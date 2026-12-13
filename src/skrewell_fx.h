/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Live Performance & Spatial FX Chain (100% fixed-point integers).
 * Total external .pool: 64K (stut) + 64K (delay) + 20K (reverb) + 2K (chorus) = 150 KiB. */
#pragma once
#include <stdint.h>

#define SKR_FX_STUT_LEN 16384u
#define SKR_FX_STUT_MASK (SKR_FX_STUT_LEN - 1u)
#define SKR_FX_DEL_LEN 16384u
#define SKR_FX_DEL_MASK (SKR_FX_DEL_LEN - 1u)
#define SKR_FX_REV_LEN 10240u
#define SKR_FX_CHORUS_LEN 512u
#define SKR_FX_CHORUS_MASK (SKR_FX_CHORUS_LEN - 1u)
#define SKR_SPEC_BANDS 12u

enum {
    FX_LIVE_OFF       = 0,
    FX_LIVE_STUT_4    = 1,
    FX_LIVE_STUT_8    = 2,
    FX_LIVE_STUT_16   = 3,
    FX_LIVE_STUT_32   = 4,
    FX_LIVE_FREEZE    = 5,
    FX_LIVE_REVERSE   = 6,
    FX_LIVE_TAPE_STOP = 7
};

enum {
    FX_GATE_OFF    = 0,
    FX_GATE_8      = 1,
    FX_GATE_16     = 2,
    FX_GATE_32     = 3,
    FX_GATE_EUCLID = 4,
    FX_GATE_CHAOS  = 5
};

enum {
    PERF_LP_DIVE     = (1u << 0),
    PERF_HP_DROP     = (1u << 1),
    PERF_CRUSH_BLAST = (1u << 2),
    PERF_ECHO_THROW  = (1u << 3)
};

/* Combinable live-performance mask. The exclusive core (stutter/freeze/reverse/tape) is derived from it by
 * priority, and the colour bits are applied on top of whatever core is running — that is what makes
 * "stutter 32 + 8-bit" possible. Reusing the existing crush and tilt DSP keeps this almost free. */
#define LFX_STUT4   (1u << 0)
#define LFX_STUT8   (1u << 1)
#define LFX_STUT16  (1u << 2)
#define LFX_STUT32  (1u << 3)
#define LFX_FREEZE  (1u << 4)
#define LFX_REVERSE (1u << 5)
#define LFX_TAPE    (1u << 6)
#define LFX_CRUSH   (1u << 7)
#define LFX_CHOP    (1u << 8)
#define LFX_RING    (1u << 9)
#define LFX_LPF     (1u << 10)
#define LFX_HPF     (1u << 11)
#define LFX_PUMP    (1u << 12)

/* one exclusive core at a time, highest priority first */
static inline uint8_t skr_fx_live_core(uint32_t mask)
{
    if (mask & LFX_TAPE)    return FX_LIVE_TAPE_STOP;
    if (mask & LFX_FREEZE)  return FX_LIVE_FREEZE;
    if (mask & LFX_REVERSE) return FX_LIVE_REVERSE;
    if (mask & LFX_STUT32)  return FX_LIVE_STUT_32;
    if (mask & LFX_STUT16)  return FX_LIVE_STUT_16;
    if (mask & LFX_STUT8)   return FX_LIVE_STUT_8;
    if (mask & LFX_STUT4)   return FX_LIVE_STUT_4;
    return FX_LIVE_OFF;
}

