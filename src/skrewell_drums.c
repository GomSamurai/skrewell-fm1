/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic 6-Voice Fixed-Point Drum Kit. */
#include "skrewell_drums.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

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

/* Soft polynomial clipper in Q15 (-32767..32767) */
static inline int32_t drm_sat_q15(int32_t x)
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
    uint32_t bd_base_inc;
    uint32_t bd_sweep_inc;
    uint32_t sd_base_inc;
    uint32_t pc_car_inc;
    uint32_t pc_mod_inc;
    uint16_t bd_dec, sd_dec, ch_dec, oh_dec, cp_dec, pc_dec;
} drm_kit_spec_t;

/* Phase increment constants = round(freq * 2^32 / 44100) */
static const drm_kit_spec_t DRM_KITS[DRM_NUM_KITS] = {
    /* 0: TECHNO — tight punchy 52Hz kick, crisp 185Hz snare, fast hats */
    { 5064748u, 32000000u, 18018815u, 14608900u, 35061360u, 32640u, 32510u, 32000u, 32690u, 32520u, 32540u },
    /* 1: 808 SUB — deep 44Hz sub boom, warm snare, metallic 808 hats */
    { 4285556u, 22000000u, 16557800u, 11687120u, 22205528u, 32710u, 32560u, 32120u, 32715u, 32550u, 32610u },
    /* 2: INDUS — slammed mid-kick, harsh clang snare & anvil FM perc */
    { 6038738u, 44000000u, 23374140u, 19478533u, 52592040u, 32600u, 32460u, 31900u, 32660u, 32490u, 32480u },
    /* 3: GLITCH — laser zaps & tight micro-clicks */
    { 4675152u, 62000000u, 27270000u, 29217800u, 81809840u, 32480u, 32340u, 31680u, 32590u, 32410u, 32360u },
    /* 4: 909 CLUB — punchy 58Hz house/techno thump, crisp 210Hz snap snare, bright hats */
    { 5649142u, 40000000u, 20453800u, 16557800u, 42100000u, 32665u, 32535u, 32080u, 32700u, 32540u, 32580u },
    /* 5: ACID DUB — deep sub kick, dub rim/tom perc & splashy open hats */
    { 4480354u, 28000000u, 15583800u, 12661100u, 29800000u, 32700u, 32550u, 31980u, 32722u, 32580u, 32630u },
};

void skr_drums_reset(skr_drums_t *d)
{
    d->bd_ph = d->sd_ph = d->hat_p1 = d->hat_p2 = d->hat_p3 = 0u;
    d->pc_ph = d->pc_mod_ph = d->cp_tick = 0u;
    d->bd_env = d->bd_click = d->sd_env = d->sd_n_env = 0;
    d->ch_env = d->oh_env = d->cp_env = d->pc_env = 0;
    d->sd_hp_prev = d->sd_hp_y = d->hat_hp_prev = d->hat_hp_y = 0;
    d->cp_bp_lp = d->cp_hp_prev = d->cp_bp_hp = 0;
    d->hp_prev_l = d->hp_prev_r = d->hp_y_l = d->hp_y_r = 0;
    d->crush_hold_l = d->crush_hold_r = 0;
    d->crush_cnt = 0u;
    d->ratchet_acc = 0u;
    d->bd_sweep_q15 = d->sd_sweep_q15 = 0u;
}

void skr_drums_init(skr_drums_t *d, uint32_t seed)
{
    memset(d, 0, sizeof(*d));
    d->rng = seed ? seed : 0xB00B5723u;
    d->kit_id = DRM_KIT_TECHNO;
    d->to_fx = 1u;
    d->bd_punch = 560u;
    d->bd_decay = 520u;
    d->sd_snap = 580u;
    d->hat_tone = 540u;
    d->bd_lvl = 940u;
    d->sd_lvl = 900u;
    d->hat_lvl = 820u;
    d->perc_lvl = 880u;
    d->drive = 220u;
    d->sidechain = 0u;
    d->master_lvl = 880u;
    skr_drums_reset(d);
}

