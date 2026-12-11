/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic Companion Synths (Gate-Held Bass + 3-Voice Poly Lead).
 * Q24 ADSR envelopes + Cytomic TPT ZDF SVF + SKR_TANH_Q15 saturation.
 * Zero float/double, zero 64-bit div/mod. */
#include "skrewell_synth.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

#define SYN_ENV_MAX_Q24   (32767u << 9)  /* 16,776,704 */
#define SYN_ENV_FLOOR_Q24 (12u << 9)     /* -68 dB floor */

static const uint32_t SYN_INC_C9[12] = {
    815363807u, 863847862u, 915214929u, 969636441u,
    1027294024u, 1088380105u, 1153098554u, 1221665363u,
    1294309365u, 1371273005u, 1452813141u, 1539201906u
};

static const uint16_t SYN_SCALE_MASKS[7] = {
    0x0FFFu, 0x0AB5u, 0x0AD5u, 0x0AB3u, 0x05A9u, 0x0555u, 0x0081u
};

static inline int32_t syn_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int32_t syn_tanh_q15(int32_t x)
{
    int32_t neg = 0, ax, idx, frac, y;
    if (x < 0) { neg = 1; ax = -x; } else { ax = x; }
    ax >>= 1; /* Q15 -> table x in [0..4] (16384 = 1.0) for true unity gain */
    if (ax >= 65536) return neg ? -32767 : 32767;
    idx = ax >> 8;
    frac = ax & 255;
    y = (int32_t)SKR_TANH_Q15[idx] +
        ((((int32_t)SKR_TANH_Q15[idx + 1] - (int32_t)SKR_TANH_Q15[idx]) * frac) >> 8);
    return neg ? -y : y;
}

/* Pure 32-bit integer PolyBLEP sawtooth in Q15 (-32767..32767) */
static inline int32_t syn_poly_saw_q15(uint32_t ph, uint32_t inc)
{
    int32_t naive = (int32_t)(ph >> 16) - 32768;
    uint32_t d = inc >> 8;
    if (d < 1u) d = 1u;
    if (ph < inc) {
        uint32_t t = ph / d;
        int32_t corr = (int32_t)(t + t - ((t * t) >> 8) - 256u) << 7;
        return syn_clamp(naive - corr, -32767, 32767);
    } else {
        uint32_t wrap = (0xFFFFFFFFu - ph) + 1u;
        if (wrap < inc) {
            uint32_t t = wrap / d;
            int32_t corr = (int32_t)(t + t - ((t * t) >> 8) - 256u) << 7;
            return syn_clamp(naive + corr, -32767, 32767);
        }
    }
    return naive;
}

/* Pure 32-bit integer PolyBLEP Pulse/Square via shifted saw difference */
static inline int32_t syn_poly_pulse_q15(uint32_t ph, uint32_t inc, uint32_t pw)
{
    int32_t s1 = syn_poly_saw_q15(ph, inc);
    int32_t s2 = syn_poly_saw_q15(ph + pw, inc);
    return syn_clamp((s1 - s2) >> 1, -32767, 32767);
}

static inline int32_t syn_sat_q15(int32_t x)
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

/* Cytomic TPT ZDF SVF coefs from SKR_TAN_Q14 (0..1023 cutoff pos) */
typedef struct {
    uint16_t a1, a2, g_q14, k_q14;
} syn_svf_coef_t;

static void syn_svf_coef(syn_svf_coef_t *c, int32_t pos_0_1023, int32_t res_0_1023)
{
    uint32_t p = (uint32_t)syn_clamp(pos_0_1023, 0, 1023);
    uint32_t q8 = (p * 255u) >> 2;
    uint32_t idx = q8 >> 8;
    uint32_t frac = q8 & 255u;
    int32_t ga = (int32_t)SKR_TAN_Q14[idx];
    int32_t gb = (int32_t)SKR_TAN_Q14[idx < 255u ? idx + 1u : 255u];
    uint32_t g = (uint32_t)(ga + (((gb - ga) * (int32_t)frac) >> 8));
    int32_t r = syn_clamp(res_0_1023, 0, 1023);
    int32_t k_q14 = 28000 - ((r * 24500) >> 10); /* 28000 (gentle) -> 3500 (screaming acid) */
    uint32_t gk = g + (uint32_t)k_q14;
    uint32_t denom_q14 = 16384u + ((g * gk) >> 14);
    uint32_t a1 = (1u << 29) / denom_q14; /* 32-bit unsigned div */
    uint32_t a2 = (g * a1) >> 14;
    c->a1 = (uint16_t)(a1 > 32768u ? 32768u : a1);
    c->a2 = (uint16_t)(a2 > 32768u ? 32768u : a2);
    c->g_q14 = (uint16_t)(g > 32767u ? 32767u : g);
    c->k_q14 = (uint16_t)k_q14;
}

