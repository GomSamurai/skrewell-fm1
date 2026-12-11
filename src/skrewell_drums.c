/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Pro Algorithmic 6-Voice Fixed-Point Drum Machine (0 bytes .pool).
 * Q24 exponential envelopes, Cytomic TPT ZDF SVF shaping, 6-osc TR-808 hat matrix,
 * 4-slap handclap, 3-layer analog kick. Strict JieLi pi32v2 integer compliance. */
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

/* Q24 exponential decay: env -= ((env >> 10) * rate) >> 10.
 * At 44.1 kHz, T40_ms ~= 109500 / rate (e.g., rate=300 -> 365 ms, rate=150 -> 730 ms). */
static inline uint32_t drm_env_decay(uint32_t env_q24, uint32_t rate)
{
    uint32_t d = ((env_q24 >> 10) * rate) >> 10;
    if (d == 0u) d = 1u;
    return (env_q24 > d + DRM_ENV_FLOOR_Q24) ? (env_q24 - d) : 0u;
}

/* Warm unity-gain Q15 tanh soft clipper using SKR_TANH_Q15 */
static inline int32_t drm_tanh_q15(int32_t x)
{
    int32_t neg = 0, ax, idx, frac, y;
    if (x < 0) { neg = 1; ax = -x; } else { ax = x; }
    ax >>= 1; /* Q15 -> table x in [0..4] (16384 = 1.0) */
    if (ax >= 65536) return neg ? -32767 : 32767;
    idx = ax >> 8;
    frac = ax & 255;
    y = (int32_t)SKR_TANH_Q15[idx] +
        ((((int32_t)SKR_TANH_Q15[idx + 1] - (int32_t)SKR_TANH_Q15[idx]) * frac) >> 8);
    return neg ? -y : y;
}

typedef struct {
    uint16_t a1, a2, g_q14, k_q14;
} drm_svf_coef_t;

static void drm_svf_coef(drm_svf_coef_t *c, uint16_t g_q14, int32_t k_q14)
{
    uint32_t g = (uint32_t)g_q14;
    uint32_t gk = g + (uint32_t)k_q14;
    uint32_t denom_q14 = 16384u + ((g * gk) >> 14);
    uint32_t a1 = (1u << 29) / denom_q14; /* pure 32-bit unsigned division */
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
    uint32_t bd_base_inc;
    uint32_t bd_sweep_inc;
    uint16_t bd_sweep_rate; /* Q24 pitch dive rate */
    uint16_t bd_rate;       /* Q24 body decay rate */
    uint16_t bd_sat;        /* 0..256 sub saturation */

    uint32_t sd_base_inc;
    uint16_t sd_body_rate;
    uint16_t sd_noise_rate;
    uint16_t sd_hp_g;       /* Q14 SVF cutoff for snare wires */

    uint16_t ch_rate;
    uint16_t oh_rate;
    uint16_t cp_rate;

    uint8_t  pc_mode;       /* 0 = Tom pitch drop, 1 = 808 Cowbell/Rim, 2 = FM Clang */
    uint32_t pc_car_inc;
    uint32_t pc_mod_inc;
    uint16_t pc_rate;
} drm_kit_spec_t;

/* Phase increment constants = round(freq * 2^32 / 44100).
 * Verified realistic club drum timings using T40_ms ~= 109500 / rate:
 *   BD: 260..600 ms | SD: 160..280 ms | CH: 55..85 ms | OH: 340..620 ms | CP: 250..360 ms */
