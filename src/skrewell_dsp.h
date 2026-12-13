/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: clean-room fixed-point chaotic feedback bank DSP engine.
 * Designed for JieLi AC791N (pi32v2, no FPU, no 64-bit div) and Dinghy host/browser. */
#pragma once
#include <stdint.h>

#ifndef SKR_NV
#define SKR_NV 4u                   /* 4 stereo voices = 8 coupled levers */
#endif
#define SKR_NLEV (SKR_NV * 2u)
#define SKR_LIVE_VOICES 3u  /* voices actually computed and drawn: the format keeps 4 for compatibility */      /* even levers -> L, odd levers -> R */

#ifndef SKR_DELAY_LEN
#define SKR_DELAY_LEN 8192u         /* ~185.7 ms max at 44.1 kHz (128 KiB .pool) */
#endif
#define SKR_DELAY_MASK (SKR_DELAY_LEN - 1u)

#define SKR_CTRL_N 32u              /* control/smoothing sub-block size */
#define SKR_NUM_BARS 8u             /* 8 bar functions per voice */
#define SKR_NUM_PRESETS 32u
#define SKR_SCOPE_PTS 32u           /* 32 smooth anti-aliased XY attractor points */
/* the 32 scope points are sampled every 8 frames: one full revolution per ring = 256 frames = 172.3 Hz,
 * which is why the shape presets run their phasor at exactly 1 << 24 per sample */
#define SKR_SHAPE_INC (1u << 24)

enum {
    SKR_TOPO_LOOP = 0,              /* pulse + HP->LP SVF inside feedback loop */
    SKR_TOPO_PRE  = 1,              /* pulse + multimode SVF before summer */
    SKR_TOPO_BARE = 2,              /* parabolic osc, pure feedback combs */
    SKR_TOPO_FOLD = 3,              /* West-Coast wavefolder inside feedback loop */
    SKR_TOPO_SHAPE = 4              /* visual engine: the voice traces a closed figure in L/R */
};

enum {
    SKR_BAR_PITCH = 0,              /* oscillator frequency */
    SKR_BAR_FM    = 1,              /* FM source voice selector */
    SKR_BAR_AMP   = 2,              /* oscillator amplitude inside loop */
    SKR_BAR_AM    = 3,              /* AM source voice selector */
    SKR_BAR_CUT   = 4,              /* pre cutoff / loop HP corner */
    SKR_BAR_TYP   = 5,              /* pre LP-BP-HP morph / loop LP corner */
    SKR_BAR_TIME  = 6,              /* tuned delay / comb time */
    SKR_BAR_FBK   = 7               /* loop feedback gain */
};

typedef struct {
    uint16_t a1, a2, a3, k_q14;     /* Q15 coefficients, k in Q14 */
} skr_svf_coef_t;

typedef struct {
    int32_t ic1, ic2;               /* Q14 integrator states */
    int32_t lp, bp, hp;             /* Q14 outputs */
} skr_svf_t;

typedef struct {
    int32_t env;                    /* Q14 peak envelope */
    int32_t sm;                     /* Q14 smoothed denominator */
    int32_t inv_q15;                /* reciprocal (16384 << 15) / sm, updated 1:16 */
} skr_norm_t;

typedef struct {
    uint16_t bars[SKR_NUM_BARS][SKR_NV]; /* 0..1023 */
    uint16_t macro_pitch;           /* 0..1023 (512 = identity) */
    uint16_t macro_cutoff;          /* 0..1023 (512 = identity) */
    uint16_t macro_delay;           /* 0..1023 (512 = identity) */
    uint16_t flow;                  /* 0..1023 (chaos macro) */
    uint8_t topology;               /* SKR_TOPO_LOOP / PRE / BARE */
    int8_t transpose_st;            /* -24..+24 semitones */
    uint16_t master_q15;            /* 0..32767 */
} skr_patch_t;

