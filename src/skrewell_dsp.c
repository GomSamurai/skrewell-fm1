/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1 fixed-point C DSP engine.
 * Strict JieLi pi32v2 compliance:
 *   - No float / double / libm
 *   - No 64-bit division or modulo (only 32-bit unsigned/signed division, guarded != 0)
 *   - No constants in 0xFFC00000..0xFFCFFFFF
 */
#include "skrewell_dsp.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t clamp_u32(int32_t v, uint32_t hi)
{
    if (v <= 0) return 0u;
    return (uint32_t)v > hi ? hi : (uint32_t)v;
}

static uint32_t xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0x13579BDFu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* Table interpolation helpers */
static uint32_t lut_u32_256(const uint32_t *tbl, uint32_t pos_0_1023)
{
    uint32_t p = pos_0_1023 > 1023u ? 1023u : pos_0_1023;
    uint32_t q8 = (p * 255u) >> 2;
    uint32_t idx = q8 >> 8;
    uint32_t frac = q8 & 255u;
    uint32_t a = tbl[idx];
    uint32_t b = tbl[idx + 1u];
    int64_t diff = (int64_t)b - (int64_t)a;
    return (uint32_t)((int64_t)a + ((diff * (int64_t)frac) >> 8));
}

static uint16_t lut_u16_256(const uint16_t *tbl, uint32_t pos_0_1023)
{
    uint32_t p = pos_0_1023 > 1023u ? 1023u : pos_0_1023;
    uint32_t q8 = (p * 255u) >> 2;
    uint32_t idx = q8 >> 8;
    uint32_t frac = q8 & 255u;
    int32_t a = (int32_t)tbl[idx];
    int32_t b = (int32_t)tbl[idx + 1u];
    return (uint16_t)(a + (((b - a) * (int32_t)frac) >> 8));
}

/* Skrewell shaper curve: pos=0 -> v^4, pos=512 -> v, pos=1023 -> v^(1/4). */
static uint32_t shape_bar(uint32_t v, uint32_t pos)
{
    uint32_t v_q15, v2, v4, qidx, qsub, vq_q15, out_q15;
    if (v == 0u) return 0u;
    if (v >= 1023u) return 1023u;
    v_q15 = (v << 15) / 1023u;
    if (pos <= 512u) {
        v2 = (v_q15 * v_q15) >> 15;
        v4 = (v2 * v2) >> 15;
        out_q15 = v4 + (uint32_t)(((int32_t)v_q15 - (int32_t)v4) * (int32_t)pos >> 9);
    } else {
        uint32_t p2 = pos - 512u;
        uint32_t q8 = (v_q15 * 256u) >> 15;
        qidx = q8 > 255u ? 255u : q8;
        qsub = (v_q15 - (qidx << 7));
        vq_q15 = (uint32_t)SKR_QRT_Q15[qidx] +
                 (((uint32_t)(SKR_QRT_Q15[qidx + 1u] - SKR_QRT_Q15[qidx]) * qsub) >> 7);
        out_q15 = v_q15 + (((vq_q15 - v_q15) * p2) >> 9);
    }
    return (out_q15 * 1023u) >> 15;
}

/* 2^x where x is Q12 octaves (4096 = 1.0). Returns Q15 (32768 = 1.0). */
#define SKR_RENDER_NV SKR_LIVE_VOICES    /* voices actually computed; the 4th is kept in the format for compatibility */

static inline uint32_t skr_exp2_q15(int32_t x_q12)
{
    int32_t ipart, f_q12;
    uint32_t idx, sub, frac_q15;
    if (x_q12 < -24576) x_q12 = -24576;
    if (x_q12 >  24576) x_q12 =  24576;
    if (x_q12 >= 0) {
        ipart = x_q12 >> 12;
    } else {
        ipart = -(((-x_q12) + 4095) >> 12);
    }
    f_q12 = x_q12 - (ipart * 4096);
    idx = (uint32_t)f_q12 >> 4;
    sub = (uint32_t)f_q12 & 15u;
    frac_q15 = SKR_EXP2_FRAC_Q15[idx] +
               (((SKR_EXP2_FRAC_Q15[idx + 1u] - SKR_EXP2_FRAC_Q15[idx]) * sub) >> 4);
    if (ipart >= 0) return frac_q15 << (uint32_t)ipart;
    return frac_q15 >> (uint32_t)(-ipart);
}

/* Fast Q14 tanh(x): input x in Q14 (16384 = 1.0), output in [-16384, 16384]. */
static inline int32_t skr_tanh_q14(int32_t x_q14)
{
    int32_t neg = 0, ax, idx, frac, y;
    if (x_q14 < 0) {
        neg = 1;
        ax = -x_q14;
    } else {
        ax = x_q14;
    }
    if (ax >= 65536) return neg ? -16384 : 16384;
    idx = ax >> 8;
    frac = ax & 255;
    y = (int32_t)SKR_TANH_Q15[idx] +
        ((((int32_t)SKR_TANH_Q15[idx + 1] - (int32_t)SKR_TANH_Q15[idx]) * frac) >> 8);
    y >>= 1;
    return neg ? -y : y;
}

static inline __attribute__((always_inline)) int32_t skr_fold_q14(int32_t x)
{
    int32_t v = x + (x >> 1);
    int32_t pass;
    for (pass = 0; pass < 4; pass++) {
        if (v > 16384) v = 32768 - v;
        else if (v < -16384) v = -32768 - v;
        else break;
    }
    return clamp_i32(v, -16384, 16384);
}

/* Continuous C1 parabolic knee saturator in Q14 (<= 1 multiply, zero LUT miss). */
static inline int32_t fast_sat_q14(int32_t x)
{
    int32_t neg = 0, ax, e;
    if (x < 0) {
        neg = 1;
        ax = -x;
    } else {
        ax = x;
    }
    if (ax <= 12288) return x;
    if (ax >= 20480) return neg ? -16384 : 16384;
    e = ax - 12288;
    ax = 12288 + e - ((e * e) >> 14);
    return neg ? -ax : ax;
}

static void svf_compute_coefs(skr_svf_coef_t *c, uint16_t g_q14, int32_t k_q14)
{
    uint32_t g = (uint32_t)g_q14;
    uint32_t gk = g + (uint32_t)k_q14;
    uint32_t denom_q14 = 16384u + ((g * gk) >> 14);
    uint32_t a1 = (1u << 29) / denom_q14;
    uint32_t a2 = (g * a1) >> 14;
    uint32_t a3 = (g * a2) >> 14;
    c->a1 = (uint16_t)(a1 > 32768u ? 32768u : a1);
    c->a2 = (uint16_t)(a2 > 32768u ? 32768u : a2);
    c->a3 = (uint16_t)(a3 > 32768u ? 32768u : a3);
    c->k_q14 = (uint16_t)clamp_i32(k_q14, 800, 32767);
}

