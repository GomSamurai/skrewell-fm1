/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Pro Algorithmic 12-Kit Fixed-Point Drum Machine (0 bytes .pool).
 * Distinct multi-mode synthesis per kit (Kick/Snare/Hats/Clap/Perc),
 * Q24 exponential envelopes, Cytomic TPT ZDF SVF shaping, P-Lock velocity & pitch.
 * Strict JieLi pi32v2 integer compliance. */
#include "skrewell_drums.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

#define DRM_ENV_MAX_Q24   (32767u << 9)   /* 16,776,704 (~24-bit fixed envelope) */
#define DRM_ENV_FLOOR_Q24 (16u << 9)      /* -66 dB floor */

static inline int32_t drm_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint32_t drm_rng(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0xD41B9123u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* Pure 32-bit linear-interpolated sine from 256-entry SKR_SINE_Q15 */
static inline int32_t drm_sine_q15(uint32_t ph)
{
    uint32_t idx = (ph >> 24) & 255u;
    int32_t frac = (int32_t)((ph >> 16) & 255u);
    int32_t a = (int32_t)SKR_SINE_Q15[idx];
    int32_t b = (int32_t)SKR_SINE_Q15[(idx + 1u) & 255u];
    return a + (((b - a) * frac) >> 8);
}

/* Q24 exponential decay: At 44.1 kHz, T40_ms ~= 109500 / rate */
static inline uint32_t drm_env_decay(uint32_t env_q24, uint32_t rate)
{
    uint32_t d = ((env_q24 >> 10) * rate) >> 10;
    if (d == 0u) d = 1u;
    return (env_q24 > d + DRM_ENV_FLOOR_Q24) ? (env_q24 - d) : 0u;
}

/* Semitone pitch multiplier table for -12..+12 st in Q15 (32768 = 1.0x) */
static const uint32_t DRM_SEMI_Q15[25] = {
    16384u, 17358u, 18390u, 19484u, 20643u, 21870u, 23170u, 24548u, 26008u, 27554u, 29193u, 30929u,
    32768u,
    34717u, 36781u, 38968u, 41285u, 43740u, 46341u, 49097u, 52016u, 55109u, 58386u, 61858u, 65536u
};

/* Per-voice pitch multiplier (0..1023 -> 0.5x .. 1.0x @ 512 .. ~2.0x in Q15) + P-Lock offset */
static inline uint32_t drm_pitch_mul_q15(uint16_t v, int8_t semi_ofs)
{
    uint32_t val = v > 1023u ? 1023u : (uint32_t)v;
    uint32_t base = (val <= 512u) ? (16384u + (val << 5)) : (32768u + ((val - 512u) << 6));
    int32_t si = (int32_t)semi_ofs + 12;
    if (si < 0) si = 0;
    if (si > 24) si = 24;
    return (uint32_t)(((uint64_t)base * DRM_SEMI_Q15[si]) >> 15);
}

/* Per-voice decay rate scaler: v=0 -> 3.0x rate (short), 512 -> 1.0x, 1023 -> 0.40x (long) */
static inline uint32_t drm_decay_rate(uint16_t base_rate, uint16_t v_dec)
{
    uint32_t val = v_dec > 1023u ? 1023u : (uint32_t)v_dec;
    uint32_t mult_q8 = (val <= 512u) ? (768u - val) : (256u - (((val - 512u) * 154u) >> 9));
    uint32_t r = ((uint32_t)base_rate * mult_q8) >> 8;
    return r < 24u ? 24u : r;
}

static inline int32_t drm_tanh_q15(int32_t x)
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

static inline int32_t drm_fold_q15(int32_t x)
{
    while (x > 32767 || x < -32767) {
        if (x > 32767) x = 65534 - x;
        if (x < -32767) x = -65534 - x;
    }
    return x;
}

typedef struct {
    uint16_t a1, a2, g_q14, k_q14;
} drm_svf_coef_t;

static void drm_svf_coef(drm_svf_coef_t *c, uint16_t g_q14, int32_t k_q14)
{
    uint32_t g = (uint32_t)g_q14;
    uint32_t gk = g + (uint32_t)k_q14;
    uint32_t denom_q14 = 16384u + ((g * gk) >> 14);
    uint32_t a1 = (1u << 29) / denom_q14;
    uint32_t a2 = (g * a1) >> 14;
    c->a1 = (uint16_t)(a1 > 32768u ? 32768u : a1);
    c->a2 = (uint16_t)(a2 > 32768u ? 32768u : a2);
    c->g_q14 = (uint16_t)(g > 32767u ? 32767u : g);
    c->k_q14 = (uint16_t)drm_clamp(k_q14, 1200, 32767);
}

static inline void drm_svf_step(int32_t v0, const drm_svf_coef_t *c,
                                int32_t *ic1, int32_t *ic2,
                                int32_t *out_lp, int32_t *out_bp, int32_t *out_hp)
{
    int32_t v3 = drm_clamp(v0 - *ic2, -32767, 32767);
    int32_t bp = ((int32_t)c->a1 * *ic1 + (int32_t)c->a2 * v3) >> 15;
    int32_t lp = *ic2 + (((int32_t)c->g_q14 * bp) >> 14);
    int32_t hp;
    bp = drm_clamp(bp, -32767, 32767);
    lp = drm_clamp(lp, -32767, 32767);
    hp = drm_clamp(v0 - (((int32_t)c->k_q14 * bp) >> 14) - lp, -32767, 32767);
    *ic1 = drm_clamp(bp + bp - *ic1, -24576, 24576);
    *ic2 = drm_clamp(lp + lp - *ic2, -24576, 24576);
    *out_lp = lp;
    *out_bp = bp;
    *out_hp = hp;
}

typedef struct {
    uint8_t  bd_mode;       /* 0=Punch 1=808Sub 2=FoldCrunch 3=Break 4=FMZap 5=SoftDub */
    uint32_t bd_base_inc;
    uint32_t bd_sweep_inc;
    uint16_t bd_sweep_rate;
    uint16_t bd_rate;
    uint16_t bd_sat;

    uint8_t  sd_mode;       /* 0=909 1=808 2=DnBCrack 3=IndusFM 4=WoodRim 5=GlitchBrush */
    uint32_t sd_base_inc;
    uint16_t sd_body_rate;
    uint16_t sd_noise_rate;
    uint16_t sd_hp_g;       /* Q14 SVF cutoff */

    uint8_t  hat_mode;      /* 0=MetallicHP 1=DarkBP 2=RingClang 3=NoiseAir */
    uint16_t hat_pitch_q12; /* 4096 = 1.0x HAT_OSC_BASE */
    uint16_t hat_hp_g;      /* Q14 hat filter cutoff */
    uint16_t ch_rate;
    uint16_t oh_rate;

    uint8_t  cp_mode;       /* 0=909Tight 1=808Wide 2=IndusSlam 3=DubSnap */
    uint16_t cp_rate;
    uint16_t cp_bp_g;       /* Q14 clap bandpass center */
    uint16_t cp_slap_gap;   /* samples between slaps */

    uint8_t  pc_mode;       /* 0=SubTom 1=Cowbell 2=IndusAnvil 3=IDMZap 4=Woodblock 5=DubPing */
    uint32_t pc_car_inc;
    uint32_t pc_mod_inc;
    uint16_t pc_rate;

    uint16_t def_drive;     /* signature kit drive */
} drm_kit_spec_t;

/* 12 Distinct Electronic Drum Kits: round(freq * 2^32 / 44100) */
static const drm_kit_spec_t DRM_KITS[DRM_NUM_KITS] = {
    /* 0: MINIML — Tight micro-punch 48 Hz kick, dry sidestick rim, silky dark hats, woody FM perc */
    { 0u, 4675152u, 28000000u, 4200u, 440u, 90u,
      4u, 37011600u, 2200u, 1100u, 2100u,
      1u, 3400u, 6400u, 2600u, 360u,
      3u, 680u, 2600u, 260u,
      4u, 27271700u, 68179250u, 640u, 110u },

    /* 1: DRKTCH — Dark 45 Hz warehouse thump, gritty metallic snare, dark BP hats, industrial anvil */
    { 2u, 4382955u, 36000000u, 3800u, 250u, 240u,
      3u, 18505800u, 880u, 420u, 2200u,
      2u, 2900u, 5200u, 1650u, 240u,
      2u, 340u, 1300u, 280u,
      2u, 19479800u, 53180000u, 340u, 320u },

    /* 2: 909CLB — Classic 54 Hz 909 club punch, crisp dual-shell snare, bright 909 hats, classic clap, analog tom */
    { 0u, 5259546u, 33000000u, 3500u, 360u, 120u,
      0u, 19479800u, 1080u, 480u, 3100u,
      0u, 4500u, 10800u, 1950u, 310u,
      0u, 390u, 1950u, 340u,
      0u, 14609800u, 29219600u, 430u, 150u },

    /* 3: 808SUB — Deep 39 Hz long 808 sub boom, snappy 808 tone snare, sizzling hats, wide 808 clap, 808 cowbell */
    { 1u, 3798560u, 17500000u, 2300u, 125u, 60u,
      1u, 17531800u, 960u, 440u, 4200u,
      0u, 4100u, 12500u, 2200u, 250u,
      1u, 330u, 1450u, 510u,
      1u, 52595460u, 77919900u, 420u, 80u },

    /* 4: DNBBRK — Fast 68 Hz neuro punch kick, cracking 230 Hz break snare, crisp break shaker/ride, snappy clap, tom */
    { 3u, 6623132u, 39000000u, 5200u, 680u, 150u,
      2u, 22401800u, 1250u, 620u, 3800u,
      3u, 4800u, 9600u, 2400u, 410u,
      0u, 520u, 2400u, 290u,
      0u, 17531800u, 35063600u, 620u, 210u },

    /* 5: INDUS — Slammed wavefolded 50 Hz EBM kick, metallic crushed snare, clangorous ring hats, overdriven slam clap, anvil */
    { 2u, 4869950u, 45000000u, 4400u, 290u, 360u,
      3u, 21427800u, 760u, 340u, 2600u,
      2u, 2400u, 4800u, 1400u, 220u,
      2u, 290u, 1150u, 240u,
      2u, 23375800u, 64283450u, 290u, 480u },

    /* 6: DUBTCH — Deep muffled dub thump (42 Hz), dry dub rimshot, dark filtered dub hiss hats, spatial snap, minor chord ping */
    { 5u, 4090758u, 21000000u, 2800u, 260u, 50u,
      4u, 33115600u, 1950u, 900u, 1700u,
      1u, 3100u, 3400u, 1850u, 210u,
      3u, 460u, 1900u, 360u,
      5u, 25323700u, 42206166u, 260u, 160u },

    /* 7: IDMGLC — Razor FM laser kick, micro glitch-brush snare, hyper-short 22 ms needle hats, tight micro clap, IDM zap */
    { 4u, 5843940u, 48000000u, 5800u, 580u, 120u,
      5u, 24349700u, 1600u, 850u, 5200u,
      0u, 6400u, 14800u, 3900u, 480u,
      0u, 660u, 3200u, 210u,
      3u, 42855500u, 108000000u, 720u, 190u },

    /* 8: AMBNT — Ultra-soft deep atmospheric sub pulse, brushed ambient snare, airy ocean shaker hat, distant soft snap, harmonic ping */
    { 5u, 3895960u, 14000000u, 1900u, 170u, 20u,
      5u, 16557800u, 920u, 480u, 2400u,
      3u, 3600u, 4200u, 1250u, 140u,
      3u, 310u, 1200u, 450u,
      5u, 21427800u, 35713000u, 210u, 40u },

    /* 9: ACIDHR — Heavy hard-tek distorted 56 Hz wavefolded stomper, razor 909 snare, intense hats, slammed clap, acid zap */
    { 2u, 5454344u, 44000000u, 4900u, 330u, 410u,
      2u, 20940800u, 1100u, 460u, 3400u,
      0u, 5200u, 11800u, 2100u, 290u,
      2u, 360u, 1850u, 260u,
      3u, 35063600u, 87659000u, 540u, 520u },

    /* 10: ELCTRO — Tight Kraftwerk FM zap kick, crisp 808 electronic snare, bright metallic hats, snappy 808 clap, FM tom */
    { 4u, 5064748u, 36000000u, 4600u, 420u, 100u,
      1u, 18505800u, 1050u, 540u, 4400u,
      0u, 4900u, 13200u, 2350u, 320u,
      1u, 410u, 1650u, 440u,
      1u, 52595460u, 77919900u, 470u, 140u },

    /* 11: LOFIDB — Warm dusty 44 Hz tape thump, muted lo-fi brush/wood snare, dark band-limited hats, dusty finger snap, woodblock */
    { 5u, 4285556u, 22000000u, 3100u, 310u, 190u,
      4u, 29219700u, 1450u, 660u, 1400u,
      1u, 2700u, 2600u, 1750u, 260u,
      3u, 430u, 1100u, 380u,
      4u, 21427800u, 53569500u, 520u, 280u }
};

/* Genuine TR-808 6-oscillator metallic network base frequencies (Hz -> uint32 inc @ 44.1 kHz) */
static const uint32_t HAT_OSC_BASE[6] = {
    19996200u, 29648500u, 35998900u, 50910800u, 52595900u, 77919900u
};

void skr_drums_reset(skr_drums_t *d)
{
    uint32_t i;
    d->noise_prev = 0;
    d->noise_lp = 0;
    d->bd_ph = d->bd_click_ph = 0u;
    d->bd_sweep_q24 = d->bd_sub_sw_q24 = d->bd_env_q24 = d->bd_click_q24 = 0u;
    d->sd_ph1 = d->sd_ph2 = 0u;
    d->sd_sweep_q24 = d->sd_env_q24 = d->sd_n_env_q24 = d->sd_crack_q24 = 0u;
    d->sd_svf_ic1 = d->sd_svf_ic2 = 0;
    for (i = 0u; i < 6u; i++) {
        d->hat_p[i] = 0u;
        d->step_pitch[i] = 0;
    }
    d->ch_env_q24 = d->oh_env_q24 = 0u;
    d->oh_choke = 0u;
    d->hat_svf_ic1 = d->hat_svf_ic2 = 0;
    d->cp_tick = d->cp_ph = d->cp_env_q24 = d->cp_slap_q24 = 0u;
    d->cp_svf_ic1 = d->cp_svf_ic2 = 0;
    d->pc_ph = d->pc_mod_ph = d->pc_sweep_q24 = d->pc_env_q24 = 0u;
    d->pc_svf_ic1 = d->pc_svf_ic2 = 0;
    d->bd_env = d->sd_env = d->sd_n_env = d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
    d->hp_prev_l = d->hp_prev_r = d->hp_y_l = d->hp_y_r = 0;
    d->dc_xl = d->dc_yl = d->dc_xr = d->dc_yr = 0;
    d->crush_hold_l = d->crush_hold_r = 0;
    d->crush_cnt = 0u;
    d->ratchet_acc = 0u;
}

/* Put the engine at rest without touching a single user parameter (kit, tune, levels, mutes, drive).
 * Used when the DRUM track is muted or the kit level is zero: if the render is skipped, the Q24 envelopes
 * would stay frozen, the cached telemetry (bd_env) with them, and the kick sidechain would stay latched on
 * the other three tracks; unmuting would then resume a stale hit. Clearing them here keeps the mix honest. */
void skr_drums_silence(skr_drums_t *d)
{
    if (!d) return;
    d->bd_env_q24 = d->bd_click_q24 = d->bd_sweep_q24 = d->bd_sub_sw_q24 = 0u;
    d->sd_env_q24 = d->sd_n_env_q24 = d->sd_crack_q24 = d->sd_sweep_q24 = 0u;
    d->ch_env_q24 = d->oh_env_q24 = 0u;
    d->oh_choke = 0u;
    d->cp_env_q24 = d->cp_slap_q24 = 0u;
    d->pc_env_q24 = d->pc_sweep_q24 = 0u;
    d->bd_env = d->sd_env = d->sd_n_env = d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
}

void skr_drums_load_kit(skr_drums_t *d, uint8_t kit_id)
{
    if (!d) return;
    d->kit_id = (uint8_t)(kit_id % DRM_NUM_KITS);
    /* Do NOT reset v_tune/v_decay/v_tone here: they are the user's per-voice edits (ARP 3/5) and the kit
     * encoder used to wipe them on every turn, which is why TUNE/TONE seemed not to work. */
    d->drive = DRM_KITS[d->kit_id].def_drive;
}

uint16_t skr_drums_kit_hz(uint8_t kit_id)
{
    uint32_t inc = DRM_KITS[kit_id % DRM_NUM_KITS].bd_base_inc;
    return (uint16_t)(((uint64_t)inc * 44100u) >> 32);
}

void skr_drums_init(skr_drums_t *d, uint32_t seed)
{
    static const uint16_t DEF_LVL[DRM_NUM_VOICES] = {940u, 880u, 780u, 800u, 820u, 840u};
    uint32_t i;
    memset(d, 0, sizeof(*d));
    d->rng = seed ? seed : 0xB00B5723u;
    d->to_fx = 1u;
    for (i = 0u; i < DRM_NUM_VOICES; i++) {
        d->v_lvl[i] = DEF_LVL[i];
        /* 512 = nominal. Leaving these at 0 (the memset) made every voice start 12 st down, with a 3x
         * shorter decay and TONE at zero, which is why kicks went subsonic and TONE seemed dead. */
        d->v_tune[i]  = 512u;
        d->v_decay[i] = 512u;
        d->v_tone[i]  = 512u;
    }
    d->tune = 512u;
    d->sidechain = 0u;
    d->master_lvl = 880u;
    skr_drums_load_kit(d, DRM_KIT_MINIMAL);
    skr_drums_reset(d);
}

void skr_drums_trigger_plock(skr_drums_t *d, uint8_t mask, uint8_t vel_level, int8_t pitch_ofs)
{
    /* vel_level: 0=NORM (~82%), 1=GHOST (~48%), 2=ACC (100%), 3=HARD (100% + extra click) */
    uint32_t amp_q24;
    uint8_t active = (uint8_t)(mask & ~d->mute_mask);
    int8_t po = (pitch_ofs < -12) ? -12 : ((pitch_ofs > 12) ? 12 : pitch_ofs);

    if (vel_level == 1u)      amp_q24 = (DRM_ENV_MAX_Q24 >> 1);
    else if (vel_level == 2u) amp_q24 = DRM_ENV_MAX_Q24;
    else if (vel_level >= 3u) amp_q24 = DRM_ENV_MAX_Q24;
    else                      amp_q24 = (DRM_ENV_MAX_Q24 >> 4) * 13u;

    if (active & DRM_BIT_BD) {
        d->step_pitch[0] = po;
        d->bd_ph = 0u;
        d->bd_click_ph = 0u;
        d->bd_sweep_q24 = DRM_ENV_MAX_Q24;
        d->bd_sub_sw_q24 = DRM_ENV_MAX_Q24;
        d->bd_env_q24 = amp_q24;
        d->bd_click_q24 = ((uint32_t)((vel_level >= 3u ? 14000u : 10000u) + (d->v_tone[0] * 20u)) << 9);
        d->bd_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_SD) {
        d->step_pitch[1] = po;
        d->sd_ph1 = 0u;
        d->sd_ph2 = 0u;
        d->sd_sweep_q24 = DRM_ENV_MAX_Q24;
        d->sd_env_q24 = (amp_q24 * 3u) >> 2;
        d->sd_n_env_q24 = amp_q24;
        d->sd_crack_q24 = (vel_level >= 2u) ? DRM_ENV_MAX_Q24 : ((DRM_ENV_MAX_Q24 * 3u) >> 2);
        d->sd_env = (int32_t)(d->sd_env_q24 >> 9);
        d->sd_n_env = (int32_t)(d->sd_n_env_q24 >> 9);
    }
    if (active & DRM_BIT_CH) {
        d->step_pitch[2] = po;
        d->ch_env_q24 = amp_q24;
        d->oh_choke = 1u;   /* choke the open hat with a ~4 ms fade (zeroing it was a click) */
        d->ch_env = (int32_t)(amp_q24 >> 9);
    }
    if ((active & DRM_BIT_OH) && !(active & DRM_BIT_CH)) {
        d->step_pitch[3] = po;
        d->oh_env_q24 = amp_q24;
        d->oh_choke = 0u;
        d->oh_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_CP) {
        d->step_pitch[4] = po;
        d->cp_tick = 0u;
        d->cp_ph = 0u;
        d->cp_slap_q24 = DRM_ENV_MAX_Q24;
        d->cp_env_q24 = amp_q24;
        d->cp_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_PC) {
        d->step_pitch[5] = po;
        d->pc_ph = 0u;
        d->pc_mod_ph = 0u;
        d->pc_sweep_q24 = DRM_ENV_MAX_Q24;
        d->pc_env_q24 = amp_q24;
        d->pc_env = (int32_t)(amp_q24 >> 9);
    }
}

void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent)
{
    skr_drums_trigger_plock(d, mask, accent ? 2u : 0u, 0);
}