static inline int32_t syn_svf_lp(int32_t v0, const syn_svf_coef_t *c, int32_t *ic1, int32_t *ic2)
{
    int32_t v3 = syn_clamp(v0 - *ic2, -32767, 32767);
    int32_t bp = ((int32_t)c->a1 * *ic1 + (int32_t)c->a2 * v3) >> 15;
    int32_t lp = *ic2 + (((int32_t)c->g_q14 * bp) >> 14);
    bp = syn_clamp(bp, -32767, 32767);
    lp = syn_clamp(lp, -32767, 32767);
    *ic1 = syn_sat_q15(bp + bp - *ic1);
    *ic2 = syn_clamp(lp + lp - *ic2, -32767, 32767);
    return lp;
}

/* Compute Q24 ADSR per-block rates: atk_step (linear), dec/rel rates (exp T40 = 25..4100 ms) */
static uint32_t syn_atk_step_q24(uint16_t atk_knob)
{
    uint32_t ms = 2u + (((uint32_t)atk_knob * (uint32_t)atk_knob) >> 10); /* 2..1024 ms */
    uint32_t smp = ms * 44u;
    uint32_t st = SYN_ENV_MAX_Q24 / (smp ? smp : 1u);
    return st < 64u ? 64u : st;
}

static uint32_t syn_exp_rate(uint16_t knob, uint32_t min_ms)
{
    uint32_t ms = min_ms + (((uint32_t)knob * (uint32_t)knob) >> 8); /* up to ~4.1s */
    uint32_t r = 109500u / (ms ? ms : 1u);
    return r < 18u ? 18u : (r > 12000u ? 12000u : r);
}

static inline uint32_t syn_decay_toward(uint32_t env_q24, uint32_t tgt_q24, uint32_t rate)
{
    uint32_t diff, d;
    if (env_q24 <= tgt_q24) return tgt_q24;
    diff = env_q24 - tgt_q24;
    d = ((diff >> 10) * rate) >> 10;
    if (d == 0u) d = 1u;
    return (diff > d + SYN_ENV_FLOOR_Q24) ? (env_q24 - d) : tgt_q24;
}

/* Step upward diatonically in the selected scale for genuine musical chords */
static int32_t syn_scale_step(int32_t note, uint8_t scale_id, int32_t deg)
{
    uint16_t mask;
    int32_t cur = note, rem = deg;
    if (scale_id == 0u || scale_id > 6u) {
        return note + (deg == 2 ? 3 : (deg == 4 ? 7 : deg));
    }
    if (scale_id == 6u) {
        return note + (deg == 2 ? 7 : (deg == 4 ? 12 : deg * 5));
    }
    mask = SYN_SCALE_MASKS[scale_id];
    while (rem > 0 && cur < 108) {
        int32_t oct, semi;
        cur++;
        oct = cur / 12;
        semi = cur - oct * 12;
        if ((mask >> semi) & 1u) rem--;
    }
    return cur;
}

static uint32_t syn_note_inc(int32_t note)
{
    uint32_t oct;
    note = syn_clamp(note, 24, 108);
    oct = (uint32_t)note / 12u;
    return SYN_INC_C9[(uint32_t)note % 12u] >> (10u - oct);
}