static inline __attribute__((always_inline)) void svf_process(skr_svf_t *s, int32_t v0, const skr_svf_coef_t *c)
{
    int32_t v3 = clamp_i32(v0 - s->ic2, -32767, 32767);
    int32_t bp = ((int32_t)c->a1 * s->ic1 + (int32_t)c->a2 * v3) >> 15;
    int32_t lp = s->ic2 + (((int32_t)c->a2 * s->ic1 + (int32_t)c->a3 * v3) >> 15);
    int32_t hp;
    bp = clamp_i32(bp, -32767, 32767);
    lp = clamp_i32(lp, -32767, 32767);
    hp = v0 - (((int32_t)c->k_q14 * bp) >> 14) - lp;
    s->bp = bp;
    s->lp = lp;
    s->hp = clamp_i32(hp, -32767, 32767);
    s->ic1 = fast_sat_q14(bp + bp - s->ic1);
    s->ic2 = fast_sat_q14(lp + lp - s->ic2);
}

static inline __attribute__((always_inline)) int32_t svf_morph(const skr_svf_t *s, int32_t typ_q12)
{
    if (typ_q12 <= 4096) {
        return s->lp + (((s->bp - s->lp) * typ_q12) >> 12);
    }
    return s->bp + (((s->hp - s->bp) * (typ_q12 - 4096)) >> 12);
}

/* 12 curated original presets covering ambient, glitch, industrial, vocal & drone territories */
typedef struct {
    const char *name;
    uint8_t topo;
    uint16_t pitch_m, cut_m, del_m, flow;
    uint16_t bars[SKR_NUM_BARS][SKR_NV];
} skr_preset_def_t;

