/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Dual LFO, ADSR/Drone Envelope, Chaos Arp & Polymetric 64-Step 4-Track Sequencer.
 * Per-lane/track lengths, 9-slot Euclidean generator, 8 electronic styles, structured randomizers.
 * 100% pure integer fixed-point C. */
#pragma once
#include "skrewell_dsp.h"
#include "skrewell_fx.h"
#include "skrewell_drums.h"
#include "skrewell_synth.h"

#define SKR_NUM_LFOS   2u
#define SKR_SEQ_STEPS  64u
#define SKR_EUCL_SLOTS 9u  /* 0..5=BD..PC, 6=SKRW, 7=BASS, 8=LEAD */
#define SKR_NUM_STYLES 8u

enum {
    LFO_WAVE_SINE  = 0,
    LFO_WAVE_TRI   = 1,
    LFO_WAVE_SAW   = 2,
    LFO_WAVE_SQR   = 3,
    LFO_WAVE_CHAOS = 4
};

enum {
    MOD_DST_OFF      = 0,
    MOD_DST_FLOW     = 1,
    MOD_DST_PITCH    = 2,
    MOD_DST_CUTOFF   = 3,
    MOD_DST_DELAY    = 4,
    MOD_DST_TILT     = 5,
    MOD_DST_DRIVE    = 6,
    MOD_DST_BASS_CUT = 7,
    MOD_DST_LEAD_CUT = 8,
    MOD_DST_COUNT    = 9
};

enum {
    ENV_MODE_DRONE = 0,     /* always open */
    ENV_MODE_GATE  = 1,     /* keys/seq open VCA + Env */
    ENV_MODE_TRIG  = 2      /* one-shot swell/percussion burst on trigger */
};

enum {
    ENV_STAGE_IDLE = 0,
    ENV_STAGE_ATK  = 1,
    ENV_STAGE_DEC  = 2,
    ENV_STAGE_SUS  = 3,
    ENV_STAGE_REL  = 4
};

enum {
    ARP_OFF    = 0,
    ARP_UP     = 1,
    ARP_DOWN   = 2,
    ARP_UPDOWN = 3,
    ARP_RANDOM = 4,
    ARP_CHAOS  = 5
};

enum {
    SCALE_CHROM  = 0,
    SCALE_MINOR  = 1,
    SCALE_DORIAN = 2,
    SCALE_PHRYG  = 3,
    SCALE_PENT   = 4,
    SCALE_WHOLE  = 5,
    SCALE_FIFTHS = 6
};

enum {
    STEP_BASS_ACT   = (1u << 0),
    STEP_BASS_SLIDE = (1u << 1),
    STEP_BASS_ACC   = (1u << 2)
};

enum {
    STEP_LEAD_ACT   = (1u << 0),
    STEP_LEAD_CHORD = (1u << 1)
};

typedef struct {
    uint8_t enabled;        /* 0/1 */
    uint8_t pulses;         /* 0..steps */
    uint8_t steps;          /* 1..64 (also sets independent length when applied) */
    uint8_t rot;            /* 0..63 */
} skr_euclid_t;

typedef struct {
    uint8_t wave;           /* LFO_WAVE_* */
    uint8_t dst;            /* MOD_DST_* */
    uint16_t rate;          /* 0..1023 (~0.05 Hz .. 20 Hz) */
    int16_t depth;          /* -512..+511 */
    uint32_t phase;
    int32_t sh_val;         /* Q15 */
    int32_t out_q15;        /* -32767..32767 */
} skr_lfo_t;

typedef struct {
    uint8_t mode;           /* ENV_MODE_* */
    uint8_t stage;          /* ENV_STAGE_* */
    uint16_t attack;        /* 0..1023 */
    uint16_t decay;         /* 0..1023 */
    uint16_t sustain;       /* 0..1023 */
    uint16_t release;       /* 0..1023 */
    int16_t env_to_flow;    /* -512..+511 */
    uint32_t level_q15;     /* 0..32767 */
    uint8_t gate_held;
} skr_env_t;