void skr_synth_reset(skr_synth_t *s)
{
    uint32_t i;
    s->bass_ph = s->bass_ph2 = s->bass_mod_ph = s->bass_pwm_ph = 0u;
    s->bass_env_q24 = s->bass_fenv_q24 = 0u;
    s->bass_env = s->bass_fenv = 0;
    s->bass_stage = SYN_ST_IDLE;
    s->bass_gate = 0u;
    s->bass_ic1 = s->bass_ic2 = 0;
    s->bass_slide = 0u;
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        memset(&s->lv[i], 0, sizeof(s->lv[i]));
        s->lv[i].pan_q8 = (i == 0u) ? 128u : ((i == 1u) ? 72u : 184u);
    }
    s->lead_env = s->lead_fenv = 0;
    s->lead_ic1_l = s->lead_ic2_l = s->lead_ic1_r = s->lead_ic2_r = 0;
}

void skr_synth_init(skr_synth_t *s)
{
    memset(s, 0, sizeof(*s));
    s->to_fx = 1u;

    /* Track 3: Punchy Acid Bass defaults */
    s->bass_wave = BASS_WAVE_SUB;     /* 0: ACID Saw */
    s->bass_cut = 320u;
    s->bass_res = 560u;
    s->bass_atk = 15u;
    s->bass_dec = 480u;
    s->bass_sus = 420u;
    s->bass_fenv_amt = 680u;
    s->bass_sub = 360u;
    s->bass_lvl = 840u;
    s->bass_tgt_inc = s->bass_inc = syn_note_inc(41); /* F2 */
    s->bass_acc_q4 = 16u;

    /* Track 4: Lush 3-Voice Polyphonic Synth defaults */
    s->lead_wave = LEAD_WAVE_DETUNE;  /* 0: SUPRSW */
    s->lead_cut = 540u;
    s->lead_res = 260u;
    s->lead_det = 380u;
    s->lead_atk = 40u;
    s->lead_rel = 520u;
    s->lead_fenv_amt = 520u;
    s->lead_lvl = 780u;

    skr_synth_reset(s);
}

void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide)
{
    uint32_t inc = syn_note_inc((int32_t)midi_note);
    s->bass_tgt_inc = inc;
    s->bass_slide = slide ? 1u : 0u;
    s->bass_acc_q4 = accent ? 20u : 16u;
    if (!slide || s->bass_inc == 0u) {
        s->bass_inc = inc;
    }
    if (!slide || s->bass_stage == SYN_ST_IDLE || s->bass_stage == SYN_ST_REL) {
        s->bass_stage = SYN_ST_ATK;
        s->bass_fenv_q24 = accent ? SYN_ENV_MAX_Q24 : ((SYN_ENV_MAX_Q24 * 3u) >> 2);
    } else if (accent) {
        s->bass_fenv_q24 = SYN_ENV_MAX_Q24;
    }
    s->bass_gate = 1u;
}

void skr_synth_rel_bass(skr_synth_t *s)
{
    if (!s) return;
    s->bass_gate = 0u;
    if (s->bass_stage != SYN_ST_IDLE) {
        s->bass_stage = SYN_ST_REL;
    }
}

static void lead_alloc_voice(skr_synth_t *s, int32_t midi_note)
{
    uint32_t i, pick = 0u, best_score = 0xFFFFFFFFu;
    uint32_t base, det_q15;

    /* 1. Reuse same note, else IDLE voice, else releasing voice, else oldest active voice */
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        syn_lead_voice_t *v = &s->lv[i];
        uint32_t score;
        if (v->stage != SYN_ST_IDLE && (int32_t)v->note == midi_note) {
            pick = i;
            break;
        }
        if (v->stage == SYN_ST_IDLE) score = 0u;
        else if (v->stage == SYN_ST_REL) score = 0x40000000u + v->age;
        else score = 0x80000000u + v->age;
        if (score < best_score) {
            best_score = score;
            pick = i;
        }
    }

    {
        syn_lead_voice_t *v = &s->lv[pick];
        base = syn_note_inc(midi_note);
        det_q15 = 64u + (((uint32_t)s->lead_det * 520u) >> 10);
        v->note = (uint8_t)syn_clamp(midi_note, 24, 108);
        v->stage = SYN_ST_ATK;
        v->gate = 1u;
        v->age = ++s->lead_age_ctr;
        v->inc0 = base;
        v->inc1 = (uint32_t)(((uint64_t)base * (32768u + det_q15)) >> 15);
        v->fenv_q24 = SYN_ENV_MAX_Q24;
        if (v->env_q24 < (1024u << 9)) v->env_q24 = 0u;
    }
}

