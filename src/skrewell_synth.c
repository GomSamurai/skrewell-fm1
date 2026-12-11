/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1: Algorithmic Companion Synths (Bass + Poly/Chord Lead). */
#include "skrewell_synth.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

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
        int32_t oct = cur / 12;
        int32_t semi = cur - oct * 12;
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
    s->bass_ph = s->bass_ph2 = s->bass_mod_ph = 0u;
    s->bass_env = s->bass_fenv = 0;
    s->bass_ic1 = s->bass_ic2 = 0;
    s->bass_slide = 0u;
    s->lead_ph[0] = s->lead_ph[1] = s->lead_ph[2] = s->lead_mod_ph = 0u;
    s->lead_env = s->lead_fenv = 0;
    s->lead_ic1_l = s->lead_ic2_l = s->lead_ic1_r = s->lead_ic2_r = 0;
}

void skr_synth_init(skr_synth_t *s)
{
    memset(s, 0, sizeof(*s));
    s->to_fx = 1u;
    s->bass_wave = BASS_WAVE_SAW;
    s->bass_cut = 420u;
    s->bass_res = 540u;
    s->bass_dec = 480u;
    s->bass_sub = 240u;
    s->bass_lvl = 840u;
    s->bass_tgt_inc = s->bass_inc = syn_note_inc(41); /* F2 */

    s->lead_wave = LEAD_WAVE_MINCH;
    s->lead_cut = 620u;
    s->lead_res = 280u;
    s->lead_det = 340u;
    s->lead_rel = 520u;
    s->lead_lvl = 780u;
    s->lead_inc[0] = syn_note_inc(65);
    s->lead_inc[1] = syn_note_inc(68);
    s->lead_inc[2] = syn_note_inc(72);
    skr_synth_reset(s);
}

void skr_synth_trig_bass(skr_synth_t *s, uint8_t midi_note, uint8_t accent, uint8_t slide)
{
    uint32_t inc = syn_note_inc((int32_t)midi_note);
    s->bass_tgt_inc = inc;
    s->bass_slide = slide ? 1u : 0u;
    if (!slide || s->bass_inc == 0u) {
        s->bass_inc = inc;
    }
    s->bass_env = accent ? 32767 : 26500;
    s->bass_fenv = accent ? 32767 : 21000;
}

void skr_synth_trig_lead(skr_synth_t *s, uint8_t midi_note, uint8_t chord_flag, uint8_t scale_id)
{
    uint32_t base = syn_note_inc((int32_t)midi_note);
    uint32_t det = 128u + (((uint32_t)s->lead_det) >> 1); /* 128..639 out of 32768 */
    if (s->lead_wave == LEAD_WAVE_MINCH || chord_flag) {
        s->lead_inc[0] = base;
        s->lead_inc[1] = syn_note_inc(syn_scale_step((int32_t)midi_note, scale_id, 2));
        s->lead_inc[2] = syn_note_inc(syn_scale_step((int32_t)midi_note, scale_id, 4));
    } else if (s->lead_wave == LEAD_WAVE_5THPD) {
        s->lead_inc[0] = base;
        s->lead_inc[1] = syn_note_inc((int32_t)midi_note + 7);
        s->lead_inc[2] = syn_note_inc((int32_t)midi_note + 12);
    } else {
        s->lead_inc[0] = base;
        s->lead_inc[1] = (uint32_t)(((uint64_t)base * (32768u + det)) >> 15);
        s->lead_inc[2] = (uint32_t)(((uint64_t)base * (32768u - det)) >> 15);
    }
    s->lead_env = 28500;
    s->lead_fenv = 29000;
}

