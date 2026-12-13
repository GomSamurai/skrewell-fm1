/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Pro Algorithmic 12-Kit Fixed-Point Drum Machine (0 bytes .pool).
 * 6 distinct kick architectures, 6 snare modes, 4 hat networks, 4 clap modes, 6 perc modes,
 * Q24 exponential envelopes, Cytomic TPT ZDF SVF shaping, P-Lock micro-pitch & velocity,
 * and independent per-voice Tune/Decay/Tone/Level. Strict JieLi pi32v2 integer compliance. */
#pragma once
#include <stdint.h>

#define DRM_NUM_VOICES 6u
#define DRM_NUM_KITS   12u

enum {
    DRM_BIT_BD  = (1u << 0), /* Kick */
    DRM_BIT_SD  = (1u << 1), /* Snare / Rim */
    DRM_BIT_CH  = (1u << 2), /* Closed Hat (chokes OH) */
    DRM_BIT_OH  = (1u << 3), /* Open Hat / Ride */
    DRM_BIT_CP  = (1u << 4), /* Handclap / Snap */
    DRM_BIT_PC  = (1u << 5), /* Tom / Cowbell / Anvil / Zap / Wood / Ping */
    DRM_BIT_ACC = (1u << 6)  /* Accent (+30% punch) */
};

enum {
    DRM_KIT_MINIMAL = 0,  /* MINIML: Minimal / Microhouse */
    DRM_KIT_DRKTCH  = 1,  /* DRKTCH: Dark Warehouse Techno */
    DRM_KIT_909CLB  = 2,  /* 909CLB: Classic 909 Club */
    DRM_KIT_808SUB  = 3,  /* 808SUB: Classic Deep 808 */
    DRM_KIT_DNBBRK  = 4,  /* DNBBRK: Drum & Bass / Neuro Break */
    DRM_KIT_INDUS   = 5,  /* INDUS: Industrial / EBM Smash */
    DRM_KIT_DUBTCH  = 6,  /* DUBTCH: Dub Techno / Chord Perc */
    DRM_KIT_IDMGLC  = 7,  /* IDMGLC: IDM / Glitch / Micro-Zap */
    DRM_KIT_AMBNT   = 8,  /* AMBNT: Ambient / Soft Brush & Sub */
    DRM_KIT_ACIDHR  = 9,  /* ACIDHR: Acid / Hard Tek */
    DRM_KIT_ELCTRO  = 10, /* ELCTRO: Electro / Kraftwerk FM */
    DRM_KIT_LOFIDB  = 11  /* LOFIDB: Lo-Fi / Dusty Vinyl Dub */
};

enum {
    DRM_FX_FILL    = (1u << 0), /* 1/32 Fill Roll */
    DRM_FX_RATCHET = (1u << 1), /* 1/32 Retrigger on ratchet_lane */
    DRM_FX_CRUSH   = (1u << 2), /* Live Drum Bitcrush + Grit */
    DRM_FX_NOKICK  = (1u << 3), /* Momentary Kick Kill + HP Sweep */
    DRM_FX_SLAM    = (1u << 4)  /* Accent Slam + Drive + Sidechain Pump */
};

typedef struct {
    /* Editable Drum Kit & Per-Voice Parameters (0..1023 unless noted) */
    uint8_t  kit_id;       /* DRM_KIT_* (0..11) */
    uint8_t  mute_mask;    /* 6 bits (BD..PC) */
    uint8_t  to_fx;        /* 1 = route drums before FX chain, 0 = clean post-FX */
    uint8_t  live_fx_mask; /* DRM_FX_* live momentary effects */
    uint8_t  ratchet_lane; /* 0..5 selected voice for DRM_FX_RATCHET */
    uint8_t  crush_cnt;    /* decimation counter */
    uint8_t  oh_choke;     /* 1 = open hat is being choked by the closed hat (short fade, no click) */
    uint32_t ratchet_acc;  /* sample accumulator for live ratchet */

    /* Independent Per-Voice Sound Shaping (0=BD, 1=SD, 2=CH, 3=OH, 4=CP, 5=PC) */
    uint16_t v_tune[DRM_NUM_VOICES];  /* 0..1023 (512 = 0 st, 0.5x..2.0x) */
    uint16_t v_decay[DRM_NUM_VOICES]; /* 0..1023 (512 = nominal kit decay) */
    uint16_t v_tone[DRM_NUM_VOICES];  /* 0..1023 (punch/wire/cutoff/width/FM) */
    uint16_t v_lvl[DRM_NUM_VOICES];   /* 0..1023 per-voice mix level */
    int8_t   step_pitch[DRM_NUM_VOICES]; /* Per-step P-Lock semitone offset (-12..+12) */

    /* Global Drum Bus */
    uint16_t tune;         /* Global kit tuning (0..1023, 512 = 0 st) */
    uint16_t drive;        /* Soft saturation on drum bus (0..1023) */
    uint16_t sidechain;    /* Kick ducking depth on Skrewell/Synths (0..1023) */
    uint16_t master_lvl;   /* Drum bus master (0..1023, default 880) */

    /* Public Q15 telemetry envelopes (0..32767) for meters & sidechain */
    int32_t  bd_env, sd_env, sd_n_env, ch_env, oh_env, cp_env, pc_env;

    /* Internal Q24 envelopes & synthesis states (pure 32-bit integer) */
    uint32_t rng;
    int32_t  noise_prev, noise_lp;
    uint32_t bd_ph, bd_click_ph, bd_sweep_q24, bd_sub_sw_q24, bd_env_q24, bd_click_q24;
    uint32_t sd_ph1, sd_ph2, sd_sweep_q24, sd_env_q24, sd_n_env_q24, sd_crack_q24;
    int32_t  sd_svf_ic1, sd_svf_ic2;

    uint32_t hat_p[6];
    uint32_t ch_env_q24, oh_env_q24;
    int32_t  hat_svf_ic1, hat_svf_ic2;

    uint32_t cp_tick, cp_ph, cp_env_q24, cp_slap_q24;
    int32_t  cp_svf_ic1, cp_svf_ic2;

    uint32_t pc_ph, pc_mod_ph, pc_sweep_q24, pc_env_q24;
    int32_t  pc_svf_ic1, pc_svf_ic2;

    int32_t  hp_prev_l, hp_prev_r, hp_y_l, hp_y_r;
    int32_t  dc_xl, dc_yl, dc_xr, dc_yr;
    int32_t  crush_hold_l, crush_hold_r;
} skr_drums_t;

void skr_drums_init(skr_drums_t *d, uint32_t seed);
void skr_drums_reset(skr_drums_t *d);
void skr_drums_silence(skr_drums_t *d);
void skr_drums_load_kit(skr_drums_t *d, uint8_t kit_id);
/* Kick fundamental of a kit in whole Hz: lets the UI prove that the kit actually changed (a banner with a
 * number cannot be mistaken for "sounds the same"). */
uint16_t skr_drums_kit_hz(uint8_t kit_id);
void skr_drums_trigger_plock(skr_drums_t *d, uint8_t mask, uint8_t vel_level, int8_t pitch_ofs);
void skr_drums_trigger(skr_drums_t *d, uint8_t mask, uint8_t accent);
void skr_drums_rand_voice(skr_drums_t *d, uint8_t lane);
void skr_drums_rand_kit(skr_drums_t *d);
void skr_drums_render(skr_drums_t *d, int32_t *out_lr, uint32_t n_frames);
