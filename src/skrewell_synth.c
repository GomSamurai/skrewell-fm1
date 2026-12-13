/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Studio Algorithmic Companion Synths (Bass 16 Presets + Poly Lead 16 Presets).
 * Q24 ADSR envelopes, Cytomic TPT ZDF SVF (62 Hz..14 kHz), linear-interpolated sine & FM,
 * 3-osc stereo Supersaw, coherent sound randomizers. Zero float/double, zero 64-bit div/mod. */
#include "skrewell_synth.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

#define SYN_ENV_MAX_Q24   (32767u << 9)  /* 16,776,704 */
#define SYN_ENV_FLOOR_Q24 (12u << 9)     /* -68 dB floor */

static const uint32_t SYN_INC_C9[12] = {
    815363807u, 863847862u, 915214929u, 969636441u,
    1027294024u, 1088380105u, 1153098554u, 1221665363u,
    1294309365u, 1371273005u, 1452813141u, 1539201906u
};

static const uint16_t SYN_SCALE_MASKS[7] = {
    0x0FFFu, 0x0AB5u, 0x0AD5u, 0x0AB3u, 0x05A9u, 0x0555u, 0x0081u
};

typedef struct {
    uint8_t  wave;
    uint16_t cut, res, p1, p2, p3, fenv, p4; /* Bass: atk,dec,sus,sub | Lead: det,atk,rel,lvl_hint */
} syn_preset_spec_t;

static const syn_preset_spec_t BASS_PRESETS[SYN_NUM_BPRESETS] = {
    /* 0: ACID303 */ { 0u, 360u, 640u,  12u, 420u, 340u, 760u, 220u },
    /* 1: DEEPSUB */ { 2u, 420u, 180u,  15u, 520u, 780u, 260u, 480u },
    /* 2: RUMBLE  */ { 0u, 220u, 280u,  45u, 620u, 520u, 420u, 760u },
    /* 3: REESEDB */ { 3u, 520u, 320u,  30u, 580u, 860u, 380u, 420u },
    /* 4: FMLATLY */ { 4u, 640u, 200u,  10u, 360u, 240u, 780u, 320u },
    /* 5: MINPLK  */ { 1u, 340u, 420u,   8u, 290u, 120u, 680u, 260u },
    /* 6: DRKSAW  */ { 0u, 300u, 480u,  18u, 460u, 440u, 580u, 540u },
    /* 7: HOLLOW  */ { 1u, 440u, 520u,  22u, 480u, 620u, 490u, 360u },
    /* 8: SUB808  */ { 2u, 560u, 120u,  10u, 740u,  80u, 180u, 640u },
    /* 9: TECHGRT */ { 5u, 420u, 580u,  10u, 410u, 380u, 690u, 480u },
    /*10: DUBSUB  */ { 2u, 320u, 340u,  25u, 540u, 680u, 420u, 720u },
    /*11: NEURORS */ { 3u, 610u, 680u,  20u, 520u, 820u, 620u, 520u },
    /*12: DONKFM  */ { 4u, 720u, 310u,   8u, 280u, 140u, 860u, 200u },
    /*13: WOBBLE  */ { 1u, 480u, 720u,  35u, 600u, 740u, 720u, 460u },
    /*14: INDUSBS */ { 5u, 490u, 640u,  10u, 440u, 560u, 780u, 620u },
    /*15: SILKSUB */ { 2u, 620u, 220u,  35u, 640u, 880u, 210u, 320u }
};

static const syn_preset_spec_t LEAD_PRESETS[SYN_NUM_LPRESETS] = {
    /* 0: DUBSTAB */ { 2u, 480u, 460u, 420u,  12u, 390u, 680u, 820u },
    /* 1: DRKPAD  */ { 1u, 440u, 240u, 540u, 320u, 780u, 360u, 780u },
    /* 2: SUPERSW */ { 0u, 690u, 220u, 580u,  25u, 480u, 480u, 820u },
    /* 3: DXRHODS */ { 3u, 740u, 160u, 280u,  10u, 560u, 640u, 840u },
    /* 4: GLASBEL */ { 4u, 820u, 220u, 340u,  10u, 720u, 760u, 800u },
    /* 5: MINPLK  */ { 5u, 560u, 420u, 320u,   8u, 280u, 720u, 820u },
    /* 6: CYBORG  */ { 7u, 610u, 520u, 460u,  15u, 420u, 680u, 800u },
    /* 7: INDSTAB */ { 7u, 680u, 680u, 620u,   8u, 310u, 790u, 840u },
    /* 8: ICEPAD  */ { 1u, 660u, 360u, 640u, 380u, 840u, 420u, 760u },
    /* 9: ACIDLD  */ { 5u, 520u, 760u, 240u,  10u, 360u, 840u, 820u },
    /*10: CHRDTEC */ { 2u, 580u, 540u, 480u,  10u, 340u, 740u, 840u },
    /*11: BELLPAD */ { 4u, 680u, 280u, 440u, 180u, 820u, 520u, 780u },
    /*12: ORGAN8  */ { 6u, 760u, 140u, 240u,  12u, 240u, 220u, 840u },
    /*13: RESPLK  */ { 5u, 440u, 690u, 380u,   8u, 320u, 820u, 820u },
    /*14: VOIDDRN */ { 0u, 360u, 380u, 760u, 460u, 880u, 340u, 760u },
    /*15: IDMKEY  */ { 3u, 780u, 320u, 360u,   8u, 260u, 710u, 820u }
};