void skr_synth_render(skr_synth_t *s, int32_t *out_lr, uint32_t n_frames, uint8_t skip_lead)
{
    uint32_t n;
    uint32_t do_bass, do_lead;

    if (!s) return;
    do_bass = (s->bass_lvl > 0u && s->bass_env > 16) ? 1u : 0u;
    do_lead = (!skip_lead && s->lead_lvl > 0u && s->lead_env > 16) ? 1u : 0u;
    if (!do_bass && !do_lead) return;

    /* Bass per-block setup */
    int32_t b_lvl = (int32_t)(s->bass_lvl << 5);
    int32_t b_sub = (int32_t)(s->bass_sub << 4);
    int32_t b_dec = 32550 + ((int32_t)s->bass_dec >> 3); /* ~32550..32677 */
    int32_t b_fdec = 32400 + ((int32_t)s->bass_dec >> 2);
    int32_t eff_b_res = (int32_t)s->bass_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 420 : 0);
    if (eff_b_res > 1023) eff_b_res = 1023;
    int32_t b_damp_q15 = 30000 - (eff_b_res * 24);
    if (b_damp_q15 < 5200) b_damp_q15 = 5200;
    int32_t b_base_cut = syn_clamp((int32_t)s->bass_cut + (int32_t)s->mod_bass_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 420 : 0), 0, 1023);

    /* Lead per-block setup (resonant 2-pole Chamberlin LP + Pluck snappy decay) */
    int32_t l_lvl = (int32_t)(s->lead_lvl << 5);
    int32_t l_dec = (s->lead_wave == LEAD_WAVE_PLUCK)
                    ? (32100 + ((int32_t)s->lead_rel >> 1))
                    : (32590 + ((int32_t)s->lead_rel >> 3));
    int32_t l_fdec = (s->lead_wave == LEAD_WAVE_PLUCK) ? 32120 : 32480;
    int32_t l_base_cut = syn_clamp((int32_t)s->lead_cut + (int32_t)s->mod_lead_cut +
                                   ((s->live_fx_mask & SYN_FX_OPEN) ? 420 : 0), 0, 1023);
    int32_t eff_l_res = (int32_t)s->lead_res + ((s->live_fx_mask & SYN_FX_SCREAM) ? 420 : 0);
    if (eff_l_res > 1023) eff_l_res = 1023;
    int32_t l_damp_q15 = 30000 - (eff_l_res * 22);
    if (l_damp_q15 < 6500) l_damp_q15 = 6500;
    uint8_t oct_up = (s->live_fx_mask & SYN_FX_OCT) ? 1u : 0u;

    for (n = 0; n < n_frames; n++) {
        int32_t mix_l = 0, mix_r = 0;

        /* ---- Track 3: Monophonic Acid / Sub / Reese Bass ---- */
        if (do_bass && s->bass_env > 16) {
            int32_t osc, cut_q15, bp, lp;
            uint32_t b_inc;
            if (s->bass_inc != s->bass_tgt_inc) {
                int32_t diff = (int32_t)s->bass_tgt_inc - (int32_t)s->bass_inc;
                int32_t step = diff >> 8;
                if (step == 0) s->bass_inc = s->bass_tgt_inc;
                else           s->bass_inc = (uint32_t)((int32_t)s->bass_inc + step);
            }
            b_inc = oct_up ? (s->bass_inc << 1) : s->bass_inc;
            s->bass_ph += b_inc;

            if (s->bass_wave == BASS_WAVE_SUB) {
                osc = SKR_SINE_Q15[(s->bass_ph >> 24) & 255u];
                s->bass_ph2 += (b_inc >> 1);
            } else if (s->bass_wave == BASS_WAVE_SAW) {
                osc = syn_poly_saw_q15(s->bass_ph, b_inc);
                s->bass_ph2 += (b_inc >> 1);
            } else if (s->bass_wave == BASS_WAVE_SQR) {
                osc = (int32_t)SKR_PULSE_Q14[(s->bass_ph >> 24) & 255u] << 1;
                s->bass_ph2 += (b_inc >> 1);
            } else if (s->bass_wave == BASS_WAVE_FMACD) {
                int32_t m;
                s->bass_mod_ph += (b_inc << 1);
                s->bass_ph2 += (b_inc >> 1);
                m = (SKR_SINE_Q15[(s->bass_mod_ph >> 24) & 255u] * s->bass_fenv) >> 15;
                osc = SKR_SINE_Q15[((s->bass_ph >> 24) + (uint32_t)(m >> 9)) & 255u];
            } else { /* BASS_WAVE_REESE */
                uint32_t inc2 = b_inc + (b_inc >> 7);
                s->bass_ph2 += inc2;
                osc = (syn_poly_saw_q15(s->bass_ph, b_inc) + syn_poly_saw_q15(s->bass_ph2, inc2)) >> 1;
            }

            if (b_sub > 0 && s->bass_wave != BASS_WAVE_REESE) {
                int32_t sub = SKR_SINE_Q15[(s->bass_ph2 >> 24) & 255u];
                osc = syn_clamp(osc + ((sub * b_sub) >> 15), -32767, 32767);
            }

            cut_q15 = 1800 + (b_base_cut * 18) + ((s->bass_fenv * 12000) >> 15);
            if (cut_q15 > 20500) cut_q15 = 20500;

            /* Chamberlin 2-pole resonant LP filter */
            lp = syn_clamp(s->bass_ic2 + ((cut_q15 * s->bass_ic1) >> 15), -32767, 32767);
            {
                int32_t fb_in = syn_clamp(osc - lp - ((b_damp_q15 * s->bass_ic1) >> 15), -32767, 32767);
                bp = syn_clamp(s->bass_ic1 + ((cut_q15 * fb_in) >> 15), -32767, 32767);
            }
            s->bass_ic1 = bp;
            s->bass_ic2 = lp;

            lp = ((lp * s->bass_env) >> 15);
            lp = (lp * b_lvl) >> 15;
            mix_l += lp;
            mix_r += lp;
            s->bass_env = (s->bass_env * b_dec) >> 15;
            s->bass_fenv = (s->bass_fenv * b_fdec) >> 15;
        } else if (do_bass) {
            s->bass_env = 0;
        }

        /* ---- Track 4: 3-Osc Paraphonic Chord / Bell / Pluck Lead ---- */
        if (do_lead && s->lead_env > 16) {
            int32_t o0, o1, o2, ll, lr, l_cut_q15, lpl, bpl, lpr, bpr;
            uint32_t li0 = oct_up ? (s->lead_inc[0] << 1) : s->lead_inc[0];
            uint32_t li1 = oct_up ? (s->lead_inc[1] << 1) : s->lead_inc[1];
            uint32_t li2 = oct_up ? (s->lead_inc[2] << 1) : s->lead_inc[2];
            s->lead_ph[0] += li0;
            s->lead_ph[1] += li1;
            s->lead_ph[2] += li2;

            if (s->lead_wave == LEAD_WAVE_FMBEL) {
                int32_t m;
                s->lead_mod_ph += (li0 * 3u);
                m = (SKR_SINE_Q15[(s->lead_mod_ph >> 24) & 255u] * s->lead_env) >> 15;
                o0 = SKR_SINE_Q15[((s->lead_ph[0] >> 24) + (uint32_t)(m >> 9)) & 255u];
                o1 = SKR_SINE_Q15[((s->lead_ph[1] >> 24) + (uint32_t)(m >> 10)) & 255u];
                o2 = SKR_SINE_Q15[(s->lead_ph[2] >> 24) & 255u];
            } else {
                o0 = syn_poly_saw_q15(s->lead_ph[0], li0);
                o1 = syn_poly_saw_q15(s->lead_ph[1], li1);
                o2 = syn_poly_saw_q15(s->lead_ph[2], li2);
            }

            /* Stereo triad pan spread + 2-pole resonant Chamberlin LP */
            ll = syn_clamp((o0 + o1 + (o2 >> 1)) >> 1, -32767, 32767);
            lr = syn_clamp((o0 + o2 + (o1 >> 1)) >> 1, -32767, 32767);
            l_cut_q15 = 1600 + (l_base_cut * 17) + ((s->lead_fenv * 10500) >> 15);
            if (l_cut_q15 > 20500) l_cut_q15 = 20500;

            lpl = syn_clamp(s->lead_ic2_l + ((l_cut_q15 * s->lead_ic1_l) >> 15), -32767, 32767);
            bpl = syn_clamp(s->lead_ic1_l + ((l_cut_q15 * syn_clamp(ll - lpl - ((l_damp_q15 * s->lead_ic1_l) >> 15), -32767, 32767)) >> 15), -32767, 32767);
            s->lead_ic1_l = bpl;
            s->lead_ic2_l = lpl;

            lpr = syn_clamp(s->lead_ic2_r + ((l_cut_q15 * s->lead_ic1_r) >> 15), -32767, 32767);
            bpr = syn_clamp(s->lead_ic1_r + ((l_cut_q15 * syn_clamp(lr - lpr - ((l_damp_q15 * s->lead_ic1_r) >> 15), -32767, 32767)) >> 15), -32767, 32767);
            s->lead_ic1_r = bpr;
            s->lead_ic2_r = lpr;

            ll = (((lpl * s->lead_env) >> 15) * l_lvl) >> 15;
            lr = (((lpr * s->lead_env) >> 15) * l_lvl) >> 15;
            mix_l += ll;
            mix_r += lr;
            s->lead_env = (s->lead_env * l_dec) >> 15;
            s->lead_fenv = (s->lead_fenv * l_fdec) >> 15;
        } else if (do_lead) {
            s->lead_env = 0;
        }

        if (s->live_fx_mask & SYN_FX_DRIVE) {
            int32_t dl = syn_clamp((mix_l * 7) >> 2, -65535, 65535);
            int32_t dr = syn_clamp((mix_r * 7) >> 2, -65535, 65535);
            int32_t nl = syn_clamp(dl >> 1, -32767, 32767);
            int32_t nr = syn_clamp(dr >> 1, -32767, 32767);
            nl = nl - ((((nl * nl) >> 15) * nl) >> 16);
            nr = nr - ((((nr * nr) >> 15) * nr) >> 16);
            mix_l = syn_clamp(nl << 1, -32767, 32767);
            mix_r = syn_clamp(nr << 1, -32767, 32767);
        }

        out_lr[2u * n]      = syn_clamp(out_lr[2u * n] + mix_l, -32767, 32767);
        out_lr[2u * n + 1u] = syn_clamp(out_lr[2u * n + 1u] + mix_r, -32767, 32767);
    }
}