void skr_drums_rand_voice(skr_drums_t *d, uint8_t lane)
{
    uint32_t r;
    if (!d) return;
    lane %= DRM_NUM_VOICES;
    r = drm_rng(&d->rng);
    /* Coherent bounds: avoid silent/extreme glitch parameters */
    d->v_tune[lane]  = (uint16_t)(240u + (r % 545u));
    r = drm_rng(&d->rng);
    d->v_decay[lane] = (uint16_t)(200u + (r % 640u));
    r = drm_rng(&d->rng);
    d->v_tone[lane]  = (uint16_t)(180u + (r % 700u));
    r = drm_rng(&d->rng);
    d->v_lvl[lane]   = (uint16_t)(720u + (r % 260u));
}

void skr_drums_rand_kit(skr_drums_t *d)
{
    uint32_t i, r;
    if (!d) return;
    r = drm_rng(&d->rng);
    d->kit_id = (uint8_t)(r % DRM_NUM_KITS);
    for (i = 0u; i < DRM_NUM_VOICES; i++) {
        skr_drums_rand_voice(d, (uint8_t)i);
    }
    d->v_tune[0] = (uint16_t)(380u + (drm_rng(&d->rng) % 260u)); /* keep kick focused in sub range */
    d->drive = (uint16_t)(60u + (drm_rng(&d->rng) % 480u));
}

