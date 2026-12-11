/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic Companion Synths — Track 3 (Acid/Sub Bass) + Track 4 (Poly/Chord Lead).
 * Zero .pool usage, strict JieLi pi32v2 fixed-point integer math. */
#pragma once
#include <stdint.h>

enum {
    BASS_WAVE_SUB   = 0,
    BASS_WAVE_SAW   = 1,
    BASS_WAVE_SQR   = 2,
    BASS_WAVE_FMACD = 3,
    BASS_WAVE_REESE = 4
};

enum {
    LEAD_WAVE_DETUNE = 0,
    LEAD_WAVE_FMBEL  = 1,
    LEAD_WAVE_MINCH  = 2,
    LEAD_WAVE_5THPD  = 3,
    LEAD_WAVE_PLUCK  = 4
};

enum {
    SYN_FX_OPEN   = (1u << 0), /* Momentary Filter Open (+420 cut) */
    SYN_FX_SCREAM = (1u << 1), /* Momentary Acid Reso Boost (+420 res) */
    SYN_FX_OCT    = (1u << 2), /* Live Octave Up (+12 st) */
    SYN_FX_DRIVE  = (1u << 3), /* Live Overdrive Grit */
    SYN_FX_ECHO   = (1u << 4)  /* Dub Echo Throw */
};

typedef struct {
    /* Track 3: Monophonic Acid/Sub/Reese Bass */
    uint8_t  bass_wave;      /* BASS_WAVE_* */
    uint16_t bass_cut;       /* 0..1023 */
    uint16_t bass_res;       /* 0..1023 */
    uint16_t bass_dec;       /* 0..1023 */
    uint16_t bass_sub;       /* -1 oct sub oscillator mix (0..1023) */
    uint16_t bass_lvl;       /* 0..1023 (default 840) */
    int16_t  mod_bass_cut;   /* -512..+512 */
    uint8_t  to_fx;          /* 1 = route synths before FX, 0 = clean post-FX */
    uint8_t  live_fx_mask;   /* SYN_FX_* live momentary effects */

    /* Track 4: 3-Osc Paraphonic Chord / Bell / Pluck Lead */
    uint8_t  lead_wave;      /* LEAD_WAVE_* */
    uint16_t lead_cut;       /* 0..1023 */
    uint16_t lead_res;       /* 0..1023 (resonant 2-pole filter) */
    uint16_t lead_det;       /* 0..1023 */
    uint16_t lead_rel;       /* 0..1023 */
    uint16_t lead_lvl;       /* 0..1023 (default 560) */
    int16_t  mod_lead_cut;   /* -512..+512 */

    /* Bass audio state */
    uint32_t bass_ph, bass_ph2, bass_mod_ph, bass_inc, bass_tgt_inc;
    uint8_t  bass_slide;
    int32_t  bass_env, bass_fenv;
    int32_t  bass_ic1, bass_ic2;

    /* Lead audio state (3 oscillators + stereo resonant 2-pole SVF) */
    uint32_t lead_ph[3], lead_inc[3];
    uint32_t lead_mod_ph;
    int32_t  lead_env, lead_fenv;
    int32_t  lead_ic1_l, lead_ic2_l, lead_ic1_r, lead_ic2_r;
} skr_synth_t;

void skr_synth_init(skr_synth_t *s);
void skr_synth_reset(skr_synth_t *s);
void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide);
void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id);
void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead);