static inline int32_t syn_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint32_t syn_rng(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* Linear-interpolated Q15 sine (eliminates 8-bit quantization hiss in sub, FM, bells, organ) */
static inline int32_t syn_sine_q15(uint32_t ph)
{
    uint32_t idx = (ph >> 24) & 255u;
    int32_t frac = (int32_t)((ph >> 16) & 255u);
    int32_t a = (int32_t)SKR_SINE_Q15[idx];
    int32_t b = (int32_t)SKR_SINE_Q15[(idx + 1u) & 255u];
    return a + (((b - a) * frac) >> 8);
}

static inline int32_t syn_tanh_q15(int32_t x)
{
    int32_t neg = 0, ax, idx, frac, y;
    if (x < 0) { neg = 1; ax = -x; } else { ax = x; }
    ax >>= 1;
    if (ax >= 65536) return neg ? -32767 : 32767;
    idx = ax >> 8;
    frac = ax & 255;
    y = (int32_t)SKR_TANH_Q15[idx] +
        ((((int32_t)SKR_TANH_Q15[idx + 1] - (int32_t)SKR_TANH_Q15[idx]) * frac) >> 8);
    return neg ? -y : y;
}

static inline int32_t syn_fold_q15(int32_t x)
{
    while (x > 32767 || x < -32767) {
        if (x > 32767) x = 65534 - x;
        if (x < -32767) x = -65534 - x;
    }
    return x;
}

/* Pure 32-bit integer PolyBLEP sawtooth in Q15 (-32767..32767) */
static inline int32_t syn_poly_saw_q15(uint32_t ph, uint32_t inc)
{
    int32_t naive = (int32_t)(ph >> 16) - 32768;
    uint32_t d = inc >> 8;
    if (d < 1u) d = 1u;
    if (ph < inc) {
        uint32_t t = ph / d;
        int32_t corr = (int32_t)(t + t - ((t * t) >> 8) - 256u) << 7;
        return syn_clamp(naive - corr, -32767, 32767);
    } else {
        uint32_t wrap = (0xFFFFFFFFu - ph) + 1u;
        if (wrap < inc) {
            uint32_t t = wrap / d;
            int32_t corr = (int32_t)(t + t - ((t * t) >> 8) - 256u) << 7;
            return syn_clamp(naive + corr, -32767, 32767);
        }
    }
    return naive;
}

/* Pure 32-bit integer PolyBLEP Pulse/Square via shifted saw difference */
static inline int32_t syn_poly_pulse_q15(uint32_t ph, uint32_t inc, uint32_t pw)
{
    int32_t s1 = syn_poly_saw_q15(ph, inc);
    int32_t s2 = syn_poly_saw_q15(ph + pw, inc);
    return syn_clamp((s1 - s2) >> 1, -32767, 32767);
}

static inline int32_t syn_sat_q15(int32_t x)
{
    int32_t neg = 0, ax, e;
    if (x < 0) { neg = 1; ax = -x; } else { ax = x; }
    if (ax <= 24576) return x;
    if (ax >= 49152) return neg ? -32767 : 32767;
    e = ax - 24576;
    ax = 24576 + (e >> 1) - ((e * e) >> 17);
    if (ax > 32767) ax = 32767;
    return neg ? -ax : ax;
}

typedef struct {
    uint16_t a1, a2, g_q14, k_q14;
} syn_svf_coef_t;

static void syn_svf_coef(syn_svf_coef_t *c, int32_t pos_0_1023, int32_t res_0_1023)
{
    uint32_t p = (uint32_t)syn_clamp(pos_0_1023, 0, 1023);
    uint32_t q8 = (p * 255u) >> 2;
    uint32_t idx = q8 >> 8;
    uint32_t frac = q8 & 255u;
    int32_t ga = (int32_t)SKR_TAN_Q14[idx];
    int32_t gb = (int32_t)SKR_TAN_Q14[idx < 255u ? idx + 1u : 255u];
    uint32_t g = (uint32_t)(ga + (((gb - ga) * (int32_t)frac) >> 8));
    int32_t r = syn_clamp(res_0_1023, 0, 1023);
    int32_t k_q14 = 28000 - ((r * 24500) >> 10);
    uint32_t gk = g + (uint32_t)k_q14;
    uint32_t denom_q14 = 16384u + ((g * gk) >> 14);
    uint32_t a1 = (1u << 29) / denom_q14;
    uint32_t a2 = (g * a1) >> 14;
    c->a1 = (uint16_t)(a1 > 32768u ? 32768u : a1);
    c->a2 = (uint16_t)(a2 > 32768u ? 32768u : a2);
    c->g_q14 = (uint16_t)(g > 32767u ? 32767u : g);
    c->k_q14 = (uint16_t)k_q14;
}

static inline int32_t syn_svf_lp(int32_t v0, const syn_svf_coef_t *c, int32_t *ic1, int32_t *ic2)
{
    int32_t v3 = syn_clamp(v0 - *ic2, -32767, 32767);
    int32_t bp = ((int32_t)c->a1 * *ic1 + (int32_t)c->a2 * v3) >> 15;
    int32_t lp = *ic2 + (((int32_t)c->g_q14 * bp) >> 14);
    bp = syn_clamp(bp, -32767, 32767);
    lp = syn_clamp(lp, -32767, 32767);
    *ic1 = syn_sat_q15(bp + bp - *ic1);
    *ic2 = syn_clamp(lp + lp - *ic2, -32767, 32767);
    return lp;
}

static uint32_t syn_atk_step_q24(uint16_t atk_knob)
{
    uint32_t ms = 2u + (((uint32_t)atk_knob * (uint32_t)atk_knob) >> 10);
    uint32_t smp = ms * 44u;
    uint32_t st = SYN_ENV_MAX_Q24 / (smp ? smp : 1u);
    return st < 64u ? 64u : st;
}

static uint32_t syn_exp_rate(uint16_t knob, uint32_t min_ms)
{
    uint32_t ms = min_ms + (((uint32_t)knob * (uint32_t)knob) >> 8);
    uint32_t r = 109500u / (ms ? ms : 1u);
    return r < 18u ? 18u : (r > 12000u ? 12000u : r);
}

static inline uint32_t syn_decay_toward(uint32_t env_q24, uint32_t tgt_q24, uint32_t rate)
{
    uint32_t diff, d;
    if (env_q24 <= tgt_q24) return tgt_q24;
    diff = env_q24 - tgt_q24;
    d = ((diff >> 10) * rate) >> 10;
    if (d == 0u) d = 1u;
    return (diff > d + SYN_ENV_FLOOR_Q24) ? (env_q24 - d) : tgt_q24;
}

static int32_t syn_scale_step(int32_t note, uint8_t scale_id, int32_t deg)
{
    uint16_t mask;
    int32_t cur = note, rem = deg;
    if (scale_id == 0u || scale_id > 6u) {
        return note + (deg == 2 ? 3 : (deg == 4 ? 7 : deg));
    }
    if (scale_id == 6u) {
        return note + (deg == 2 ? 7 : (deg == 4 ? 12 : deg * 5));
    }
    mask = SYN_SCALE_MASKS[scale_id];
    while (rem > 0 && cur < 108) {
        int32_t oct, semi;
        cur++;
        oct = cur / 12;
        semi = cur - oct * 12;
        if ((mask >> semi) & 1u) rem--;
    }
    return cur;
}

static uint32_t syn_note_inc(int32_t note)
{
    uint32_t oct;
    note = syn_clamp(note, 24, 108);
    oct = (uint32_t)note / 12u;
    return SYN_INC_C9[(uint32_t)note % 12u] >> (10u - oct);
}

/* Phase-increment multiplier for the pitch bend. The increments are stored unbent at note-on and bent
 * here, once per block, so a bend costs nothing per sample. */
static uint32_t syn_apply_bend(uint32_t inc, uint32_t bend_q16)
{
    return (uint32_t)(((uint64_t)inc * (uint64_t)bend_q16) >> 16);
}

/* 2^x for x in semitones, as a Q16 multiplier of the frequency. Taylor to the square term over the
 * bend range (BEND_RANGE = 2 st): error < 0.5 cent at full deflection, no table, no float. */
void skr_synth_set_bend(skr_synth_t *s, int32_t bend_q12)
{
    int32_t st, f;
    if (!s) return;
    st = bend_q12;
    if (st < -8192) st = -8192; else if (st > 8192) st = 8192;
    f = 65536 + ((3785 * st) >> 12) + ((109 * ((st * st) >> 12)) >> 12);
    s->bend_q16 = (uint32_t)f;
}

void skr_synth_reset(skr_synth_t *s)
{
    uint32_t i;
    s->bass_ph = s->bass_ph2 = s->bass_mod_ph = s->bass_pwm_ph = 0u;
    s->bass_env_q24 = s->bass_fenv_q24 = 0u;
    s->bass_env = s->bass_fenv = 0;
    s->bass_stage = SYN_ST_IDLE;
    s->bass_gate = 0u;
    s->bass_ic1 = s->bass_ic2 = 0;
    s->bass_slide = 0u;
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        memset(&s->lv[i], 0, sizeof(s->lv[i]));
        s->lv[i].pan_q8 = (i == 0u) ? 128u : ((i == 1u) ? 72u : 184u);
    }
    s->lead_env = s->lead_fenv = 0;
    s->lead_ic1_l = s->lead_ic2_l = s->lead_ic1_r = s->lead_ic2_r = 0;
}