void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent)
{
    const drm_kit_spec_t *k = &DRM_KITS[d->kit_id % DRM_NUM_KITS];
    int32_t amp = accent ? 32767 : 25200;
    uint8_t active = (uint8_t)(mask & ~d->mute_mask);

    if (active & DRM_BIT_BD) {
        d->bd_ph = 0u;
        d->bd_inc = k->bd_base_inc;
        d->bd_sweep_q15 = 18000u + (((uint32_t)d->bd_punch * 14700u) >> 10);
        d->bd_env = amp;
        d->bd_click = accent ? 28000 : 20000;
    }
    if (active & DRM_BIT_SD) {
        d->sd_ph = 0u;
        d->sd_inc = k->sd_base_inc;
        d->sd_sweep_q15 = 16000u;
        d->sd_env = (amp * 3) >> 2;
        d->sd_n_env = amp;
    }
    if (active & DRM_BIT_CH) {
        d->ch_env = amp;
        d->oh_env = 0; /* Closed hat chokes Open hat cleanly */
    }
    if ((active & DRM_BIT_OH) && !(active & DRM_BIT_CH)) {
        d->oh_env = amp;
    }
    if (active & DRM_BIT_CP) {
        d->cp_tick = 0u;
        d->cp_env = amp;
    }
    if (active & DRM_BIT_PC) {
        d->pc_ph = 0u;
        d->pc_mod_ph = 0u;
        d->pc_inc = k->pc_car_inc;
        d->pc_mod_inc = k->pc_mod_inc;
        d->pc_env = amp;
    }
}