static const skr_preset_def_t SKR_PRESETS[SKR_NUM_PRESETS] = {
    {   /* 0: STAGNUM — standing pool, slow beating fifths, high feedback */
        "STAGNUM", SKR_TOPO_LOOP, 512, 540, 680, 220,
        {{360, 382, 405, 420}, {260, 520, 780,  40}, {820, 760, 790, 720}, {510, 760,  40, 260},
         {210, 240, 190, 270}, {680, 620, 740, 600}, {860, 910, 820, 950}, {940, 920, 960, 910}}
    },
    {   /* 1: GRANDO — hail, short tuned combs, high Flow scatter */
        "GRANDO", SKR_TOPO_LOOP, 560, 512, 310, 860,
        {{280, 540, 720, 910}, {750, 120, 960, 410}, {900, 820, 880, 760}, {340, 880, 160, 620},
         {320, 450, 280, 520}, {780, 650, 860, 700}, {180, 290, 140, 360}, {840, 780, 890, 810}}
    },
    {   /* 2: UNUM — star topology, voice 2 drives the whole bank */
        "UNUM", SKR_TOPO_PRE, 512, 560, 480, 640,
        {{210, 430, 640, 840}, {340, 340, 340, 340}, {880, 740, 820, 680}, {340, 340, 340, 340},
         {420, 560, 680, 760}, {240, 480, 640, 880}, {420, 550, 630, 380}, {890, 860, 920, 840}}
    },
    {   /* 3: VITRUM — glass, bright highpassed resonant combs */
        "VITRUM", SKR_TOPO_PRE, 640, 740, 390, 520,
        {{580, 690, 760, 850}, {512, 820, 200, 640}, {720, 660, 740, 620}, {820, 200, 640, 512},
         {720, 810, 770, 860}, {880, 920, 800, 960}, {260, 330, 220, 410}, {760, 720, 800, 740}}
    },
    {   /* 4: LIMUS — silt, deep dark sub-bass drones */
        "LIMUS", SKR_TOPO_LOOP, 360, 440, 740, 360,
        {{140, 185, 230, 270}, {256, 512, 768, 128}, {940, 880, 910, 840}, {768, 256, 512,  40},
         {140, 180, 160, 210}, {460, 520, 440, 550}, {780, 850, 910, 720}, {950, 930, 940, 900}}
    },
    {   /* 5: CHORDA — harmonic string chord in calm BARE topology */
        "CHORDA", SKR_TOPO_BARE, 512, 512, 512, 260,
        {{360, 445, 505, 595}, {256, 512, 768, 100}, {860, 720, 640, 560}, {512, 768, 256, 880},
         {500, 500, 500, 500}, {500, 500, 500, 500}, {340, 410, 470, 530}, {910, 890, 920, 880}}
    },
    {   /* 6: AETHER — wide shimmer pad, gentle ring-mod & long combs */
        "AETHER", SKR_TOPO_PRE, 580, 620, 610, 310,
        {{420, 495, 565, 680}, {340, 680,  20, 980}, {780, 700, 740, 650}, {680, 340, 980,  20},
         {520, 610, 580, 690}, {320, 440, 380, 510}, {720, 790, 850, 690}, {930, 900, 950, 890}}
    },
    {   /* 7: FERRUM — metallic industrial bell / clang */
        "FERRUM", SKR_TOPO_LOOP, 540, 590, 260, 740,
        {{480, 615, 730, 890}, {680, 320, 910, 120}, {880, 840, 860, 790}, {900, 100, 650, 380},
         {440, 530, 480, 620}, {720, 790, 680, 840}, {120, 165, 210, 145}, {920, 880, 940, 870}}
    },
    {   /* 8: FRACTURA — broken clicks, sputtering gate-like chaos */
        "FRACTURA", SKR_TOPO_LOOP, 450, 480, 420, 940,
        {{110, 760, 290, 940}, {980,  40, 620, 310}, {960, 310, 880, 450}, {140, 920, 480, 770},
         {190, 580, 310, 740}, {610, 840, 540, 910}, {240, 680, 130, 890}, {960, 780, 920, 690}}
    },
    {   /* 9: NEBULA — warm parabolic choir / drifting organ */
        "NEBULA", SKR_TOPO_BARE, 480, 512, 660, 430,
        {{310, 385, 455, 530}, {512, 820, 190, 640}, {840, 780, 820, 760}, {180, 440, 720, 960},
         {500, 500, 500, 500}, {500, 500, 500, 500}, {690, 740, 810, 870}, {880, 910, 860, 920}}
    },
    {   /* 10: VORTEX — circular chain 1->2->3->4->1 cross-modulation */
        "VORTEX", SKR_TOPO_LOOP, 512, 520, 500, 780,
        {{330, 470, 610, 750}, {341, 682, 1023,  0}, {860, 860, 860, 860}, {341, 682, 1023,  0},
         {290, 390, 490, 590}, {660, 720, 780, 840}, {380, 460, 540, 620}, {910, 910, 910, 910}}
    },
    {   /* 11: CRYSTAL — high pitched glistening ice combs */
        "CRYSTAL", SKR_TOPO_PRE, 720, 780, 320, 480,
        {{640, 720, 810, 910}, { 80, 940, 380, 640}, {790, 740, 820, 710}, {640, 380, 940,  80},
         {640, 710, 790, 850}, {490, 620, 750, 880}, {160, 210, 270, 320}, {880, 850, 910, 830}}
    },
    {   /* 12: FOLDRA — West-Coast harmonic wavefolder feedback */
        "FOLDRA", SKR_TOPO_FOLD, 500, 560, 460, 540,
        {{320, 440, 560, 680}, {420, 840, 180, 620}, {860, 820, 780, 740}, {210, 640, 480, 900},
         {310, 420, 380, 490}, {610, 690, 580, 740}, {320, 410, 360, 470}, {900, 880, 920, 860}}
    },
    {   /* 13: ABYSS — cavernous sub-harmonic ocean */
        "ABYSS", SKR_TOPO_LOOP, 310, 380, 840, 320,
        {{110, 145, 195, 240}, {256, 512, 768, 128}, {960, 900, 920, 860}, {512, 256, 768, 128},
         {130, 160, 140, 190}, {420, 480, 400, 510}, {880, 940, 980, 840}, {960, 940, 970, 920}}
    },
    {   /* 14: SOLIS — radiant resonant fifths choir */
        "SOLIS", SKR_TOPO_PRE, 540, 660, 520, 240,
        {{390, 460, 530, 600}, {120, 380, 640, 900}, {840, 790, 810, 760}, {340, 680,  40, 512},
         {520, 590, 560, 630}, {260, 340, 300, 420}, {460, 530, 490, 580}, {920, 900, 940, 880}}
    },
    {   /* 15: KINETIC — hyper-fast polyrhythmic scatter combs */
        "KINETIC", SKR_TOPO_LOOP, 620, 640, 180, 890,
        {{440, 690, 310, 880}, {920, 180, 740, 460}, {910, 860, 890, 830}, {680, 120, 840, 380},
         {380, 520, 440, 610}, {790, 710, 860, 650}, { 90, 130, 110, 160}, {860, 820, 890, 840}}
    },
    {   /* 16: PLASMA — liquid Buchla-style cross-folded formants */
        "PLASMA", SKR_TOPO_FOLD, 560, 610, 380, 720,
        {{280, 510, 640, 790}, {620, 240, 880, 410}, {880, 840, 810, 770}, {410, 820, 290, 680},
         {440, 560, 490, 640}, {680, 760, 640, 810}, {220, 310, 260, 380}, {930, 900, 950, 890}}
    },
    {   /* 17: MONOLITH — brutalist industrial drone slab */
        "MONOLITH", SKR_TOPO_LOOP, 400, 490, 240, 810,
        {{190, 260, 390, 520}, {780, 340, 960, 160}, {980, 940, 960, 910}, {840, 420, 920, 210},
         {280, 360, 420, 510}, {740, 810, 690, 860}, {140, 180, 120, 210}, {950, 930, 960, 920}}
    },
    {   /* 18: SPECTRA — crystalline bell resonators */
        "SPECTRA", SKR_TOPO_PRE, 680, 710, 290, 410,
        {{520, 650, 740, 870}, {320, 680, 940, 180}, {780, 720, 760, 690}, {640, 240, 860, 420},
         {610, 690, 740, 810}, {420, 510, 460, 580}, {190, 240, 290, 340}, {890, 860, 910, 840}}
    },
    {   /* 19: PULSAR — syncopated FM wavefold pulse train */
        "PULSAR", SKR_TOPO_FOLD, 480, 520, 210, 910,
        {{240, 480, 720, 960}, {840, 420, 140, 680}, {920, 870, 900, 840}, {310, 760, 520, 940},
         {340, 480, 410, 580}, {720, 800, 680, 850}, {160, 220, 140, 280}, {910, 880, 930, 860}}
    },
    {   /* 20: VELVET — lush warm analog-parabolic brass bed */
        "VELVET", SKR_TOPO_BARE, 460, 512, 580, 190,
        {{300, 365, 435, 505}, {180, 440, 700, 920}, {820, 780, 800, 740}, {240, 520, 780, 120},
         {500, 500, 500, 500}, {500, 500, 500, 500}, {480, 540, 600, 660}, {890, 870, 900, 860}}
    },
    {   /* 21: ACIDIC — squelchy high-Q sweeping comb lines */
        "ACIDIC", SKR_TOPO_LOOP, 440, 620, 340, 670,
        {{220, 340, 460, 580}, {512, 820, 240, 690}, {900, 850, 880, 820}, {340, 680, 180, 840},
         {480, 620, 540, 690}, {680, 740, 620, 790}, {260, 320, 380, 440}, {940, 910, 950, 890}}
    },
    {   /* 22: CYBERIA — dark neon cybernetic fold matrix */
        "CYBERIA", SKR_TOPO_FOLD, 530, 600, 430, 760,
        {{370, 510, 660, 810}, {740, 210, 920, 480}, {890, 840, 870, 810}, {480, 910, 220, 690},
         {390, 510, 450, 590}, {660, 740, 620, 790}, {290, 370, 330, 420}, {930, 900, 940, 880}}
    },
    {   /* 23: OMEGA — massive multi-octave folded catastrophe drone */
        "OMEGA", SKR_TOPO_FOLD, 410, 470, 760, 610,
        {{160, 310, 540, 820}, {340, 680, 1020,  60}, {940, 900, 920, 880}, {680, 1020,  60, 340},
         {210, 320, 430, 540}, {590, 680, 640, 740}, {640, 760, 840, 920}, {970, 950, 980, 940}}
    },
    /* ---- 24..31: the SHAPE family. Not about the sound: the voice traces a closed figure in L/R and the
     * XY visualizer draws it. The bars are the STARTING POINT: macros PTCH (speed), CUT (opening), DEL
     * (lobes / Lissajous ratio) and FLOW (speed) keep morphing it, and the bar editor is live. */
    {   /* 24: CIRCLE — polar with a tiny depth, so CUT can open it */
        "CIRCLE", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {900, 900, 900, 900}, {0, 0, 0, 0},
         {64, 64, 64, 64}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}}
    },
    {   /* 25: HEXAGON — six lobes (TIME 320), medium depth */
        "HEXAGON", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {880, 880, 880, 880}, {0, 0, 0, 0},
         {750, 750, 750, 750}, {0, 0, 0, 0}, {320, 320, 320, 320}, {0, 0, 0, 0}}
    },
    {   /* 26: RHOMBUS — four deep lobes */
        "RHOMBUS", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {880, 880, 880, 880}, {0, 0, 0, 0},
         {880, 880, 880, 880}, {0, 0, 0, 0}, {110, 110, 110, 110}, {0, 0, 0, 0}}
    },
    {   /* 27: STAR — five sharp points (deepest) */
        "STAR", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {860, 860, 860, 860}, {0, 0, 0, 0},
         {1000, 1000, 1000, 1000}, {0, 0, 0, 0}, {210, 210, 210, 210}, {0, 0, 0, 0}}
    },
    {   /* 28: TRIANG — three lobes, soft depth */
        "TRIANG", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {880, 880, 880, 880}, {0, 0, 0, 0},
         {650, 650, 650, 650}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}}
    },
    {   /* 29: LISSAJ — Lissajous 1:2 (TYPE >= 512, TIME 0 -> a=1, CUT 64 -> b=2) */
        "LISSAJ", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {900, 900, 900, 900}, {0, 0, 0, 0},
         {64, 64, 64, 64}, {1023, 1023, 1023, 1023}, {0, 0, 0, 0}, {0, 0, 0, 0}}
    },
    {   /* 30: LISS32 — Lissajous 3:2 */
        "LISS32", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {900, 900, 900, 900}, {0, 0, 0, 0},
         {64, 64, 64, 64}, {1023, 1023, 1023, 1023}, {256, 256, 256, 256}, {0, 0, 0, 0}}
    },
    {   /* 31: GEOMET — four voices, four different figures at once */
        "GEOMET", SKR_TOPO_SHAPE, 512, 512, 512, 512,
        {{512, 512, 512, 512}, {0, 0, 0, 0}, {920, 820, 880, 840}, {0, 0, 0, 0},
         {64, 750, 1000, 64}, {0, 0, 0, 1023}, {0, 320, 210, 512}, {0, 0, 0, 0}}
    }
};