void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n, eff_drv;
    const drm_kit_spec_t *k;
    int32_t master_q15, bd_g, sd_g, ch_g, oh_g, cp_g, pc_g, drv_gain;
    uint32_t tune_q15, bd_t_q15, sd_t_q15, cp_t_q15, pc_t_q15;
    uint32_t bd_rate, bd_sw_rate, bd_sw_span, bd_click_inc, bd_sat_amt;
    uint32_t sd_body_r, sd_noise_r, ch_r, oh_r, cp_r, pc_r;
    uint32_t hat_inc[6], cp_snap_inc;
    drm_svf_coef_t sd_svf, hat_svf, cp_svf;
    int32_t snap_gain_q10;
    uint8_t hat_lane;

    if (!d) return;
    if (d->master_lvl == 0u) { skr_drums_silence(d); return; }   /* level zero: rest, never freeze */
    if ((d->bd_env_q24 | d->sd_env_q24 | d->sd_n_env_q24 | d->ch_env_q24 |
         d->oh_env_q24 | d->cp_env_q24 | d->pc_env_q24) == 0u) {
        d->bd_env = d->sd_env = d->sd_n_env = d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
        return; /* 100% free when drums are silent */
    }

    k = &DRM_KITS[d->kit_id % DRM_NUM_KITS];
    master_q15 = (int32_t)(d->master_lvl << 5);
    bd_g = (int32_t)(d->v_lvl[0] << 5);
    sd_g = (int32_t)(d->v_lvl[1] << 5);
    ch_g = (int32_t)(d->v_lvl[2] << 5);
    oh_g = (int32_t)(d->v_lvl[3] << 5);
    cp_g = (int32_t)(d->v_lvl[4] << 5);
    pc_g = (int32_t)(d->v_lvl[5] << 5);

    /* Global tune + per-voice pitch + per-step P-Lock semitone offset */
    tune_q15 = (uint32_t)drm_pitch_mul_q15(d->tune, 0);   /* 512 = 1.0000x exactly, +/-12 st around it */
    bd_t_q15 = (uint32_t)(((uint64_t)tune_q15 * drm_pitch_mul_q15(d->v_tune[0], d->step_pitch[0])) >> 15);
    sd_t_q15 = (uint32_t)(((uint64_t)tune_q15 * drm_pitch_mul_q15(d->v_tune[1], d->step_pitch[1])) >> 15);
    cp_t_q15 = (uint32_t)(((uint64_t)tune_q15 * drm_pitch_mul_q15(d->v_tune[4], d->step_pitch[4])) >> 15);
    pc_t_q15 = (uint32_t)(((uint64_t)tune_q15 * drm_pitch_mul_q15(d->v_tune[5], d->step_pitch[5])) >> 15);

    eff_drv = (uint32_t)d->drive;
    if (d->live_fx_mask & DRM_FX_CRUSH) eff_drv += 360u;
    if (d->live_fx_mask & DRM_FX_SLAM)  eff_drv += 450u;
    if (eff_drv > 1023u) eff_drv = 1023u;
    drv_gain = 1024 + (int32_t)(eff_drv * 3u);

    /* Per-voice Kick parameters */
    bd_rate      = drm_decay_rate(k->bd_rate, d->v_decay[0]);
    bd_sw_rate   = (uint32_t)k->bd_sweep_rate;
    bd_sw_span   = (uint32_t)(((uint64_t)k->bd_sweep_inc * (16384u + ((uint32_t)d->v_tone[0] << 4))) >> 15);
    bd_click_inc = 146000000u + ((uint32_t)d->v_tone[0] * 140000u);
    bd_sat_amt   = (uint32_t)k->bd_sat + ((uint32_t)d->v_tone[0] >> 2);

    /* Per-voice Snare parameters */
    sd_body_r  = drm_decay_rate(k->sd_body_rate, d->v_decay[1]);
    sd_noise_r = drm_decay_rate(k->sd_noise_rate, d->v_decay[1]);
    {
        uint32_t sg = ((uint32_t)k->sd_hp_g * (256u + ((uint32_t)d->v_tone[1] >> 1))) >> 9;
        if (sg > 19000u) sg = 19000u;
        drm_svf_coef(&sd_svf, (uint16_t)sg, (k->sd_mode == 5u) ? 7500 : 13000);
        snap_gain_q10 = 640 + (((int32_t)d->v_tone[1] * 1100) >> 10);
    }

    /* Per-voice CH / OH metallic hat network with genuine kit-specific pitch & SVF filter */
    ch_r = drm_decay_rate(k->ch_rate, d->v_decay[2]);
    oh_r = drm_decay_rate(k->oh_rate, d->v_decay[3]);
    /* Pick the lane with the louder envelope instead of "CH if it is ringing at all": with the old rule the
     * open hat inherited the closed hat's pitch and filter while the CH tail was still alive (audit D-5). */
    hat_lane = (d->ch_env_q24 >= d->oh_env_q24) ? 2u : 3u;
    {
        uint32_t hg = ((uint32_t)k->hat_hp_g * (192u + ((uint32_t)d->v_tone[hat_lane] >> 1))) >> 9;
        uint32_t h_scale_q15 = (uint32_t)(((uint64_t)drm_pitch_mul_q15(d->v_tune[hat_lane], d->step_pitch[hat_lane]) *
                                           (uint32_t)k->hat_pitch_q12) >> 12);
        uint32_t i;
        if (hg > 21000u) hg = 21000u;
        if (hg < 900u) hg = 900u;
        drm_svf_coef(&hat_svf, (uint16_t)hg, (k->hat_mode == 1u) ? 7200 : 11200);
        for (i = 0u; i < 6u; i++) {
            hat_inc[i] = (uint32_t)(((uint64_t)HAT_OSC_BASE[i] * h_scale_q15) >> 15);
        }
    }

    /* Per-voice Clap / Snap parameters */
    cp_r = drm_decay_rate(k->cp_rate, d->v_decay[4]);
    {
        uint32_t cp_g_raw = ((uint32_t)k->cp_bp_g * (256u + ((uint32_t)d->v_tone[4] >> 1))) >> 9;
        uint32_t cp_bp_g = (uint32_t)(((uint64_t)cp_g_raw * cp_t_q15) >> 15);
        if (cp_bp_g > 11000u) cp_bp_g = 11000u;
        if (cp_bp_g < 450u) cp_bp_g = 450u;
        drm_svf_coef(&cp_svf, (uint16_t)cp_bp_g, (k->cp_mode == 1u) ? 8800 : 11200);
        cp_snap_inc = (uint32_t)(((uint64_t)175318000u * cp_t_q15) >> 15);
    }
    pc_r = drm_decay_rate(k->pc_rate, d->v_decay[5]);

    for (n = 0; n < n_frames; n++) {
        int32_t acc_l = 0, acc_r = 0;
        int32_t noise = (int32_t)(drm_rng(&d->rng) >> 16) - 32768;
        int32_t hp_noise = (noise - d->noise_prev) >> 1;
        d->noise_prev = noise;
        d->noise_lp += (noise - d->noise_lp) >> 2;

        /* ---- 1. Multi-Mode Analog / Folded / FM / Dub Kick ---- */
        if (d->bd_env_q24 > 0u) {
            uint32_t sw1 = (uint32_t)(((uint64_t)bd_sw_span * (d->bd_sweep_q24 >> 9)) >> 15);
            uint32_t sw2 = (uint32_t)(((uint64_t)(k->bd_base_inc >> 1) * (d->bd_sub_sw_q24 >> 9)) >> 15);
            uint32_t inc = (uint32_t)(((uint64_t)(k->bd_base_inc + sw1 + sw2) * bd_t_q15) >> 15);
            int32_t sine, click_osc, click_sig, env15, body;
            d->bd_ph += inc;
            d->bd_click_ph += bd_click_inc;
            env15 = (int32_t)(d->bd_env_q24 >> 9);

            if (k->bd_mode == 4u) {
                /* Mode 4: FM Laser Zap Kick */
                int32_t fm = (drm_sine_q15(d->bd_ph * 2u) * (int32_t)(d->bd_sweep_q24 >> 9)) >> 15;
                sine = drm_sine_q15(d->bd_ph + ((uint32_t)fm << 18));
            } else {
                sine = drm_sine_q15(d->bd_ph);
            }

            click_osc = drm_sine_q15(d->bd_click_ph);
            if (k->bd_mode == 1u) {
                /* 808 Sub: ultra-clean minimal click */
                click_sig = (click_osc * (int32_t)(d->bd_click_q24 >> 10)) >> 15;
            } else if (k->bd_mode == 5u) {
                /* Dub/Ambient Soft Thud: filtered warm thump */
                click_sig = (((click_osc + d->noise_lp) >> 2) * (int32_t)(d->bd_click_q24 >> 10)) >> 15;
            } else {
                click_sig = (((click_osc * 3 + hp_noise) >> 2) * (int32_t)(d->bd_click_q24 >> 9)) >> 15;
            }

            body = ((sine * env15) >> 15) + click_sig;
            if (k->bd_mode == 2u) {
                /* Industrial / Acid: wavefolded + hard driven crunch */
                body = drm_fold_q15((body * (256 + (int32_t)bd_sat_amt)) >> 8);
                body = drm_tanh_q15(body + (body >> 2));
            } else if (k->bd_mode == 5u) {
                body = (body * 22000 + d->hp_prev_l * 10767) >> 15; /* soft warmth without mud */
            } else if (bd_sat_amt > 0u) {
                body = drm_tanh_q15(body + ((body * (int32_t)bd_sat_amt) >> 8));
            }
            body = (body * bd_g) >> 15;
            if (!(d->live_fx_mask & DRM_FX_NOKICK)) {
                acc_l += body;
                acc_r += body;
            }
            d->bd_sweep_q24  = drm_env_decay(d->bd_sweep_q24, bd_sw_rate);
            d->bd_sub_sw_q24 = drm_env_decay(d->bd_sub_sw_q24, 1200u);
            d->bd_click_q24  = drm_env_decay(d->bd_click_q24, 34000u);
            d->bd_env_q24    = drm_env_decay(d->bd_env_q24, bd_rate);
        }

        /* ---- 2. 6-Mode Snare / Metallic / Sidestick / Brush ---- */
        if (d->sd_env_q24 > 0u || d->sd_n_env_q24 > 0u) {
            int32_t tone = 0, lp, bp, hp, wires, snr, crack = 0;
            if (d->sd_env_q24 > 0u) {
                uint32_t sw = (uint32_t)(((uint64_t)(k->sd_base_inc >> 1) * (d->sd_sweep_q24 >> 9)) >> 15);
                uint32_t inc1 = (uint32_t)(((uint64_t)(k->sd_base_inc + sw) * sd_t_q15) >> 15);
                uint32_t inc2 = (k->sd_mode == 4u) ? ((inc1 * 275u) >> 7) : ((inc1 * 189u) >> 7);
                int32_t sh1, sh2, e15;
                d->sd_ph1 += inc1;
                d->sd_ph2 += inc2;
                e15 = (int32_t)(d->sd_env_q24 >> 9);
                sh1 = drm_sine_q15(d->sd_ph1);
                if (k->sd_mode == 3u) {
                    /* Industrial FM metallic snare body */
                    int32_t m = (drm_sine_q15(d->sd_ph2) * e15) >> 15;
                    tone = (drm_sine_q15(d->sd_ph1 + ((uint32_t)m << 18)) * e15) >> 15;
                } else {
                    sh2 = drm_sine_q15(d->sd_ph2);
                    tone = (((sh1 * 3 + sh2) >> 2) * e15) >> 15;
                }
                d->sd_sweep_q24 = drm_env_decay(d->sd_sweep_q24, (k->sd_mode == 2u) ? 7500u : 5200u);
                d->sd_env_q24   = drm_env_decay(d->sd_env_q24, sd_body_r);
            }
            if (d->sd_crack_q24 > 0u) {
                crack = ((hp_noise >> 1) * (int32_t)(d->sd_crack_q24 >> 9)) >> 15;
                d->sd_crack_q24 = drm_env_decay(d->sd_crack_q24, 26000u);
            }
            drm_svf_step(noise, &sd_svf, &d->sd_svf_ic1, &d->sd_svf_ic2, &lp, &bp, &hp);
            if (k->sd_mode == 4u) {
                /* Dub/Minimal Rimshot: woody twin-shell dominant, crisp small click air */
                wires = (bp * snap_gain_q10) >> 12;
                snr = drm_clamp((tone + (tone >> 1)) + crack + ((wires * (int32_t)(d->sd_n_env_q24 >> 9)) >> 15), -32767, 32767);
            } else if (k->sd_mode == 5u) {
                /* Ambient / Glitch Brush: bandpass air dominant */
                wires = drm_clamp(((bp * 2 + hp) * snap_gain_q10) >> 11, -32767, 32767);
                wires = (wires * (int32_t)(d->sd_n_env_q24 >> 9)) >> 15;
                snr = drm_clamp((tone >> 1) + wires, -32767, 32767);
            } else {
                wires = drm_clamp(((hp + bp) * snap_gain_q10) >> 10, -32767, 32767);
                wires = (wires * (int32_t)(d->sd_n_env_q24 >> 9)) >> 15;
                if (k->sd_mode == 3u) wires = drm_tanh_q15(wires + (wires >> 1));
                snr = drm_clamp(tone + crack + wires, -32767, 32767);
            }
            snr = (snr * sd_g) >> 15;
            acc_l += snr;
            acc_r += (snr * 31600) >> 15;
            if (d->sd_n_env_q24 > 0u) d->sd_n_env_q24 = drm_env_decay(d->sd_n_env_q24, sd_noise_r);
        }

        /* ---- 3 & 4. 4-Mode Hi-Hat Synthesis (TR Metallic HP / Dark BP / Ring Clang / Shaker) ---- */
        if (d->oh_choke && d->oh_env_q24 > 0u) {
            d->oh_env_q24 -= (d->oh_env_q24 >> 3) + 1u;    /* ~0.2 ms tau: a choke, not a step */
            if (d->oh_env_q24 < 1024u) { d->oh_env_q24 = 0u; d->oh_choke = 0u; }
        }
        if (d->ch_env_q24 > 0u || d->oh_env_q24 > 0u) {
            uint32_t env_q24 = d->ch_env_q24 > d->oh_env_q24 ? d->ch_env_q24 : d->oh_env_q24;
            int32_t h_g = (d->ch_env_q24 > 0u) ? ch_g : oh_g;
            int32_t met, lp, bp, hp, hat;
            uint32_t i;

            for (i = 0u; i < 6u; i++) d->hat_p[i] += hat_inc[i];
            if (k->hat_mode == 2u) {
                /* Ring-modulated metallic industrial pairs */
                int32_t o0 = ((d->hat_p[0] >> 31) & 1u) ? 16384 : -16384;
                int32_t o1 = ((d->hat_p[1] >> 31) & 1u) ? 16384 : -16384;
                int32_t o2 = ((d->hat_p[2] >> 31) & 1u) ? 16384 : -16384;
                int32_t o3 = ((d->hat_p[4] >> 31) & 1u) ? 16384 : -16384;
                int32_t rm = ((o0 * o2) >> 15) + ((o1 * o3) >> 15);
                met = (rm * 3 + hp_noise) >> 2;
            } else if (k->hat_mode == 3u) {
                /* Break/Ambient airy shaker + faint metallic sheen */
                int32_t osc_sum = 0;
                for (i = 0u; i < 6u; i++) osc_sum += ((d->hat_p[i] >> 31) & 1u) ? 1400 : -1400;
                met = (noise * 3 + osc_sum) >> 2;
            } else {
                int32_t osc_sum = 0;
                for (i = 0u; i < 6u; i++) osc_sum += ((d->hat_p[i] >> 31) & 1u) ? 3800 : -3800;
                met = (osc_sum * 3 + noise) >> 2;
            }

            drm_svf_step(met, &hat_svf, &d->hat_svf_ic1, &d->hat_svf_ic2, &lp, &bp, &hp);
            if (k->hat_mode == 1u) {
                /* Dark Minimal / Dub / Lo-Fi: bandpass focus (warm sizzle, zero harsh shrillness) */
                hat = drm_clamp(bp + (bp >> 1) + (hp >> 3), -32767, 32767);
            } else if (k->hat_mode == 3u) {
                hat = drm_clamp(bp + (hp >> 1), -32767, 32767);
            } else {
                hat = drm_clamp(hp + (bp >> 1), -32767, 32767);
            }
            hat = (((hat * (int32_t)(env_q24 >> 9)) >> 15) * h_g) >> 15;
            acc_l += hat;
            acc_r += (hat * 29600) >> 15;
            if (d->ch_env_q24 > 0u) d->ch_env_q24 = drm_env_decay(d->ch_env_q24, ch_r);
            if (d->oh_env_q24 > 0u) d->oh_env_q24 = drm_env_decay(d->oh_env_q24, oh_r);
        }

        /* ---- 5. 4-Mode Clap / Slam / Finger Snap ---- */
        if (d->cp_env_q24 > 0u) {
            int32_t lp, bp, hp, clap_env, cp, cp_raw;
            uint32_t gap = (uint32_t)k->cp_slap_gap;
            if (k->cp_mode == 3u) {
                /* Mode 3: Acoustic / Dub Finger Snap */
                int32_t snap_tone, env15;
                d->cp_ph += cp_snap_inc;
                snap_tone = drm_sine_q15(d->cp_ph);
                drm_svf_step(hp_noise, &cp_svf, &d->cp_svf_ic1, &d->cp_svf_ic2, &lp, &bp, &hp);
                env15 = (int32_t)(d->cp_env_q24 >> 9);
                cp_raw = drm_clamp(((snap_tone * 3) >> 2) + (bp >> 1), -32767, 32767);
                cp = (((cp_raw * env15) >> 15) * cp_g) >> 15;
                d->cp_env_q24 = drm_env_decay(d->cp_env_q24, cp_r);
            } else {
                if (d->cp_tick == gap || d->cp_tick == gap * 2u || d->cp_tick == gap * 3u) {
                    d->cp_slap_q24 = DRM_ENV_MAX_Q24;
                }
                d->cp_tick++;
                drm_svf_step(noise, &cp_svf, &d->cp_svf_ic1, &d->cp_svf_ic2, &lp, &bp, &hp);
                cp_raw = drm_clamp(bp + (bp >> 1) + (hp >> 2), -32767, 32767);
                if (k->cp_mode == 2u) cp_raw = drm_tanh_q15(cp_raw + (cp_raw >> 1));
                clap_env = (int32_t)((d->cp_slap_q24 > (d->cp_env_q24 >> 1) ? d->cp_slap_q24 : (d->cp_env_q24 >> 1)) >> 9);
                cp = (((cp_raw * clap_env) >> 15) * cp_g) >> 15;
                if (d->cp_slap_q24 > 0u) d->cp_slap_q24 = drm_env_decay(d->cp_slap_q24, 13200u);
                d->cp_env_q24 = drm_env_decay(d->cp_env_q24, cp_r);
            }
            acc_l += (cp * 27600) >> 15;
            acc_r += cp;
        }

        /* ---- 6. 6-Mode Perc: Sub Tom / Cowbell / Anvil / IDM Zap / Woodblock / Dub Ping ---- */
        if (d->pc_env_q24 > 0u) {
            int32_t sig = 0, pc;
            if (k->pc_mode == 0u) {
                uint32_t sw = (uint32_t)(((uint64_t)k->pc_car_inc * (d->pc_sweep_q24 >> 9)) >> 15);
                uint32_t sw_s = (uint32_t)(((uint64_t)sw * (16384u + ((uint32_t)d->v_tone[5] << 4))) >> 15);
                uint32_t inc = (uint32_t)(((uint64_t)(k->pc_car_inc + sw_s) * pc_t_q15) >> 15);
                d->pc_ph += inc;
                sig = drm_sine_q15(d->pc_ph);
                d->pc_sweep_q24 = drm_env_decay(d->pc_sweep_q24, 2400u);
            } else if (k->pc_mode == 1u) {
                int32_t sq1, sq2, lp, bp, hp;
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * pc_t_q15) >> 15);
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * pc_t_q15) >> 15);
                sq1 = ((d->pc_ph >> 31) & 1u) ? 16384 : -16384;
                sq2 = ((d->pc_mod_ph >> 31) & 1u) ? 16384 : -16384;
                drm_svf_step((sq1 + sq2) >> 1, &cp_svf, &d->pc_svf_ic1, &d->pc_svf_ic2, &lp, &bp, &hp);
                sig = drm_clamp(bp + (bp >> 1), -32767, 32767);
            } else if (k->pc_mode == 2u) {
                int32_t fm_depth = 12000 + ((int32_t)d->v_tone[5] * 20);
                int32_t m;
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * pc_t_q15) >> 15);
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * pc_t_q15) >> 15);
                m = (drm_sine_q15(d->pc_mod_ph) * (int32_t)(d->pc_env_q24 >> 9)) >> 15;
                m = (m * fm_depth) >> 15;
                sig = drm_sine_q15(d->pc_ph + ((uint32_t)m << 18));
            } else if (k->pc_mode == 3u) {
                uint32_t sw = (uint32_t)(((uint64_t)k->pc_car_inc * (d->pc_sweep_q24 >> 9)) >> 14);
                uint32_t inc = (uint32_t)(((uint64_t)(k->pc_car_inc + sw) * pc_t_q15) >> 15);
                int32_t m;
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * pc_t_q15) >> 15);
                d->pc_ph     += inc;
                m = (drm_sine_q15(d->pc_mod_ph) * (int32_t)(d->pc_sweep_q24 >> 9)) >> 15;
                sig = drm_sine_q15(d->pc_ph + ((uint32_t)m << (17u + (d->v_tone[5] >> 8))));
                d->pc_sweep_q24 = drm_env_decay(d->pc_sweep_q24, 5800u);
            } else if (k->pc_mode == 4u) {
                /* Mode 4: Minimal Organic Woodblock / Marimba Pluck */
                int32_t s1, s2;
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * pc_t_q15) >> 15);
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * pc_t_q15) >> 15);
                s1 = drm_sine_q15(d->pc_ph);
                s2 = (drm_sine_q15(d->pc_mod_ph) * (int32_t)(d->pc_sweep_q24 >> 9)) >> 15;
                sig = drm_clamp((s1 * 3 + s2) >> 2, -32767, 32767);
                d->pc_sweep_q24 = drm_env_decay(d->pc_sweep_q24, 4800u);
            } else {
                /* Mode 5: Dub Minor Chord / Metallic Echo Ping */
                int32_t s1, s2, lp, bp, hp;
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * pc_t_q15) >> 15);
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * pc_t_q15) >> 15);
                s1 = drm_sine_q15(d->pc_ph);
                s2 = drm_sine_q15(d->pc_mod_ph);
                drm_svf_step((s1 + s2) >> 1, &cp_svf, &d->pc_svf_ic1, &d->pc_svf_ic2, &lp, &bp, &hp);
                sig = drm_clamp(lp + (bp >> 1), -32767, 32767);
            }
            /* TONE must be audible in EVERY perc mode (audit D-4): modes 1 (cowbell), 4 (woodblock) and
             * 5 (ping) never read v_tone, so a uniform tone gain is applied here. 512 = 1.0000x. */
            sig = (sig * (512 + (int32_t)d->v_tone[5])) >> 10;
            if (sig > 32767) sig = 32767; else if (sig < -32767) sig = -32767;
            pc = (((sig * (int32_t)(d->pc_env_q24 >> 9)) >> 15) * pc_g) >> 15;
            acc_l += pc;
            acc_r += (pc * 26500) >> 15;
            d->pc_env_q24 = drm_env_decay(d->pc_env_q24, pc_r);
        }

        /* ---- Bus DC Blocker + Live Performance FX + Warm Drive + Master Mix ---- */
        {
            int32_t dl = acc_l - d->dc_xl + ((d->dc_yl * 32600) >> 15);
            int32_t dr = acc_r - d->dc_xr + ((d->dc_yr * 32600) >> 15);
            d->dc_xl = acc_l; d->dc_xr = acc_r;
            acc_l = d->dc_yl = drm_clamp(dl, -32767, 32767);
            acc_r = d->dc_yr = drm_clamp(dr, -32767, 32767);
        }
        if (d->live_fx_mask & DRM_FX_NOKICK) {
            int32_t hl = acc_l - d->hp_prev_l + ((d->hp_y_l * 28200) >> 15);
            int32_t hr = acc_r - d->hp_prev_r + ((d->hp_y_r * 28200) >> 15);
            d->hp_prev_l = acc_l;
            d->hp_prev_r = acc_r;
            acc_l = d->hp_y_l = drm_clamp(hl, -32767, 32767);
            acc_r = d->hp_y_r = drm_clamp(hr, -32767, 32767);
        } else {
            d->hp_prev_l = acc_l;
            d->hp_prev_r = acc_r;
            d->hp_y_l = d->hp_y_r = 0;
        }
        if (d->live_fx_mask & DRM_FX_CRUSH) {
            if ((d->crush_cnt & 3u) == 0u) {
                d->crush_hold_l = acc_l & ~0x03FF;
                d->crush_hold_r = acc_r & ~0x03FF;
            }
            d->crush_cnt++;
            acc_l = d->crush_hold_l;
            acc_r = d->crush_hold_r;
        }
        if (eff_drv > 0u) {
            acc_l = drm_tanh_q15((acc_l * drv_gain) >> 10);
            acc_r = drm_tanh_q15((acc_r * drv_gain) >> 10);
        }
        acc_l = (drm_clamp(acc_l, -32767, 32767) * master_q15) >> 15;
        acc_r = (drm_clamp(acc_r, -32767, 32767) * master_q15) >> 15;
        out_lr[2u * n]      = drm_clamp(out_lr[2u * n] + acc_l, -32767, 32767);
        out_lr[2u * n + 1u] = drm_clamp(out_lr[2u * n + 1u] + acc_r, -32767, 32767);
    }

    /* Update Q15 telemetry mirrors for meters and kick sidechain */
    d->bd_env   = (int32_t)(d->bd_env_q24   >> 9);
    d->sd_env   = (int32_t)(d->sd_env_q24   >> 9);
    d->sd_n_env = (int32_t)(d->sd_n_env_q24 >> 9);
    d->ch_env   = (int32_t)(d->ch_env_q24   >> 9);
    d->oh_env   = (int32_t)(d->oh_env_q24   >> 9);
    d->cp_env   = (int32_t)(d->cp_env_q24   >> 9);
    d->pc_env   = (int32_t)(d->pc_env_q24   >> 9);
}
