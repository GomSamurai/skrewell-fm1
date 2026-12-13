/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic Companion Synths
 *   - Track 3: Monophonic Gate-Held ADSR Acid/303/Sub/Reese/FM/Grit Bass (16 Presets)
 *   - Track 4: 3-Voice Polyphonic ADSR Synth (16 Presets, 8 Waves, True 3-Osc Supersaw)
 * Zero .pool usage, Q24 envelopes, Cytomic TPT ZDF SVF, interpolated sine, strict pi32v2 C. */
#pragma once
#include <stdint.h>

#define SYN_LEAD_VOICES  3u
#define SYN_NUM_BWAVES   6u
#define SYN_NUM_LWAVES   8u
#define SYN_NUM_BPRESETS 16u
#define SYN_NUM_LPRESETS 16u

enum {
    BASS_WAVE_SUB   = 0, /* ACID: PolyBLEP Saw + subtle warmth */
    BASS_WAVE_SAW   = 1, /* 303SQ: PWM Square + Sub */
    BASS_WAVE_SQR   = 2, /* SUB808: Pure interpolated Sub + 2nd harmonic */
    BASS_WAVE_FMACD = 3, /* REESE: Stereo Detuned Dual Saws */
    BASS_WAVE_REESE = 4, /* FMBAS: Clean 2-Op DX Slap/Donk FM Bass */
    BASS_WAVE_GRIT  = 5  /* GRITBS: Wavefolded & Overdriven Industrial Bass */
};

enum {
    LEAD_WAVE_DETUNE = 0, /* SUPRSW: 3-Osc Stereo Supersaw per Voice */
    LEAD_WAVE_FMBEL  = 1, /* DRKPAD: Warm Detuned Analog String/Synth Pad */
    LEAD_WAVE_DUBCHD = 2, /* DUBCHD: Stereo Filtered Dub Chord Stab */
    LEAD_WAVE_MINCH  = 3, /* EPKEYS: Classic Interpolated FM Rhodes EP */
    LEAD_WAVE_5THPD  = 4, /* FMBELL: Crystalline 3.5x FM Glass Bell */
    LEAD_WAVE_PLUCK  = 5, /* PLUCK: Snappy Resonant Analog Pluck */
    LEAD_WAVE_ORGAN  = 6, /* ORGAN: Interpolated 4-Drawbar Synth Organ */
    LEAD_WAVE_METSTB = 7  /* METSTB: Inharmonic Metallic FM Synth Stab */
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
    uint32_t ph0, ph1, ph2, mod_ph;
    uint32_t base0, base1, base2;   /* unbent increments: the pitch bend is applied per block */
    uint32_t inc0, inc1, inc2;
    uint32_t env_q24, fenv_q24;
} syn_lead_voice_t;

typedef struct {
    /* Track 3: Monophonic Acid / Sub / Reese / FM / Grit Bass (0..1023) */
    uint8_t  bass_preset;    /* 0..15 */
    uint8_t  bass_wave;      /* 0..5 */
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

    /* Track 4: 3-Voice Polyphonic Lead / Pad / DubChord / Keys / Bell / Pluck / Organ / Stab */
    uint8_t  lead_preset;    /* 0..15 */
    uint8_t  lead_wave;      /* 0..7 */
    uint16_t lead_cut;       /* 0..1023 */
    uint16_t lead_res;       /* 0..1023 */
    uint16_t lead_det;       /* 0..1023 detune / stereo width */
    uint16_t lead_atk;       /* 0..1023 */
    uint16_t lead_rel;       /* 0..1023 (decay/release time) */
    uint16_t lead_fenv_amt;  /* 0..1023 filter envelope depth */
    uint16_t lead_lvl;       /* 0..1023 (default 780) */
    uint8_t  chord_type;     /* 0 TRIAD (diatonic) 1 MIN 2 MAJ 3 SUS2 4 SUS4 5 POWER 6 MIN7 7 MAJ7 */
    int16_t  mod_lead_cut;   /* -512..+512 */

    /* Public Q15 telemetry envelopes (0..32767) for UI meters */
    int32_t  bass_env, bass_fenv;
    int32_t  lead_env, lead_fenv;

    /* Audio state */
    uint32_t rng;
    uint32_t bass_ph, bass_ph2, bass_mod_ph, bass_pwm_ph;
    uint32_t bass_inc, bass_tgt_inc, bass_base_inc; /* base: unbent; tgt/inc: bent for this block */
    uint32_t bend_q16;                              /* pitch-bend multiplier in Q16 (65536 = no bend) */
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
void skr_synth_load_bass_preset(skr_synth_t *s, uint8_t idx);
void skr_synth_load_lead_preset(skr_synth_t *s, uint8_t idx);
void skr_synth_rand_bass(skr_synth_t *s);
void skr_synth_rand_lead(skr_synth_t *s);
void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide);
void skr_synth_rel_bass(skr_synth_t *s);
void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id);
void skr_synth_rel_lead(skr_synth_t *s, uint8_t midi_note); /* 0xFF = release all */
void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead);
/* pitch bend: 1/4096 semitone, the same unit as kit_midi's bend_q12(); applied once per block */
void skr_synth_set_bend(skr_synth_t *s, int32_t bend_q12);