static void skr_control_tick(skr_engine_t *e)
{
    uint32_t c;
    uint32_t flow = clamp_u32((int32_t)e->patch.flow + (int32_t)e->mod_flow, 1023u);
    uint32_t m_pitch = clamp_u32((int32_t)e->patch.macro_pitch + (int32_t)e->mod_pitch, 1023u);
    uint32_t m_cut   = clamp_u32((int32_t)e->patch.macro_cutoff + (int32_t)e->mod_cutoff, 1023u);
    uint32_t m_del   = clamp_u32((int32_t)e->patch.macro_delay + (int32_t)e->mod_delay, 1023u);

    int32_t total_st, trans_q12, trans_ratio_q15, del_trans_q15;
    uint32_t res_q14, smt_idx, mean_del_pos = 0u;
    uint16_t c_glide, d_glide;

    /* Morph interpolation toward random targets if active */
    if (e->morph_active && e->morph_mode != 2u && e->morph_mode != 3u) {
        uint32_t step_q16 = 64u + ((uint32_t)e->morph_speed << 3);
        uint32_t arrived = 1u;
        uint32_t fn;
        for (fn = 0; fn < SKR_NUM_BARS; fn++) {
            for (c = 0; c < SKR_NV; c++) {
                uint32_t cur = e->morph_q16[fn][c];
                uint32_t tgt = (uint32_t)e->morph_target[fn][c] << 16;
                if (cur < tgt) {
                    uint32_t diff = tgt - cur;
                    cur = diff <= step_q16 ? tgt : cur + step_q16;
                    arrived = 0u;
                } else if (cur > tgt) {
                    uint32_t diff = cur - tgt;
                    cur = diff <= step_q16 ? tgt : cur - step_q16;
                    arrived = 0u;
                }
                e->morph_q16[fn][c] = cur;
                e->patch.bars[fn][c] = (uint16_t)(cur >> 16);
            }
        }
        if (arrived) skr_morph_trigger(e);
    } else if (e->morph_active && e->morph_mode == 2u) {
        /* STEP: move only on a sequencer step, so the patch escalates instead of sliding */
        if (e->morph_step) {
            uint32_t step_q16 = 64u + ((uint32_t)e->morph_speed << 3);
            uint32_t arrived = 1u;
            uint32_t fn;
            for (fn = 0; fn < SKR_NUM_BARS; fn++) {
                for (c = 0; c < SKR_NV; c++) {
                    uint32_t cur = e->morph_q16[fn][c];
                    uint32_t tgt = (uint32_t)e->morph_target[fn][c] << 16;
                    if (cur < tgt) { uint32_t d = tgt - cur; cur = d <= step_q16 ? tgt : cur + step_q16; arrived = 0u; }
                    else if (cur > tgt) { uint32_t d = cur - tgt; cur = d <= step_q16 ? tgt : cur - step_q16; arrived = 0u; }
                    e->morph_q16[fn][c] = cur;
                    e->patch.bars[fn][c] = (uint16_t)(cur >> 16);
                }
            }
            if (arrived) skr_morph_trigger(e);
        }
    } else if (e->morph_active && e->morph_mode == 3u) {
        /* RND: jump straight to a fresh target every step (rhythmic chaos) */
        if (e->morph_step) {
            uint32_t fn;
            skr_morph_trigger(e);
            for (fn = 0; fn < SKR_NUM_BARS; fn++) {
                for (c = 0; c < SKR_NV; c++) {
                    e->morph_q16[fn][c] = (uint32_t)e->morph_target[fn][c] << 16;
                    e->patch.bars[fn][c] = e->morph_target[fn][c];
                }
            }
        }
    }
    e->morph_step = 0u;

    e->fm_log_q12 = (int32_t)((flow * 16384u) / 1023u);
    e->am_depth_q12 = (int32_t)((flow * 20480u) / 1023u);
    res_q14 = 14745u - ((flow * 9830u) / 1023u);
    e->filt_k_q14 = (int32_t)(2u * (16384u - res_q14));
    e->nrm_floor_q14 = (int32_t)(16384u - ((flow * 15893u) / 1023u));

    total_st = clamp_i32((int32_t)e->patch.transpose_st + (int32_t)e->mod_transpose, -36, 36);
    trans_q12 = (total_st * 4096) / 12;
    trans_ratio_q15 = (int32_t)skr_exp2_q15(trans_q12);
    del_trans_q15 = (int32_t)skr_exp2_q15(-trans_q12);

    smt_idx = 60u + ((flow * 160u) >> 10);
    c_glide = SKR_ONEPOLE_Q15[smt_idx > 255u ? 255u : smt_idx];
    d_glide = SKR_ONEPOLE_Q15[(smt_idx >> 1) + 20u];
    {
        uint32_t cg = (uint32_t)c_glide * SKR_CTRL_N;
        uint32_t dg = (uint32_t)d_glide * SKR_CTRL_N;
        c_glide = (uint16_t)(cg > 30000u ? 30000u : cg);
        d_glide = (uint16_t)(dg > 24000u ? 24000u : dg);
    }

    for (c = 0; c < SKR_NV; c++) {
        uint32_t p_bar = shape_bar(e->patch.bars[SKR_BAR_PITCH][c], m_pitch);
        uint32_t cut_bar = shape_bar(e->patch.bars[SKR_BAR_CUT][c], m_cut);
        uint32_t typ_bar = e->patch.bars[SKR_BAR_TYP][c];
        uint32_t del_bar = shape_bar(e->patch.bars[SKR_BAR_TIME][c], m_del);

        uint32_t raw_inc = lut_u32_256(SKR_PITCH_INC, p_bar);
        uint32_t tgt_inc = (uint32_t)(((uint64_t)raw_inc * (uint32_t)trans_ratio_q15) >> 15);
        uint32_t raw_del = lut_u32_256(SKR_DEL_SMP_Q8, del_bar);
        uint32_t tgt_del = (uint32_t)(((uint64_t)raw_del * (uint32_t)del_trans_q15) >> 15);

        uint16_t tgt_cut_g, tgt_lp_g;
        int32_t tgt_amp = (int32_t)((e->patch.bars[SKR_BAR_AMP][c] << 14) / 1023u);
        int32_t tgt_fbk = (int32_t)((e->patch.bars[SKR_BAR_FBK][c] << 14) / 1023u);
        int32_t tgt_typ = (int32_t)((typ_bar << 13) / 1023u);
        int32_t tgt_fm_pos = (int32_t)((e->patch.bars[SKR_BAR_FM][c] * ((SKR_NV - 1u) * 4096u)) / 1023u);
        int32_t tgt_am_pos = (int32_t)((e->patch.bars[SKR_BAR_AM][c] * ((SKR_NV - 1u) * 4096u)) / 1023u);

        if (tgt_inc > 0x70000000u) tgt_inc = 0x70000000u;
        if (tgt_inc < 100u) tgt_inc = 100u;
        if (tgt_del < 256u) tgt_del = 256u;
        if (tgt_del > ((SKR_DELAY_LEN - 2u) << 8)) tgt_del = (SKR_DELAY_LEN - 2u) << 8;
        mean_del_pos += del_bar;

        if (e->patch.topology == SKR_TOPO_LOOP || e->patch.topology == SKR_TOPO_FOLD) {
            uint32_t lp_norm = ((cut_bar * (1023u - typ_bar)) >> 11) + typ_bar;
            uint32_t hp_norm = (lp_norm * typ_bar) >> 10;
            tgt_cut_g = lut_u16_256(SKR_TAN_Q14, hp_norm > 1023u ? 1023u : hp_norm);
            tgt_lp_g  = lut_u16_256(SKR_TAN_Q14, lp_norm > 1023u ? 1023u : lp_norm);
        } else {
            tgt_cut_g = lut_u16_256(SKR_TAN_Q14, cut_bar);
            tgt_lp_g  = tgt_cut_g;
        }

        e->base_inc[c] += (uint32_t)(((int64_t)((int32_t)tgt_inc - (int32_t)e->base_inc[c]) * c_glide) >> 15);
        e->del_smp_q8[c] += (uint32_t)(((int64_t)((int32_t)tgt_del - (int32_t)e->del_smp_q8[c]) * d_glide) >> 15);
        e->amp_q14[c] += (int32_t)(((int64_t)(tgt_amp - e->amp_q14[c]) * d_glide) >> 15);
        e->fbk_q14[c] += (int32_t)(((int64_t)(tgt_fbk - e->fbk_q14[c]) * d_glide) >> 15);
        e->typ_q12[c] += (int32_t)(((int64_t)(tgt_typ - e->typ_q12[c]) * d_glide) >> 15);
        e->fm_pos_q12[c] += (int32_t)(((int64_t)(tgt_fm_pos - e->fm_pos_q12[c]) * d_glide) >> 15);
        e->am_pos_q12[c] += (int32_t)(((int64_t)(tgt_am_pos - e->am_pos_q12[c]) * d_glide) >> 15);
        e->cut_g_q14[c] = (uint16_t)((int32_t)e->cut_g_q14[c] +
                          (((int32_t)tgt_cut_g - (int32_t)e->cut_g_q14[c]) * (int32_t)d_glide >> 15));
        e->lp_g_q14[c]  = (uint16_t)((int32_t)e->lp_g_q14[c] +
                          (((int32_t)tgt_lp_g - (int32_t)e->lp_g_q14[c]) * (int32_t)d_glide >> 15));

        svf_compute_coefs(&e->cut_c[c], e->cut_g_q14[c], e->filt_k_q14);
        svf_compute_coefs(&e->lp_c[c], e->lp_g_q14[c], e->filt_k_q14);
    }

    {
        uint32_t avg_del = mean_del_pos / SKR_NV;
        uint32_t nrm_speed = 60u + ((flow * 140u) >> 10) + (((1023u - avg_del) * 40u) >> 10);
        if (nrm_speed > 255u) nrm_speed = 255u;
        e->sm_coef_q15 = SKR_ONEPOLE_Q15[nrm_speed];
        e->rel_coef_q15 = (uint16_t)(32768u - (e->sm_coef_q15 >> 2));
        if (e->rel_coef_q15 > 32766u) e->rel_coef_q15 = 32766u;
    }
}