void skr_synth_load_bass_preset(skr_synth_t *s, uint8_t idx)
{
    const syn_preset_spec_t *p;
    if (!s) return;
    idx %= SYN_NUM_BPRESETS;
    p = &BASS_PRESETS[idx];
    s->bass_preset   = idx;
    s->bass_wave     = p->wave % SYN_NUM_BWAVES;
    s->bass_cut      = p->cut;
    s->bass_res      = p->res;
    s->bass_atk      = p->p1;
    s->bass_dec      = p->p2;
    s->bass_sus      = p->p3;
    s->bass_fenv_amt = p->fenv;
    s->bass_sub      = p->p4;
}

void skr_synth_load_lead_preset(skr_synth_t *s, uint8_t idx)
{
    const syn_preset_spec_t *p;
    if (!s) return;
    idx %= SYN_NUM_LPRESETS;
    p = &LEAD_PRESETS[idx];
    s->lead_preset   = idx;
    s->lead_wave     = p->wave % SYN_NUM_LWAVES;
    s->lead_cut      = p->cut;
    s->lead_res      = p->res;
    s->lead_det      = p->p1;
    s->lead_atk      = p->p2;
    s->lead_rel      = p->p3;
    s->lead_fenv_amt = p->fenv;
}

void skr_synth_rand_bass(skr_synth_t *s)
{
    uint32_t r;
    if (!s) return;
    r = syn_rng(&s->rng);
    s->bass_wave     = (uint8_t)(r % SYN_NUM_BWAVES);
    s->bass_cut      = (uint16_t)(240u + (syn_rng(&s->rng) % 580u));
    s->bass_res      = (uint16_t)(120u + (syn_rng(&s->rng) % 640u));
    s->bass_atk      = (uint16_t)(6u + (syn_rng(&s->rng) % 45u));
    s->bass_dec      = (uint16_t)(240u + (syn_rng(&s->rng) % 480u));
    s->bass_sus      = (uint16_t)(120u + (syn_rng(&s->rng) % 700u));
    s->bass_fenv_amt = (uint16_t)(240u + (syn_rng(&s->rng) % 680u));
    s->bass_sub      = (uint16_t)(160u + (syn_rng(&s->rng) % 600u));
}