typedef struct {
    /* FX1: Distortion / Wavefolder / Bitcrusher / Harmonic Shimmer */
    uint16_t drive;         /* 0..1023 */
    uint16_t fold;          /* 0..1023 */
    uint16_t crush;         /* 0..1023 */
    uint16_t shimmer;       /* 0..1023 (octave-up exciter + sub warmth) */
    int16_t  mod_drive;     /* -512..+512 */

    /* FX2: DJ Master Tilt Filter */
    uint16_t tilt;          /* 0..1023 (512 = flat bypass) */
    uint16_t tilt_res;      /* 0..1023 */
    int16_t  mod_tilt;      /* -512..+512 */

    /* FX3: Stereo Chorus / Flanger */
    uint16_t chorus_rate;   /* 0..1023 */
    uint16_t chorus_depth;  /* 0..1023 */
    uint16_t chorus_mix;    /* 0..1023 */
    uint16_t chorus_fbk;    /* 0..800 (Flanger feedback!) */

    /* FX4: Rhythmic Trance Gate + Stereo Auto-Pan */
    uint8_t  gate_mode;     /* FX_GATE_* */
    uint16_t autopan;       /* 0..1023 */

    /* FX5: Live Stutter / Freeze / Reverse / Tape-Stop + DJ Drops */
    uint8_t  live_mode;     /* FX_LIVE_* */
    uint8_t  live_prev_mode;
    uint32_t live_mask;     /* LFX_* combinable bits (0 = the legacy single-mode path) */
    uint32_t chop_ph, ring_ph, pump_ph;
    uint8_t  perf_flags;    /* PERF_* bitmask */

    /* FX6: Stereo Ping-Pong Delay */
    uint8_t  delay_sync;    /* 0=FREE, 1=1/16, 2=1/8, 3=3/16, 4=1/4 */
    uint16_t delay_time;    /* 0..1023 */
    uint16_t delay_fbk;     /* 0..950 */
    uint16_t delay_damp;    /* 0..1023 */
    uint16_t delay_mix;     /* 0..1023 */

    /* FX7: Compact Integer Stereo Reverb + Master Glue */
    uint16_t rev_size;      /* 0..1023 */
    uint16_t rev_damp;      /* 0..1023 */
    uint16_t rev_mix;       /* 0..1023 */
    uint16_t master_glue;   /* 0..1023 (Master Soft-Limiter / Bus Glue) */

    /* External .pool buffers */
    int16_t (*stut_buf)[SKR_FX_STUT_LEN];     /* 64 KiB */
    int16_t (*del_buf)[SKR_FX_DEL_LEN];       /* 64 KiB */
    int16_t *rev_buf;                          /* 20 KiB */
    int16_t (*chorus_buf)[SKR_FX_CHORUS_LEN]; /* 2 KiB */

    /* Internal state */
    uint16_t crush_cnt;
    int32_t  crush_hold_l, crush_hold_r;
    int32_t  shim_hp_l, shim_hp_r, shim_prev_l, shim_prev_r;

    int32_t  tilt_ic1_l, tilt_ic2_l, tilt_ic1_r, tilt_ic2_r;

    uint16_t chorus_w;
    uint32_t chorus_ph;

    uint32_t gate_acc;
    uint8_t  gate_step;
    uint16_t gate_env_q15;
    uint32_t pan_ph;
    uint32_t fx_rng;

    uint16_t stut_w;
    uint32_t stut_freeze_anchor;
    uint32_t stut_play_pos;
    uint32_t stut_slice_len;
    int32_t  tape_pos_q16;
    int32_t  tape_spd_q16;

    uint16_t del_w;
    uint32_t del_cur_l_q8, del_cur_r_q8;
    int32_t  del_lp_l, del_lp_r;

    uint16_t rev_comb_pos[8];
    int32_t  rev_comb_lp[8];
    uint16_t rev_ap_pos[4];
    int32_t  bus_env_q15;      /* peak follower of the bus limiter (see skr_fx_bus_limit) */

    /* 12-band lightweight spectrum telemetry (0..32767) */
    int32_t  spec_lp[SKR_SPEC_BANDS];
    volatile uint16_t spec_band[SKR_SPEC_BANDS];
} skr_fx_t;

void skr_fx_init(skr_fx_t *fx,
                 int16_t (*stut_buf)[SKR_FX_STUT_LEN],
                 int16_t (*del_buf)[SKR_FX_DEL_LEN],
                 int16_t *rev_buf,
                 int16_t (*chorus_buf)[SKR_FX_CHORUS_LEN]);
void skr_fx_reset(skr_fx_t *fx);
void skr_fx_process(skr_fx_t *fx, int32_t *out_lr, uint32_t n_frames, uint32_t bpm);
/* The two send effects, fed by their own bus and adding only their wet to the dry bus. With the send bus
 * equal to the dry bus this is mathematically identical to the old inline order: the shortest delay line
 * (887 samples) is longer than a block (256), so interleaving per sample or per block cannot differ. */
void skr_fx_send_process(skr_fx_t *fx, const int32_t *send_lr, int32_t *out_lr, uint32_t n_frames, uint32_t bpm);
/* The four tracks sum well over full scale before the rack, so the delay and the reverb used to record an
 * already clipped signal. This trims the bus only while it is hot (fast attack, ~80 ms release): quiet
 * material passes untouched, hot material keeps its loudness without folding. */
void skr_fx_bus_limit(skr_fx_t *fx, int32_t *out_lr, uint32_t n_frames);
void skr_fx_master_glue(int32_t *out_lr, uint32_t n_frames, uint16_t glue_0_1023);
void skr_fx_update_spec(skr_fx_t *fx, const int16_t *wave_l, const int16_t *wave_r, uint32_t len);