typedef struct {
    skr_patch_t patch;

    /* Live control-rate modulation offsets (written by skrewell_mod, read-only here) */
    int16_t mod_pitch;              /* -512..+512 */
    int16_t mod_cutoff;             /* -512..+512 */
    int16_t mod_delay;              /* -512..+512 */
    int16_t mod_flow;               /* -512..+1023 */
    int8_t  mod_transpose;          /* extra semitones from arp/seq */
    uint16_t mod_amp_q15;           /* VCA envelope multiplier (32767 = open) */

    /* Morph state toward random target bank */
    uint8_t morph_active;
    uint16_t morph_speed;           /* 1..1023 */
    uint8_t morph_mode;             /* 0=OFF 1=SMOOTH 2=STEP 3=RND (set from the app) */
    uint8_t morph_step;             /* 1 on a sequencer step; consumed by the STEP/RND modes */
    uint16_t morph_target[SKR_NUM_BARS][SKR_NV];
    uint32_t morph_q16[SKR_NUM_BARS][SKR_NV];

    /* Smoothed per-voice running values (Q12 / Q14 / Q8) */
    uint32_t base_inc[SKR_NV];
    uint32_t del_smp_q8[SKR_NV];
    int32_t amp_q14[SKR_NV];
    int32_t fbk_q14[SKR_NV];
    int32_t typ_q12[SKR_NV];        /* 0..8192 (0=LP, 4096=BP, 8192=HP) */
    int32_t fm_pos_q12[SKR_NV];     /* 0..(SKR_NV-1)*4096 */
    int32_t am_pos_q12[SKR_NV];
    uint16_t cut_g_q14[SKR_NV];
    uint16_t lp_g_q14[SKR_NV];

    skr_svf_coef_t cut_c[SKR_NV];
    skr_svf_coef_t lp_c[SKR_NV];

    /* Global Flow-derived control state */
    int32_t fm_log_q12;             /* 0..16384 (1x .. 16x) */
    int32_t am_depth_q12;           /* 0..20480 (0 .. 5x) */
    int32_t filt_k_q14;             /* damping 2*(1-res) */
    int32_t nrm_floor_q14;          /* 16384 .. 491 */
    uint16_t rel_coef_q15;
    uint16_t sm_coef_q15;

    /* Per-lever audio state */
    uint32_t phase[SKR_NLEV];
    int32_t y[SKR_NLEV];            /* Q14 output */
    int32_t y_prev[SKR_NLEV];       /* Q14 previous-sample output */
    skr_svf_t svf_a[SKR_NLEV];
    skr_svf_t svf_b[SKR_NLEV];
    skr_norm_t norm[SKR_NLEV];
    uint16_t del_w[SKR_NLEV];
    int16_t (*delay_buf)[SKR_DELAY_LEN]; /* external buffer (in .pool on FM-1) */

    /* Output DC blockers (Q14 state) */
    int32_t dcx_l, dcy_l, dcx_r, dcy_r;

    /* RNG for randomize & morph */
    uint32_t rng;

    /* Live voice mute mask (bits 0..3), comb freeze, stereo width & display anti-alias LP */
    uint8_t voice_mute_mask;
    uint8_t comb_freeze;            /* 1 = freeze internal comb delay buffers */
    uint16_t stereo_width;          /* 0=mono, 512=normal, 1023=extra wide */
    int32_t scope_lp_x[SKR_NV];
    int32_t scope_lp_y[SKR_NV];

    /* Dense XY attractor telemetry & voice levels for 240x240 TFT */
    volatile int16_t scope_x[SKR_NV];
    volatile int16_t scope_y[SKR_NV];
    volatile int16_t scope_ring_x[SKR_SCOPE_PTS][SKR_NV];
    volatile int16_t scope_ring_y[SKR_SCOPE_PTS][SKR_NV];
    volatile uint8_t scope_idx;
    volatile uint16_t voice_lvl[SKR_NV];
    uint32_t inc_hold[SKR_NLEV];    /* FM increment reused across two samples (phase still advances every sample) */
    int32_t vca_prev;               /* last VCA gain: the envelope arrives once per block, this declicks it */
    uint32_t ctrl_rem;
} skr_engine_t;

void skr_init(skr_engine_t *e, int16_t (*delay_buf)[SKR_DELAY_LEN], uint32_t seed);
void skr_reset_audio(skr_engine_t *e);
void skr_load_preset(skr_engine_t *e, uint32_t idx);
const char *skr_preset_name(uint32_t idx);
void skr_randomize(skr_engine_t *e, int func_only);
void skr_morph_trigger(skr_engine_t *e);
void skr_render(skr_engine_t *e, int32_t *out_lr, uint32_t n_frames);