void skr_synth_rand_lead(skr_synth_t *s)
{
    uint32_t r;
    if (!s) return;
    r = syn_rng(&s->rng);
    s->lead_wave     = (uint8_t)(r % SYN_NUM_LWAVES);
    s->lead_cut      = (uint16_t)(340u + (syn_rng(&s->rng) % 580u));
    s->lead_res      = (uint16_t)(100u + (syn_rng(&s->rng) % 580u));
    s->lead_det      = (uint16_t)(180u + (syn_rng(&s->rng) % 580u));
    s->lead_atk      = (s->lead_wave == LEAD_WAVE_FMBEL)
                     ? (uint16_t)(120u + (syn_rng(&s->rng) % 380u))
                     : (uint16_t)(6u + (syn_rng(&s->rng) % 90u));
    s->lead_rel      = (uint16_t)(240u + (syn_rng(&s->rng) % 600u));
    s->lead_fenv_amt = (uint16_t)(220u + (syn_rng(&s->rng) % 660u));
}

void skr_synth_init(skr_synth_t *s)
{
    memset(s, 0, sizeof(*s));
    s->rng = 0xCAFE5723u;
    s->to_fx = 1u;
    s->bass_lvl = 840u;
    s->lead_lvl = 780u;
    s->bend_q16 = 65536u;
    s->bass_base_inc = syn_note_inc(41);              /* F2 */
    s->bass_tgt_inc = s->bass_inc = s->bass_base_inc;
    s->bass_acc_q4 = 16u;

    skr_synth_load_bass_preset(s, 0u);
    skr_synth_load_lead_preset(s, 0u);
    skr_synth_reset(s);
}

void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide)
{
    uint32_t inc = syn_note_inc((int32_t)midi_note);
    uint32_t bent = syn_apply_bend(inc, s->bend_q16);
    s->bass_base_inc = inc;
    s->bass_tgt_inc = bent;
    s->bass_slide = slide ? 1u : 0u;
    s->bass_acc_q4 = accent ? 20u : 16u;
    if (!slide || s->bass_inc == 0u) {
        s->bass_inc = bent;
    }
    if (!slide || s->bass_stage == SYN_ST_IDLE || s->bass_stage == SYN_ST_REL) {
        s->bass_stage = SYN_ST_ATK;
        s->bass_fenv_q24 = accent ? SYN_ENV_MAX_Q24 : ((SYN_ENV_MAX_Q24 * 3u) >> 2);
    } else if (accent) {
        s->bass_fenv_q24 = SYN_ENV_MAX_Q24;
    }
    s->bass_gate = 1u;
}

void skr_synth_rel_bass(skr_synth_t *s)
{
    if (!s) return;
    s->bass_gate = 0u;
    if (s->bass_stage != SYN_ST_IDLE) {
        s->bass_stage = SYN_ST_REL;
    }
}

static void assign_lead_voice(syn_lead_voice_t *v, int32_t midi_note, uint16_t det, uint32_t age, uint32_t bend_q16)
{
    uint32_t base = syn_note_inc(midi_note);
    uint32_t det_q15 = 64u + (((uint32_t)det * 520u) >> 10);
    v->note = (uint8_t)syn_clamp(midi_note, 24, 108);
    v->stage = SYN_ST_ATK;
    v->gate = 1u;
    v->age = age;
    v->base0 = base;
    v->base1 = (uint32_t)(((uint64_t)base * (32768u + det_q15)) >> 15);
    v->base2 = (uint32_t)(((uint64_t)base * (32768u - ((det_q15 * 7u) >> 3))) >> 15);
    v->inc0 = syn_apply_bend(v->base0, bend_q16);
    v->inc1 = syn_apply_bend(v->base1, bend_q16);
    v->inc2 = syn_apply_bend(v->base2, bend_q16);
    v->fenv_q24 = SYN_ENV_MAX_Q24;
    if (v->env_q24 < (1024u << 9)) v->env_q24 = 0u;
}

static void lead_alloc_voice(skr_synth_t *s, int32_t midi_note)
{
    uint32_t i, pick = 0u, best_score = 0xFFFFFFFFu;
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        syn_lead_voice_t *v = &s->lv[i];
        uint32_t score;
        if (v->stage != SYN_ST_IDLE && (int32_t)v->note == midi_note) {
            pick = i;
            break;
        }
        if (v->stage == SYN_ST_IDLE) score = 0u;
        else if (v->stage == SYN_ST_REL) score = 0x40000000u + v->age;
        else score = 0x80000000u + v->age;
        if (score < best_score) {
            best_score = score;
            pick = i;
        }
    }
    assign_lead_voice(&s->lv[pick], midi_note, s->lead_det, ++s->lead_age_ctr, s->bend_q16);
}