static const drm_kit_spec_t DRM_KITS[DRM_NUM_KITS] = {
    /* 0: 909 CLUB — 54Hz punchy kick, 185Hz tight snare + crisp wires, analog tom */
    { 5259546u, 28000000u, 3200u, 310u, 110u,
      18018815u, 850u, 420u, 2200u,
      1520u, 270u, 360u,
      0u, 15583800u, 25000000u, 420u },
    /* 1: 808 SUB — deep 44Hz 808 boom, warm 170Hz snare, 540+800Hz classic cowbell */
    { 4285556u, 19500000u, 2400u, 165u, 75u,
      16557800u, 720u, 380u, 2600u,
      1680u, 210u, 330u,
      1u, 52595460u, 77919000u, 520u },
    /* 2: TECHNO — slammed 50Hz warehouse thump, loud snare, sharp 909/clang perc */
    { 4869950u, 34000000u, 3800u, 265u, 180u,
      19479800u, 920u, 460u, 2900u,
      1780u, 310u, 390u,
      0u, 13635800u, 31000000u, 460u },
    /* 3: INDUS — mid-punch distorted kick, metallic snare, FM anvil clang */
    { 5843940u, 42000000u, 4400u, 340u, 230u,
      22401800u, 780u, 350u, 1900u,
      1380u, 240u, 310u,
      2u, 21427800u, 58439400u, 340u },
    /* 4: BREAK — tight funky 62Hz kick, snappy acoustic-style 205Hz break snare, fast hats */
    { 6038738u, 24000000u, 3600u, 440u, 95u,
      19966800u, 980u, 520u, 2500u,
      1900u, 340u, 440u,
      0u, 20453800u, 28000000u, 510u },
    /* 5: ACID DUB — sub-heavy kick, dubby rimshot/cowbell, splashy open hats */
    { 4480354u, 22000000u, 2700u, 200u, 120u,
      16070800u, 760u, 360u, 2100u,
      1480u, 185u, 295u,
      1u, 49673400u, 73536200u, 410u },
};

/* Genuine TR-808 6-oscillator metallic network frequencies (Hz -> uint32 inc @ 44.1 kHz):
 * 205.3 Hz, 304.4 Hz, 369.6 Hz, 522.7 Hz, 540.0 Hz, 800.0 Hz */
static const uint32_t HAT_OSC_BASE[6] = {
    19996200u, 29648500u, 35998900u, 50910800u, 52595900u, 77919900u
};

void skr_drums_reset(skr_drums_t *d)
{
    uint32_t i;
    d->bd_ph = 0u;
    d->bd_sweep_q24 = d->bd_env_q24 = d->bd_click_q24 = 0u;
    d->sd_ph1 = d->sd_ph2 = 0u;
    d->sd_sweep_q24 = d->sd_env_q24 = d->sd_n_env_q24 = d->sd_crack_q24 = 0u;
    d->sd_svf_ic1 = d->sd_svf_ic2 = 0;
    for (i = 0u; i < 6u; i++) d->hat_p[i] = 0u;
    d->ch_env_q24 = d->oh_env_q24 = 0u;
    d->hat_svf_ic1 = d->hat_svf_ic2 = 0;
    d->cp_tick = d->cp_env_q24 = d->cp_slap_q24 = 0u;
    d->cp_svf_ic1 = d->cp_svf_ic2 = 0;
    d->pc_ph = d->pc_mod_ph = d->pc_sweep_q24 = d->pc_env_q24 = 0u;
    d->pc_svf_ic1 = d->pc_svf_ic2 = 0;
    d->bd_env = d->sd_env = d->sd_n_env = d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
    d->hp_prev_l = d->hp_prev_r = d->hp_y_l = d->hp_y_r = 0;
    d->crush_hold_l = d->crush_hold_r = 0;
    d->crush_cnt = 0u;
    d->ratchet_acc = 0u;
}

void skr_drums_init(skr_drums_t *d, uint32_t seed)
{
    memset(d, 0, sizeof(*d));
    d->rng = seed ? seed : 0xB00B5723u;
    d->kit_id = DRM_KIT_TECHNO; /* 909 CLUB default */
    d->to_fx = 1u;
    d->bd_punch = 580u;
    d->bd_decay = 540u;
    d->sd_snap = 620u;
    d->hat_tone = 540u;
    d->tune = 512u;
    d->bd_lvl = 940u;
    d->sd_lvl = 900u;
    d->hat_lvl = 800u;
    d->perc_lvl = 860u;
    d->drive = 180u;
    d->sidechain = 0u;
    d->master_lvl = 880u;
    skr_drums_reset(d);
}