void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id)
{
    if (!s) return;
    if (chord_flag) {
        /* Assign full 3-voice diatonic triad cleanly across the 3 poly voices */
        int32_t n0 = (int32_t)midi_note;
        int32_t n1 = syn_scale_step(n0, scale_id, 2);
        int32_t n2 = syn_scale_step(n0, scale_id, 4);
        int32_t notes[3] = {n0, n1, n2};
        uint32_t i;
        for (i = 0u; i < 3u; i++) {
            syn_lead_voice_t *v = &s->lv[i];
            uint32_t base = syn_note_inc(notes[i]);
            uint32_t det_q15 = 64u + (((uint32_t)s->lead_det * 520u) >> 10);
            v->note = (uint8_t)syn_clamp(notes[i], 24, 108);
            v->stage = SYN_ST_ATK;
            v->gate = 1u;
            v->age = ++s->lead_age_ctr;
            v->inc0 = base;
            v->inc1 = (uint32_t)(((uint64_t)base * (32768u + det_q15)) >> 15);
            v->fenv_q24 = SYN_ENV_MAX_Q24;
            if (v->env_q24 < (1024u << 9)) v->env_q24 = 0u;
        }
    } else {
        lead_alloc_voice(s, (int32_t)midi_note);
    }
}

void skr_synth_rel_lead(skr_synth_t *s, uint8_t midi_note)
{
    uint32_t i;
    if (!s) return;
    for (i = 0u; i < SYN_LEAD_VOICES; i++) {
        syn_lead_voice_t *v = &s->lv[i];
        if (v->stage != SYN_ST_IDLE && (midi_note == 0xFFu || v->note == midi_note)) {
            v->gate = 0u;
            v->stage = SYN_ST_REL;
        }
    }
}

