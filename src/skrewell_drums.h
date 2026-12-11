/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Pro Algorithmic 6-Voice Fixed-Point Drum Machine (0 bytes .pool).
 * Q24 exponential envelopes, Cytomic TPT ZDF SVF noise shaping, 6-osc TR-808 hat matrix,
 * 4-slap handclap, 3-layer analog kick. Strict JieLi pi32v2 integer compliance. */
#pragma once
#include <stdint.h>

#define DRM_NUM_VOICES 6u
#define DRM_NUM_KITS   6u

enum {
    DRM_BIT_BD  = (1u << 0), /* Kick */
    DRM_BIT_SD  = (1u << 1), /* Snare */
    DRM_BIT_CH  = (1u << 2), /* Closed Hat (chokes OH) */
    DRM_BIT_OH  = (1u << 3), /* Open Hat */
    DRM_BIT_CP  = (1u << 4), /* Handclap (4-slap burst + resonant BP tail) */
    DRM_BIT_PC  = (1u << 5), /* Tom / Cowbell / FM Clang */
    DRM_BIT_ACC = (1u << 6)  /* Accent (+30% punch) */
};

enum {
    DRM_KIT_TECHNO = 0, /* 909 Club */
    DRM_KIT_808    = 1, /* 808 Sub */
    DRM_KIT_INDUS  = 2, /* Techno */
    DRM_KIT_GLITCH = 3, /* Indus */
    DRM_KIT_909    = 4, /* Break */
    DRM_KIT_ACID   = 5  /* Acid Dub */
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
    uint16_t sd_snap;      /* Snare noise / wire snap (0..1023) */
    uint16_t hat_tone;     /* Metallic hat brightness & tuning (0..1023) */
    uint16_t tune;         /* Global kit tuning (0..1023, 512 = 0 st) */
    uint16_t bd_lvl;       /* 0..1023 */
    uint16_t sd_lvl;       /* 0..1023 */
    uint16_t hat_lvl;      /* CH + OH level (0..1023) */
    uint16_t perc_lvl;     /* Independent CP + PC level (0..1023) */
    uint16_t drive;        /* Soft saturation on drum bus (0..1023) */
    uint16_t sidechain;    /* Kick ducking depth on Skrewell/Synths (0..1023) */
    uint16_t master_lvl;   /* Drum bus master (0..1023, default 880) */

    /* Public Q15 telemetry envelopes (0..32767) for meters & sidechain */
    int32_t  bd_env, sd_env, sd_n_env, ch_env, oh_env, cp_env, pc_env;

    /* Internal Q24 envelopes & synthesis states (pure 32-bit integer) */
    uint32_t rng;
    uint32_t bd_ph, bd_sweep_q24, bd_env_q24, bd_click_q24;
    uint32_t sd_ph1, sd_ph2, sd_sweep_q24, sd_env_q24, sd_n_env_q24, sd_crack_q24;
    int32_t  sd_svf_ic1, sd_svf_ic2;

    uint32_t hat_p[6];
    uint32_t ch_env_q24, oh_env_q24;
    int32_t  hat_svf_ic1, hat_svf_ic2;

    uint32_t cp_tick, cp_env_q24, cp_slap_q24;
    int32_t  cp_svf_ic1, cp_svf_ic2;

    uint32_t pc_ph, pc_mod_ph, pc_sweep_q24, pc_env_q24;
    int32_t  pc_svf_ic1, pc_svf_ic2;

    int32_t  hp_prev_l, hp_prev_r, hp_y_l, hp_y_r;
    int32_t  crush_hold_l, crush_hold_r;
} skr_drums_t;

void skr_drums_init(skr_drums_t *d, uint32_t seed);
void skr_drums_reset(skr_drums_t *d);
void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent);
void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames);