void skr_reset_audio(skr_engine_t *e)
{
    uint32_t i;
    memset(e->svf_a, 0, sizeof(e->svf_a));
    memset(e->svf_b, 0, sizeof(e->svf_b));
    memset(e->del_w, 0, sizeof(e->del_w));
    if (e->delay_buf) {
        memset(e->delay_buf, 0, SKR_NLEV * SKR_DELAY_LEN * sizeof(int16_t));
    }
    for (i = 0; i < SKR_NLEV; i++) {
        uint32_t ph_step = 0x80000000u / (SKR_NLEV >> 1);
        e->phase[i] = i * ph_step;
        e->y[i] = 0;
        e->y_prev[i] = 0;
        e->norm[i].env = 0;
        e->norm[i].sm = 16384;
        e->norm[i].inv_q15 = 32768;
    }
    e->dcx_l = e->dcy_l = e->dcx_r = e->dcy_r = 0;
    e->ctrl_rem = 0;
    e->scope_idx = 0u;
    memset(e->scope_lp_x, 0, sizeof(e->scope_lp_x));
    memset(e->scope_lp_y, 0, sizeof(e->scope_lp_y));
}

void skr_load_preset(skr_engine_t *e, uint32_t idx)
{
    const skr_preset_def_t *p = &SKR_PRESETS[idx % SKR_NUM_PRESETS];
    uint32_t fn, c;
    e->patch.topology = p->topo;
    e->patch.macro_pitch = p->pitch_m;
    /* Voicing safety: the factory table was voiced loud and bright, and the FM index plus feedback are what
     * make a patch screech on the first listen. Darken the macro cutoff by 25% and trim the two harsh bars;
     * the user can still open them from the EDIT page, but no preset is aggressive out of the box. */
    e->patch.macro_cutoff = (uint16_t)(((uint32_t)p->cut_m * 3u) / 4u);
    e->patch.macro_delay = p->del_m;
    e->patch.flow = (uint16_t)(((uint32_t)p->flow * 3u) / 4u);
    e->morph_active = 0u;
    for (fn = 0; fn < SKR_NUM_BARS; fn++) {
        for (c = 0; c < SKR_NV; c++) {
            uint16_t v = p->bars[fn][c];
            if (fn == 1u && v > 700u) v = 700u;   /* FM index: no screech */
            if (fn == 7u && v > 850u) v = 850u;   /* feedback: no runaway */
            e->patch.bars[fn][c] = v;
            e->morph_target[fn][c] = v;
            e->morph_q16[fn][c] = (uint32_t)v << 16;
        }
    }
    skr_control_tick(e);
}

