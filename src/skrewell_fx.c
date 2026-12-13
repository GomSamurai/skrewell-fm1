/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1 fixed-point FX rack + Spectrum 12.
 * Strict JieLi pi32v2 compliance:
 *   - No float / double / libm
 *   - No 64-bit division or modulo
 *   - No constants in 0xFFC00000..0xFFCFFFFF
 */
#include "skrewell_fx.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

static int32_t fx_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t fx_clamp_u32(int32_t v, uint32_t hi)
{
    if (v <= 0) return 0u;
    return (uint32_t)v > hi ? hi : (uint32_t)v;
}

static uint32_t fx_xorshift(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0x51A7F00Du;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int32_t fx_tanh_q15(int32_t x_q14)
{
    int32_t neg = 0, ax, idx, frac, y;
    if (x_q14 < 0) { neg = 1; ax = -x_q14; } else { ax = x_q14; }
    if (ax >= 65536) return neg ? -32767 : 32767;
    idx = ax >> 8;
    frac = ax & 255;
    y = (int32_t)SKR_TANH_Q15[idx] +
        ((((int32_t)SKR_TANH_Q15[idx + 1] - (int32_t)SKR_TANH_Q15[idx]) * frac) >> 8);
    return neg ? -y : y;
}

static uint16_t fx_tan_lut(uint32_t pos_0_1023)
{
    uint32_t p = pos_0_1023 > 1023u ? 1023u : pos_0_1023;
    uint32_t q8 = (p * 255u) >> 2;
    uint32_t idx = q8 >> 8;
    uint32_t frac = q8 & 255u;
    int32_t a = (int32_t)SKR_TAN_Q14[idx];
    int32_t b = (int32_t)SKR_TAN_Q14[idx + 1u];
    return (uint16_t)(a + (((b - a) * (int32_t)frac) >> 8));
}

/* Reverb prime buffer lengths & offsets (sum = 9782 <= SKR_FX_REV_LEN 10240) */
static const uint16_t REV_COMB_LEN[8] = {887u, 997u, 1117u, 1231u, 911u, 1021u, 1141u, 1259u};
static const uint16_t REV_COMB_OFS[8] = {0u, 887u, 1884u, 3001u, 4232u, 5143u, 6164u, 7305u};
static const uint16_t REV_AP_LEN[4]   = {241u, 347u, 263u, 367u};
static const uint16_t REV_AP_OFS[4]   = {8564u, 8805u, 9152u, 9415u};

/* Euclidean 16-step trance-gate rhythm (5/16) */
static const uint16_t EUCLID_GATE_MASK = 0x9249u;

/* Decimated 1:4 1-pole crossover cutoffs in Q15 (for 12-band spectrum) */
static const uint16_t SPEC_COEF_Q15[SKR_SPEC_BANDS] = {
    210u, 340u, 540u, 860u, 1360u, 2150u, 3400u, 5300u, 8200u, 12600u, 19000u, 28000u
};

void skr_fx_reset(skr_fx_t *fx)
{
    fx->crush_cnt = 0u;
    fx->bus_env_q15 = 0;
    fx->crush_hold_l = fx->crush_hold_r = 0;
    fx->shim_hp_l = fx->shim_hp_r = fx->shim_prev_l = fx->shim_prev_r = 0;
    fx->tilt_ic1_l = fx->tilt_ic2_l = fx->tilt_ic1_r = fx->tilt_ic2_r = 0;
    fx->chorus_w = 0u;
    fx->chorus_ph = 0u;
    fx->gate_acc = 0u;
    fx->gate_step = 0u;
    fx->gate_env_q15 = 32767u;
    fx->pan_ph = 0u;
    fx->stut_w = 0u;
    fx->stut_freeze_anchor = 0u;
    fx->stut_play_pos = 0u;
    fx->stut_slice_len = 5512u;
    fx->tape_pos_q16 = 0;
    fx->tape_spd_q16 = 65536;
    fx->live_prev_mode = FX_LIVE_OFF;
    fx->live_mask = 0u;
    fx->chop_ph = 0u;
    fx->ring_ph = 0u;
    fx->pump_ph = 0u;
    fx->del_w = 0u;
    fx->del_cur_l_q8 = 5000u << 8;
    fx->del_cur_r_q8 = 3750u << 8;
    fx->del_lp_l = fx->del_lp_r = 0;
    memset(fx->rev_comb_pos, 0, sizeof(fx->rev_comb_pos));
    memset(fx->rev_comb_lp, 0, sizeof(fx->rev_comb_lp));
    memset(fx->rev_ap_pos, 0, sizeof(fx->rev_ap_pos));
    memset(fx->spec_lp, 0, sizeof(fx->spec_lp));
    memset((void *)fx->spec_band, 0, sizeof(fx->spec_band));
    if (fx->stut_buf)   memset(fx->stut_buf,   0, 2u * SKR_FX_STUT_LEN   * sizeof(int16_t));
    if (fx->del_buf)    memset(fx->del_buf,    0, 2u * SKR_FX_DEL_LEN    * sizeof(int16_t));
    if (fx->rev_buf)    memset(fx->rev_buf,    0, SKR_FX_REV_LEN * sizeof(int16_t));
    if (fx->chorus_buf) memset(fx->chorus_buf, 0, 2u * SKR_FX_CHORUS_LEN * sizeof(int16_t));
}

void skr_fx_init(skr_fx_t *fx,
                 int16_t (*stut_buf)[SKR_FX_STUT_LEN],
                 int16_t (*del_buf)[SKR_FX_DEL_LEN],
                 int16_t *rev_buf,
                 int16_t (*chorus_buf)[SKR_FX_CHORUS_LEN])
{
    memset(fx, 0, sizeof(*fx));
    fx->stut_buf = stut_buf;
    fx->del_buf = del_buf;
    fx->rev_buf = rev_buf;
    fx->chorus_buf = chorus_buf;
    fx->fx_rng = 0x7713BEEFu;

    fx->tilt = 512u;
    fx->tilt_res = 280u;
    fx->chorus_rate = 260u;
    fx->chorus_depth = 480u;
    fx->chorus_fbk = 0u;
    fx->delay_sync = 0u;
    fx->delay_time = 360u;
    fx->delay_fbk = 380u;
    fx->delay_damp = 450u;
    fx->rev_size = 680u;
    fx->rev_damp = 420u;
    fx->master_glue = 320u;
    skr_fx_reset(fx);
}

static inline int32_t wavefold_q15(int32_t x, uint32_t fold_amt)
{
    int32_t gain_q10 = 1024 + (int32_t)(fold_amt * 3u);
    int32_t v = (x * gain_q10) >> 10;
    while (v > 32767 || v < -32767) {
        if (v > 32767) v = 65534 - v;
        if (v < -32767) v = -65534 - v;
    }
    return v;
}

void skr_fx_update_spec(skr_fx_t *fx, const int16_t *wave_l, const int16_t *wave_r, uint32_t len)
{
    uint32_t n, b;
    if (!fx || !wave_l || !wave_r || !len) return;
    for (n = 0; n < len; n++) {
        int32_t x_m = ((int32_t)wave_l[n] + (int32_t)wave_r[n]) >> 1;
        for (b = 0; b < SKR_SPEC_BANDS; b++) {
            int32_t c = (int32_t)SPEC_COEF_Q15[b];
            int32_t diff = fx_clamp(x_m - fx->spec_lp[b], -65534, 65534);
            int32_t band_sig, mag;
            uint16_t cur, tgt;
            fx->spec_lp[b] += (diff * c) >> 15;
            if (b == 0u) band_sig = fx->spec_lp[0];
            else if (b == SKR_SPEC_BANDS - 1u) band_sig = x_m - fx->spec_lp[b - 1u];
            else band_sig = fx->spec_lp[b] - fx->spec_lp[b - 1u];
            mag = band_sig < 0 ? -band_sig : band_sig;
            if (b > 0u) mag <<= 1;
            cur = fx->spec_band[b];
            tgt = (uint16_t)(mag > 32767 ? 32767 : mag);
            if (tgt > cur) fx->spec_band[b] = tgt;
            else           fx->spec_band[b] = (uint16_t)((cur * 31u) >> 5);
        }
    }
}

void skr_fx_bus_limit(skr_fx_t *fx, int32_t *out_lr, uint32_t n_frames)
{
    uint32_t n;
    int32_t env;
    if (!fx || !out_lr || !n_frames) return;
    env = fx->bus_env_q15;
    for (n = 0u; n < n_frames; n++) {
        int32_t l = out_lr[2u * n], r = out_lr[2u * n + 1u];
        int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
        int32_t pk = al > ar ? al : ar;
        if (pk > env) env += (pk - env) >> 1;      /* immediate attack (half a sample away) */
        else          env -= (env - pk) >> 7;      /* ~80 ms release at 44.1 kHz */
        if (env > 32767) {
            int32_t g = (int32_t)(((int32_t)32767 << 15) / env);   /* gain, Q15 */
            l = (l * g) >> 15;
            r = (r * g) >> 15;
        }
        out_lr[2u * n]      = fx_clamp(l, -32767, 32767);
        out_lr[2u * n + 1u] = fx_clamp(r, -32767, 32767);
    }
    fx->bus_env_q15 = env;
}

void skr_fx_process(skr_fx_t *fx, int32_t *out_lr, uint32_t n_frames, uint32_t bpm)
{
    uint32_t n;
    uint32_t eff_drive = fx_clamp_u32((int32_t)fx->drive + (int32_t)fx->mod_drive, 1023u);
    uint32_t eff_crush = (fx->perf_flags & PERF_CRUSH_BLAST) ? 760u : fx->crush;
    uint32_t eff_tilt  = fx_clamp_u32((int32_t)fx->tilt  + (int32_t)fx->mod_tilt, 1023u);
    uint32_t eff_tres  = fx->tilt_res;

    if (fx->perf_flags & PERF_LP_DIVE) { eff_tilt = 110u; eff_tres = 760u; }
    else if (fx->perf_flags & PERF_HP_DROP) { eff_tilt = 910u; eff_tres = 760u; }

    uint32_t tilt_active = (eff_tilt < 490u || eff_tilt > 534u) ? 1u : 0u;
    uint32_t tilt_is_hp = (eff_tilt > 534u) ? 1u : 0u;
    uint32_t eff_del_mix = (fx->perf_flags & PERF_ECHO_THROW) ? 840u : fx->delay_mix;

    /* Combinable live colour stage: reuse the existing crush and tilt DSP, so a held key is just a forced
     * value, and add the two effects that did not exist (chop and ring). The exclusive core
     * (stutter/freeze/reverse/tape) is derived from the same mask by skr_fx_live_core(). */
    if (fx->live_mask) fx->live_mode = skr_fx_live_core(fx->live_mask);
    if (fx->live_mask & LFX_LPF)   { eff_tilt = 150u; tilt_active = 1u; tilt_is_hp = 0u; }
    if (fx->live_mask & LFX_HPF)   { eff_tilt = 880u; tilt_active = 1u; tilt_is_hp = 1u; }

    /* Ultra-fast bypass when no FX are engaged: only tap stutter ring & clamp */
    if (eff_drive == 0u && fx->fold == 0u && fx->shimmer == 0u && eff_crush == 0u &&
        !tilt_active && fx->chorus_mix == 0u && fx->gate_mode == FX_GATE_OFF &&
        fx->autopan == 0u && eff_del_mix == 0u && fx->rev_mix == 0u &&
        !(fx->live_mask & (LFX_CRUSH | LFX_CHOP | LFX_RING | LFX_PUMP)) &&
        fx->live_mode == FX_LIVE_OFF) {
        if (fx->live_prev_mode != FX_LIVE_OFF) fx->live_prev_mode = FX_LIVE_OFF;
        if (fx->tape_spd_q16 < 65536) {
            fx->tape_spd_q16 += (int32_t)(n_frames << 4);
            if (fx->tape_spd_q16 > 65536) fx->tape_spd_q16 = 65536;
        }
        if (fx->stut_buf) {
            uint16_t w = fx->stut_w;
            for (n = 0; n < n_frames; n++) {
                int32_t l = fx_clamp(out_lr[2u * n], -32767, 32767);
                int32_t r = fx_clamp(out_lr[2u * n + 1u], -32767, 32767);
                w = (uint16_t)((w + 1u) & SKR_FX_STUT_MASK);
                fx->stut_buf[0][w] = (int16_t)l;
                fx->stut_buf[1][w] = (int16_t)r;
                out_lr[2u * n]      = l;
                out_lr[2u * n + 1u] = r;
            }
            fx->stut_w = w;
        }
        return;
    }

    uint16_t a1_t = 0u, a2_t = 0u, a3_t = 0u, k_t = 16384u;
    if (tilt_active) {
        uint32_t cut_pos, res_q14 = 3276u + ((uint32_t)eff_tres * 11500u >> 10);
        uint32_t k = 2u * (16384u - res_q14), denom;
        uint16_t g;
        cut_pos = !tilt_is_hp ? (240u + ((eff_tilt * 740u) / 490u))
                              : (120u + (((eff_tilt - 535u) * 760u) / 488u));
        g = fx_tan_lut(cut_pos);
        denom = 16384u + (((uint32_t)g * ((uint32_t)g + k)) >> 14);
        a1_t = (uint16_t)((1u << 29) / denom);
        a2_t = (uint16_t)(((uint32_t)g * a1_t) >> 14);
        a3_t = (uint16_t)(((uint32_t)g * a2_t) >> 14);
        k_t = (uint16_t)k;
    }

    /* Live stutter/tape transition */
    uint32_t safe_bpm = bpm < 40u ? 40u : (bpm > 240u ? 240u : bpm);
    uint32_t beat_smp = (44100u * 60u) / safe_bpm;
    if (fx->live_mode != fx->live_prev_mode) {
        uint32_t slice = beat_smp;
        if (fx->live_mode == FX_LIVE_STUT_8)  slice = beat_smp >> 1;
        if (fx->live_mode == FX_LIVE_STUT_16) slice = beat_smp >> 2;
        if (fx->live_mode == FX_LIVE_STUT_32) slice = beat_smp >> 3;
        if (fx->live_mode == FX_LIVE_FREEZE)  slice = 6000u;
        if (fx->live_mode == FX_LIVE_REVERSE) slice = 16000u;
        /* The ring is 371 ms: a 1/4 at 120 BPM (500 ms) does not fit. Halve the slice until it does
         * (1/4 -> 1/8 -> 1/16) instead of clamping to a length that is not on the grid. */
        while (slice > SKR_FX_STUT_LEN - 8u) slice >>= 1;
        if (slice < 400u) slice = 400u;
        if (fx->live_prev_mode == FX_LIVE_OFF && fx->live_mode != FX_LIVE_OFF) {
            fx->stut_freeze_anchor = fx->stut_w;
            fx->stut_play_pos = 0u;
            fx->tape_pos_q16 = (int32_t)((fx->stut_w & SKR_FX_STUT_MASK) << 16);
            fx->tape_spd_q16 = 65536;
        }
        fx->stut_slice_len = slice;
        fx->live_prev_mode = fx->live_mode;
    }

    /* Chorus LFO increment (~0.15 Hz .. 6 Hz) */
    uint32_t ch_inc = 14600u + (((uint32_t)fx->chorus_rate * (uint32_t)fx->chorus_rate) >> 1);
    uint32_t ch_depth_smp = 20u + ((uint32_t)fx->chorus_depth * 180u >> 10);
    int32_t  ch_mix_q15 = (int32_t)fx->chorus_mix << 4;
    int32_t  ch_fbk_q15 = (int32_t)(fx->chorus_fbk > 800u ? 800u : fx->chorus_fbk) << 5;

    /* Rhythmic Trance Gate + Auto-Pan block setup */
    uint32_t gate_div_smp = beat_smp >> 1;
    if (fx->gate_mode == FX_GATE_16 || fx->gate_mode == FX_GATE_EUCLID || fx->gate_mode == FX_GATE_CHAOS)
        gate_div_smp = beat_smp >> 2;
    else if (fx->gate_mode == FX_GATE_32)
        gate_div_smp = beat_smp >> 3;
    if (gate_div_smp < 256u) gate_div_smp = 256u;
    uint32_t pan_inc = 20000u + (((uint32_t)fx->autopan * 180000u) >> 10);

    /* Delay & Reverb live in skr_fx_send_process(): they read their own send bus so a track can be sent to
     * the reverb without sending it to the delay (and vice versa). */

    for (n = 0; n < n_frames; n++) {
        int32_t l = fx_clamp(out_lr[2u * n], -32767, 32767);
        int32_t r = fx_clamp(out_lr[2u * n + 1u], -32767, 32767);

        /* ---- FX1: Drive / Wavefolder / Bitcrusher / Harmonic Shimmer ---- */
        if (eff_drive > 0u) {
            int32_t drv_gain = 4096 + (int32_t)(eff_drive * 16u);
            int32_t dl = fx_tanh_q15((l * drv_gain) >> 13);
            int32_t dr = fx_tanh_q15((r * drv_gain) >> 13);
            int32_t amt = (int32_t)(eff_drive << 4);
            l += ((dl - l) * amt) >> 14;
            r += ((dr - r) * amt) >> 14;
        }
        if (fx->fold > 0u) {
            int32_t fl = wavefold_q15(l, fx->fold), fr = wavefold_q15(r, fx->fold);
            int32_t amt = (int32_t)(fx->fold << 4);
            l += ((fl - l) * amt) >> 14;
            r += ((fr - r) * amt) >> 14;
        }
        if (fx->shimmer > 0u) {
            int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
            int32_t d_al = al - fx->shim_prev_l, d_ar = ar - fx->shim_prev_r;
            int32_t amt = (int32_t)(fx->shimmer << 4);
            int32_t lk_l = fx->shim_hp_l >> 5, lk_r = fx->shim_hp_r >> 5;
            if (fx->shim_hp_l > 0 && !lk_l) lk_l = 1;
            if (fx->shim_hp_r > 0 && !lk_r) lk_r = 1;
            fx->shim_prev_l = al; fx->shim_prev_r = ar;
            fx->shim_hp_l = fx_clamp(d_al + fx->shim_hp_l - lk_l, -32767, 32767);
            fx->shim_hp_r = fx_clamp(d_ar + fx->shim_hp_r - lk_r, -32767, 32767);
            l = fx_clamp(l + ((fx->shim_hp_l * amt) >> 15), -32767, 32767);
            r = fx_clamp(r + ((fx->shim_hp_r * amt) >> 15), -32767, 32767);
        }
        if (eff_crush > 0u) {
            uint16_t hold_n = (uint16_t)(1u + (eff_crush >> 6));
            uint32_t shift = eff_crush >> 7;
            if (fx->crush_cnt == 0u) {
                if (shift > 0u) {
                    uint32_t mask = ~((1u << (shift + 4u)) - 1u);
                    fx->crush_hold_l = (int32_t)((uint32_t)l & mask);
                    fx->crush_hold_r = (int32_t)((uint32_t)r & mask);
                } else {
                    fx->crush_hold_l = l; fx->crush_hold_r = r;
                }
            }
            fx->crush_cnt++;
            if (fx->crush_cnt >= hold_n) fx->crush_cnt = 0u;
            l = fx->crush_hold_l; r = fx->crush_hold_r;
        }

        /* ---- FX2: DJ Master Tilt Filter ---- */
        if (tilt_active) {
            int32_t v0l = l >> 1, v0r = r >> 1;
            int32_t v3l = v0l - fx->tilt_ic2_l;
            int32_t bpl = fx_clamp(((int32_t)a1_t * fx->tilt_ic1_l + (int32_t)a2_t * v3l) >> 15, -32767, 32767);
            int32_t lpl = fx_clamp(fx->tilt_ic2_l + (((int32_t)a2_t * fx->tilt_ic1_l + (int32_t)a3_t * v3l) >> 15), -32767, 32767);
            int32_t hpl = v0l - (((int32_t)k_t * bpl) >> 14) - lpl;
            fx->tilt_ic1_l = fx_clamp(bpl + bpl - fx->tilt_ic1_l, -32767, 32767);
            fx->tilt_ic2_l = fx_clamp(lpl + lpl - fx->tilt_ic2_l, -32767, 32767);

            int32_t v3r = v0r - fx->tilt_ic2_r;
            int32_t bpr = fx_clamp(((int32_t)a1_t * fx->tilt_ic1_r + (int32_t)a2_t * v3r) >> 15, -32767, 32767);
            int32_t lpr = fx_clamp(fx->tilt_ic2_r + (((int32_t)a2_t * fx->tilt_ic1_r + (int32_t)a3_t * v3r) >> 15), -32767, 32767);
            int32_t hpr = v0r - (((int32_t)k_t * bpr) >> 14) - lpr;
            fx->tilt_ic1_r = fx_clamp(bpr + bpr - fx->tilt_ic1_r, -32767, 32767);
            fx->tilt_ic2_r = fx_clamp(lpr + lpr - fx->tilt_ic2_r, -32767, 32767);

            l = fx_clamp((tilt_is_hp ? hpl : lpl) << 1, -32767, 32767);
            r = fx_clamp((tilt_is_hp ? hpr : lpr) << 1, -32767, 32767);
        }

        /* ---- FX3: Linearly Interpolated Stereo Chorus / Flanger ---- */
        if (fx->chorus_buf && fx->chorus_mix > 0u) {
            uint16_t cw = (uint16_t)((fx->chorus_w + 1u) & SKR_FX_CHORUS_MASK);
            int32_t s_l = SKR_SINE_Q15[(fx->chorus_ph >> 24) & 255u];
            int32_t s_r = SKR_SINE_Q15[((fx->chorus_ph >> 24) + 64u) & 255u];
            uint32_t d_l_q8 = ((40u + ch_depth_smp) << 8) + (uint32_t)(((s_l + 32768) * (int32_t)ch_depth_smp) >> 8);
            uint32_t d_r_q8 = ((40u + ch_depth_smp) << 8) + (uint32_t)(((s_r + 32768) * (int32_t)ch_depth_smp) >> 8);
            uint32_t i_l = d_l_q8 >> 8, f_l = d_l_q8 & 255u;
            uint32_t i_r = d_r_q8 >> 8, f_r = d_r_q8 & 255u;
            int32_t l0 = fx->chorus_buf[0][(cw - i_l) & SKR_FX_CHORUS_MASK];
            int32_t l1 = fx->chorus_buf[0][(cw - i_l - 1u) & SKR_FX_CHORUS_MASK];
            int32_t r0 = fx->chorus_buf[1][(cw - i_r) & SKR_FX_CHORUS_MASK];
            int32_t r1 = fx->chorus_buf[1][(cw - i_r - 1u) & SKR_FX_CHORUS_MASK];
            int32_t wet_l = l0 + (((l1 - l0) * (int32_t)f_l) >> 8);
            int32_t wet_r = r0 + (((r1 - r0) * (int32_t)f_r) >> 8);
            fx->chorus_buf[0][cw] = (int16_t)fx_clamp(l + ((wet_l * ch_fbk_q15) >> 15), -32767, 32767);
            fx->chorus_buf[1][cw] = (int16_t)fx_clamp(r + ((wet_r * ch_fbk_q15) >> 15), -32767, 32767);
            fx->chorus_w = cw;
            fx->chorus_ph += ch_inc;
            l = fx_clamp(l + (((wet_l - l) * ch_mix_q15) >> 15), -32767, 32767);
            r = fx_clamp(r + (((wet_r - r) * ch_mix_q15) >> 15), -32767, 32767);
        }

        /* ---- FX4: Rhythmic Trance Gate + Stereo Auto-Pan ---- */
        if (fx->gate_mode != FX_GATE_OFF) {
            uint8_t gate_open;
            fx->gate_acc++;
            if (fx->gate_acc >= gate_div_smp) {
                fx->gate_acc = 0u;
                fx->gate_step = (uint8_t)((fx->gate_step + 1u) & 15u);
            }
            if (fx->gate_mode == FX_GATE_EUCLID) {
                gate_open = (uint8_t)((EUCLID_GATE_MASK >> fx->gate_step) & 1u);
            } else if (fx->gate_mode == FX_GATE_CHAOS) {
                if (fx->gate_acc == 0u) fx->gate_step = (uint8_t)(fx_xorshift(&fx->fx_rng) & 1u);
                gate_open = fx->gate_step;
            } else {
                gate_open = (fx->gate_acc < (gate_div_smp >> 1)) ? 1u : 0u;
            }
            if (gate_open) {
                if (fx->gate_env_q15 < 32767u) {
                    fx->gate_env_q15 = (uint16_t)(fx->gate_env_q15 + 360u);
                    if (fx->gate_env_q15 > 32767u) fx->gate_env_q15 = 32767u;
                }
            } else {
                if (fx->gate_env_q15 > 180u) fx->gate_env_q15 = (uint16_t)(fx->gate_env_q15 - 180u);
                else fx->gate_env_q15 = 0u;
            }
            l = (l * (int32_t)fx->gate_env_q15) >> 15;
            r = (r * (int32_t)fx->gate_env_q15) >> 15;
        }
        if (fx->autopan > 0u) {
            int32_t sv = SKR_SINE_Q15[(fx->pan_ph >> 24) & 255u];
            int32_t depth_sv = (sv * (int32_t)fx->autopan) >> 10;
            int32_t gl = 32767 - (depth_sv > 0 ? depth_sv : 0);
            int32_t gr = 32767 + (depth_sv < 0 ? depth_sv : 0);
            fx->pan_ph += pan_inc;
            l = (l * gl) >> 15;
            r = (r * gr) >> 15;
        }

        /* ---- FX5: Live Stutter / Freeze / Reverse / Tape-Stop ---- */
        if (fx->stut_buf) {
            if (fx->live_mode == FX_LIVE_OFF) {
                uint16_t w = (uint16_t)((fx->stut_w + 1u) & SKR_FX_STUT_MASK);
                fx->stut_w = w;
                fx->stut_buf[0][w] = (int16_t)l;
                fx->stut_buf[1][w] = (int16_t)r;
                if (fx->tape_spd_q16 < 65536) {
                    fx->tape_spd_q16 += 16;
                    if (fx->tape_spd_q16 > 65536) fx->tape_spd_q16 = 65536;
                }
            } else if (fx->live_mode == FX_LIVE_TAPE_STOP) {
                uint32_t idx0 = ((uint32_t)(fx->tape_pos_q16 >> 16)) & SKR_FX_STUT_MASK;
                uint32_t idx1 = (idx0 + 1u) & SKR_FX_STUT_MASK;
                int32_t frac = (fx->tape_pos_q16 >> 8) & 255;
                int32_t al = fx->stut_buf[0][idx0], bl = fx->stut_buf[0][idx1];
                int32_t ar = fx->stut_buf[1][idx0], br = fx->stut_buf[1][idx1];
                int32_t spd_q15 = fx->tape_spd_q16 >> 1;
                l = ((al + (((bl - al) * frac) >> 8)) * spd_q15) >> 15;
                r = ((ar + (((br - ar) * frac) >> 8)) * spd_q15) >> 15;
                fx->tape_pos_q16 += fx->tape_spd_q16;
                if (fx->tape_spd_q16 > 0) {
                    fx->tape_spd_q16 -= 5;
                    if (fx->tape_spd_q16 < 0) fx->tape_spd_q16 = 0;
                }
            } else if (fx->live_mode == FX_LIVE_REVERSE) {
                uint32_t sl = fx->stut_slice_len;
                uint32_t rp = (fx->stut_freeze_anchor - fx->stut_play_pos) & SKR_FX_STUT_MASK;
                l = fx->stut_buf[0][rp];
                r = fx->stut_buf[1][rp];
                if (fx->stut_play_pos < 64u) {
                    l = (l * (int32_t)fx->stut_play_pos) >> 6;
                    r = (r * (int32_t)fx->stut_play_pos) >> 6;
                } else if (sl - fx->stut_play_pos < 64u) {
                    int32_t fade = (int32_t)(sl - fx->stut_play_pos);
                    l = (l * fade) >> 6; r = (r * fade) >> 6;
                }
                fx->stut_play_pos++;
                if (fx->stut_play_pos >= sl) fx->stut_play_pos = 0u;
            } else {
                uint32_t sl = fx->stut_slice_len;
                uint32_t base = (fx->stut_freeze_anchor - sl) & SKR_FX_STUT_MASK;
                uint32_t rp = (base + fx->stut_play_pos) & SKR_FX_STUT_MASK;
                l = fx->stut_buf[0][rp];
                r = fx->stut_buf[1][rp];
                if (fx->stut_play_pos < 48u) {
                    int32_t fade = (int32_t)fx->stut_play_pos * 682;
                    l = (l * fade) >> 15; r = (r * fade) >> 15;
                } else if (sl - fx->stut_play_pos < 48u) {
                    int32_t fade = (int32_t)(sl - fx->stut_play_pos) * 682;
                    l = (l * fade) >> 15; r = (r * fade) >> 15;
                }
                fx->stut_play_pos++;
                if (fx->stut_play_pos >= sl) fx->stut_play_pos = 0u;
            }
        }

        /* ---- FX5b: colour stage, AFTER the core. The crush has to come after the stutter or it would be
         * lost (the ring is not written while a core is replaying), and that order is what makes
         * "stutter 32 + 8-bit" actually sound like both. ---- */
        if (fx->live_mask & (LFX_CRUSH | LFX_CHOP | LFX_RING | LFX_PUMP)) {
            if (fx->live_mask & LFX_CRUSH) { l &= ~0x7FF; r &= ~0x7FF; }
            if (fx->live_mask & LFX_CHOP) {
                fx->chop_ph += 389566u;                  /* ~2 Hz square gate */
                if (fx->chop_ph & 0x80000000u) { l = 0; r = 0; }
            }
            if (fx->live_mask & LFX_RING) {
                uint32_t t = fx->ring_ph >> 16;          /* triangle, -32768..32767 */
                int32_t s = (t < 32768u) ? ((int32_t)t * 2 - 32768) : (98304 - (int32_t)t * 2);
                fx->ring_ph += 21434000u;                /* 220 Hz */
                l = (l * s) >> 15;
                r = (r * s) >> 15;
            }
            if (fx->live_mask & LFX_PUMP) {
                uint32_t t = fx->pump_ph >> 16;
                int32_t s = (t < 32768u) ? ((int32_t)t * 2 - 32768) : (98304 - (int32_t)t * 2);
                int32_t g = 26214 + ((s * 6553) >> 15);  /* 0.6 .. 1.0: a real duck, like a sidechain */
                fx->pump_ph += 779000u;                  /* ~8 Hz */
                l = (l * g) >> 15;
                r = (r * g) >> 15;
            }
        }

        out_lr[2u * n]      = l;
        out_lr[2u * n + 1u] = r;
    }
}

void skr_fx_send_process(skr_fx_t *fx, const int32_t *send_lr, int32_t *out_lr, uint32_t n_frames, uint32_t bpm)
{
    uint32_t n, safe_bpm, beat_smp;
    uint32_t del_smp_l, del_smp_r, del_tgt_l_q8, del_tgt_r_q8;
    int32_t del_fbk_q15, del_damp_q15, del_mix_q15, rev_fbk_q15, rev_damp_q15, rev_mix_q15;
    if (!fx || !send_lr || !out_lr || !fx->del_buf || !fx->rev_buf) return;
    safe_bpm = bpm < 40u ? 40u : (bpm > 240u ? 240u : bpm);
    beat_smp = (44100u * 60u) / safe_bpm;

    del_smp_l = 1200u + (((uint32_t)fx->delay_time * 14800u) >> 10);
    if (fx->delay_sync == 1u)      del_smp_l = beat_smp >> 2;
    else if (fx->delay_sync == 2u) del_smp_l = beat_smp >> 1;
    else if (fx->delay_sync == 3u) del_smp_l = (beat_smp * 3u) >> 2;
    else if (fx->delay_sync >= 4u) del_smp_l = beat_smp;
    while (del_smp_l > SKR_FX_DEL_LEN - 8u) del_smp_l >>= 1;
    if (del_smp_l < 256u) del_smp_l = 256u;
    del_smp_r = (del_smp_l * 3u) >> 2;
    del_tgt_l_q8 = del_smp_l << 8;
    del_tgt_r_q8 = del_smp_r << 8;
    del_fbk_q15 = (int32_t)((fx->perf_flags & PERF_ECHO_THROW) ? 840u : fx->delay_fbk) << 5;
    del_damp_q15 = 32767 - ((int32_t)fx->delay_damp * 28);
    del_mix_q15 = (int32_t)((fx->perf_flags & PERF_ECHO_THROW) ? 840u : fx->delay_mix) << 5;
    rev_fbk_q15 = 24000 + ((int32_t)fx->rev_size * 7);
    rev_damp_q15 = (int32_t)fx->rev_damp * 26;
    rev_mix_q15 = (int32_t)fx->rev_mix << 5;

    for (n = 0; n < n_frames; n++) {
        int32_t in_l = fx_clamp(send_lr[2u * n], -32767, 32767);
        int32_t in_r = fx_clamp(send_lr[2u * n + 1u], -32767, 32767);
        int32_t l = in_l, r = in_r;

        /* ---- FX6: Slewed Stereo Ping-Pong Delay ---- */
        if (del_mix_q15 > 0) {
            uint16_t dw = (uint16_t)((fx->del_w + 1u) & SKR_FX_DEL_MASK);
            uint32_t il, fl, ir, fr;
            int32_t a0, a1, tap_l, tap_r, fb_l, fb_r;

            fx->del_cur_l_q8 = (uint32_t)((int32_t)fx->del_cur_l_q8 + (((int32_t)del_tgt_l_q8 - (int32_t)fx->del_cur_l_q8) >> 10));
            fx->del_cur_r_q8 = (uint32_t)((int32_t)fx->del_cur_r_q8 + (((int32_t)del_tgt_r_q8 - (int32_t)fx->del_cur_r_q8) >> 10));
            il = fx->del_cur_l_q8 >> 8; fl = fx->del_cur_l_q8 & 255u;
            ir = fx->del_cur_r_q8 >> 8; fr = fx->del_cur_r_q8 & 255u;
            a0 = fx->del_buf[0][(dw - il) & SKR_FX_DEL_MASK];
            a1 = fx->del_buf[0][(dw - il - 1u) & SKR_FX_DEL_MASK];
            tap_l = a0 + (((a1 - a0) * (int32_t)fl) >> 8);
            a0 = fx->del_buf[1][(dw - ir) & SKR_FX_DEL_MASK];
            a1 = fx->del_buf[1][(dw - ir - 1u) & SKR_FX_DEL_MASK];
            tap_r = a0 + (((a1 - a0) * (int32_t)fr) >> 8);

            fx->del_lp_l += ((tap_l - fx->del_lp_l) * del_damp_q15) >> 15;
            fx->del_lp_r += ((tap_r - fx->del_lp_r) * del_damp_q15) >> 15;

            fb_l = l + ((fx->del_lp_r * del_fbk_q15) >> 15);
            fb_r = (r >> 1) + ((fx->del_lp_l * del_fbk_q15) >> 15);

            fx->del_w = dw;
            fx->del_buf[0][dw] = (int16_t)fx_clamp(fb_l, -32767, 32767);
            fx->del_buf[1][dw] = (int16_t)fx_clamp(fb_r, -32767, 32767);

            l = fx_clamp(l + ((tap_l * del_mix_q15) >> 15), -32767, 32767);
            r = fx_clamp(r + ((tap_r * del_mix_q15) >> 15), -32767, 32767);
        }

        /* ---- FX7: Compact Integer Stereo Reverb ---- */
        if (fx->rev_mix > 0u) {
            int32_t in_m = (l + r) >> 2, acc_l = 0, acc_r = 0;
            uint32_t i;
            for (i = 0; i < 8u; i++) {
                uint16_t ofs = REV_COMB_OFS[i], len = REV_COMB_LEN[i], pos = fx->rev_comb_pos[i];
                int32_t out_c = fx->rev_buf[ofs + pos];
                fx->rev_comb_lp[i] = out_c + (((fx->rev_comb_lp[i] - out_c) * rev_damp_q15) >> 15);
                fx->rev_buf[ofs + pos] = (int16_t)fx_clamp(
                    in_m + ((fx->rev_comb_lp[i] * rev_fbk_q15) >> 15), -32767, 32767);
                if (++pos >= len) pos = 0u;
                fx->rev_comb_pos[i] = pos;
                if (i < 4u) acc_l += out_c; else acc_r += out_c;
            }
            acc_l >>= 1; acc_r >>= 1;
            for (i = 0; i < 4u; i++) {
                uint16_t ofs = REV_AP_OFS[i], len = REV_AP_LEN[i], pos = fx->rev_ap_pos[i];
                int32_t buf_v = fx->rev_buf[ofs + pos];
                int32_t x = (i < 2u) ? acc_l : acc_r, y = buf_v - x;
                fx->rev_buf[ofs + pos] = (int16_t)fx_clamp(x + (buf_v >> 1), -32767, 32767);
                if (++pos >= len) pos = 0u;
                fx->rev_ap_pos[i] = pos;
                if (i < 2u) acc_l = fx_clamp(y, -32767, 32767); else acc_r = fx_clamp(y, -32767, 32767);
            }
            l = fx_clamp(l + ((acc_l * rev_mix_q15) >> 15), -32767, 32767);
            r = fx_clamp(r + ((acc_r * rev_mix_q15) >> 15), -32767, 32767);
        }

        /* only the wet part is added: the dry bus already carries the track */
        out_lr[2u * n]      = fx_clamp(out_lr[2u * n]      + (l - in_l), -32767, 32767);
        out_lr[2u * n + 1u] = fx_clamp(out_lr[2u * n + 1u] + (r - in_r), -32767, 32767);
    }
}

void skr_fx_master_glue(int32_t *out_lr, uint32_t n_frames, uint16_t glue_0_1023)
{
    uint32_t n;
    int32_t drive_q14;
    if (!out_lr || glue_0_1023 == 0u) return;
    /* 1.0x..1.31x bus gain into C1 parabolic soft-knee ceiling (>= 24576) */
    drive_q14 = 16384 + ((int32_t)(glue_0_1023 > 1023u ? 1023u : glue_0_1023) * 5);
    for (n = 0; n < n_frames; n++) {
        uint32_t ch;
        for (ch = 0u; ch < 2u; ch++) {
            int32_t x = (fx_clamp(out_lr[2u * n + ch], -32767, 32767) * drive_q14) >> 14;
            int32_t neg = x < 0 ? 1 : 0;
            int32_t ax = neg ? -x : x;
            if (ax > 24576) {
                if (ax >= 40960) {
                    ax = 32767;
                } else {
                    int32_t e = ax - 24576;
                    ax = 24576 + e - ((e * e) >> 15);
                    if (ax > 32767) ax = 32767;
                }
            }
            out_lr[2u * n + ch] = neg ? -ax : ax;
        }
    }
}
