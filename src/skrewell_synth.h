/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic Companion Synths
 *   - Track 3: Monophonic Gate-Held ADSR Acid/Sub/Reese/FM Bass
 *   - Track 4: 3-Voice Polyphonic ADSR Synth (Supersaw / Pad / EP Keys / Bell / Pluck / Organ)
 * Zero .pool usage, Q24 envelopes, Cytomic TPT ZDF SVF, strict JieLi pi32v2 integer math. */
#pragma once
#include <stdint.h>

#define SYN_LEAD_VOICES 3u
#define SYN_NUM_BWAVES  5u
#define SYN_NUM_LWAVES  6u

enum {
    BASS_WAVE_SUB   = 0, /* ACID: PolyBLEP Saw + Sub */
    BASS_WAVE_SAW   = 1, /* 303SQ: PWM Square + Sub */
    BASS_WAVE_SQR   = 2, /* SUB808: Warm Saturated Sub + Tri */
    BASS_WAVE_FMACD = 3, /* REESE: Stereo Detuned Saws + Sub */
    BASS_WAVE_REESE = 4  /* FMBAS: 2-Op DX Slap FM Bass */
};

enum {
    LEAD_WAVE_DETUNE = 0, /* SUPRSW: 6-Osc Stereo Supersaw */
    LEAD_WAVE_FMBEL  = 1, /* PAD: Lush Analog String/Synth Pad */
    LEAD_WAVE_MINCH  = 2, /* EPKEYS: Classic FM Electric Piano Keys */
    LEAD_WAVE_5THPD  = 3, /* BELL: Crystalline 3.5x FM Glass Bell */
    LEAD_WAVE_PLUCK  = 4, /* PLUCK: Snappy Resonant Analog Pluck */
    LEAD_WAVE_ORGAN  = 5  /* ORGAN: Additive 4-Drawbar Synth Organ */
};

enum {
    SYN_FX_OPEN   = (1u << 0), /* Momentary Filter Open (+380 cut) */
    SYN_FX_SCREAM = (1u << 1), /* Momentary Acid Reso Boost (+420 res) */
    SYN_FX_OCT    = (1u << 2), /* Live Octave Up (+12 st) */
    SYN_FX_DRIVE  = (1u << 3), /* Live Overdrive Grit */
    SYN_FX_ECHO   = (1u << 4)  /* Dub Echo Throw */
};

enum {
    SYN_ST_IDLE = 0,
    SYN_ST_ATK  = 1,
    SYN_ST_DEC  = 2,
    SYN_ST_SUS  = 3,
    SYN_ST_REL  = 4
};

typedef struct {
    uint8_t  note;
    uint8_t  stage;
    uint8_t  gate;
    uint8_t  pan_q8;     /* 64..192 (128 = center) */
    uint32_t age;
    uint32_t ph0, ph1, mod_ph;
    uint32_t inc0, inc1;
    uint32_t env_q24, fenv_q24;
} syn_lead_voice_t;

typedef struct {
    /* Track 3: Monophonic Acid / Sub / Reese / FM Bass (0..1023) */
    uint8_t  bass_wave;      /* 0..4 */
    uint16_t bass_cut;       /* 0..1023 */
    uint16_t bass_res;       /* 0..1023 */
    uint16_t bass_atk;       /* 0..1023 */
    uint16_t bass_dec;       /* 0..1023 */
    uint16_t bass_sus;       /* 0..1023 */
    uint16_t bass_fenv_amt;  /* 0..1023 filter envelope depth */
    uint16_t bass_sub;       /* -1 oct sub oscillator mix (0..1023) */
    uint16_t bass_lvl;       /* 0..1023 (default 840) */
    int16_t  mod_bass_cut;   /* -512..+512 */
    uint8_t  to_fx;          /* 1 = route synths before FX, 0 = clean post-FX */
    uint8_t  live_fx_mask;   /* SYN_FX_* live momentary effects */

    /* Track 4: 3-Voice Polyphonic Lead / Pad / Keys / Bell / Pluck / Organ */
    uint8_t  lead_wave;      /* 0..5 */
    uint16_t lead_cut;       /* 0..1023 */
    uint16_t lead_res;       /* 0..1023 */
    uint16_t lead_det;       /* 0..1023 detune / stereo width */
    uint16_t lead_atk;       /* 0..1023 */
    uint16_t lead_rel;       /* 0..1023 (decay/release time) */
    uint16_t lead_fenv_amt;  /* 0..1023 filter envelope depth */
    uint16_t lead_lvl;       /* 0..1023 (default 780) */
    int16_t  mod_lead_cut;   /* -512..+512 */

    /* Public Q15 telemetry envelopes (0..32767) for UI meters */
    int32_t  bass_env, bass_fenv;
    int32_t  lead_env, lead_fenv;

    /* Bass audio state */
    uint32_t bass_ph, bass_ph2, bass_mod_ph, bass_pwm_ph;
    uint32_t bass_inc, bass_tgt_inc;
    uint8_t  bass_slide, bass_stage, bass_gate, bass_acc_q4;
    uint32_t bass_env_q24, bass_fenv_q24;
    int32_t  bass_ic1, bass_ic2;

    /* 3-Voice Polyphonic Lead audio state */
    syn_lead_voice_t lv[SYN_LEAD_VOICES];
    uint32_t lead_age_ctr;
    int32_t  lead_ic1_l, lead_ic2_l, lead_ic1_r, lead_ic2_r;
} skr_synth_t;

void skr_synth_init(skr_synth_t *s);
void skr_synth_reset(skr_synth_t *s);
void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide);
void skr_synth_rel_bass(skr_synth_t *s);
void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id);
void skr_synth_rel_lead(skr_synth_t *s, uint8_t midi_note); /* 0xFF = release all */
void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead);