const char *skr_preset_name(uint32_t idx)
{
    return SKR_PRESETS[idx % SKR_NUM_PRESETS].name;
}

void skr_randomize(skr_engine_t *e, int func_only)
{
    uint32_t fn, c;
    uint32_t star_mode = (xorshift32(&e->rng) & 3u) == 0u;
    uint32_t star_src = (xorshift32(&e->rng) % SKR_NV) * (1023u / (SKR_NV - 1u));
    for (fn = 0; fn < SKR_NUM_BARS; fn++) {
        if (func_only >= 0 && (int)fn != func_only) continue;
        for (c = 0; c < SKR_NV; c++) {
            uint32_t r = xorshift32(&e->rng) & 1023u;
            if (fn == SKR_BAR_FBK) r = 560u + (r * 440u >> 10);
            else if (fn == SKR_BAR_AMP) r = 420u + (r * 580u >> 10);
            else if (fn == SKR_BAR_FM && star_mode) r = star_src;
            e->patch.bars[fn][c] = (uint16_t)r;
            e->morph_q16[fn][c] = r << 16;
        }
    }
}

void skr_morph_trigger(skr_engine_t *e)
{
    uint32_t fn, c;
    for (fn = 0; fn < SKR_NUM_BARS; fn++) {
        for (c = 0; c < SKR_NV; c++) {
            uint32_t r = xorshift32(&e->rng) & 1023u;
            if (fn == SKR_BAR_FBK) r = 620u + (r * 380u >> 10);
            else if (fn == SKR_BAR_AMP) r = 450u + (r * 550u >> 10);
            e->morph_target[fn][c] = (uint16_t)r;
            e->morph_q16[fn][c] = (uint32_t)e->patch.bars[fn][c] << 16;
        }
    }
}

void skr_init(skr_engine_t *e, int16_t (*delay_buf)[SKR_DELAY_LEN], uint32_t seed)
{
    uint32_t c;
    memset(e, 0, sizeof(*e));
    e->delay_buf = delay_buf;
    e->rng = seed ? seed : 0x534B5257u;
    e->patch.master_q15 = 24576u;
    e->mod_amp_q15 = 32767u;
    e->morph_speed = 240u;
    e->stereo_width = 640u;
    e->comb_freeze = 0u;
    skr_reset_audio(e);
    skr_load_preset(e, 0u);
    for (c = 0; c < 16u; c++) skr_control_tick(e);
}

static inline int32_t read_delay_q14(const int16_t *buf, uint16_t w, uint32_t d_q8)
{
    uint32_t i = d_q8 >> 8;
    uint32_t frac = d_q8 & 255u;
    int32_t a, b;
    if (i < 1u) i = 1u;
    if (i >= SKR_DELAY_LEN - 1u) i = SKR_DELAY_LEN - 2u;
    a = (int32_t)buf[(w - i) & SKR_DELAY_MASK];
    b = (int32_t)buf[(w - i - 1u) & SKR_DELAY_MASK];
    return a + (((b - a) * (int32_t)frac) >> 8);
}

/* ---- Shape engine (topology 4): not a feedback network but a visual one. The voice traces a closed
 * figure in the L/R plane, which is exactly what the XY visualizer draws.
 *   bars[TYP]  >= 512  -> Lissajous: a = 1 + TIME/128, b = 2 + CUT/128
 *   bars[TYP]  <  512  -> polar: r = 1 + depth*sin(k*theta), k = 3 + TIME/102, depth = CUT/39
 * The macros are applied through shape_bar() exactly like the chaotic path does, so PTCH moves the phasor,
 * CUT opens the figure and DEL counts its lobes: a shape preset is a starting point, not a fixed picture. */
static inline int32_t shape_sin_q15(uint32_t ph)
{
    uint32_t idx = (ph >> 24) & 255u;
    int32_t frac = (int32_t)((ph >> 16) & 255u);
    int32_t a = (int32_t)SKR_SINE_Q15[idx];
    int32_t b = (int32_t)SKR_SINE_Q15[(idx + 1u) & 255u];
    return a + (((b - a) * frac) >> 8);
}