void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n, eff_drv;
    const drm_kit_spec_t *k;
    int32_t master_q15, bd_g, sd_g, hat_g, perc_g, drv_gain, dyn_bd_dec;
    uint32_t hat_inc1, hat_inc2, hat_inc3;

    if (!d || d->master_lvl == 0u) return;
    if ((d->bd_env | d->sd_env | d->sd_n_env | d->ch_env | d->oh_env | d->cp_env | d->pc_env) == 0) {
        return; /* 100% free when drums are silent */
    }

    k = &DRM_KITS[d->kit_id % DRM_NUM_KITS];
    master_q15 = (int32_t)(d->master_lvl << 5);
    bd_g  = (int32_t)(d->bd_lvl << 5);
    sd_g  = (int32_t)(d->sd_lvl << 5);
    hat_g = (int32_t)(d->hat_lvl << 5);
    perc_g = (int32_t)(d->perc_lvl << 5);
    eff_drv = (uint32_t)d->drive;
    if (d->live_fx_mask & DRM_FX_CRUSH) eff_drv += 400u;
    if (d->live_fx_mask & DRM_FX_SLAM)  eff_drv += 450u;
    if (eff_drv > 1023u) eff_drv = 1023u;
    drv_gain = 1024 + (int32_t)(eff_drv * 3u);
    dyn_bd_dec = drm_clamp((int32_t)k->bd_dec - 120 + ((int32_t)d->bd_decay >> 2), 32200, 32752);

    hat_inc1 = 198000000u + (((uint32_t)d->hat_tone) << 17);
    hat_inc2 = 294000000u + (((uint32_t)d->hat_tone) << 18);
    hat_inc3 = 431000000u + (((uint32_t)d->hat_tone) << 18);

    for (n = 0; n < n_frames; n++) {
        int32_t acc_l = 0, acc_r = 0;
        int32_t noise = (int32_t)(drm_rng(&d->rng) >> 16) - 32768;

        /* 1. Kick (exponential pitch sweep sine + click transient) */
        if (d->bd_env > 16) {
            uint32_t sw_inc = k->bd_base_inc +
                (uint32_t)(((uint64_t)k->bd_sweep_inc * d->bd_sweep_q15) >> 15);
            int32_t s, body;
            d->bd_ph += sw_inc;
            d->bd_sweep_q15 = (d->bd_sweep_q15 * 32120u) >> 15;
            s = SKR_SINE_Q15[(d->bd_ph >> 24) & 255u];
            body = ((s * d->bd_env) >> 15) + d->bd_click;
            body = (body * bd_g) >> 15;
            if (!(d->live_fx_mask & DRM_FX_NOKICK)) {
                acc_l += body;
                acc_r += body;
            }
            d->bd_click = (d->bd_click * 24000) >> 15;
            d->bd_env = (d->bd_env * dyn_bd_dec) >> 15;
        } else {
            d->bd_env = 0;
            d->bd_click = 0;
        }

        /* 2. Snare (pitch-drop body tone + high-passed noise) */
        if (d->sd_env > 16 || d->sd_n_env > 16) {
            int32_t tone = 0, hp_n, snr;
            if (d->sd_env > 16) {
                uint32_t sd_sw = k->sd_base_inc +
                    (uint32_t)(((uint64_t)(k->sd_base_inc >> 1) * d->sd_sweep_q15) >> 15);
                d->sd_ph += sd_sw;
                d->sd_sweep_q15 = (d->sd_sweep_q15 * 31200u) >> 15;
                tone = (SKR_SINE_Q15[(d->sd_ph >> 24) & 255u] * d->sd_env) >> 15;
                d->sd_env = (d->sd_env * (int32_t)k->sd_dec) >> 15;
            } else {
                d->sd_env = 0;
            }
            hp_n = noise - d->sd_hp_prev + ((d->sd_hp_y * 28000) >> 15);
            d->sd_hp_prev = noise;
            d->sd_hp_y = drm_clamp(hp_n, -32767, 32767);
            snr = tone + (((d->sd_hp_y * ((int32_t)d->sd_snap << 4)) >> 14) * d->sd_n_env >> 15);
            snr = (snr * sd_g) >> 15;
            acc_l += snr;
            acc_r += snr;
            d->sd_n_env = (d->sd_n_env * (int32_t)k->sd_dec) >> 15;
        } else {
            d->sd_env = d->sd_n_env = 0;
        }

        /* 3 & 4. Metallic Hats (CH & OH sharing XOR triad) */
        if (d->ch_env > 16 || d->oh_env > 16) {
            int32_t env_h = d->ch_env > d->oh_env ? d->ch_env : d->oh_env;
            int32_t met, hp_h, hat;
            d->hat_p1 += hat_inc1;
            d->hat_p2 += hat_inc2;
            d->hat_p3 += hat_inc3;
            met = (int32_t)((((d->hat_p1 ^ d->hat_p2 ^ d->hat_p3) >> 31) & 1u) ? 16384 : -16384);
            met = (met + (noise >> 1)) >> 1;
            hp_h = met - d->hat_hp_prev + ((d->hat_hp_y * 24500) >> 15);
            d->hat_hp_prev = met;
            d->hat_hp_y = drm_clamp(hp_h, -32767, 32767);
            hat = (((d->hat_hp_y * env_h) >> 15) * hat_g) >> 15;
            /* Slight stereo shimmer offset for width */
            acc_l += hat;
            acc_r += (hat * 29500) >> 15;
            if (d->ch_env > 16) d->ch_env = (d->ch_env * (int32_t)k->ch_dec) >> 15;
            else d->ch_env = 0;
            if (d->oh_env > 16) d->oh_env = (d->oh_env * (int32_t)k->oh_dec) >> 15;
            else d->oh_env = 0;
        } else {
            d->ch_env = d->oh_env = 0;
        }

        /* 5. Clap (3 micro-bursts in first ~28 ms + genuine ~1.3kHz bandpass noise tail) */
        if (d->cp_env > 16) {
            int32_t burst = d->cp_env;
            int32_t hp_c, bp;
            if (d->cp_tick < 90u ||
                (d->cp_tick >= 440u && d->cp_tick < 530u) ||
                (d->cp_tick >= 880u && d->cp_tick < 970u)) {
                burst = 29000;
            }
            d->cp_tick++;
            d->cp_bp_lp += ((noise - d->cp_bp_lp) * 9500) >> 15;
            hp_c = d->cp_bp_lp - d->cp_hp_prev + ((d->cp_bp_hp * 28500) >> 15);
            d->cp_hp_prev = d->cp_bp_lp;
            d->cp_bp_hp = drm_clamp(hp_c, -32767, 32767);
            bp = drm_clamp((d->cp_bp_hp * 3) >> 1, -32767, 32767);
            bp = ((bp * burst) >> 15);
            bp = (bp * perc_g) >> 15;
            acc_l += (bp * 27000) >> 15;
            acc_r += bp;
            d->cp_env = (d->cp_env * (int32_t)k->cp_dec) >> 15;
        } else {
            d->cp_env = 0;
        }

        /* 6. FM Perc / Tom */
        if (d->pc_env > 16) {
            int32_t mod, car;
            d->pc_mod_ph += k->pc_mod_inc;
            d->pc_ph += k->pc_car_inc;
            mod = (SKR_SINE_Q15[(d->pc_mod_ph >> 24) & 255u] * d->pc_env) >> 15;
            car = SKR_SINE_Q15[((d->pc_ph >> 24) + (uint32_t)(mod >> 8)) & 255u];
            car = (((car * d->pc_env) >> 15) * perc_g) >> 15;
            acc_l += car;
            acc_r += (car * 26000) >> 15;
            d->pc_env = (d->pc_env * (int32_t)k->pc_dec) >> 15;
        } else {
            d->pc_env = 0;
        }

        /* Live Performance Drum FX + Bus Drive + Master Mix into out_lr */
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
            acc_l = drm_sat_q15((acc_l * drv_gain) >> 10);
            acc_r = drm_sat_q15((acc_r * drv_gain) >> 10);
        }
        acc_l = (drm_clamp(acc_l, -32767, 32767) * master_q15) >> 15;
        acc_r = (drm_clamp(acc_r, -32767, 32767) * master_q15) >> 15;
        out_lr[2u * n]      = drm_clamp(out_lr[2u * n] + acc_l, -32767, 32767);
        out_lr[2u * n + 1u] = drm_clamp(out_lr[2u * n + 1u] + acc_r, -32767, 32767);
    }
}