void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent)
{
    uint32_t amp_q24 = accent ? DRM_ENV_MAX_Q24 : ((DRM_ENV_MAX_Q24 >> 4) * 13u);
    uint8_t active = (uint8_t)(mask & ~d->mute_mask);

    if (active & DRM_BIT_BD) {
        d->bd_ph = 0u;
        d->bd_sweep_q24 = DRM_ENV_MAX_Q24;
        d->bd_env_q24 = amp_q24;
        d->bd_click_q24 = ((uint32_t)(12000u + (d->bd_punch * 18u)) << 9);
        d->bd_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_SD) {
        d->sd_ph1 = 0u;
        d->sd_ph2 = 0u;
        d->sd_sweep_q24 = DRM_ENV_MAX_Q24;
        d->sd_env_q24 = (amp_q24 * 3u) >> 2;
        d->sd_n_env_q24 = amp_q24;
        d->sd_crack_q24 = accent ? DRM_ENV_MAX_Q24 : ((DRM_ENV_MAX_Q24 * 3u) >> 2);
        d->sd_env = (int32_t)(d->sd_env_q24 >> 9);
        d->sd_n_env = (int32_t)(d->sd_n_env_q24 >> 9);
    }
    if (active & DRM_BIT_CH) {
        d->ch_env_q24 = amp_q24;
        d->oh_env_q24 = 0u; /* Closed hat chokes Open hat cleanly */
        d->ch_env = (int32_t)(amp_q24 >> 9);
        d->oh_env = 0;
    }
    if ((active & DRM_BIT_OH) && !(active & DRM_BIT_CH)) {
        d->oh_env_q24 = amp_q24;
        d->oh_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_CP) {
        d->cp_tick = 0u;
        d->cp_slap_q24 = DRM_ENV_MAX_Q24;
        d->cp_env_q24 = amp_q24;
        d->cp_env = (int32_t)(amp_q24 >> 9);
    }
    if (active & DRM_BIT_PC) {
        d->pc_ph = 0u;
        d->pc_mod_ph = 0u;
        d->pc_sweep_q24 = DRM_ENV_MAX_Q24;
        d->pc_env_q24 = amp_q24;
        d->pc_env = (int32_t)(amp_q24 >> 9);
    }
}