static void skr_render_shape(skr_engine_t *e, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n, c;
    int32_t vca = e->vca_prev;
    int32_t vca_tgt = ((int32_t)e->patch.master_q15 * (int32_t)e->mod_amp_q15) >> 15;
    uint32_t flow = clamp_u32((int32_t)e->patch.flow + (int32_t)e->mod_flow, 1023u);
    uint32_t m_pitch = clamp_u32((int32_t)e->patch.macro_pitch  + (int32_t)e->mod_pitch,  1023u);
    uint32_t m_cut   = clamp_u32((int32_t)e->patch.macro_cutoff + (int32_t)e->mod_cutoff, 1023u);
    uint32_t m_del   = clamp_u32((int32_t)e->patch.macro_delay  + (int32_t)e->mod_delay,  1023u);

    for (n = 0u; n < n_frames; n++) {
        int32_t sum_l = 0, sum_r = 0, dv = vca_tgt - vca;
        vca += (dv > 0) ? (dv >> 3) : (dv >> 6);
        for (c = 0u; c < SKR_NV; c++) {
            uint32_t pb = shape_bar(e->patch.bars[SKR_BAR_PITCH][c], m_pitch);
            uint32_t cb = shape_bar(e->patch.bars[SKR_BAR_CUT][c],   m_cut);
            uint32_t tb = shape_bar(e->patch.bars[SKR_BAR_TIME][c],  m_del);
            int32_t  amp = (int32_t)e->patch.bars[SKR_BAR_AMP][c];
            uint32_t lis = (e->patch.bars[SKR_BAR_TYP][c] >= 512u) ? 1u : 0u;
            int32_t  size_q15 = 8192 + amp * 24;                  /* 8192..32744 */
            uint32_t inc = (1u << 24) + (pb << 14) + (flow << 13) + ((uint32_t)c << 20);
            int32_t  l, r;
            uint32_t ph;
            e->phase[c * 2u] += inc;
            ph = e->phase[c * 2u] + ((uint32_t)c << 28);          /* a quarter turn per voice */
            if (!lis) {
                uint32_t k = 3u + ((tb * 10u) >> 10);             /* 3..12 lobes */
                int32_t  depth = (int32_t)(cb * 26u);             /* 0..~0.8 */
                int32_t ct = shape_sin_q15(ph + 0x40000000u);
                int32_t st = shape_sin_q15(ph);
                if (depth > 0) {
                    int32_t m = shape_sin_q15(ph * k);
                    int32_t rad = 32767 + ((depth * m) >> 15);
                    ct = (ct * rad) >> 15;
                    st = (st * rad) >> 15;
                }
                l = ct; r = st;
            } else {
                uint32_t a = 1u + (tb >> 7);                      /* 1..8 */
                uint32_t b = 2u + (cb >> 7);                      /* 2..9 */
                l = shape_sin_q15(ph * a);
                r = shape_sin_q15(ph * b);
            }
            l = (l * size_q15) >> 15;
            r = (r * size_q15) >> 15;
            l = clamp_i32(l, -32767, 32767);   /* the radial opening can push past full scale */
            r = clamp_i32(r, -32767, 32767);
            e->y[c * 2u] = l;
            e->y[c * 2u + 1u] = r;
            sum_l += l; sum_r += r;
        }
        if ((n & 7u) == 0u) {
            uint8_t sidx = (uint8_t)(e->scope_idx & (SKR_SCOPE_PTS - 1u));
            for (c = 0u; c < SKR_NV; c++) {
                e->scope_lp_x[c] += (e->y[c * 2u] - e->scope_lp_x[c]) >> 1;
                e->scope_lp_y[c] += (e->y[c * 2u + 1u] - e->scope_lp_y[c]) >> 1;
                e->scope_ring_x[sidx][c] = (int16_t)clamp_i32(e->scope_lp_x[c], -24576, 24576);
                e->scope_ring_y[sidx][c] = (int16_t)clamp_i32(e->scope_lp_y[c], -24576, 24576);
            }
            e->scope_idx = (uint8_t)((sidx + 1u) & (SKR_SCOPE_PTS - 1u));
        }
        sum_l = ((sum_l >> 2) * vca) >> 15;
        sum_r = ((sum_r >> 2) * vca) >> 15;
        out_lr[2u * n]      += clamp_i32(sum_l, -32767, 32767);
        out_lr[2u * n + 1u] += clamp_i32(sum_r, -32767, 32767);
    }
    e->vca_prev = vca;
    for (n = 0u; n < SKR_NV; n++) {
        int32_t vx = e->scope_lp_x[n], vy = e->scope_lp_y[n];
        int32_t ax = vx < 0 ? -vx : vx, ay = vy < 0 ? -vy : vy;
        e->scope_x[n] = (int16_t)clamp_i32(vx, -24576, 24576);
        e->scope_y[n] = (int16_t)clamp_i32(vy, -24576, 24576);
        e->voice_lvl[n] = ((e->voice_mute_mask >> n) & 1u) ? 0u : (uint16_t)((ax + ay) >> 1);
    }
}