void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id)
{
    if (!s) return;
    if (chord_flag) {
        int32_t n0 = (int32_t)midi_note;
        int32_t n1, n2;
        /* Chord type is chosen in semitones (predictable) except TRIAD, which stays diatonic in the active
         * scale. Computed at note-on, so there is no per-sample cost at all. */
        switch (s->chord_type) {
            case 1u:  n1 = n0 + 3;  n2 = n0 + 7;  break;   /* MIN    */
            case 2u:  n1 = n0 + 4;  n2 = n0 + 7;  break;   /* MAJ    */
            case 3u:  n1 = n0 + 2;  n2 = n0 + 7;  break;   /* SUS2   */
            case 4u:  n1 = n0 + 5;  n2 = n0 + 7;  break;   /* SUS4   */
            case 5u:  n1 = n0 + 7;  n2 = n0 + 12; break;   /* POWER  */
            case 6u:  n1 = n0 + 3;  n2 = n0 + 10; break;   /* MIN7   */
            case 7u:  n1 = n0 + 4;  n2 = n0 + 11; break;   /* MAJ7   */
            default:  n1 = syn_scale_step(n0, scale_id, 2); n2 = syn_scale_step(n0, scale_id, 4); break;
        }
        {   /* keep every voice inside the safe MIDI window */
            int32_t notes[3] = {n0, n1, n2};
            uint32_t i;
            for (i = 0u; i < 3u; i++) {
                if (notes[i] < 24) notes[i] = 24;
                if (notes[i] > 108) notes[i] = 108;
                assign_lead_voice(&s->lv[i], notes[i], s->lead_det, ++s->lead_age_ctr, s->bend_q16);
            }
        }
    } else {
        lead_alloc_voice(s, (int32_t)midi_note);
    }
}

void skr_synth_rel_lead(skr_synth_t *s, uint8_t midi_note)
{
    uint32_t i;
    if (!s) return;
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        syn_lead_voice_t *v = &s->lv[i];
        if (v->stage != SYN_ST_IDLE && (midi_note == 0xFFu || v->note == midi_note)) {
            v->gate = 0u;
            v->stage = SYN_ST_REL;
        }
    }
}