typedef struct {
    uint8_t mode;           /* ARP_* */
    uint8_t div_idx;        /* 0=1/4, 1=1/8, 2=1/16, 3=1/32 */
    uint8_t octaves;        /* 1..3 */
    uint8_t cur_pos;
    int8_t  dir;            /* +1 / -1 */
    uint8_t cur_oct;
    int8_t  out_st;         /* semitone offset */
} skr_arp_t;

typedef struct {
    uint8_t active;         /* 0 or 1 */
    int8_t  note_offset;    /* -24..+24 semitones */
    int16_t flow_lock;      /* -1 = unlocked, 0..1023 = locked Flow */
    uint8_t stutter_lock;   /* 0 = none, 1..4 = FX_LIVE_STUT_4..32 */
    uint8_t accent;         /* 0 or 1 */
    uint8_t gate;           /* 0=AUTO(75%), 1=25%, 2=50%, 3=100%, 4=2-ST, 5=TIE */
    uint8_t prob;           /* 0=global, 1..10 = 10..100% */
} skr_seq_step_t;

typedef struct {
    uint8_t vel;            /* 0=NORM, 1=GHOST, 2=ACC, 3=HARD */
    uint8_t ratchet;        /* 0=1X, 1=2X, 2=3X, 3=4X hits per step */
    int8_t  pitch;          /* -12..+12 semitone P-Lock */
    uint8_t prob;           /* 0=global, 1..10 = 10..100% */
} skr_drum_plock_t;

typedef struct {
    uint8_t flags;          /* STEP_BASS_* */
    int8_t  note;           /* -12..+24 semitones relative to F2 */
    uint8_t gate;           /* 0=AUTO, 1=25%, 2=50%, 3=95%, 4=2-ST, 5=4-ST */
    uint8_t prob;           /* 0=global, 1..10 = 10..100% */
} skr_bass_step_t;

typedef struct {
    uint8_t flags;          /* STEP_LEAD_* */
    int8_t  note;           /* -12..+24 semitones relative to F4 */
    uint8_t gate;           /* 0=AUTO, 1=25%, 2=50%, 3=100%, 4=2-ST, 5=4-ST */
    uint8_t prob;           /* 0=global, 1..10 = 10..100% */
} skr_lead_step_t;