void skr_render(skr_engine_t *e, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n;
    int32_t vca, vca_tgt;
    if (!e || !e->delay_buf) return;
    if (e->patch.topology == SKR_TOPO_SHAPE) { skr_render_shape(e, out_lr, n_frames); return; }
    vca_tgt = ((int32_t)e->patch.master_q15 * (int32_t)e->mod_amp_q15) >> 15;
    vca = e->vca_prev;
    for (n = 0; n < n_frames; n++) {
        uint32_t c, k;
        int32_t sum_l = 0, sum_r = 0;
        uint32_t upd_inv = ((n & 15u) == 0u) ? 1u : 0u;
        if (e->ctrl_rem == 0u) {
            skr_control_tick(e);
            e->ctrl_rem = SKR_CTRL_N;
        }
        e->ctrl_rem--;

        for (k = 0; k < SKR_NLEV; k++) e->y_prev[k] = e->y[k];

        if ((n & 7u) == 0u) {
            uint8_t sidx = (uint8_t)(e->scope_idx & (SKR_SCOPE_PTS - 1u));
            for (c = 0; c < SKR_NV; c++) {
                e->scope_lp_x[c] += (e->y[c * 2u] - e->scope_lp_x[c]) >> 1;
                e->scope_lp_y[c] += (e->y[c * 2u + 1u] - e->scope_lp_y[c]) >> 1;
                e->scope_ring_x[sidx][c] = (int16_t)clamp_i32(e->scope_lp_x[c], -24576, 24576);
                e->scope_ring_y[sidx][c] = (int16_t)clamp_i32(e->scope_lp_y[c], -24576, 24576);
            }
            e->scope_idx = (uint8_t)((sidx + 1u) & (SKR_SCOPE_PTS - 1u));
        }

        /* Render three voices of the four the format carries: the 4th slot stays in the project and in the
         * patch bars (so nothing breaks and old projects load), but its DSP is not computed. That is a
         * straight 25% off the most expensive engine in the firmware. */
        for (c = 0; c < SKR_RENDER_NV; c++) {
            int32_t pf = e->fm_pos_q12[c];
            int32_t pa = e->am_pos_q12[c];
            uint32_t f0 = (uint32_t)(pf >> 12);
            uint32_t f1 = f0 + 1u < SKR_NV ? f0 + 1u : f0;
            int32_t ff = pf & 4095;
            uint32_t a0 = (uint32_t)(pa >> 12);
            uint32_t a1 = a0 + 1u < SKR_NV ? a0 + 1u : a0;
            int32_t af = pa & 4095;

            for (k = 0; k < 2u; k++) {
                uint32_t lev = c * 2u + k;
                uint32_t slot = 1u - k;
                int32_t mf = e->y_prev[f0 * 2u + slot] +
                             (((e->y_prev[f1 * 2u + slot] - e->y_prev[f0 * 2u + slot]) * ff) >> 12);
                int32_t ma = e->y_prev[a0 * 2u + slot] +
                             (((e->y_prev[a1 * 2u + slot] - e->y_prev[a0 * 2u + slot]) * af) >> 12);

                /* The FM increment (exp2 table + a 64-bit multiply) is computed every other sample and
                 * reused; the PHASE still advances every sample, so pitch and tuning do not change. The FM
                 * signal that feeds it is already band-limited far below 22 kHz. */
                uint32_t ph;
                {
                    uint32_t inc;
                    if ((n & 1u) == 0u) {
                        int32_t oct_q12 = (e->fm_log_q12 * mf) >> 14;
                        uint32_t ratio_q15 = skr_exp2_q15(oct_q12);
                        inc = (uint32_t)(((uint64_t)e->base_inc[c] * ratio_q15) >> 15);
                        if (inc > 0x70000000u) inc = 0x70000000u;
                        e->inc_hold[lev] = inc;
                    } else {
                        inc = e->inc_hold[lev];
                    }
                    ph = e->phase[lev] + inc;
                    e->phase[lev] = ph;
                }
                int32_t osc, am_mod, d, a_abs, env_dec, env_e, r, loop_sum;
                uint16_t w;

                if (e->patch.topology == SKR_TOPO_BARE) {
                    int32_t x = (int32_t)(ph >> 17) - 16384;
                    int32_t ax = x < 0 ? -x : x;
                    osc = (x * (16384 - ax)) >> 12;
                } else {
                    osc = (int32_t)SKR_PULSE_Q14[ph >> 24];
                }

                am_mod = clamp_i32(16384 + ((e->am_depth_q12 * ma) >> 12), -49152, 49152);
                osc = (osc * e->amp_q14[c]) >> 14;
                osc = (osc * am_mod) >> 14;
                osc = clamp_i32(osc, -65536, 65536);

                d = read_delay_q14(e->delay_buf[lev], e->del_w[lev], e->del_smp_q8[c]);
                a_abs = d < 0 ? -d : d;
                if (a_abs > 32768) a_abs = 32768;
                /* The normalizer is a slow smoother by construction: updating it every other sample halves
                 * its per-sample cost and is inaudible (the envelope moves far slower than 22 kHz). The
                 * gain it produces is still applied to every sample through inv_q15. */
                if ((n & 1u) == 0u) {
                    env_dec = (e->norm[lev].env * (int32_t)e->rel_coef_q15) >> 15;
                    e->norm[lev].env = a_abs > env_dec ? a_abs : env_dec;
                    env_e = clamp_i32(e->norm[lev].env, e->nrm_floor_q14, 32768);
                    e->norm[lev].sm += ((env_e - e->norm[lev].sm) * (int32_t)e->sm_coef_q15) >> 15;
                    if (e->norm[lev].sm < 164) e->norm[lev].sm = 164;
                }
                if (upd_inv) {
                    e->norm[lev].inv_q15 = (int32_t)((16384u << 15) / (uint32_t)e->norm[lev].sm);
                }

                r = clamp_i32((int32_t)(((int64_t)d * e->norm[lev].inv_q15) >> 15), -24576, 24576);
                e->y[lev] = r;

                {
                    int32_t fb_sig = (r * e->fbk_q14[c]) >> 14;
                    if (e->patch.topology == SKR_TOPO_PRE) {
                        svf_process(&e->svf_a[lev], osc, &e->cut_c[c]);
                        loop_sum = svf_morph(&e->svf_a[lev], e->typ_q12[c]) + fb_sig;
                    } else if (e->patch.topology == SKR_TOPO_BARE) {
                        loop_sum = osc + fb_sig;
                    } else if (e->patch.topology == SKR_TOPO_FOLD) {
                        svf_process(&e->svf_a[lev], skr_fold_q14(osc + fb_sig), &e->cut_c[c]);
                        svf_process(&e->svf_b[lev], e->svf_a[lev].hp, &e->lp_c[c]);
                        loop_sum = e->svf_b[lev].lp;
                    } else {
                        svf_process(&e->svf_a[lev], osc + fb_sig, &e->cut_c[c]);
                        svf_process(&e->svf_b[lev], e->svf_a[lev].hp, &e->lp_c[c]);
                        loop_sum = e->svf_b[lev].lp;
                    }
                }

                w = (uint16_t)((e->del_w[lev] + 1u) & SKR_DELAY_MASK);
                e->del_w[lev] = w;
                if (!e->comb_freeze) {
                    e->delay_buf[lev][w] = (int16_t)clamp_i32(loop_sum, -32767, 32767);
                }

                if (!((e->voice_mute_mask >> c) & 1u)) {
                    if (k == 0u) sum_l += r;
                    else sum_r += r;
                }
            }
        }

        {
            int32_t out_l, out_r;
            if (e->stereo_width != 512u) {
                int32_t mid = (sum_l + sum_r) >> 1;
                int32_t side = ((sum_l - sum_r) * (int32_t)e->stereo_width) >> 10;
                sum_l = mid + side;
                sum_r = mid - side;
            }
            int32_t leak_l = e->dcy_l >> 11;
            int32_t leak_r = e->dcy_r >> 11;
            if (e->dcy_l > 0 && !leak_l) leak_l = 1;
            if (e->dcy_r > 0 && !leak_r) leak_r = 1;
            e->dcy_l = sum_l - e->dcx_l + e->dcy_l - leak_l;
            e->dcx_l = sum_l;
            e->dcy_r = sum_r - e->dcx_r + e->dcy_r - leak_r;
            e->dcx_r = sum_r;

            /* Declick the master VCA. The envelope is advanced once per block (skrewell_mod), so a raw
             * multiply steps the gain every 5.8 ms: that is a click on short attacks and a 172 Hz "zipper"
             * on the kick sidechain. One-pole here: fast open (1/8), smooth close (1/64). */
            {
                int32_t dv = vca_tgt - vca;
                vca += (dv > 0) ? (dv >> 3) : (dv >> 6);
            }
            out_l = skr_tanh_q14(e->dcy_l >> 2);
            out_r = skr_tanh_q14(e->dcy_r >> 2);
            out_l = (out_l * vca) >> 14;
            out_r = (out_r * vca) >> 14;
            out_lr[2u * n]      += clamp_i32(out_l, -32767, 32767);
            out_lr[2u * n + 1u] += clamp_i32(out_r, -32767, 32767);
        }
    }
    e->vca_prev = vca;

    for (n = 0; n < SKR_NV; n++) {
        int32_t vx = e->scope_lp_x[n];
        int32_t vy = e->scope_lp_y[n];
        int32_t ax = vx < 0 ? -vx : vx;
        int32_t ay = vy < 0 ? -vy : vy;
        e->scope_x[n] = (int16_t)clamp_i32(vx, -24576, 24576);
        e->scope_y[n] = (int16_t)clamp_i32(vy, -24576, 24576);
        e->voice_lvl[n] = ((e->voice_mute_mask >> n) & 1u) ? 0u : (uint16_t)((ax + ay) >> 1);
    }
}