void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead)
{
    uint32_t n, i;
    uint32_t do_bass, do_lead = 0u;
    int32_t b_lvl, l_lvl;
    uint32_t b_atk_st, b_dec_r, b_rel_r, b_sus_q24, b_f_r;
    uint32_t l_atk_st, l_dec_r, l_rel_r, l_sus_q24, l_f_r;
    int32_t b_sub_g, b_base_cut, b_res, l_base_cut, l_res;
    uint8_t oct_up;
    syn_svf_coef_t b_svf, l_svf;

    if (!s) return;
    do_bass = (s->bass_lvl > 0u && s->bass_stage != SYN_ST_IDLE) ? 1u : 0u;
    if (!skip_lead && s->lead_lvl > 0u) {
        for (i = 0u; i < SYN_LEAD_VOICES; i++) {
            if (s->lv[i].stage != SYN_ST_IDLE) { do_lead = 1u; break; }
        }
    }
    if (!do_bass && !do_lead) {
        s->bass_env = s->bass_fenv = 0;
        s->lead_env = s->lead_fenv = 0;
        return;
    }

    /* Pitch bend: rebend the stored increments and the bass target once per block (the slide ramp then
     * follows the bent target, which is exactly the "wheel moves the note" behaviour). */
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        syn_lead_voice_t *v = &s->lv[i];
        if (v->base0) {
            v->inc0 = syn_apply_bend(v->base0, s->bend_q16);
            v->inc1 = syn_apply_bend(v->base1, s->bend_q16);
            v->inc2 = syn_apply_bend(v->base2, s->bend_q16);
        }
    }
    if (s->bass_base_inc) s->bass_tgt_inc = syn_apply_bend(s->bass_base_inc, s->bend_q16);

    oct_up = (s->live_fx_mask & SYN_FX_OCT) ? 1u : 0u;

    /* ---- Bass per-block setup (Fixed open cutoff sweep: 62 Hz .. 14 kHz) */
    b_lvl = (int32_t)(s->bass_lvl << 5);
    b_sub_g = (int32_t)(s->bass_sub << 4);
    b_atk_st = syn_atk_step_q24(s->bass_atk);
    b_dec_r  = syn_exp_rate(s->bass_dec, 40u);
    b_rel_r  = syn_exp_rate((uint16_t)(s->bass_dec >> 1), 35u);
    b_f_r    = syn_exp_rate(s->bass_dec, 65u);
    b_sus_q24 = ((uint32_t)s->bass_sus * (SYN_ENV_MAX_Q24 >> 10));
    b_res = syn_clamp((int32_t)s->bass_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 380 : 0), 0, 1023);
    b_base_cut = syn_clamp(460 + (((int32_t)s->bass_cut + (int32_t)s->mod_bass_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 360 : 0)) * 555 >> 10), 0, 1023);

    /* ---- Lead per-block setup (Fixed open cutoff sweep: 75 Hz .. 14 kHz) */
    l_lvl = (int32_t)(s->lead_lvl << 5);
    {
        uint16_t eff_atk = s->lead_atk;
        uint16_t eff_rel = s->lead_rel;
        l_atk_st = syn_atk_step_q24(eff_atk);
        if (s->lead_wave == LEAD_WAVE_PLUCK || s->lead_wave == LEAD_WAVE_DUBCHD || s->lead_wave == LEAD_WAVE_METSTB) {
            l_sus_q24 = SYN_ENV_MAX_Q24 >> 3;
            l_dec_r = syn_exp_rate((uint16_t)(eff_rel >> 1), 65u);
            l_rel_r = syn_exp_rate(eff_rel, 90u);
            l_f_r   = syn_exp_rate((uint16_t)(eff_rel >> 1), 55u);
        } else if (s->lead_wave == LEAD_WAVE_MINCH || s->lead_wave == LEAD_WAVE_5THPD) {
            l_sus_q24 = (s->lead_wave == LEAD_WAVE_5THPD) ? (SYN_ENV_MAX_Q24 >> 3) : (SYN_ENV_MAX_Q24 >> 1);
            l_dec_r = syn_exp_rate(eff_rel, 180u);
            l_rel_r = syn_exp_rate(eff_rel, 120u);
            l_f_r   = syn_exp_rate((uint16_t)(eff_rel >> 1), 70u);
        } else {
            l_sus_q24 = (SYN_ENV_MAX_Q24 * 7u) >> 3;
            l_dec_r = syn_exp_rate(eff_rel, 140u);
            l_rel_r = syn_exp_rate(eff_rel, (s->lead_wave == LEAD_WAVE_ORGAN) ? 45u : 130u);
            l_f_r   = syn_exp_rate(eff_rel, 120u);
        }
    }
    l_res = syn_clamp((int32_t)s->lead_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 380 : 0), 0, 1023);
    l_base_cut = syn_clamp(480 + (((int32_t)s->lead_cut + (int32_t)s->mod_lead_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 360 : 0)) * 540 >> 10), 0, 1023);

    syn_svf_coef(&b_svf, b_base_cut, b_res);
    syn_svf_coef(&l_svf, l_base_cut, l_res);

    for (n = 0; n < n_frames; n++) {
        int32_t mix_l = 0, mix_r = 0;

        if ((n & 15u) == 0u) {
            if (do_bass) {
                int32_t fmod = (((int32_t)(s->bass_fenv_q24 >> 9) * (int32_t)s->bass_fenv_amt) >> 15);
                int32_t pos = b_base_cut + ((fmod * 480) >> 10);
                syn_svf_coef(&b_svf, pos, b_res);
            }
            if (do_lead) {
                uint32_t max_fe = 0u;
                for (i = 0u; i < SYN_LEAD_VOICES; i++) {
                    if (s->lv[i].fenv_q24 > max_fe) max_fe = s->lv[i].fenv_q24;
                }
                int32_t fmod = (((int32_t)(max_fe >> 9) * (int32_t)s->lead_fenv_amt) >> 15);
                int32_t pos = l_base_cut + ((fmod * 480) >> 10);
                syn_svf_coef(&l_svf, pos, l_res);
            }
        }

        /* ---- Track 3: Monophonic Acid / 303 / Sub / Reese / FM / Grit Bass ---- */
        if (do_bass && s->bass_stage != SYN_ST_IDLE) {
            uint32_t b_inc;
            int32_t osc_l = 0, osc_r = 0, b_env15, lp;

            if (s->bass_stage == SYN_ST_ATK) {
                s->bass_env_q24 += b_atk_st;
                if (s->bass_env_q24 >= SYN_ENV_MAX_Q24) {
                    s->bass_env_q24 = SYN_ENV_MAX_Q24;
                    s->bass_stage = SYN_ST_DEC;
                }
            } else if (s->bass_stage == SYN_ST_DEC) {
                s->bass_env_q24 = syn_decay_toward(s->bass_env_q24, b_sus_q24, b_dec_r);
                if (s->bass_env_q24 <= b_sus_q24) {
                    s->bass_stage = s->bass_gate ? SYN_ST_SUS : SYN_ST_REL;
                }
            } else if (s->bass_stage == SYN_ST_SUS) {
                s->bass_env_q24 = b_sus_q24;
                if (!s->bass_gate) s->bass_stage = SYN_ST_REL;
            } else {
                s->bass_env_q24 = syn_decay_toward(s->bass_env_q24, 0u, b_rel_r);
                if (s->bass_env_q24 == 0u) s->bass_stage = SYN_ST_IDLE;
            }
            s->bass_fenv_q24 = syn_decay_toward(s->bass_fenv_q24, 0u, b_f_r);

            if (s->bass_inc != s->bass_tgt_inc) {
                int32_t diff = (int32_t)s->bass_tgt_inc - (int32_t)s->bass_inc;
                int32_t step = diff >> 8;
                s->bass_inc = (step == 0) ? s->bass_tgt_inc : (uint32_t)((int32_t)s->bass_inc + step);
            }
            b_inc = oct_up ? (s->bass_inc << 1) : s->bass_inc;
            s->bass_ph += b_inc;
            s->bass_ph2 += (b_inc >> 1);
            s->bass_pwm_ph += 110000u;

            if (s->bass_wave == BASS_WAVE_SUB) {
                /* 0: ACID — Crisp PolyBLEP Saw + subtle analog warmth */
                osc_l = syn_poly_saw_q15(s->bass_ph, b_inc);
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_SAW) {
                /* 1: 303SQ — PWM Square */
                uint32_t pw = 0x58000000u + (uint32_t)(syn_sine_q15(s->bass_pwm_ph) << 14);
                osc_l = syn_poly_pulse_q15(s->bass_ph, b_inc, pw);
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_SQR) {
                /* 2: SUB808 — Clean Interpolated Sub + Warm 2nd Harmonic */
                int32_t s1 = syn_sine_q15(s->bass_ph);
                int32_t s2 = syn_sine_q15(s->bass_ph << 1);
                osc_l = syn_tanh_q15(s1 + (s2 >> 2));
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_FMACD) {
                /* 3: REESE — Stereo Detuned Dual PolyBLEP Saws */
                uint32_t inc2 = b_inc + (b_inc >> 7);
                int32_t s1 = syn_poly_saw_q15(s->bass_ph, b_inc);
                int32_t s2;
                s->bass_mod_ph += inc2;
                s2 = syn_poly_saw_q15(s->bass_mod_ph, inc2);
                osc_l = (s1 * 3 + s2) >> 2;
                osc_r = (s2 * 3 + s1) >> 2;
            } else if (s->bass_wave == BASS_WAVE_REESE) {
                /* 4: FMBAS — Smooth 2-Op DX Slap/Donk FM Bass (32-bit phase modulation) */
                int32_t m, fenv15 = (int32_t)(s->bass_fenv_q24 >> 9);
                s->bass_mod_ph += (b_inc << 1);
                m = (syn_sine_q15(s->bass_mod_ph) * (6000 + fenv15)) >> 15;
                osc_l = syn_sine_q15(s->bass_ph + ((uint32_t)m << 17));
                osc_r = osc_l;
            } else {
                /* 5: GRITBS — Wavefolded + Overdriven Industrial Bass */
                int32_t saw = syn_poly_saw_q15(s->bass_ph, b_inc);
                int32_t sub = syn_sine_q15(s->bass_ph2);
                osc_l = syn_tanh_q15(syn_fold_q15((saw * 3 + sub) >> 1));
                osc_r = osc_l;
            }

            if (b_sub_g > 0 && s->bass_wave != BASS_WAVE_SQR) {
                int32_t sub = syn_sine_q15(s->bass_ph2);
                int32_t add = (sub * b_sub_g) >> 15;
                osc_l = syn_clamp(osc_l + add, -32767, 32767);
                osc_r = syn_clamp(osc_r + add, -32767, 32767);
            }

            {
                int32_t mono_in = (osc_l + osc_r) >> 1;
                lp = syn_svf_lp(mono_in, &b_svf, &s->bass_ic1, &s->bass_ic2);
                b_env15 = (int32_t)(s->bass_env_q24 >> 9);
                lp = (((lp * b_env15) >> 15) * b_lvl) >> 15;
                lp = (lp * (int32_t)s->bass_acc_q4) >> 4;
                if (s->bass_wave == BASS_WAVE_FMACD) {
                    int32_t diff = ((osc_l - osc_r) >> 2);
                    diff = (((diff * b_env15) >> 15) * b_lvl) >> 15;
                    mix_l += syn_clamp(lp + diff, -32767, 32767);
                    mix_r += syn_clamp(lp - diff, -32767, 32767);
                } else {
                    mix_l += lp;
                    mix_r += lp;
                }
            }
        }

        /* ---- Track 4: 3-Voice Polyphonic Stereo Synth ---- */
        if (do_lead) {
            int32_t sum_l = 0, sum_r = 0;
            for (i = 0u; i < SYN_LEAD_VOICES; i++) {
                syn_lead_voice_t *v = &s->lv[i];
                uint32_t i0, i1, i2;
                int32_t vo_l = 0, vo_r = 0, e15;
                if (v->stage == SYN_ST_IDLE) continue;

                if (v->stage == SYN_ST_ATK) {
                    v->env_q24 += l_atk_st;
                    if (v->env_q24 >= SYN_ENV_MAX_Q24) {
                        v->env_q24 = SYN_ENV_MAX_Q24;
                        v->stage = SYN_ST_DEC;
                    }
                } else if (v->stage == SYN_ST_DEC) {
                    v->env_q24 = syn_decay_toward(v->env_q24, l_sus_q24, l_dec_r);
                    if (v->env_q24 <= l_sus_q24) {
                        v->stage = v->gate ? SYN_ST_SUS : SYN_ST_REL;
                    }
                } else if (v->stage == SYN_ST_SUS) {
                    v->env_q24 = l_sus_q24;
                    if (!v->gate) v->stage = SYN_ST_REL;
                } else {
                    v->env_q24 = syn_decay_toward(v->env_q24, 0u, l_rel_r);
                    if (v->env_q24 == 0u) { v->stage = SYN_ST_IDLE; continue; }
                }
                v->fenv_q24 = syn_decay_toward(v->fenv_q24, 0u, l_f_r);

                i0 = oct_up ? (v->inc0 << 1) : v->inc0;
                i1 = oct_up ? (v->inc1 << 1) : v->inc1;
                i2 = oct_up ? (v->inc2 << 1) : v->inc2;
                v->ph0 += i0;
                v->ph1 += i1;
                v->ph2 += i2;

                if (s->lead_wave == LEAD_WAVE_DETUNE) {
                    /* 0: SUPRSW — True 3-Osc Stereo Supersaw */
                    int32_t s0 = syn_poly_saw_q15(v->ph0, i0);
                    int32_t s1 = syn_poly_saw_q15(v->ph1, i1);
                    int32_t s2 = syn_poly_saw_q15(v->ph2, i2);
                    vo_l = (int32_t)(((s0 * 2 + s1 * 2 + s2) * 6554) >> 15);
                    vo_r = (int32_t)(((s0 * 2 + s2 * 2 + s1) * 6554) >> 15);
                } else if (s->lead_wave == LEAD_WAVE_FMBEL) {
                    /* 1: DRKPAD — Warm Detuned Analog Pad */
                    int32_t s0 = syn_poly_saw_q15(v->ph0, i0);
                    int32_t s1 = syn_poly_saw_q15(v->ph1, i1);
                    int32_t tr = (int32_t)(v->ph2 >> 16);
                    tr = (tr < 32768) ? (tr * 2 - 32767) : (98302 - tr * 2);
                    vo_l = (int32_t)(((s0 + s1 + tr) * 10923) >> 15);
                    vo_r = (int32_t)(((s1 + s0 + tr) * 10923) >> 15);
                } else if (s->lead_wave == LEAD_WAVE_DUBCHD) {
                    /* 2: DUBCHD — Warm Stereo Dub Chord Pulse + Detuned Saw */
                    int32_t p1 = syn_poly_pulse_q15(v->ph0, i0, 0x58000000u);
                    int32_t p2 = syn_poly_saw_q15(v->ph1, i1);
                    int32_t p3 = syn_poly_pulse_q15(v->ph2, i2, 0x70000000u);
                    vo_l = (p1 + p2) >> 1;
                    vo_r = (p1 + p3) >> 1;
                } else if (s->lead_wave == LEAD_WAVE_MINCH) {
                    /* 3: EPKEYS — Clean Interpolated DX Rhodes FM Chime */
                    int32_t fe15 = (int32_t)(v->fenv_q24 >> 9);
                    int32_t tine_m, body;
                    v->mod_ph += (i0 * 7u);
                    tine_m = (syn_sine_q15(v->mod_ph) * fe15) >> 15;
                    body = syn_sine_q15(v->ph0 + ((uint32_t)tine_m << 16));
                    vo_l = syn_clamp((body * 3 + syn_sine_q15(v->ph1)) >> 2, -32767, 32767);
                    vo_r = vo_l;
                } else if (s->lead_wave == LEAD_WAVE_5THPD) {
                    /* 4: FMBELL — Clean 3.5x Glass FM Bell */
                    int32_t fe15 = (int32_t)(v->fenv_q24 >> 9);
                    int32_t m;
                    v->mod_ph += ((i0 * 7u) >> 1);
                    m = (syn_sine_q15(v->mod_ph) * fe15) >> 15;
                    vo_l = syn_sine_q15(v->ph0 + ((uint32_t)m << 17));
                    vo_r = syn_sine_q15(v->ph1 + ((uint32_t)m << 17));
                } else if (s->lead_wave == LEAD_WAVE_PLUCK) {
                    /* 5: PLUCK — Bright Analog Saw + Pulse */
                    int32_t sw = syn_poly_saw_q15(v->ph0, i0);
                    int32_t sq = syn_poly_pulse_q15(v->ph1, i1, 0x60000000u);
                    vo_l = vo_r = (sw + sq) >> 1;
                } else if (s->lead_wave == LEAD_WAVE_ORGAN) {
                    /* 6: ORGAN — Interpolated 4-Drawbar Additive Organ */
                    uint32_t p = v->ph0;
                    int32_t d16 = syn_sine_q15(p >> 1);
                    int32_t d8  = syn_sine_q15(p);
                    int32_t d4  = syn_sine_q15(p << 1);
                    int32_t d22 = syn_sine_q15(p * 3u);
                    vo_l = vo_r = (d16 + d8 * 2 + d4 + (d22 >> 1)) >> 2;
                } else {
                    /* 7: METSTB — Inharmonic Metallic 2.41x Industrial/IDM FM Stab.
                     * 309/128 = 2.414: the product i0 * 309 overflows 32 bits from D3 up, which made the
                     * modulator collapse by a factor of ~35 on the upper keyboard. Split it instead. */
                    int32_t fe15 = (int32_t)(v->fenv_q24 >> 9);
                    int32_t m;
                    v->mod_ph += ((i0 >> 7) * 309u) + (((i0 & 127u) * 309u) >> 7);
                    m = (syn_sine_q15(v->mod_ph) * (8192 + fe15)) >> 15;
                    vo_l = syn_tanh_q15(syn_sine_q15(v->ph0 + ((uint32_t)m << 17)));
                    vo_r = syn_tanh_q15(syn_sine_q15(v->ph1 + ((uint32_t)m << 17)));
                }

                e15 = (int32_t)(v->env_q24 >> 9);
                vo_l = (vo_l * e15) >> 15;
                vo_r = (vo_r * e15) >> 15;
                sum_l += (vo_l * (256 - (int32_t)v->pan_q8)) >> 8;
                sum_r += (vo_r * (int32_t)v->pan_q8) >> 8;
            }

            {
                int32_t lpl = syn_svf_lp(syn_clamp(sum_l, -32767, 32767), &l_svf, &s->lead_ic1_l, &s->lead_ic2_l);
                int32_t lpr = syn_svf_lp(syn_clamp(sum_r, -32767, 32767), &l_svf, &s->lead_ic1_r, &s->lead_ic2_r);
                mix_l += (lpl * l_lvl) >> 15;
                mix_r += (lpr * l_lvl) >> 15;
            }
        }

        if (s->live_fx_mask & SYN_FX_DRIVE) {
            mix_l = syn_tanh_q15((mix_l * 7) >> 2);
            mix_r = syn_tanh_q15((mix_r * 7) >> 2);
        }

        out_lr[2u * n]      = syn_clamp(out_lr[2u * n] + mix_l, -32767, 32767);
        out_lr[2u * n + 1u] = syn_clamp(out_lr[2u * n + 1u] + mix_r, -32767, 32767);
    }

    s->bass_env  = (int32_t)(s->bass_env_q24  >> 9);
    s->bass_fenv = (int32_t)(s->bass_fenv_q24 >> 9);
    {
        uint32_t max_e = 0u, max_fe = 0u;
        for (i = 0u; i < SYN_LEAD_VOICES; i++) {
            if (s->lv[i].env_q24 > max_e) max_e = s->lv[i].env_q24;
            if (s->lv[i].fenv_q24 > max_fe) max_fe = s->lv[i].fenv_q24;
        }
        s->lead_env  = (int32_t)(max_e >> 9);
        s->lead_fenv = (int32_t)(max_fe >> 9);
    }
}