typedef struct {
    skr_lfo_t lfo[SKR_NUM_LFOS];
    skr_env_t env;
    skr_arp_t arp;

    /* Transport & Polymetric 64-Step 4-Track Groovebox Sequencer */
    uint8_t  seq_playing;
    uint8_t  seq_enabled;   /* 1 = sequence modifies pitch/locks while playing */
    uint16_t bpm;           /* 40..240 */
    uint8_t  seq_step;      /* 0..63 global UI playhead */
    uint8_t  pat_len;       /* 16, 32, 48, or 64 global fallback */
    uint8_t  swing;         /* 0..50 % */
    uint8_t  step_prob;     /* 10..100 % */
    uint8_t  bank_follow;   /* 0/1: UI follows playing bank A..D */
    uint16_t chaos_drift;   /* 0..1023: slow organic bar mutation */
    uint32_t step_count;    /* monotonic 16th counter for polymeter */
    uint32_t step_acc;      /* sample accumulator toward next step */
    uint32_t arp_acc;
    uint32_t drift_acc;

    uint8_t      drm_len[DRM_NUM_VOICES];   /* 1..64 independent step length per drum lane */
    uint8_t      drm_step[DRM_NUM_VOICES];  /* live playhead per drum lane */
    uint8_t      trk_len[4];                /* 1..64 independent length: SKRW/DRUM/BASS/LEAD */
    uint8_t      trk_step[4];               /* live playhead per track */
    skr_euclid_t eucl[SKR_EUCL_SLOTS];      /* independent Euclidean engine per voice/track */
    uint8_t      rand_density;              /* 10..100 % randomizer density */
    uint8_t      rand_style;                /* 0..7 preset style index */

    skr_seq_step_t   steps[SKR_SEQ_STEPS];
    uint8_t          drum_steps[SKR_SEQ_STEPS];
    skr_drum_plock_t drum_plock[SKR_SEQ_STEPS];
    /* Microtiming of the drum track: a per-step delay in 1/24 of a step (0 = on the grid). The sequencer
     * fires on 256-frame boundaries, so the delay is applied in whole blocks — it can only be late, never
     * early. Useful for lazy snares, flams and pushed hats; melodic tracks keep the global swing. */
    uint8_t          drm_nudge[SKR_SEQ_STEPS];
    /* How many WHOLE STEPS a note holds (0 = use the gate fraction). A pad has to be able to last 16
     * steps, which a fraction of a step cannot express; the length lives here, not in the pattern length. */
    uint8_t          hold[3][SKR_SEQ_STEPS];   /* SKRW, bass, lead: note length in steps (0 = AUTO) */
    uint16_t         drum_pend_left;      /* samples left before the delayed hit fires (0 = none) */
    uint8_t          drum_pend_mask;
    uint8_t          drum_pend_vel[DRM_NUM_VOICES];
    int8_t           drum_pend_pitch[DRM_NUM_VOICES];
    uint8_t          drum_pend_ratchet[DRM_NUM_VOICES];
    /* Per-lane P-locks (audit M-05): with polymetric lanes, the velocity/pitch/prob/ratchet of a hit belong
     * to the step of ITS lane, not to the step of the drum track. One record per voice per lane step. */
    skr_drum_plock_t drum_plock_lane[DRM_NUM_VOICES][SKR_SEQ_STEPS];
    skr_bass_step_t  bass_steps[SKR_SEQ_STEPS];
    skr_lead_step_t  lead_steps[SKR_SEQ_STEPS];

    /* Live Groovebox & Clock Controls */
    uint8_t  scale_id;      /* SCALE_* quantizer */
    uint32_t held_mask;
    uint32_t prev_held_mask;
    uint8_t  flow_surge;    /* momentary +512 Flow boost */
    uint8_t  manual_live_fx;/* user's live FX pad choice when seq doesn't override */
    uint8_t  track_mute_mask; /* bits 0..3: SKRW / DRUM / BASS / LEAD */
    uint8_t  fill_active;   /* 1 = momentary 1/32 drum fill ratchet */
    uint8_t  live_rec;      /* 1 = real-time overdub into active track */
    uint8_t  ext_clk_active;/* 1 = external MIDI clock advances seq steps */
    volatile uint8_t ext_step_pulse; /* set every 6 MIDI clock ticks (1/16th) */
    uint8_t  arp_target;    /* 0 = SKRW, 1 = BASS, 2 = LEAD */
    uint32_t skrw_gate_rem;
    uint32_t bass_gate_rem;
    uint32_t lead_gate_rem;
    uint32_t fill_acc;
    uint32_t retrig_acc, retrig_div;
    uint8_t  retrig_rem, retrig_mask, retrig_vel;
    int8_t   retrig_pitch;
    uint32_t rng;
    uint8_t  last_hit[4];   /* did SKRW/DRUM/BASS/LEAD play on the previous step? (PRE / NEI conditions) */
} skr_mod_t;

void skr_mod_init(skr_mod_t *m, uint32_t seed);
void skr_mod_start_seq(skr_mod_t *m);
void skr_mod_trigger_env(skr_mod_t *m);
void skr_euclid_apply(skr_mod_t *m, uint8_t slot);
void skr_mod_sync_lengths(skr_mod_t *m, uint8_t len);
void skr_mod_rand_drum_lane(skr_mod_t *m, uint8_t lane, uint8_t density);
void skr_mod_rand_drums_full(skr_mod_t *m, uint8_t density);
void skr_mod_clear_drum_lane(skr_mod_t *m, uint8_t lane);
void skr_mod_load_style(skr_mod_t *m, skr_drums_t *drums, uint8_t style_id, uint8_t target);
void skr_mod_gen_track(skr_mod_t *m, uint32_t track_id);
void skr_mod_gen_pattern(skr_mod_t *m);
void skr_mod_copy_bank(skr_mod_t *m, uint32_t track_id, uint32_t src_bank, int dst_bank);
void skr_mod_clear_track(skr_mod_t *m, uint32_t track_id);
void skr_mod_clear_all(skr_mod_t *m);
int8_t skr_quantize_st(int32_t st, uint8_t scale_id);
void skr_mod_tick(skr_mod_t *m, skr_engine_t *e, skr_fx_t *fx,
                  skr_drums_t *drums, skr_synth_t *syn, uint32_t n_frames);