void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n, eff_drv;
    const drm_kit_spec_t *k;
    int32_t master_q15, bd_g, sd_g, hat_g, perc_g, drv_gain;
    uint32_t bd_rate, bd_sw_rate, bd_sw_span, tune_q15;
    uint32_t hat_inc[6], hat_g_q14;
    drm_svf_coef_t sd_svf, hat_svf, cp_svf;
    int32_t snap_gain_q10;

    if (!d || d->master_lvl == 0u) return;
    if ((d->bd_env_q24 | d->sd_env_q24 | d->sd_n_env_q24 | d->ch_env_q24 |
         d->oh_env_q24 | d->cp_env_q24 | d->pc_env_q24) == 0u) {
        d->bd_env = d->sd_env = d->sd_n_env = d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
        return; /* 100% free when drums are silent */
    }

    k = &DRM_KITS[d->kit_id % DRM_NUM_KITS];
    master_q15 = (int32_t)(d->master_lvl << 5);
    bd_g   = (int32_t)(d->bd_lvl << 5);
    sd_g   = (int32_t)(d->sd_lvl << 5);
    hat_g  = (int32_t)(d->hat_lvl << 5);
    perc_g = (int32_t)(d->perc_lvl << 5);

    /* Global tune (0..1023 -> 0.707x .. 1.414x in Q15) */
    tune_q15 = 23170u + (((uint32_t)d->tune * 23170u) >> 10);

    eff_drv = (uint32_t)d->drive;
    if (d->live_fx_mask & DRM_FX_CRUSH) eff_drv += 360u;
    if (d->live_fx_mask & DRM_FX_SLAM)  eff_drv += 450u;
    if (eff_drv > 1023u) eff_drv = 1023u;
    drv_gain = 1024 + (int32_t)(eff_drv * 3u);

    /* Kick parameters: T40 = 150ms .. 820ms controlled by bd_decay */
    {
        uint32_t r = (uint32_t)k->bd_rate;
        uint32_t min_r = r > 180u ? (r - 140u) : 110u;
        uint32_t max_r = r + 360u;
        bd_rate = max_r - (((max_r - min_r) * (uint32_t)d->bd_decay) >> 10);
        bd_sw_rate = (uint32_t)k->bd_sweep_rate;
        bd_sw_span = (uint32_t)(((uint64_t)k->bd_sweep_inc * (16384u + ((uint32_t)d->bd_punch << 4))) >> 15);
    }

    /* Cytomic SVFs computed once per block (zero divisions in audio loop) */
    drm_svf_coef(&sd_svf,  k->sd_hp_g, 18500); /* crisp snare wires */
    {
        uint32_t hidx = 224u + (((uint32_t)d->hat_tone * 24u) >> 10);
        if (hidx > 250u) hidx = 250u;
        hat_g_q14 = SKR_TAN_Q14[hidx];
        drm_svf_coef(&hat_svf, (uint16_t)hat_g_q14, 16000);
    }
    drm_svf_coef(&cp_svf,  1550u, 6200); /* ~1.3 kHz resonant clap bandpass */

    /* TR-808 6-oscillator hat frequency matrix scaled by hat_tone */
    {
        uint32_t h_scale_q15 = 24576u + (((uint32_t)d->hat_tone * 16384u) >> 10);
        uint32_t i;
        for (i = 0u; i < 6u; i++) {
            hat_inc[i] = (uint32_t)(((uint64_t)HAT_OSC_BASE[i] * h_scale_q15) >> 15);
        }
    }
    snap_gain_q10 = 600 + ((int32_t)d->sd_snap * 1200 >> 10);

    for (n = 0; n < n_frames; n++) {
        int32_t acc_l = 0, acc_r = 0;
        int32_t noise = (int32_t)(drm_rng(&d->rng) >> 16) - 32768;

        /* ---- 1. Analog 3-Layer Kick (beater click + pitch dive + saturated sub body) */
        if (d->bd_env_q24 > 0u) {
            uint32_t sw = (uint32_t)(((uint64_t)bd_sw_span * (d->bd_sweep_q24 >> 9)) >> 15);
            uint32_t inc = (uint32_t)(((uint64_t)(k->bd_base_inc + sw) * tune_q15) >> 15);
            int32_t sine, click_sig, env15, body;
            d->bd_ph += inc;
            sine = SKR_SINE_Q15[(d->bd_ph >> 24) & 255u];
            if (k->bd_sat > 0u) {
                int32_t driven = sine + ((sine * (int32_t)k->bd_sat) >> 8);
                sine = drm_tanh_q15(driven);
            }
            env15 = (int32_t)(d->bd_env_q24 >> 9);
            click_sig = (int32_t)(d->bd_click_q24 >> 9);
            click_sig = (click_sig * ((noise >> 2) + 24576)) >> 15;
            body = ((sine * env15) >> 15) + click_sig;
            body = (body * bd_g) >> 15;
            if (!(d->live_fx_mask & DRM_FX_NOKICK)) {
                acc_l += body;
                acc_r += body;
            }
            d->bd_sweep_q24 = drm_env_decay(d->bd_sweep_q24, bd_sw_rate);
            d->bd_click_q24 = drm_env_decay(d->bd_click_q24, 30500u); /* ~3.5 ms transient */
            d->bd_env_q24   = drm_env_decay(d->bd_env_q24, bd_rate);
        }

        /* ---- 2. Dual-Shell Snare + Stick Crack + Cytomic SVF Wires */
        if (d->sd_env_q24 > 0u || d->sd_n_env_q24 > 0u) {
            int32_t tone = 0, lp, bp, hp, wires, snr, crack = 0;
            if (d->sd_env_q24 > 0u) {
                uint32_t sw = (uint32_t)(((uint64_t)(k->sd_base_inc >> 1) * (d->sd_sweep_q24 >> 9)) >> 15);
                uint32_t inc1 = (uint32_t)(((uint64_t)(k->sd_base_inc + sw) * tune_q15) >> 15);
                uint32_t inc2 = (inc1 * 9u) >> 3; /* overtone harmonic */
                int32_t sh1, sh2, e15;
                d->sd_ph1 += inc1;
                d->sd_ph2 += inc2;
                sh1 = SKR_SINE_Q15[(d->sd_ph1 >> 24) & 255u];
                sh2 = SKR_SINE_Q15[(d->sd_ph2 >> 24) & 255u];
                e15 = (int32_t)(d->sd_env_q24 >> 9);
                tone = (((sh1 * 3 + sh2) >> 2) * e15) >> 15;
                d->sd_sweep_q24 = drm_env_decay(d->sd_sweep_q24, 4800u);
                d->sd_env_q24   = drm_env_decay(d->sd_env_q24, k->sd_body_rate);
            }
            if (d->sd_crack_q24 > 0u) {
                crack = ((noise >> 1) * (int32_t)(d->sd_crack_q24 >> 9)) >> 15;
                d->sd_crack_q24 = drm_env_decay(d->sd_crack_q24, 24000u); /* ~4.5 ms stick crack */
            }
            drm_svf_step(noise, &sd_svf, &d->sd_svf_ic1, &d->sd_svf_ic2, &lp, &bp, &hp);
            wires = drm_clamp(((hp + (bp >> 1)) * snap_gain_q10) >> 10, -32767, 32767);
            wires = (wires * (int32_t)(d->sd_n_env_q24 >> 9)) >> 15;
            snr = drm_clamp(tone + crack + wires, -32767, 32767);
            snr = (snr * sd_g) >> 15;
            acc_l += snr;
            acc_r += snr;
            if (d->sd_n_env_q24 > 0u) d->sd_n_env_q24 = drm_env_decay(d->sd_n_env_q24, k->sd_noise_rate);
        }

        /* ---- 3 & 4. TR-808 6-Oscillator Metallic Hats + Air through Cytomic HP */
        if (d->ch_env_q24 > 0u || d->oh_env_q24 > 0u) {
            uint32_t env_q24 = d->ch_env_q24 > d->oh_env_q24 ? d->ch_env_q24 : d->oh_env_q24;
            uint32_t xor_m = 0u, i;
            int32_t met, lp, bp, hp, hat;
            for (i = 0u; i < 6u; i++) {
                d->hat_p[i] += hat_inc[i];
                xor_m ^= d->hat_p[i];
            }
            met = ((xor_m >> 31) & 1u) ? 20000 : -20000;
            met = (met * 3 + noise) >> 2;
            drm_svf_step(met, &hat_svf, &d->hat_svf_ic1, &d->hat_svf_ic2, &lp, &bp, &hp);
            hat = (((hp * (int32_t)(env_q24 >> 9)) >> 15) * hat_g) >> 15;
            acc_l += hat;
            acc_r += (hat * 29800) >> 15;
            if (d->ch_env_q24 > 0u) d->ch_env_q24 = drm_env_decay(d->ch_env_q24, k->ch_rate);
            if (d->oh_env_q24 > 0u) d->oh_env_q24 = drm_env_decay(d->oh_env_q24, k->oh_rate);
        }

        /* ---- 5. 4-Slap Handclap + Cytomic Resonant 1.3 kHz Bandpass Tail */
        if (d->cp_env_q24 > 0u) {
            int32_t lp, bp, hp, clap_env, cp;
            if (d->cp_tick == 460u || d->cp_tick == 940u || d->cp_tick == 1450u) {
                d->cp_slap_q24 = DRM_ENV_MAX_Q24;
            }
            d->cp_tick++;
            drm_svf_step(noise, &cp_svf, &d->cp_svf_ic1, &d->cp_svf_ic2, &lp, &bp, &hp);
            bp = drm_clamp((bp * 3) >> 1, -32767, 32767);
            clap_env = (int32_t)((d->cp_slap_q24 > (d->cp_env_q24 >> 1) ? d->cp_slap_q24 : (d->cp_env_q24 >> 1)) >> 9);
            cp = (((bp * clap_env) >> 15) * perc_g) >> 15;
            acc_l += (cp * 27600) >> 15;
            acc_r += cp;
            if (d->cp_slap_q24 > 0u) d->cp_slap_q24 = drm_env_decay(d->cp_slap_q24, 12500u); /* ~8.8 ms slap decay */
            d->cp_env_q24 = drm_env_decay(d->cp_env_q24, k->cp_rate);
        }

        /* ---- 6. Perc / Analog Tom / 808 Cowbell / Industrial FM Clang */
        if (d->pc_env_q24 > 0u) {
            int32_t sig = 0, pc;
            if (k->pc_mode == 0u) {
                /* Analog pitch-dropping Tom */
                uint32_t sw = (uint32_t)(((uint64_t)k->pc_car_inc * (d->pc_sweep_q24 >> 9)) >> 15);
                uint32_t inc = (uint32_t)(((uint64_t)(k->pc_car_inc + sw) * tune_q15) >> 15);
                d->pc_ph += inc;
                sig = SKR_SINE_Q15[(d->pc_ph >> 24) & 255u];
                d->pc_sweep_q24 = drm_env_decay(d->pc_sweep_q24, 2200u);
            } else if (k->pc_mode == 1u) {
                /* Classic dual-square 808 Cowbell (540 + 800 Hz bandpass) */
                int32_t sq1, sq2, lp, bp, hp;
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * tune_q15) >> 15);
                d->pc_mod_ph += (uint32_t)(((uint64_t)k->pc_mod_inc * tune_q15) >> 15);
                sq1 = ((d->pc_ph >> 31) & 1u) ? 16384 : -16384;
                sq2 = ((d->pc_mod_ph >> 31) & 1u) ? 16384 : -16384;
                drm_svf_step((sq1 + sq2) >> 1, &cp_svf, &d->pc_svf_ic1, &d->pc_svf_ic2, &lp, &bp, &hp);
                sig = drm_clamp(bp + (bp >> 1), -32767, 32767);
            } else {
                /* Industrial FM Clang */
                int32_t m;
                d->pc_mod_ph += k->pc_mod_inc;
                d->pc_ph     += (uint32_t)(((uint64_t)k->pc_car_inc * tune_q15) >> 15);
                m = (SKR_SINE_Q15[(d->pc_mod_ph >> 24) & 255u] * (int32_t)(d->pc_env_q24 >> 9)) >> 15;
                sig = SKR_SINE_Q15[((d->pc_ph >> 24) + (uint32_t)(m >> 8)) & 255u];
            }
            pc = (((sig * (int32_t)(d->pc_env_q24 >> 9)) >> 15) * perc_g) >> 15;
            acc_l += pc;
            acc_r += (pc * 26500) >> 15;
            d->pc_env_q24 = drm_env_decay(d->pc_env_q24, k->pc_rate);
        }

        /* ---- Live Performance Drum FX + Warm Drive + Master Mix ---- */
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
