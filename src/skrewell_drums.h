/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic 6-Voice Fixed-Point Drum Kit (0 bytes .pool).
 * Strict JieLi pi32v2 compliance: pure integer Q15, zero float/double, zero 64-bit div. */
#pragma once
#include <stdint.h>

#define DRM_NUM_VOICES 6u
#define DRM_NUM_KITS   6u

enum {
    DRM_BIT_BD  = (1u << 0), /* Kick */
    DRM_BIT_SD  = (1u << 1), /* Snare */
    DRM_BIT_CH  = (1u << 2), /* Closed Hat (chokes OH) */
    DRM_BIT_OH  = (1u << 3), /* Open Hat */
    DRM_BIT_CP  = (1u << 4), /* Clap (triple burst + tail) */
    DRM_BIT_PC  = (1u << 5), /* FM Perc / Tom */
    DRM_BIT_ACC = (1u << 6)  /* Accent (+30% punch) */
};

enum {
    DRM_KIT_TECHNO = 0,
    DRM_KIT_808    = 1,
    DRM_KIT_INDUS  = 2,
    DRM_KIT_GLITCH = 3,
    DRM_KIT_909    = 4,
    DRM_KIT_ACID   = 5
};

enum {
    DRM_FX_FILL    = (1u << 0), /* 1/32 Fill Roll */
    DRM_FX_RATCHET = (1u << 1), /* 1/32 Retrigger on ratchet_lane */
    DRM_FX_CRUSH   = (1u << 2), /* Live Drum Bitcrush + Grit */
    DRM_FX_NOKICK  = (1u << 3), /* Momentary Kick Kill + HP Sweep */
    DRM_FX_SLAM    = (1u << 4)  /* Accent Slam + Drive + Sidechain Pump */
};

typedef struct {
    /* Editable Drum Kit Parameters (0..1023 unless noted) */
    uint8_t  kit_id;       /* DRM_KIT_* */
    uint8_t  mute_mask;    /* 6 bits (BD..PC) */
    uint8_t  to_fx;        /* 1 = route drums before FX chain, 0 = clean post-FX */
    uint8_t  live_fx_mask; /* DRM_FX_* live momentary effects */
    uint8_t  ratchet_lane; /* 0..5 selected voice for DRM_FX_RATCHET */
    uint8_t  crush_cnt;    /* decimation counter */
    uint32_t ratchet_acc;  /* sample accumulator for live ratchet */
    uint16_t bd_punch;     /* Kick pitch sweep / click (0..1023) */
    uint16_t bd_decay;     /* Kick body decay / sub length (0..1023) */
    uint16_t sd_snap;      /* Snare noise / snap (0..1023) */
    uint16_t hat_tone;     /* Metallic hat brightness & decay (0..1023) */
    uint16_t bd_lvl;       /* 0..1023 */
    uint16_t sd_lvl;       /* 0..1023 */
    uint16_t hat_lvl;      /* CH + OH level (0..1023) */
    uint16_t perc_lvl;     /* Independent CP + PC level (0..1023) */
    uint16_t drive;        /* Soft saturation on drum bus (0..1023) */
    uint16_t sidechain;    /* Kick ducking depth on Skrewell/Synths (0..1023) */
    uint16_t master_lvl;   /* Drum bus master (0..1023, default 720) */

    /* Audio synthesis state (pure integer) */
    uint32_t rng;
    uint32_t bd_ph, bd_inc, bd_sweep_q15;
    int32_t  bd_env, bd_click;

    uint32_t sd_ph, sd_inc, sd_sweep_q15;
    int32_t  sd_env, sd_n_env, sd_hp_prev, sd_hp_y;

    uint32_t hat_p1, hat_p2, hat_p3;
    int32_t  ch_env, oh_env, hat_hp_prev, hat_hp_y;

    uint32_t cp_tick;
    int32_t  cp_env, cp_bp_lp, cp_hp_prev, cp_bp_hp;

    uint32_t pc_ph, pc_mod_ph, pc_inc, pc_mod_inc;
    int32_t  pc_env;
    int32_t  hp_prev_l, hp_prev_r, hp_y_l, hp_y_r;
    int32_t  crush_hold_l, crush_hold_r;
} skr_drums_t;

void skr_drums_init(skr_drums_t *d, uint32_t seed);
void skr_drums_reset(skr_drums_t *d);
void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent);
void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames);