void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead)
{
    uint32_t n, i;
    uint32_t do_bass, do_lead = 0u;
    int32_t b_lvl, l_lvl;
    uint32_t b_atk_st, b_dec_r, b_rel_r, b_sus_q24, b_f_r;
    uint32_t l_atk_st, l_dec_r, l_rel_r, l_sus_q24, l_f_r;
    int32_t b_sub_g, b_base_cut, b_res, l_base_cut, l_res;
    uint8_t oct_up;
    syn_svf_coef_t b_svf, l_svf;

    if (!s) return;
    do_bass = (s->bass_lvl > 0u && s->bass_stage != SYN_ST_IDLE) ? 1u : 0u;
    if (!skip_lead && s->lead_lvl > 0u) {
        for (i = 0u; i < SYN_LEAD_VOICES; i++) {
            if (s->lv[i].stage != SYN_ST_IDLE) { do_lead = 1u; break; }
        }
    }
    if (!do_bass && !do_lead) {
        s->bass_env = s->bass_fenv = 0;
        s->lead_env = s->lead_fenv = 0;
        return;
    }

    oct_up = (s->live_fx_mask & SYN_FX_OCT) ? 1u : 0u;

    /* ---- Bass per-block setup */
    b_lvl = (int32_t)(s->bass_lvl << 5);
    b_sub_g = (int32_t)(s->bass_sub << 4);
    b_atk_st = syn_atk_step_q24(s->bass_atk);
    b_dec_r  = syn_exp_rate(s->bass_dec, 40u);
    b_rel_r  = syn_exp_rate((uint16_t)(s->bass_dec >> 1), 35u);
    b_f_r    = syn_exp_rate(s->bass_dec, 65u);
    b_sus_q24 = ((uint32_t)s->bass_sus * (SYN_ENV_MAX_Q24 >> 10));
    b_res = syn_clamp((int32_t)s->bass_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 420 : 0), 0, 1023);
    b_base_cut = syn_clamp(340 + (((int32_t)s->bass_cut + (int32_t)s->mod_bass_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 380 : 0)) * 660 >> 10), 0, 1023);

    /* ---- Lead per-block setup (mode-aware ADSR) */
    l_lvl = (int32_t)(s->lead_lvl << 5);
    {
        uint16_t eff_atk = (s->lead_wave == LEAD_WAVE_FMBEL) ? (uint16_t)(s->lead_atk + 220u) : s->lead_atk;
        uint16_t eff_rel = (s->lead_wave == LEAD_WAVE_FMBEL) ? (uint16_t)(s->lead_rel + 260u) : s->lead_rel;
        if (eff_atk > 1023u) eff_atk = 1023u;
        if (eff_rel > 1023u) eff_rel = 1023u;
        l_atk_st = syn_atk_step_q24(eff_atk);
        if (s->lead_wave == LEAD_WAVE_PLUCK) {
            l_sus_q24 = SYN_ENV_MAX_Q24 >> 3;
            l_dec_r = syn_exp_rate((uint16_t)(s->lead_rel >> 1), 65u);
            l_rel_r = syn_exp_rate(eff_rel, 90u);
            l_f_r   = syn_exp_rate((uint16_t)(s->lead_rel >> 1), 55u);
        } else if (s->lead_wave == LEAD_WAVE_MINCH || s->lead_wave == LEAD_WAVE_5THPD) {
            /* EP Keys & Bell: percussive decay to medium sustain while held */
            l_sus_q24 = (s->lead_wave == LEAD_WAVE_5THPD) ? (SYN_ENV_MAX_Q24 >> 3) : (SYN_ENV_MAX_Q24 >> 1);
            l_dec_r = syn_exp_rate(eff_rel, 180u);
            l_rel_r = syn_exp_rate(eff_rel, 120u);
            l_f_r   = syn_exp_rate((uint16_t)(eff_rel >> 1), 70u);
        } else {
            /* Supersaw, Pad, Organ: full sustain while key is held */
            l_sus_q24 = (SYN_ENV_MAX_Q24 * 7u) >> 3;
            l_dec_r = syn_exp_rate(eff_rel, 140u);
            l_rel_r = syn_exp_rate(eff_rel, (s->lead_wave == LEAD_WAVE_ORGAN) ? 45u : 130u);
            l_f_r   = syn_exp_rate(eff_rel, 120u);
        }
    }
    l_res = syn_clamp((int32_t)s->lead_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 420 : 0), 0, 1023);
    l_base_cut = syn_clamp(360 + (((int32_t)s->lead_cut + (int32_t)s->mod_lead_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 380 : 0)) * 650 >> 10), 0, 1023);

    syn_svf_coef(&b_svf, b_base_cut, b_res);
    syn_svf_coef(&l_svf, l_base_cut, l_res);

    for (n = 0; n < n_frames; n++) {
        int32_t mix_l = 0, mix_r = 0;

        /* Refresh Cytomic TPT SVF coefficients every 16 frames (smooth filter sweeps, zero CPU spike) */
        if ((n & 15u) == 0u) {
            if (do_bass) {
                int32_t fmod = (((int32_t)(s->bass_fenv_q24 >> 9) * (int32_t)s->bass_fenv_amt) >> 15);
                int32_t pos = b_base_cut + ((fmod * 540) >> 10);
                syn_svf_coef(&b_svf, pos, b_res);
            }
            if (do_lead) {
                uint32_t max_fe = 0u;
                for (i = 0u; i < SYN_LEAD_VOICES; i++) {
                    if (s->lv[i].fenv_q24 > max_fe) max_fe = s->lv[i].fenv_q24;
                }
                int32_t fmod = (((int32_t)(max_fe >> 9) * (int32_t)s->lead_fenv_amt) >> 15);
                int32_t pos = l_base_cut + ((fmod * 520) >> 10);
                syn_svf_coef(&l_svf, pos, l_res);
            }
        }

        /* ---- Track 3: Monophonic Acid / 303 / Sub / Reese / FM Bass ---- */
        if (do_bass && s->bass_stage != SYN_ST_IDLE) {
            uint32_t b_inc;
            int32_t osc_l = 0, osc_r = 0, b_env15, lp;

            /* Step Q24 ADSR */
            if (s->bass_stage == SYN_ST_ATK) {
                s->bass_env_q24 += b_atk_st;
                if (s->bass_env_q24 >= SYN_ENV_MAX_Q24) {
                    s->bass_env_q24 = SYN_ENV_MAX_Q24;
                    s->bass_stage = SYN_ST_DEC;
                }
            } else if (s->bass_stage == SYN_ST_DEC) {
                s->bass_env_q24 = syn_decay_toward(s->bass_env_q24, b_sus_q24, b_dec_r);
                if (s->bass_env_q24 <= b_sus_q24) {
                    s->bass_stage = s->bass_gate ? SYN_ST_SUS : SYN_ST_REL;
                }
            } else if (s->bass_stage == SYN_ST_SUS) {
                s->bass_env_q24 = b_sus_q24;
                if (!s->bass_gate) s->bass_stage = SYN_ST_REL;
            } else { /* REL */
                s->bass_env_q24 = syn_decay_toward(s->bass_env_q24, 0u, b_rel_r);
                if (s->bass_env_q24 == 0u) s->bass_stage = SYN_ST_IDLE;
            }
            s->bass_fenv_q24 = syn_decay_toward(s->bass_fenv_q24, 0u, b_f_r);

            if (s->bass_inc != s->bass_tgt_inc) {
                int32_t diff = (int32_t)s->bass_tgt_inc - (int32_t)s->bass_inc;
                int32_t step = diff >> 8;
                s->bass_inc = (step == 0) ? s->bass_tgt_inc : (uint32_t)((int32_t)s->bass_inc + step);
            }
            b_inc = oct_up ? (s->bass_inc << 1) : s->bass_inc;
            s->bass_ph += b_inc;
            s->bass_ph2 += (b_inc >> 1);
            s->bass_pwm_ph += 110000u; /* ~1.1 Hz subtle PWM */

            if (s->bass_wave == BASS_WAVE_SUB) {
                /* 0: ACID — PolyBLEP Saw */
                osc_l = syn_poly_saw_q15(s->bass_ph, b_inc);
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_SAW) {
                /* 1: 303SQ — PWM Square */
                uint32_t pw = 0x58000000u + (uint32_t)(SKR_SINE_Q15[(s->bass_pwm_ph >> 24) & 255u] << 14);
                osc_l = syn_poly_pulse_q15(s->bass_ph, b_inc, pw);
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_SQR) {
                /* 2: SUB808 — Warm Saturated Sub + Tri body */
                int32_t s_wave = SKR_SINE_Q15[(s->bass_ph >> 24) & 255u];
                int32_t tri = (int32_t)(s->bass_ph >> 16);
                tri = (tri < 32768) ? (tri * 2 - 32767) : (98302 - tri * 2);
                osc_l = syn_tanh_q15(((s_wave * 3 + tri) >> 2) + (s_wave >> 2));
                osc_r = osc_l;
            } else if (s->bass_wave == BASS_WAVE_FMACD) {
                /* 3: REESE — Stereo detuned dual PolyBLEP Saws */
                uint32_t inc2 = b_inc + (b_inc >> 7);
                int32_t s1 = syn_poly_saw_q15(s->bass_ph, b_inc);
                int32_t s2;
                s->bass_mod_ph += inc2;
                s2 = syn_poly_saw_q15(s->bass_mod_ph, inc2);
                osc_l = (s1 * 3 + s2) >> 2;
                osc_r = (s2 * 3 + s1) >> 2;
            } else {
                /* 4: FMBAS — Classic 2-Op DX/Lately slap FM bass */
                int32_t m, fenv15 = (int32_t)(s->bass_fenv_q24 >> 9);
                s->bass_mod_ph += (b_inc << 1);
                m = (SKR_SINE_Q15[(s->bass_mod_ph >> 24) & 255u] * (8192 + ((fenv15 * 3) >> 2))) >> 15;
                osc_l = SKR_SINE_Q15[((s->bass_ph >> 24) + (uint32_t)(m >> 8)) & 255u];
                osc_r = osc_l;
            }

            if (b_sub_g > 0 && s->bass_wave != BASS_WAVE_SQR) {
                int32_t sub = SKR_SINE_Q15[(s->bass_ph2 >> 24) & 255u];
                int32_t add = (sub * b_sub_g) >> 15;
                osc_l = syn_clamp(osc_l + add, -32767, 32767);
                osc_r = syn_clamp(osc_r + add, -32767, 32767);
            }

            {
                int32_t mono_in = (osc_l + osc_r) >> 1;
                lp = syn_svf_lp(mono_in, &b_svf, &s->bass_ic1, &s->bass_ic2);
                b_env15 = (int32_t)(s->bass_env_q24 >> 9);
                lp = (((lp * b_env15) >> 15) * b_lvl) >> 15;
                lp = (lp * (int32_t)s->bass_acc_q4) >> 4;
                if (s->bass_wave == BASS_WAVE_FMACD) {
                    int32_t diff = ((osc_l - osc_r) >> 2);
                    diff = (((diff * b_env15) >> 15) * b_lvl) >> 15;
                    mix_l += syn_clamp(lp + diff, -32767, 32767);
                    mix_r += syn_clamp(lp - diff, -32767, 32767);
                } else {
                    mix_l += lp;
                    mix_r += lp;
                }
            }
        }

        /* ---- Track 4: 3-Voice Polyphonic Synth (Supersaw / Pad / EP Keys / Bell / Pluck / Organ) ---- */
        if (do_lead) {
            int32_t sum_l = 0, sum_r = 0;
            for (i = 0u; i < SYN_LEAD_VOICES; i++) {
                syn_lead_voice_t *v = &s->lv[i];
                uint32_t i0, i1;
                int32_t vo = 0, e15;
                if (v->stage == SYN_ST_IDLE) continue;

                /* Step voice ADSR */
                if (v->stage == SYN_ST_ATK) {
                    v->env_q24 += l_atk_st;
                    if (v->env_q24 >= SYN_ENV_MAX_Q24) {
                        v->env_q24 = SYN_ENV_MAX_Q24;
                        v->stage = SYN_ST_DEC;
                    }
                } else if (v->stage == SYN_ST_DEC) {
                    v->env_q24 = syn_decay_toward(v->env_q24, l_sus_q24, l_dec_r);
                    if (v->env_q24 <= l_sus_q24) {
                        v->stage = v->gate ? SYN_ST_SUS : SYN_ST_REL;
                    }
                } else if (v->stage == SYN_ST_SUS) {
                    v->env_q24 = l_sus_q24;
                    if (!v->gate) v->stage = SYN_ST_REL;
                } else {
                    v->env_q24 = syn_decay_toward(v->env_q24, 0u, l_rel_r);
                    if (v->env_q24 == 0u) { v->stage = SYN_ST_IDLE; continue; }
                }
                v->fenv_q24 = syn_decay_toward(v->fenv_q24, 0u, l_f_r);

                i0 = oct_up ? (v->inc0 << 1) : v->inc0;
                i1 = oct_up ? (v->inc1 << 1) : v->inc1;
                v->ph0 += i0;
                v->ph1 += i1;

                if (s->lead_wave == LEAD_WAVE_DETUNE || s->lead_wave == LEAD_WAVE_FMBEL) {
                    /* 0: SUPRSW or 1: PAD — warm detuned dual PolyBLEP Saw + Triangle blend */
                    int32_t s0 = syn_poly_saw_q15(v->ph0, i0);
                    int32_t s1 = syn_poly_saw_q15(v->ph1, i1);
                    vo = (s0 + s1) >> 1;
                    if (s->lead_wave == LEAD_WAVE_FMBEL) {
                        int32_t tr = (int32_t)(v->ph0 >> 16);
                        tr = (tr < 32768) ? (tr * 2 - 32767) : (98302 - tr * 2);
                        vo = (vo * 2 + tr) / 3;
                    }
                } else if (s->lead_wave == LEAD_WAVE_MINCH) {
                    /* 2: EPKEYS — DX Rhodes FM chime + warm fundamental */
                    int32_t fe15 = (int32_t)(v->fenv_q24 >> 9);
                    int32_t tine_m, body;
                    v->mod_ph += (i0 * 7u);
                    tine_m = (SKR_SINE_Q15[(v->mod_ph >> 24) & 255u] * fe15) >> 15;
                    body = SKR_SINE_Q15[((v->ph0 >> 24) + (uint32_t)(tine_m >> 10)) & 255u];
                    vo = syn_clamp((body * 3 + SKR_SINE_Q15[(v->ph1 >> 24) & 255u]) >> 2, -32767, 32767);
                } else if (s->lead_wave == LEAD_WAVE_5THPD) {
                    /* 3: BELL — Crystalline 3.5x FM metallic bell */
                    int32_t fe15 = (int32_t)(v->fenv_q24 >> 9);
                    int32_t m;
                    v->mod_ph += ((i0 * 7u) >> 1);
                    m = (SKR_SINE_Q15[(v->mod_ph >> 24) & 255u] * fe15) >> 15;
                    vo = SKR_SINE_Q15[((v->ph0 >> 24) + (uint32_t)(m >> 8)) & 255u];
                } else if (s->lead_wave == LEAD_WAVE_PLUCK) {
                    /* 4: PLUCK — Bright Saw + Pulse blend through snappy SVF */
                    int32_t sw = syn_poly_saw_q15(v->ph0, i0);
                    int32_t sq = syn_poly_pulse_q15(v->ph1, i1, 0x60000000u);
                    vo = (sw + sq) >> 1;
                } else {
                    /* 5: ORGAN — 4-Drawbar additive organ (0.5x + 1x + 2x + 3x) */
                    uint32_t p = v->ph0;
                    int32_t d16 = SKR_SINE_Q15[(p >> 25) & 255u];
                    int32_t d8  = SKR_SINE_Q15[(p >> 24) & 255u];
                    int32_t d4  = SKR_SINE_Q15[(p >> 23) & 255u];
                    int32_t d22 = SKR_SINE_Q15[((p * 3u) >> 24) & 255u];
                    vo = (d16 + d8 * 2 + d4 + (d22 >> 1)) >> 2;
                }

                e15 = (int32_t)(v->env_q24 >> 9);
                vo = (vo * e15) >> 15;
                sum_l += (vo * (256 - (int32_t)v->pan_q8)) >> 8;
                sum_r += (vo * (int32_t)v->pan_q8) >> 8;
            }

            {
                int32_t lpl = syn_svf_lp(syn_clamp(sum_l, -32767, 32767), &l_svf, &s->lead_ic1_l, &s->lead_ic2_l);
                int32_t lpr = syn_svf_lp(syn_clamp(sum_r, -32767, 32767), &l_svf, &s->lead_ic1_r, &s->lead_ic2_r);
                mix_l += (lpl * l_lvl) >> 15;
                mix_r += (lpr * l_lvl) >> 15;
            }
        }

        if (s->live_fx_mask & SYN_FX_DRIVE) {
            mix_l = syn_tanh_q15((mix_l * 7) >> 2);
            mix_r = syn_tanh_q15((mix_r * 7) >> 2);
        }

        out_lr[2u * n]      = syn_clamp(out_lr[2u * n] + mix_l, -32767, 32767);
        out_lr[2u * n + 1u] = syn_clamp(out_lr[2u * n + 1u] + mix_r, -32767, 32767);
    }

    /* Update Q15 telemetry mirrors */
    s->bass_env  = (int32_t)(s->bass_env_q24  >> 9);
    s->bass_fenv = (int32_t)(s->bass_fenv_q24 >> 9);
    {
        uint32_t max_e = 0u, max_fe = 0u;
        for (i = 0u; i < SYN_LEAD_VOICES; i++) {
            if (s->lv[i].env_q24 > max_e) max_e = s->lv[i].env_q24;
            if (s->lv[i].fenv_q24 > max_fe) max_fe = s->lv[i].fenv_q24;
        }
        s->lead_env  = (int32_t)(max_e >> 9);
        s->lead_fenv = (int32_t)(max_fe >> 9);
    }
}
