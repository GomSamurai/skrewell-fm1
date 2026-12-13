/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1 "GoM x T-Brothers v1.1.0":
 *   - 4-Track Polymetric 64-Step Groovebox (Skrewell + Pro 6-Voice Drum Kit + Acid Bass + Poly Lead)
 *   - Per-Voice Drum Sound Design + Per-Lane Lengths + 9-Slot Euclidean + 8 Electronic Styles
 *   - Multi-Subpage Navigation on all 8 FM-1 Section Buttons (31 contextual sub-pages)
 *   - Single-Strip 240x104 Dirty-Region Split-HUD + 4 AGC Visualizers + 5 UI Themes
 *   - Animated "T-BROTHERS x GoM" Boot Intro + 3-Page Hold-HOME Help
 * Built on Dinghy / Felucca platform for M-VAVE FM-1 (JieLi AC791N). */
#include <stdint.h>

#define APP_NAME "SKREWELL"
#define STORE_MAGIC 0x57524B53u /* "SKRW" */
#define CV_MAX (240u * 104u)

static void app_idle(void);
static void clock_rt(uint32_t st);
#define LCD_IDLE app_idle
#define MIDI_RT_HOOK(st) clock_rt(st)
#define LCD_MIRROR 1
#include "platform.c"
#define SKR_FREESTANDING 1

#include "../../src/skrewell_dsp.c"
#include "../../src/skrewell_fx.c"
#include "../../src/skrewell_drums.c"
#include "../../src/skrewell_synth.c"
#include "../../src/skrewell_mod.c"

/* MIDI routing, declared before the note handler that uses them:
 *   midi_mode 0 = a note's destination follows the screen (1.2.0 behaviour), 1 = per MIDI channel
 *   midi_base the 0-based channel of track 1; tracks take base+0..base+3 (SKRW, DRUM, BASS, LEAD) */
static uint8_t midi_mode, midi_base;
static volatile uint8_t midi_in_ch;   /* channel of the last message in (0..15), set by kit_midi.h */

/* Macro motion: the four macros written into pattern steps, applied by the audio ISR every pass. Declared
 * up here because app_audio() uses it before the store code that saves it. */
static uint16_t motion[4][SKR_SEQ_STEPS];                  /* 0..1023, the same range as the macros */
static uint8_t motion_on, motion_rec;                      /* on: playback armed; rec: capturing */
static uint8_t motion_lane_mask = 0x0Fu;                   /* which macros motion drives (and morph scope) */
static uint8_t morph_mode = 1u;                            /* 0=OFF 1=SMOOTH 2=STEP 3=RND */
static uint8_t lead_chord_type = 0u;                       /* 0 TRIAD 1 MIN 2 MAJ 3 SUS2 4 SUS4 5 POWER 6 MIN7 7 MAJ7 */
static uint32_t motion_tap_ms;                             /* REC press time: a long hold clears the motion */

/* ---- Large audio buffers in .pool (278 KiB + 48.75 KiB canvas = 326.75 KiB of 336 KiB) */
static int16_t skr_comb_pool[SKR_NLEV][SKR_DELAY_LEN] __attribute__((section(".pool")));
static int16_t skr_stut_pool[2][SKR_FX_STUT_LEN]     __attribute__((section(".pool")));
static int16_t skr_del_pool[2][SKR_FX_DEL_LEN]       __attribute__((section(".pool")));
static int16_t skr_rev_pool[SKR_FX_REV_LEN]          __attribute__((section(".pool")));
static int16_t skr_chorus_pool[2][SKR_FX_CHORUS_LEN] __attribute__((section(".pool")));

/* ---- Per-group stems and auxiliary sends (SKRW / DRUMS / SYNTH). 256 frames is the audio block: the
 * platform never asks for a bigger one, and app_audio() clamps n to this just in case. */
#define SKR_STEM_FRAMES 256u
static int32_t  stem_buf[3][SKR_STEM_FRAMES * 2u];      /* 6 KiB in .bss */
static int32_t  send_del_buf[SKR_STEM_FRAMES * 2u];     /* 2 KiB */
static int32_t  send_rev_buf[SKR_STEM_FRAMES * 2u];     /* 2 KiB */
static uint16_t send_del_lvl[3] = {1023u, 1023u, 1023u};
static uint16_t send_rev_lvl[3] = {1023u, 1023u, 1023u};

static skr_engine_t g_eng;
static skr_fx_t     g_fx;
static skr_drums_t  g_drums;
static skr_synth_t  g_syn;
static skr_mod_t    g_mod;

/* Masterpiece mix, UI & routing controls */
static volatile uint16_t skrw_mix_lvl = 720u; /* 0..1023 */
/* Per-group rack routing (bit0 SKRW, bit1 DRUMS, bit2 SYNTH). A track whose bit is clear is mixed after
 * the rack, so it keeps its level and its tails but receives no reverb, delay or drive: clear bits 1 and 2
 * and the reverb only processes the Skrewell engine. Saved in the reserved tail of the project. */
static uint8_t fx_route = 0x07u;
static uint8_t send_sel_bus = 0u;   /* GLO 7/7: 0 = editing the delay sends, 1 = the reverb sends */
static uint8_t perf_keys_mode = 0u;           /* 1 = keys 1..12 trigger Live FX directly */
#define THEME_COUNT 5u
static uint8_t ui_theme = 0u;                 /* 0..4: CRIMSON, CYBER, AMBER, ICE, MONO */
static volatile uint8_t cpu_guard_skip_rev;
static volatile uint8_t cpu_guard_skip_lead;
static uint8_t cpu_over_rev, cpu_over_lead;     /* consecutive hot blocks (arming the guard) */
static uint8_t cpu_under_rev, cpu_under_lead;   /* consecutive cool blocks (releasing it) */

/* Audio ISR / main loop telemetry, guards & lock-free trigger mailboxes */
static volatile uint32_t cpu_us_last, cpu_us_peak;
static volatile uint8_t  audio_ready = 0u;
static volatile uint8_t  saving_mute = 0u;
static volatile int16_t  wave_snap_l[64], wave_snap_r[64];

/* Drum trigger mailbox: a small ring of 32-bit words (mask | vel << 8 | pitch << 16). Written whole, so a
 * velocity can never be applied to another hit's mask; four slots so two MIDI notes in the same poll do
 * not overwrite each other (audit: the single word dropped the first one). */
#define DRM_MBX_SLOTS 4u
static volatile uint32_t drm_mbx[DRM_MBX_SLOTS];
static volatile uint8_t  drm_mbx_r = 0u, drm_mbx_w = 0u;
enum {
    SYN_EVT_BASS_ON  = 1,
    SYN_EVT_BASS_OFF = 2,
    SYN_EVT_LEAD_ON  = 3,
    SYN_EVT_LEAD_OFF = 4,
    SYN_EVT_BASS_AUD = 5,
    SYN_EVT_LEAD_AUD = 6
};
typedef struct { uint8_t kind, note, f1, f2; } syn_evt_t;
static volatile syn_evt_t syn_q[16];
static volatile uint8_t   syn_q_r = 0u, syn_q_w = 0u;
static volatile uint8_t   syn_q_reset = 0u;   /* queue overflow: release everything instead of dropping an OFF */
static volatile uint8_t   trig_env_req = 0u;
/* preset request as a sequence pair: the ISR never does a read-modify-write, so a request cannot be lost */
static volatile uint8_t   pend_preset_seq = 0u, pend_preset_val = 0u, pend_preset_done = 0u;
static uint8_t last_syn_note = 41u;
static uint8_t lead_key_note[27];
static uint8_t eucl_slot = 0u;     /* 0..5 = BD..PC, 6 = SKRW, 7 = BASS, 8 = LEAD */
static uint8_t seq_tool_tgt = 5u;  /* 0 = DR.LN, 1 = SKRW, 2 = DRUM, 3 = BASS, 4 = LEAD, 5 = ALL */
static uint8_t viz_fullscreen = 0u;
static uint32_t viz_hud_ms = 0u;
static uint8_t syn_acc_lock = 0u;
static uint8_t solo_track_mask = 0u;

/* ================= Live Performance FX expansion (HOME 2/4) =================
 * Sixteen MOMENTARY effects on the keys the mixer page had free: B5..B11 and W8..W16. The panel only raises
 * a flag while the key is held; the audio ISR advances one envelope per effect (~30 ms), applies the
 * overrides to the DSP for one block and restores the user's values, so no user parameter is ever modified
 * and nothing here reaches the project store (the save format does not change). Every effect also has four
 * live parameters (K1..K4) that draw_page_dock() shows while the effect key is held together with SEL.
 *
 * The keys keep the existing live-FX combos working: they only act on HOME 2/4 and only while FX is not
 * held. The existing w1..w7 / b1..b4 mixer keys are untouched. */
#define LFX_COUNT 16u
#define LFX_NONE  0xFFu
#define LFX_RAMP_STEP 6553u          /* 32767 / 5 blocks = ~29 ms at 256 frames per block */

/* effect indices: an own LFXI_ namespace, so they can never collide with the LFX_* live-mask bits of
 * skrewell_fx.h (both live in this translation unit) */
enum {
    LFXI_LP_DIVE = 0, LFXI_HP_SWEEP, LFXI_GATE16, LFXI_CRUSH,
    LFXI_FLANGE, LFXI_RISER, LFXI_REVERB, LFXI_TAPE,
    LFXI_DELAY, LFXI_PUMP, LFXI_KICK_KILL, LFXI_LPF,
    LFXI_SOLO_DRUMS, LFXI_SOLO_SYNTHS, LFXI_RAND_FILL, LFXI_PANIC
};

static const char *const LFX_NAME[LFX_COUNT] = {
    "LP DIVE", "HP SWEEP", "GATE 1/16", "CRUSH",
    "FLANGER", "RISER", "REVERB WASH", "TAPE STOP",
    "DELAY THROW", "PUMP", "KICK KILL", "GLOBAL LPF",
    "SOLO DRUMS", "SOLO SYNTHS", "RANDOM FILL", "FILTER PANIC"
};

typedef struct {
    const char *const lbl[4];
    uint8_t lo[4], hi[4];
} lfx_pdef_t;

/* Ranges are 0..255 and get scaled to the 0..1023 DSP range by lfx_amp(); the discrete parameters keep
 * their own small range so four detents can reach every value. */
static const lfx_pdef_t LFX_PDEF[LFX_COUNT] = {
    /* 0 LP DIVE    */ {{"CUT", "RES", "DRV", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 1 HP SWEEP   */ {{"CUT", "RES", "SWP", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 2 GATE       */ {{"RAT", "DUK", "CRH", "DRV"}, {1, 0, 0, 0},   {5, 255, 255, 255}},
    /* 3 CRUSH      */ {{"BIT", "DRV", "DUK", "GAT"}, {0, 0, 0, 0},   {255, 255, 255, 5}},
    /* 4 FLANGER    */ {{"MIX", "FBK", "RAT", "DEP"}, {0, 0, 0, 0},   {255, 200, 255, 255}},
    /* 5 RISER      */ {{"LVL", "TON", "DRV", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 6 REVERB     */ {{"MIX", "SIZ", "DMP", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 7 TAPE       */ {{"SPD", "DRV", "CRH", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 8 DELAY      */ {{"MIX", "FBK", "DMP", "DUK"}, {0, 0, 0, 0},   {255, 237, 255, 255}},
    /* 9 PUMP       */ {{"DEP", "DRV", "CRH", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 10 KICK KILL */ {{"LAN", "AMT", "DRV", "DUK"}, {0, 0, 0, 0},   {5, 255, 255, 255}},
    /* 11 GLOBAL LPF*/ {{"CUT", "RES", "DRV", "DUK"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 12 SOLO DRM  */ {{"DRM", "SKR", "BAS", "LED"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 13 SOLO SYN  */ {{"BAS", "LED", "DRM", "SKR"}, {0, 0, 0, 0},   {255, 255, 255, 255}},
    /* 14 RAND FILL */ {{"DEN", "STY", "LAN", "TRG"}, {10, 0, 0, 0},  {100, 7, 6, 1}},
    /* 15 FILT PANIC*/ {{"LEAD", "BASS", "FX", "ALL"}, {0, 0, 0, 0},  {1, 1, 1, 1}}
};

/* Defaults: the musical value each effect opens with (0..255, see LFX_PDEF). */
static uint8_t lfx_p[LFX_COUNT][4] = {
    {55, 190, 0, 0},       /* 0  LP dive:    cut, resonance, drive, duck           */
    {220, 190, 150, 0},    /* 1  HP sweep:   cut, resonance, sweep, duck          */
    {2, 0, 0, 0},          /* 2  gate 1/16:  rate, duck, crush, drive             */
    {190, 0, 0, 0},        /* 3  crush:      bits, drive, duck, gate              */
    {175, 150, 75, 175},   /* 4  flanger:    mix, feedback, rate, depth           */
    {175, 150, 0, 0},      /* 5  riser:      level, tone, drive, duck             */
    {255, 175, 105, 0},    /* 6  reverb:     mix (max), size, damp, duck          */
    {175, 0, 0, 0},        /* 7  tape stop:  speed, drive, crush, duck            */
    {255, 95, 112, 0},     /* 8  delay:      mix (max = throw), feedback, damp, duck */
    {255, 0, 0, 0},        /* 9  pump:       sidechain depth (forced), drive, crush, duck */
    {0, 255, 0, 0},        /* 10 kick kill:  lane 0..5, amount, drive, duck       */
    {100, 150, 0, 0},      /* 11 LPF:        cut, resonance, drive, duck          */
    {255, 0, 0, 0},        /* 12 solo drums: drum, skrewell, bass, lead levels    */
    {255, 255, 0, 0},      /* 13 solo synths:bass, lead, drum, skrewell levels    */
    {50, 0, 6, 1},         /* 14 random fill:density, style, lane (6 = all lanes), audition */
    {1, 0, 0, 0}           /* 15 panic:      release lead, bass, FX, full panic   */
};

typedef struct {
    volatile uint8_t on;   /* the panel owns it: 1 while the key is held */
    uint16_t env;          /* 0..32767 crossfade, advanced by the audio ISR */
    uint16_t hold;         /* blocks held, drives the riser and the HP sweep */
} lfx_mom_t;
static lfx_mom_t lfx_mom[LFX_COUNT];
static uint8_t lfx_edit = LFX_NONE;     /* effect whose four parameters the dock is editing */

static uint16_t lfx_amp(uint8_t v) { return (uint16_t)((uint16_t)v << 2); }

static uint16_t lfx_map(uint8_t v, uint16_t lo, uint16_t hi)
{
    return (uint16_t)(lo + (((uint32_t)v * (uint32_t)(hi - lo) + 127u) / 255u));
}

/* user value -> momentary target while the envelope rises, back to the user value on release */
static uint16_t lfx_blend(uint16_t user, uint16_t target, uint16_t env)
{
    return (uint16_t)((int32_t)user + ((((int32_t)target - (int32_t)user) * (int32_t)env) >> 15));
}

/* which of the four live parameters is the bus drive / crush / duck of each effect (-1: none) */
static const int8_t LFX_DRV_IDX[LFX_COUNT] = {2, -1, 3, 1, -1, 2, -1, 1, -1, 1, 2, 2, -1, -1, -1, -1};
static const int8_t LFX_CRH_IDX[LFX_COUNT] = {-1, -1, 2, -1, -1, -1, -1, 2, -1, 2, -1, -1, -1, -1, -1, -1};
static const int8_t LFX_DUK_IDX[LFX_COUNT] = {3, 3, 1, 2, -1, 3, 3, 3, 3, 3, 3, 3, -1, -1, -1, -1};

static void lfx_env_tick(void)
{
    uint32_t i;
    for (i = 0u; i < LFX_COUNT; i++) {
        uint16_t e = lfx_mom[i].env;
        if (lfx_mom[i].on) {
            e = (uint16_t)(((uint32_t)e + LFX_RAMP_STEP) > 32767u ? 32767u
                                                                  : (uint32_t)e + LFX_RAMP_STEP);
            if (lfx_mom[i].hold < 60000u) lfx_mom[i].hold++;
        } else {
            e = (e > LFX_RAMP_STEP) ? (uint16_t)(e - LFX_RAMP_STEP) : 0u;
            lfx_mom[i].hold = 0u;
        }
        lfx_mom[i].env = e;
    }
}

/* ---- phase 1: things the stem render reads before the rack (levels, drum voice level, sidechain,
 * tape-stop mode). The snapshot is restored at the end of the block. ---- */
typedef struct {
    uint16_t skrw, drm, bass, lead;
    uint16_t sidechain;
    uint16_t kick_lvl;
    uint8_t  kick_lane;
    uint8_t  flags;
} lfx_vo_t;
static lfx_vo_t lfx_vo;

static void lfx_apply_voices(void)
{
    uint16_t ed = lfx_mom[LFXI_SOLO_DRUMS].env;
    uint16_t es = lfx_mom[LFXI_SOLO_SYNTHS].env;
    uint16_t ek = lfx_mom[LFXI_KICK_KILL].env;
    uint16_t ep = lfx_mom[LFXI_PUMP].env;

    if (ed || es) {
        lfx_vo.skrw = skrw_mix_lvl;
        lfx_vo.drm  = g_drums.master_lvl;
        lfx_vo.bass = g_syn.bass_lvl;
        lfx_vo.lead = g_syn.lead_lvl;
        lfx_vo.flags |= 1u;
    }
    if (ed) {
        /* solo drums: the four cards are the four group levels while the key is held */
        skrw_mix_lvl       = lfx_blend(lfx_vo.skrw, lfx_amp(lfx_p[LFXI_SOLO_DRUMS][1]), ed);
        g_drums.master_lvl = lfx_blend(lfx_vo.drm,  lfx_amp(lfx_p[LFXI_SOLO_DRUMS][0]), ed);
        g_syn.bass_lvl     = lfx_blend(lfx_vo.bass, lfx_amp(lfx_p[LFXI_SOLO_DRUMS][2]), ed);
        g_syn.lead_lvl     = lfx_blend(lfx_vo.lead, lfx_amp(lfx_p[LFXI_SOLO_DRUMS][3]), ed);
    }
    if (es) {
        /* solo synths: same idea, the cards are bass / lead / drum / skrewell */
        g_syn.bass_lvl     = lfx_blend(lfx_vo.bass, lfx_amp(lfx_p[LFXI_SOLO_SYNTHS][0]), es);
        g_syn.lead_lvl     = lfx_blend(lfx_vo.lead, lfx_amp(lfx_p[LFXI_SOLO_SYNTHS][1]), es);
        g_drums.master_lvl = lfx_blend(lfx_vo.drm,  lfx_amp(lfx_p[LFXI_SOLO_SYNTHS][2]), es);
        skrw_mix_lvl       = lfx_blend(lfx_vo.skrw, lfx_amp(lfx_p[LFXI_SOLO_SYNTHS][3]), es);
    }

    if (ek) {
        uint8_t lane = (uint8_t)(lfx_p[LFXI_KICK_KILL][0] % 6u);
        uint16_t amt = (uint16_t)(((uint32_t)ek * (uint32_t)lfx_p[LFXI_KICK_KILL][1]) >> 8);
        lfx_vo.kick_lvl = g_drums.v_lvl[lane];
        lfx_vo.kick_lane = lane;
        lfx_vo.flags |= 2u;
        g_drums.v_lvl[lane] = lfx_blend(lfx_vo.kick_lvl, 0u, amt);
    }

    if (ep) {
        lfx_vo.sidechain = g_drums.sidechain;
        lfx_vo.flags |= 4u;
        g_drums.sidechain = lfx_blend(lfx_vo.sidechain, lfx_amp(lfx_p[LFXI_PUMP][0]), ep);
    }

    /* tape stop: the existing live-FX core, engaged a block later than the key (skr_mod_tick owns
     * live_mode, so it has to be re-asserted here every block while the key is held) */
    if (lfx_mom[LFXI_TAPE].env) g_fx.live_mode = FX_LIVE_TAPE_STOP;
}

static void lfx_restore_voices(void)
{
    if (lfx_vo.flags & 1u) {
        skrw_mix_lvl = lfx_vo.skrw;
        g_drums.master_lvl = lfx_vo.drm;
        g_syn.bass_lvl = lfx_vo.bass;
        g_syn.lead_lvl = lfx_vo.lead;
    }
    if (lfx_vo.flags & 2u) g_drums.v_lvl[lfx_vo.kick_lane] = lfx_vo.kick_lvl;
    if (lfx_vo.flags & 4u) g_drums.sidechain = lfx_vo.sidechain;
    lfx_vo.flags = 0u;
}

/* ---- phase 2: the rack parameters of the block (tilt/drive/crush/gate/chorus/reverb/delay) ---- */
typedef struct {
    uint16_t tilt, tilt_res, drive, crush;
    uint8_t  gate_mode;
    uint16_t ch_mix, ch_fbk, ch_rate, ch_depth;
    uint16_t rev_mix, rev_size, rev_damp;
    uint16_t del_mix, del_fbk, del_damp;
} lfx_rk_t;
static lfx_rk_t lfx_rk;
static uint8_t lfx_gate_drain, lfx_gate_prev;

static void lfx_rack_snapshot(void)
{
    lfx_rk.tilt = g_fx.tilt; lfx_rk.tilt_res = g_fx.tilt_res;
    lfx_rk.drive = g_fx.drive; lfx_rk.crush = g_fx.crush;
    lfx_rk.gate_mode = g_fx.gate_mode;
    lfx_rk.ch_mix = g_fx.chorus_mix; lfx_rk.ch_fbk = g_fx.chorus_fbk;
    lfx_rk.ch_rate = g_fx.chorus_rate; lfx_rk.ch_depth = g_fx.chorus_depth;
    lfx_rk.rev_mix = g_fx.rev_mix; lfx_rk.rev_size = g_fx.rev_size; lfx_rk.rev_damp = g_fx.rev_damp;
    lfx_rk.del_mix = g_fx.delay_mix; lfx_rk.del_fbk = g_fx.delay_fbk; lfx_rk.del_damp = g_fx.delay_damp;
}

static void lfx_rack_restore(void)
{
    g_fx.tilt = lfx_rk.tilt; g_fx.tilt_res = lfx_rk.tilt_res;
    g_fx.drive = lfx_rk.drive; g_fx.crush = lfx_rk.crush;
    g_fx.gate_mode = lfx_rk.gate_mode;
    g_fx.chorus_mix = lfx_rk.ch_mix; g_fx.chorus_fbk = lfx_rk.ch_fbk;
    g_fx.chorus_rate = lfx_rk.ch_rate; g_fx.chorus_depth = lfx_rk.ch_depth;
    g_fx.rev_mix = lfx_rk.rev_mix; g_fx.rev_size = lfx_rk.rev_size; g_fx.rev_damp = lfx_rk.rev_damp;
    g_fx.delay_mix = lfx_rk.del_mix; g_fx.delay_fbk = lfx_rk.del_fbk; g_fx.delay_damp = lfx_rk.del_damp;
}

static void lfx_rack_apply(void)
{
    uint16_t env, drv_add = 0u, crh_add = 0u;
    uint32_t i;
    uint8_t crush_set = 0u;

    env = lfx_mom[LFXI_LP_DIVE].env;
    if (env) {
        g_fx.tilt = lfx_blend(lfx_rk.tilt, lfx_map(lfx_p[LFXI_LP_DIVE][0], 10u, 489u), env);
        g_fx.tilt_res = lfx_blend(lfx_rk.tilt_res, lfx_amp(lfx_p[LFXI_LP_DIVE][1]), env);
    }

    env = lfx_mom[LFXI_HP_SWEEP].env;
    if (env) {
        uint16_t cut = lfx_map(lfx_p[LFXI_HP_SWEEP][0], 535u, 1010u);
        uint32_t swp = ((uint32_t)lfx_p[LFXI_HP_SWEEP][2] * lfx_mom[LFXI_HP_SWEEP].hold) >> 8;
        cut = (uint16_t)((cut + swp) > 1010u ? 1010u : (cut + swp));
        g_fx.tilt = lfx_blend(lfx_rk.tilt, cut, env);
        g_fx.tilt_res = lfx_blend(lfx_rk.tilt_res, lfx_amp(lfx_p[LFXI_HP_SWEEP][1]), env);
    }

    /* rhythmic gate: force the existing trance gate, start it open and keep it engaged until the gate has
     * come back open, so releasing the key never cuts the bus in the middle of a closed step */
    env = lfx_mom[LFXI_GATE16].env;
    if (env && !lfx_gate_prev) {
        g_fx.gate_env_q15 = 32767u;
        g_fx.gate_acc = 0u;
    }
    if (env || lfx_gate_drain) {
        if (env) lfx_gate_drain = 1u;
        if (env || g_fx.gate_env_q15 < 32000u) {
            uint8_t gm = (uint8_t)(lfx_p[LFXI_GATE16][0] % 6u);
            if (gm == 0u) gm = FX_GATE_16;
            g_fx.gate_mode = gm;
        } else {
            lfx_gate_drain = 0u;
        }
    }
    lfx_gate_prev = (uint8_t)(env ? 1u : 0u);

    env = lfx_mom[LFXI_CRUSH].env;
    if (env) {
        uint8_t gm;
        g_fx.crush = lfx_blend(lfx_rk.crush, lfx_amp(lfx_p[LFXI_CRUSH][0]), env);
        crush_set = 1u;
        gm = (uint8_t)(lfx_p[LFXI_CRUSH][3] % 6u);
        if (gm && !lfx_mom[LFXI_GATE16].env && !lfx_gate_drain) g_fx.gate_mode = gm;
    }

    env = lfx_mom[LFXI_FLANGE].env;
    if (env) {
        g_fx.chorus_mix = lfx_blend(lfx_rk.ch_mix, lfx_amp(lfx_p[LFXI_FLANGE][0]), env);
        g_fx.chorus_fbk = lfx_blend(lfx_rk.ch_fbk, (uint16_t)(lfx_p[LFXI_FLANGE][1] * 4u), env);
        g_fx.chorus_rate = lfx_blend(lfx_rk.ch_rate, lfx_amp(lfx_p[LFXI_FLANGE][2]), env);
        g_fx.chorus_depth = lfx_blend(lfx_rk.ch_depth, lfx_amp(lfx_p[LFXI_FLANGE][3]), env);
    }

    env = lfx_mom[LFXI_REVERB].env;
    if (env) {
        /* reverb wash: merge send forced high; the mix is slewed with the envelope so the tail fades */
        g_fx.rev_mix = lfx_blend(lfx_rk.rev_mix, lfx_amp(lfx_p[LFXI_REVERB][0]), env);
        g_fx.rev_size = lfx_blend(lfx_rk.rev_size, lfx_amp(lfx_p[LFXI_REVERB][1]), env);
        g_fx.rev_damp = lfx_blend(lfx_rk.rev_damp, lfx_amp(lfx_p[LFXI_REVERB][2]), env);
    }

    env = lfx_mom[LFXI_DELAY].env;
    if (env) {
        g_fx.delay_mix = lfx_blend(lfx_rk.del_mix, lfx_amp(lfx_p[LFXI_DELAY][0]), env);
        g_fx.delay_fbk = lfx_blend(lfx_rk.del_fbk, (uint16_t)(lfx_p[LFXI_DELAY][1] * 4u), env);
        g_fx.delay_damp = lfx_blend(lfx_rk.del_damp, lfx_amp(lfx_p[LFXI_DELAY][2]), env);
    }

    env = lfx_mom[LFXI_LPF].env;
    if (env) {
        g_fx.tilt = lfx_blend(lfx_rk.tilt, lfx_map(lfx_p[LFXI_LPF][0], 10u, 489u), env);
        g_fx.tilt_res = lfx_blend(lfx_rk.tilt_res, lfx_amp(lfx_p[LFXI_LPF][1]), env);
    }

    /* bus colour the effect cards add on top of the user's drive / crush (already envelope-scaled); only
     * written when a card actually contributes, so the crush blend above is not thrown away */
    for (i = 0u; i < LFX_COUNT; i++) {
        uint16_t ee = lfx_mom[i].env;
        int8_t pi;
        if (!ee) continue;
        pi = LFX_DRV_IDX[i];
        if (pi >= 0) {
            uint16_t t = (uint16_t)(((uint32_t)lfx_amp(lfx_p[i][pi]) * (uint32_t)ee) >> 15);
            if (t > drv_add) drv_add = t;
        }
        pi = LFX_CRH_IDX[i];
        if (pi >= 0) {
            uint16_t t = (uint16_t)(((uint32_t)lfx_amp(lfx_p[i][pi]) * (uint32_t)ee) >> 15);
            if (t > crh_add) crh_add = t;
        }
    }
    if (drv_add) {
        g_fx.drive = (uint16_t)(((uint32_t)lfx_rk.drive + drv_add) > 1023u ? 1023u
                                                                           : (uint32_t)lfx_rk.drive + drv_add);
    }
    if (crh_add) {
        uint16_t c2 = (uint16_t)(((uint32_t)lfx_rk.crush + crh_add) > 1023u
                                 ? 1023u : (uint32_t)lfx_rk.crush + crh_add);
        if (!crush_set || c2 > g_fx.crush) g_fx.crush = c2;
    }
}

/* ---- phase 3: master-bus things (tape drag, riser noise, duck), all after the stems are summed ---- */
static uint32_t lfx_rng = 0x9E3779B9u;
static int32_t  lfx_riser_lp;
static uint16_t lfx_riser_ph;

static void lfx_post_process(int32_t *out, uint32_t n)
{
    uint32_t i, e, duck = 0u;
    uint16_t riser = lfx_mom[LFXI_RISER].env;
    int32_t duck_gain = 32767;

    /* tape stop drag: the parameter is the playback speed the stopped tape starts from */
    if (lfx_mom[LFXI_TAPE].env) {
        int32_t cap = 4096 + (int32_t)lfx_p[LFXI_TAPE][0] * 240;
        if (g_fx.tape_spd_q16 > cap) g_fx.tape_spd_q16 = cap;
    }

    for (e = 0u; e < LFX_COUNT; e++) {
        int8_t pi = LFX_DUK_IDX[e];
        uint16_t ee = lfx_mom[e].env;
        if (pi < 0 || !ee) continue;
        {
            uint32_t d = ((uint32_t)lfx_p[e][pi] * (uint32_t)ee) >> 15;
            if (d > duck) duck = d;
        }
    }
    if (duck) duck_gain = 32767 - (int32_t)(duck * 96u);

    if (!riser && !duck) {
        if (lfx_riser_ph || lfx_riser_lp) {
            lfx_riser_ph = 0u; lfx_riser_lp = 0; lfx_rng = 0x9E3779B9u;
        }
        return;
    }

    {
        /* noise sweep: white noise through a one-pole low-pass whose cutoff rises while the key is held */
        int32_t tone = 512 + (int32_t)(((uint32_t)lfx_p[LFXI_RISER][1] * 30000u) >> 8);
        int32_t rlvl = (int32_t)(((uint32_t)riser *
                                  (256u + (uint32_t)lfx_p[LFXI_RISER][0] * 32u)) >> 15);
        for (i = 0u; i < n; i++) {
            int32_t l = out[2u * i], r = out[2u * i + 1u];
            if (riser) {
                uint32_t x = lfx_rng;
                int32_t nz, c;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                lfx_rng = x;
                nz = (int32_t)(x >> 16) - 32768;
                if (lfx_riser_ph < 65535u) lfx_riser_ph++;
                c = 256 + (int32_t)(((uint32_t)lfx_riser_ph * (uint32_t)(tone - 256)) >> 16);
                lfx_riser_lp += ((nz - lfx_riser_lp) * c) >> 15;
                l += (lfx_riser_lp * rlvl) >> 15;
                r += (lfx_riser_lp * rlvl) >> 15;
            }
            if (duck) {
                if (l > 32767) l = 32767; else if (l < -32767) l = -32767;
                if (r > 32767) r = 32767; else if (r < -32767) r = -32767;
                l = (l * duck_gain) >> 15;
                r = (r * duck_gain) >> 15;
            }
            out[2u * i] = l;
            out[2u * i + 1u] = r;
        }
    }
}

/* Hold-Key Step P-Lock Overlay + SAVE Project Manager State */
static int8_t   seq_hold_wi = -1;
static uint32_t seq_hold_ms = 0u;
static uint8_t  seq_hold_edit = 0u, seq_hold_was_act = 0u;
static uint8_t  p_lock_tab = 0u;   /* 0 = sound page, 1 = sequence page (drum steps; SELECT cycles) */
static uint8_t  save_mgr_open = 0u; /* 1 = the SAVE Project Manager screen is up (it is the only save UI) */
static uint8_t  save_sel_slot = 0u, save_del_arm = 0u, save_rename = 0u;
static uint8_t  name_cur = 0u, save_ban_on = 0u;
static uint32_t save_del_ms = 0u;                    /* start of the 2 s delete confirmation window */
static char     cur_proj_name[10] = "INIT    ";
static char     edit_name[10]     = "INIT    ";
static char     slot_names[8][10];
static uint8_t  slot_used[8];

/* Exact M-VAVE FM-1 F3..G5 Keyboard Map: 16 White keys + 11 Black keys */
static const uint8_t WHITE_KEYS[16] = {0u, 2u, 4u, 6u, 7u, 9u, 11u, 12u, 14u, 16u, 18u, 19u, 21u, 23u, 24u, 26u};
static const uint8_t BLACK_KEYS[11] = {1u, 3u, 5u, 8u, 10u, 13u, 15u, 17u, 20u, 22u, 25u};

static int32_t key_to_white(uint32_t k)
{
    uint32_t i;
    for (i = 0u; i < 16u; i++) if (WHITE_KEYS[i] == k) return (int32_t)i;
    return -1;
}

static int32_t key_to_black(uint32_t k)
{
    uint32_t i;
    for (i = 0u; i < 11u; i++) if (BLACK_KEYS[i] == k) return (int32_t)i;
    return -1;
}

/* panel key of a Live-FX slot: 0..6 = B5..B11, 7..15 = W8..W16 */
static int32_t lfx_key_of(uint8_t e)
{
    if (e <= 6u) return (int32_t)BLACK_KEYS[4u + e];
    return (int32_t)WHITE_KEYS[7u + (e - 7u)];
}

/* 1 when any of the sixteen Live-FX keys is pressed (the SEL scene combo leaves those to HOME 2/4) */
static uint8_t lfx_key_down(uint32_t down)
{
    uint32_t i;
    for (i = 0u; i < LFX_COUNT; i++) if ((down >> (uint32_t)lfx_key_of((uint8_t)i)) & 1u) return 1u;
    return 0u;
}

static void set_key_led(uint32_t id, uint8_t mode)
{
    fm1_led_key(id, mode >= 2u);
    fm1_led_key_glow(id, mode == 1u);
}

/* Walk consecutive scale degrees (deg in -16..+16) so 16 White keys play unique notes */
static int8_t scale_degree_semitone(int32_t deg, uint8_t scale_id)
{
    uint16_t mask = (scale_id < 7u) ? SCALE_MASKS[scale_id] : 0x0FFFu;
    int32_t cur = 0, rem;
    if (mask == 0x0FFFu) return (int8_t)deg;
    rem = deg;
    while (rem > 0 && cur < 36) {
        int32_t oct, semi;
        cur++;
        oct = cur >= 0 ? (cur / 12) : -(((-cur) + 11) / 12);
        semi = cur - oct * 12;
        if ((mask >> semi) & 1u) rem--;
    }
    while (rem < 0 && cur > -36) {
        int32_t oct, semi;
        cur--;
        oct = cur >= 0 ? (cur / 12) : -(((-cur) + 11) / 12);
        semi = cur - oct * 12;
        if ((mask >> semi) & 1u) rem++;
    }
    return (int8_t)cur;
}

/* ---- Clock & MIDI kit integration */
static void app_tick(uint32_t tick, uint32_t ofs)
{
    (void)ofs;
    if (g_mod.ext_clk_active) {
        if (tick == 0u) {
            uint8_t safe_len = (g_mod.pat_len >= 16u && g_mod.pat_len <= SKR_SEQ_STEPS) ? g_mod.pat_len : 32u;
            g_mod.step_count = 0xFFFFFFFFu;
            g_mod.seq_step = (uint8_t)(safe_len - 1u);
        }
        if ((tick % 6u) == 0u) {
            g_mod.ext_step_pulse = 1u;
        }
    }
}
#define CLOCK_TICK(tick, ofs) app_tick(tick, ofs)
#include "kit_clock.h"

enum {
    PAGE_HOME = 0, PAGE_EDIT = 1, PAGE_FX = 2, PAGE_LFO = 3,
    PAGE_ENV  = 4, PAGE_ARP  = 5, PAGE_SEQ = 6, PAGE_GLO = 7
};
static uint32_t page = PAGE_HOME;
static uint8_t  sub[8] = {0}; /* Sub-page index per section */
static uint8_t  seq_drum_lane = 0u; /* 0..5 (BD..PC) */
/* The drum P-lock editor addresses the step of the SELECTED lane: a lane shorter than the track grid reuses
 * its own steps (audit M-05: the plock belongs to the lane step, not to the track step). */
static uint32_t drum_lane_plock_idx(uint32_t hs)
{
    uint32_t lane = (uint32_t)(seq_drum_lane % DRM_NUM_VOICES);
    uint32_t llen = g_mod.drm_len[lane] ? g_mod.drm_len[lane] : 16u;
    if (llen > SKR_SEQ_STEPS) llen = SKR_SEQ_STEPS;
    return (hs % llen) & (SKR_SEQ_STEPS - 1u);
}

static void req_drum_plock(uint8_t mask, uint8_t vel, int8_t pitch)
{
    uint32_t v, nw;
    if (!mask) return;
    v = (uint32_t)(mask & 0x3Fu) | ((uint32_t)vel << 8) | ((uint32_t)(uint8_t)pitch << 16);
    nw = (uint32_t)((drm_mbx_w + 1u) % DRM_MBX_SLOTS);
    if (nw == drm_mbx_r) {
        /* full: merge the masks into the newest pending word and keep the newest velocity/pitch */
        uint8_t last = (uint8_t)((drm_mbx_w + DRM_MBX_SLOTS - 1u) % DRM_MBX_SLOTS);
        drm_mbx[last] = (drm_mbx[last] & 0x3Fu) | (v & 0xFFFFFF00u);
        RING_PUBLISH();
        return;
    }
    drm_mbx[drm_mbx_w] = v;
    RING_PUBLISH();
    drm_mbx_w = (uint8_t)nw;
    RING_PUBLISH();
}
static void req_drum(uint8_t mask, uint8_t acc)
{
    req_drum_plock(mask, acc ? 2u : 0u, 0);
}
static void syn_q_push(uint8_t kind, uint8_t note, uint8_t f1, uint8_t f2)
{
    uint8_t nw = (uint8_t)((syn_q_w + 1u) & 15u);
    if (nw == syn_q_r) {          /* full: ask the ISR to release everything rather than lose a note-off */
        syn_q_reset = 1u;
        RING_PUBLISH();
        return;
    }
    syn_q[syn_q_w].kind = kind;
    syn_q[syn_q_w].note = note;
    syn_q[syn_q_w].f1   = f1;
    syn_q[syn_q_w].f2   = f2;
    RING_PUBLISH();
    syn_q_w = nw;
    RING_PUBLISH();
}
static void req_bass(uint8_t note, uint8_t acc, uint8_t slide)
{
    last_syn_note = note;
    syn_q_push(SYN_EVT_BASS_ON, note, acc ? 1u : 0u, slide ? 1u : 0u);
}
static void req_bass_aud(uint8_t note, uint8_t acc, uint8_t slide)
{
    last_syn_note = note;
    syn_q_push(SYN_EVT_BASS_AUD, note, acc ? 1u : 0u, slide ? 1u : 0u);
}
static void req_bass_rel(void)
{
    syn_q_push(SYN_EVT_BASS_OFF, 0u, 0u, 0u);
}
static void req_lead(uint8_t note, uint8_t chord)
{
    last_syn_note = note;
    syn_q_push(SYN_EVT_LEAD_ON, note, chord ? 1u : 0u, 0u);
}
static void req_lead_aud(uint8_t note, uint8_t chord)
{
    last_syn_note = note;
    syn_q_push(SYN_EVT_LEAD_AUD, note, chord ? 1u : 0u, 0u);
}
static void req_lead_rel(uint8_t note)
{
    syn_q_push(SYN_EVT_LEAD_OFF, note, 0u, 0u);
}

static uint32_t midi_held_mask;
static uint8_t  chord_latch;
static uint8_t  syn_latch_mask;   /* keys held by CHORD LATCH so the synth keeps sounding in live play */
static uint32_t panel_held_mask;

static void sync_held_mask(void)
{
    g_mod.held_mask = (panel_held_mask | midi_held_mask) & 0x07FFFFFFu;
}

static void on_midi_note(uint32_t on, uint32_t note, uint32_t vel)
{
    int32_t k = (int32_t)note - 53;

    /* Channel mode: ch base+0 = SKRW (transpose), +1 = drums (36..41 = BD..PC), +2 = bass, +3 = lead.
     * The destination no longer depends on which screen is open, which is what a live setup needs. */
    if (midi_mode) {
        uint32_t trk = (uint32_t)((midi_in_ch & 15u) - (midi_base & 15u));
        if (trk > 3u) return;                       /* a channel that is not ours: ignore */
        if (trk == 1u) {
            if (on) {
                uint32_t lane = (note >= 36u && note <= 41u) ? (note - 36u) : (note % DRM_NUM_VOICES);
                req_drum((uint8_t)(1u << lane), (uint8_t)(vel >= 100u));
            }
            return;
        }
        if (trk == 2u) {
            if (on) req_bass((uint8_t)(note < 24u ? 24u : (note > 84u ? 84u : note)), (uint8_t)(vel >= 100u), 0u);
            else    req_bass_rel();
            return;
        }
        if (trk == 3u) {
            uint8_t ln = (uint8_t)(note < 36u ? 36u : (note > 100u ? 100u : note));
            if (on) req_lead(ln, (uint8_t)(vel >= 100u));
            else    req_lead_rel(ln);
            return;
        }
        /* trk 0: the chaotic patch, transposed by the key like the panel does */
        if (k < 0) k = ((k % 12) + 12) % 12;
        if (k > 26) k = 12 + (k % 12);
        if (on) midi_held_mask |= (1u << (uint32_t)k);
        else    midi_held_mask &= ~(1u << (uint32_t)k);
        sync_held_mask();
        return;
    }

    if (page == PAGE_ARP && sub[PAGE_ARP] >= 1u) {
        if (on) req_drum((uint8_t)(1u << (note % DRM_NUM_VOICES)), (uint8_t)(vel >= 100u));
        return;
    }
    if (page == PAGE_ENV && (sub[PAGE_ENV] == 2u || sub[PAGE_ENV] == 3u)) {
        if (on) req_bass((uint8_t)(note < 24u ? 24u : (note > 84u ? 84u : note)), (uint8_t)(vel >= 100u), 0u);
        else    req_bass_rel();
        return;
    }
    if (page == PAGE_ENV && sub[PAGE_ENV] >= 4u) {
        uint8_t ln = (uint8_t)(note < 36u ? 36u : (note > 100u ? 100u : note));
        if (on) req_lead(ln, (uint8_t)(vel >= 100u || syn_acc_lock));
        else    req_lead_rel(syn_acc_lock ? 0xFFu : ln);
        return;
    }
    if (k < 0) k = ((k % 12) + 12) % 12;
    if (k > 26) k = 12 + (k % 12);
    if (on) midi_held_mask |= (1u << (uint32_t)k);
    else    midi_held_mask &= ~(1u << (uint32_t)k);
    sync_held_mask();
}

static void on_midi_cc(uint32_t cc, uint32_t val)
{
    uint16_t v10 = (uint16_t)((val * 1023u) / 127u);
    if (cc == 74u) g_eng.patch.macro_cutoff = v10;
    else if (cc == 71u || cc == 16u) g_eng.patch.flow = v10;
    else if (cc == 73u || cc == 17u) g_eng.patch.macro_pitch = v10;
    else if (cc == 72u || cc == 18u) g_eng.patch.macro_delay = v10;
    else if (cc == 19u) g_syn.bass_cut = v10;
    else if (cc == 20u) g_syn.lead_cut = v10;
    else if (cc == 21u) g_drums.master_lvl = v10;
    else if (cc == 22u) g_drums.sidechain = v10;
    else if (cc == 23u) g_fx.master_glue = v10;
    else if (cc == 24u) g_eng.comb_freeze = (val >= 64u) ? 1u : 0u;
    else if (cc == 91u) g_fx.rev_mix = v10;
    else if (cc == 93u) g_fx.chorus_mix = v10;
    else if (cc == 94u) g_fx.delay_mix = v10;
}

static void on_midi_panic(void)
{
    midi_held_mask = 0u;
    panel_held_mask = 0u;
    sync_held_mask();
    saving_mute = 1u;
    RING_PUBLISH();
    fm1_delay_ms(10);
    skr_reset_audio(&g_eng);
    skr_fx_reset(&g_fx);
    skr_drums_reset(&g_drums);
    skr_synth_reset(&g_syn);
    RING_PUBLISH();
    saving_mute = 0u;
}

#define MIDI_NOTE(on, note, vel) on_midi_note(on, note, vel)
#define MIDI_CC(n, v) on_midi_cc(n, v)
#define MIDI_PANIC() on_midi_panic()
#include "kit_midi.h"
#include "kit_mirror.h"
#define BACKUP_STOP() (on_midi_panic(), clock_stop())
#include "kit_backup.h"

/* ---- Audio Interrupt (44.1 kHz, 256 stereo frames / 5.8 ms) */
static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t t0, us, i, step;
    uint8_t snap_syn_fx, snap_drm_fx, snap_skrw_fx, snap_mute;
    t0 = fm1_ticks();                 /* from the very start: clock_audio is part of the real cost */
    clock_audio(n);
    if (!audio_ready || saving_mute) return;

    if (pend_preset_seq != pend_preset_done) {
        pend_preset_done = pend_preset_seq;
        skr_load_preset(&g_eng, pend_preset_val);
    }
    if (trig_env_req) {
        skr_mod_trigger_env(&g_mod);
        trig_env_req = 0u;
    }
    while (drm_mbx_r != drm_mbx_w) {
        uint32_t v = drm_mbx[drm_mbx_r];
        drm_mbx_r = (uint8_t)((drm_mbx_r + 1u) % DRM_MBX_SLOTS);
        RING_PUBLISH();
        skr_drums_trigger_plock(&g_drums, (uint8_t)(v & 0x3Fu), (uint8_t)((v >> 8) & 0xFFu),
                                (int8_t)((v >> 16) & 0xFFu));
    }
    if (syn_q_reset) {                /* the queue overflowed: better a clean release than a stuck note */
        syn_q_reset = 0u;
        syn_q_r = syn_q_w;
        skr_synth_rel_bass(&g_syn);
        skr_synth_rel_lead(&g_syn, 0xFFu);
    }
    while (syn_q_r != syn_q_w) {
        syn_evt_t ev = syn_q[syn_q_r];
        syn_q_r = (uint8_t)((syn_q_r + 1u) & 15u);
        RING_PUBLISH();
        if (ev.kind == SYN_EVT_BASS_ON) {
            g_mod.bass_gate_rem = 0u;
            skr_synth_trig_bass(&g_syn, ev.note, ev.f1, ev.f2);
        } else if (ev.kind == SYN_EVT_BASS_AUD) {
            g_mod.bass_gate_rem = 11025u;
            skr_synth_trig_bass(&g_syn, ev.note, ev.f1, ev.f2);
        } else if (ev.kind == SYN_EVT_BASS_OFF) {
            g_mod.bass_gate_rem = 0u;
            skr_synth_rel_bass(&g_syn);
        } else if (ev.kind == SYN_EVT_LEAD_ON) {
            g_mod.lead_gate_rem = 0u;
            skr_synth_trig_lead(&g_syn, ev.note, ev.f1, g_mod.scale_id);
        } else if (ev.kind == SYN_EVT_LEAD_AUD) {
            g_mod.lead_gate_rem = 13230u;
            skr_synth_trig_lead(&g_syn, ev.note, ev.f1, g_mod.scale_id);
        } else if (ev.kind == SYN_EVT_LEAD_OFF) {
            g_mod.lead_gate_rem = 0u;
            skr_synth_rel_lead(&g_syn, ev.note);
        }
    }
    skr_mod_tick(&g_mod, &g_eng, &g_fx, &g_drums, &g_syn, n);
    skr_synth_set_bend(&g_syn, bend_q12());   /* MIDI pitch bend, slewed by kit_midi (~10 ms) */

    /* Live Performance FX: advance the momentary envelopes and apply the stem-level overrides for this
     * block (solo levels, kick kill, pump sidechain, tape-stop core). Restored at the end of the block. */
    lfx_env_tick();
    lfx_apply_voices();

    /* Macro motion: the step array drives the four macros while the pattern runs, so a gesture recorded
     * into the loop plays back every pass. Written by the main loop, read here: one byte each, atomic. */
    {
        static uint8_t last_seq_step = 0xFFu;
        uint8_t lanes = (uint8_t)(motion_on & motion_lane_mask);
        if (motion_on && !motion_rec && g_mod.seq_playing) {
            uint8_t ms = (uint8_t)(g_mod.seq_step & 63u);
            if (lanes & 1u) g_eng.patch.macro_pitch  = motion[0][ms];
            if (lanes & 2u) g_eng.patch.macro_cutoff = motion[1][ms];
            if (lanes & 4u) g_eng.patch.macro_delay  = motion[2][ms];
            if (lanes & 8u) g_eng.patch.flow         = motion[3][ms];
        }
        /* the sequencer step is the clock the STEP/RND morph modes quantise to */
        if (g_mod.seq_playing) {
            if (g_mod.seq_step != last_seq_step) { g_eng.morph_step = 1u; last_seq_step = g_mod.seq_step; }
        } else {
            last_seq_step = 0xFFu;
        }
        g_eng.morph_mode = morph_mode;
    }

    /* one snapshot per block: routing and mutes cannot change halfway through a render */
    /* both switches must agree: fx_route is the routing page (GLO 6/7) and to_fx is the per-engine
     * control saved in the project; before, only fx_route was read and to_fx was a dead control (A-1). */
    snap_syn_fx = (uint8_t)(((fx_route & 4u) != 0u) && g_syn.to_fx);
    snap_drm_fx = (uint8_t)(((fx_route & 2u) != 0u) && g_drums.to_fx);
    snap_skrw_fx = (uint8_t)((fx_route & 1u) != 0u);
    snap_mute   = g_mod.track_mute_mask;

    /* A muted (or level-zero) drum track is not rendered, so its envelopes would freeze and the kick
     * sidechain would stay latched on the rest of the mix. Rest the engine instead of freezing it. */
    if ((snap_mute & 2u) || g_drums.master_lvl == 0u) skr_drums_silence(&g_drums);

    /* ---- Stems: each engine group renders into its own buffer, so the auxiliary sends can be weighted
     * per group and the rack can be entered or skipped per group without touching the engines. ---- */
    if (n > SKR_STEM_FRAMES) n = SKR_STEM_FRAMES;
    memset(stem_buf[0], 0, (uint32_t)n * 2u * 4u);
    memset(stem_buf[1], 0, (uint32_t)n * 2u * 4u);
    memset(stem_buf[2], 0, (uint32_t)n * 2u * 4u);

    if (!(snap_mute & 1u) &&
        (g_eng.mod_amp_q15 != 0u || g_mod.env.mode == ENV_MODE_DRONE)) {
        /* The gate amplitude is the honest "is it sounding?" test: with GATE closed (no keys, no steps)
         * mod_amp_q15 is 0 and the whole chaotic engine was still being computed. Skipping it gives the
         * rest of the instrument that time back. DRONE always renders because it is always open. */
        skr_render(&g_eng, stem_buf[0], n);
        if (skrw_mix_lvl < 1020u) {
            int32_t sm = (int32_t)(skrw_mix_lvl << 5);
            for (i = 0; i < n; i++) {
                stem_buf[0][2u * i]      = (stem_buf[0][2u * i] * sm) >> 15;
                stem_buf[0][2u * i + 1u] = (stem_buf[0][2u * i + 1u] * sm) >> 15;
            }
        }
    }
    if ((snap_mute & 12u) != 12u) {
        uint16_t saved_bl = g_syn.bass_lvl, saved_ll = g_syn.lead_lvl;
        /* a muted track keeps rendering at zero level so its envelopes and releases still advance */
        if (snap_mute & 4u) g_syn.bass_lvl = 0u;
        if (snap_mute & 8u) g_syn.lead_lvl = 0u;
        skr_synth_render(&g_syn, stem_buf[2], n, cpu_guard_skip_lead);
        g_syn.bass_lvl = saved_bl; g_syn.lead_lvl = saved_ll;
    }
    {
        /* A silent drum kit was still computed: six voices of oscillators and filters per sample with
         * every envelope at zero. Any trigger raises an envelope, so the render resumes on the next hit. */
        uint32_t d_env = (uint32_t)g_drums.bd_env | (uint32_t)g_drums.sd_env | (uint32_t)g_drums.ch_env |
                         (uint32_t)g_drums.oh_env | (uint32_t)g_drums.cp_env | (uint32_t)g_drums.pc_env;
        if (!(snap_mute & 2u) && d_env != 0u) skr_drums_render(&g_drums, stem_buf[1], n);
    }

    /* Aux sends, tapped from the stems BEFORE the rack inserts (how a mixer channel send works). With all
     * levels at 1023 the buses carry the whole mix, which is exactly what the old inline rack saw. */
    for (i = 0; i < n * 2u; i++) {
        int32_t s0 = stem_buf[0][i], s1 = stem_buf[1][i], s2 = stem_buf[2][i];
        send_del_buf[i] = ((s0 * (int32_t)send_del_lvl[0]) >> 10) +
                          ((s1 * (int32_t)send_del_lvl[1]) >> 10) +
                          ((s2 * (int32_t)send_del_lvl[2]) >> 10);
        send_rev_buf[i] = ((s0 * (int32_t)send_rev_lvl[0]) >> 10) +
                          ((s1 * (int32_t)send_rev_lvl[1]) >> 10) +
                          ((s2 * (int32_t)send_rev_lvl[2]) >> 10);
    }

    /* Dry path, part 1: the groups that enter the rack. */
    for (i = 0; i < n * 2u; i++)
        out[i] = (snap_skrw_fx ? stem_buf[0][i] : 0) + (snap_syn_fx ? stem_buf[2][i] : 0);

    /* Kick Sidechain Ducking (pumps Skrewell & Synths cleanly around the kick!) */
    {
        uint16_t sc_amt = (g_drums.live_fx_mask & DRM_FX_SLAM)
                          ? (g_drums.sidechain > 760u ? g_drums.sidechain : 760u)
                          : g_drums.sidechain;
        if (snap_drm_fx && sc_amt > 0u && g_drums.bd_env > 64) {
            int32_t sc = 32767 - ((((int32_t)g_drums.bd_env >> 4) * (int32_t)sc_amt) >> 6);
            if (sc < 4096) sc = 4096;
            for (i = 0; i < n; i++) {
                out[2u * i]      = (out[2u * i] * sc) >> 15;
                out[2u * i + 1u] = (out[2u * i + 1u] * sc) >> 15;
            }
        }
    }
    if (snap_drm_fx && !(snap_mute & 2u))
        for (i = 0; i < n * 2u; i++) out[i] += stem_buf[1][i];

    {
        uint8_t saved_perf = g_fx.perf_flags;
        uint16_t saved_rev = g_fx.rev_mix, saved_del = g_fx.delay_mix;
        uint16_t use_del, use_rev;
        if (g_syn.live_fx_mask & SYN_FX_ECHO) g_fx.perf_flags |= PERF_ECHO_THROW;
        /* Live Performance FX rack overrides for this block (LP/HP/LPF, gate, crush, flanger, reverb
         * wash, delay throw and the bus colour of the cards). Snapshot first, apply, restore below. */
        lfx_rack_snapshot();
        lfx_rack_apply();
        use_del = g_fx.delay_mix;
        use_rev = g_fx.rev_mix;
        skr_fx_bus_limit(&g_fx, out, n);
        skr_fx_process(&g_fx, out, n, g_mod.bpm);
        /* Two passes, one per send effect, each reading its own bus and adding only its wet. They only run
         * when that send is actually audible: with both mixes at zero the block was paying for two full
         * reverb/delay passes every time, which is what pushed the CPU over budget. */
        if (use_del > 0u && !cpu_guard_skip_rev) {
            g_fx.rev_mix = 0u;
            skr_fx_send_process(&g_fx, send_del_buf, out, n, g_mod.bpm);
        }
        if (use_rev > 0u && !cpu_guard_skip_rev) {
            g_fx.delay_mix = 0u;
            g_fx.rev_mix = use_rev;
            skr_fx_send_process(&g_fx, send_rev_buf, out, n, g_mod.bpm);
        }
        lfx_rack_restore();
        g_fx.delay_mix = saved_del;
        g_fx.rev_mix = saved_rev;
        g_fx.perf_flags = saved_perf;
    }

    if (!snap_skrw_fx && skrw_mix_lvl > 0u && !(snap_mute & 1u))
        for (i = 0; i < n * 2u; i++) out[i] += stem_buf[0][i];
    if (!snap_syn_fx && ((snap_mute & 12u) != 12u))
        for (i = 0; i < n * 2u; i++) out[i] += stem_buf[2][i];
    {
        uint16_t sc_amt = (g_drums.live_fx_mask & DRM_FX_SLAM)
                          ? (g_drums.sidechain > 760u ? g_drums.sidechain : 760u)
                          : g_drums.sidechain;
        if (!snap_drm_fx && sc_amt > 0u && g_drums.bd_env > 64) {
            int32_t sc = 32767 - ((((int32_t)g_drums.bd_env >> 4) * (int32_t)sc_amt) >> 6);
            if (sc < 4096) sc = 4096;
            for (i = 0; i < n; i++) {
                out[2u * i]      = (out[2u * i] * sc) >> 15;
                out[2u * i + 1u] = (out[2u * i + 1u] * sc) >> 15;
            }
        }
    }
    if (!snap_drm_fx && !(snap_mute & 2u))
        for (i = 0; i < n * 2u; i++) out[i] += stem_buf[1][i];

    /* Live Performance FX master-bus stage: riser noise, duck and tape drag, then the user's parameters go
     * back to what they were before the block (nothing is ever left modified). */
    lfx_post_process(out, n);
    lfx_restore_voices();

    skr_fx_master_glue(out, n, g_fx.master_glue);

    if (midi_vol < 127u) {
        int32_t mv = midi_vol_q15();
        for (i = 0; i < n; i++) {
            out[2u * i]      = (out[2u * i] * mv) >> 15;
            out[2u * i + 1u] = (out[2u * i + 1u] * mv) >> 15;
        }
    }

    step = n >> 6;
    if (!step) step = 1u;
    for (i = 0; i < 64u; i++) {
        uint32_t si = i * step;
        if (si >= n) si = n - 1u;
        wave_snap_l[i] = (int16_t)out[2u * si];
        wave_snap_r[i] = (int16_t)out[2u * si + 1u];
    }

    us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
    cpu_us_last = us;
    if (us > cpu_us_peak) cpu_us_peak = us;

    /* CPU guards with real hysteresis: arm after N hot blocks, release only after M cool blocks in a row.
     * The old version released on the first cool block (the cooldown counter was unreachable because the
     * "us < 4600" test won), so it oscillated every ~5 blocks and made the lead stutter (H2). */
    /* The LEAD is never skipped. The old CPU guard could latch on under a heavy rack and leave the lead
     * silent for good ("the lead channel does not sound"), which is a much worse failure than a slightly
     * over-budget block: the bus limiter already protects the output. The reverb guard stays. */
    /* Lead guard, tuned so a solo lead is NEVER skipped (it sits around 86% = 5.0 ms) and only gives way
     * when the whole instrument is over budget. It releases as soon as the block is comfortable again, so
     * it cannot latch and leave the lead silent for good. */
    if (cpu_guard_skip_lead) {
        if (us < 5000u) {
            if (++cpu_under_lead >= 8u) { cpu_guard_skip_lead = 0u; cpu_under_lead = 0u; cpu_over_lead = 0u; }
        } else {
            cpu_under_lead = 0u;
        }
    } else if (us > 5450u) {
        if (++cpu_over_lead >= 4u) { cpu_guard_skip_lead = 1u; cpu_over_lead = 0u; cpu_under_lead = 0u; }
    } else {
        cpu_over_lead = 0u;
    }

    if (g_fx.rev_mix == 0u) {
        cpu_guard_skip_rev = 0u; cpu_over_rev = cpu_under_rev = 0u;
    } else if (cpu_guard_skip_rev) {
        if (us < 3800u) {
            if (++cpu_under_rev >= 16u) { cpu_guard_skip_rev = 0u; cpu_under_rev = 0u; cpu_over_rev = 0u; }
        } else {
            cpu_under_rev = 0u;
        }
    } else if (us > 4800u) {
        if (++cpu_over_rev >= 2u) { cpu_guard_skip_rev = 1u; cpu_over_rev = 0u; cpu_under_rev = 0u; }
    } else {
        cpu_over_rev = 0u;
    }
}

/* ---- RAM Scene Snapshots (8 instant recall scenes) & Flash Persistence ---- */
typedef struct {
    uint8_t valid;
    skr_patch_t patch;
    uint16_t drive, fold, crush, shimmer, tilt, tilt_res;
    uint16_t ch_rate, ch_depth, ch_mix, ch_fbk, autopan;
    uint8_t gate_mode, kit_id, bass_wave, lead_wave, del_sync, comb_freeze;
    uint16_t del_time, del_fbk, del_damp, del_mix, rev_size, rev_damp, rev_mix, master_glue, stereo_width;
    uint16_t skrw_mix, drum_mix, bass_lvl, lead_lvl;
    uint8_t voice_mute_mask, drum_mute_mask, track_mute_mask;
} skr_scene_t;

static skr_scene_t ram_scenes[8];

static void capture_scene(skr_scene_t *sc)
{
    sc->valid = 1u;
    sc->patch = g_eng.patch;
    sc->drive = g_fx.drive; sc->fold = g_fx.fold; sc->crush = g_fx.crush; sc->shimmer = g_fx.shimmer;
    sc->tilt = g_fx.tilt; sc->tilt_res = g_fx.tilt_res;
    sc->ch_rate = g_fx.chorus_rate; sc->ch_depth = g_fx.chorus_depth; sc->ch_mix = g_fx.chorus_mix; sc->ch_fbk = g_fx.chorus_fbk;
    sc->gate_mode = g_fx.gate_mode; sc->autopan = g_fx.autopan;
    sc->del_sync = g_fx.delay_sync;
    sc->del_time = g_fx.delay_time; sc->del_fbk = g_fx.delay_fbk; sc->del_damp = g_fx.delay_damp; sc->del_mix = g_fx.delay_mix;
    sc->rev_size = g_fx.rev_size; sc->rev_damp = g_fx.rev_damp; sc->rev_mix = g_fx.rev_mix;
    sc->master_glue = g_fx.master_glue; sc->stereo_width = g_eng.stereo_width; sc->comb_freeze = g_eng.comb_freeze;
    sc->skrw_mix = skrw_mix_lvl; sc->drum_mix = g_drums.master_lvl;
    sc->bass_lvl = g_syn.bass_lvl; sc->lead_lvl = g_syn.lead_lvl;
    sc->kit_id = g_drums.kit_id; sc->bass_wave = g_syn.bass_wave; sc->lead_wave = g_syn.lead_wave;
    sc->voice_mute_mask = g_eng.voice_mute_mask; sc->drum_mute_mask = g_drums.mute_mask;
    sc->track_mute_mask = g_mod.track_mute_mask;
}

static void apply_scene(const skr_scene_t *sc)
{
    if (!sc->valid) return;
    g_eng.patch = sc->patch;
    g_fx.drive = sc->drive; g_fx.fold = sc->fold; g_fx.crush = sc->crush; g_fx.shimmer = sc->shimmer;
    g_fx.tilt = sc->tilt; g_fx.tilt_res = sc->tilt_res;
    g_fx.chorus_rate = sc->ch_rate; g_fx.chorus_depth = sc->ch_depth; g_fx.chorus_mix = sc->ch_mix; g_fx.chorus_fbk = sc->ch_fbk;
    g_fx.gate_mode = sc->gate_mode; g_fx.autopan = sc->autopan;
    g_fx.delay_sync = sc->del_sync;
    g_fx.delay_time = sc->del_time; g_fx.delay_fbk = sc->del_fbk; g_fx.delay_damp = sc->del_damp; g_fx.delay_mix = sc->del_mix;
    g_fx.rev_size = sc->rev_size; g_fx.rev_damp = sc->rev_damp; g_fx.rev_mix = sc->rev_mix;
    g_fx.master_glue = sc->master_glue; g_eng.stereo_width = sc->stereo_width; g_eng.comb_freeze = sc->comb_freeze & 1u;
    skrw_mix_lvl = sc->skrw_mix; g_drums.master_lvl = sc->drum_mix;
    g_syn.bass_lvl = sc->bass_lvl; g_syn.lead_lvl = sc->lead_lvl;
    g_drums.kit_id = sc->kit_id % DRM_NUM_KITS;
    skr_drums_load_kit(&g_drums, (uint8_t)(sc->kit_id % DRM_NUM_KITS));   /* keep the kit's drive in sync */
    g_syn.bass_wave = sc->bass_wave % SYN_NUM_BWAVES;
    g_syn.lead_wave = sc->lead_wave % SYN_NUM_LWAVES;
    g_eng.voice_mute_mask = sc->voice_mute_mask & 15u;
    g_drums.mute_mask = sc->drum_mute_mask & 0x3Fu;
    g_mod.track_mute_mask = sc->track_mute_mask & 15u;
}

#define SKR_SAVE_VER_V7 7u      /* what 1.2.0 wrote: read-only from now on, never re-defined */
#define SKR_SAVE_VER    8u      /* what this build writes */
#define EXT_MOTIONCFG_AT (2358u)                 /* lane mask + morph mode */
#define EXT_CHORD_AT     (2360u)                 /* lead chord type (0..7) */
#define SKR_SAVE_EXT    2361u   /* reserved tail: ... LENGTH 2166 (192 B), motion cfg 2358 (2 B), chord 2360 */
_Static_assert(2166u + 192u + 2u <= SKR_SAVE_EXT, "the reserved tail must hold the note-length and motion config");

/* ---- v7: FROZEN. Do not add, remove or reorder a single field: this exact layout is what is sitting in
 * the flash of every 1.2.0 user, and the migration converts it byte for byte. */
typedef struct {
    uint8_t ver, preset_idx, ch, oct, user_slot, viz_mode, scale_id, ui_theme;
    uint8_t perf_keys_mode, pat_len, swing, step_prob, bank_follow, drums_to_fx, synths_to_fx, sync_int;
    uint16_t bpm, chaos_drift, morph_speed;
    char name[10];
    uint8_t bass_preset, lead_preset;
    skr_scene_t scene;
    skr_lfo_t lfo[SKR_NUM_LFOS];
    uint8_t env_mode, arp_mode, arp_div, arp_oct;
    uint16_t env_atk, env_dec, env_sus, env_rel;
    int16_t env_flow;
    /* Pro Per-Voice Drum & Synth tone + ADSR parameters */
    uint16_t drm_tune[DRM_NUM_VOICES], drm_decay[DRM_NUM_VOICES], drm_tone[DRM_NUM_VOICES], drm_lvl[DRM_NUM_VOICES];
    uint16_t drum_tune, drum_drv, sidechain;
    uint16_t bass_cut, bass_res, bass_atk, bass_dec, bass_sus, bass_fenv, bass_sub;
    uint16_t lead_cut, lead_res, lead_det, lead_atk, lead_rel, lead_fenv;
    /* Polymeter lengths, Euclidean & Randomizer state */
    uint8_t drm_len[DRM_NUM_VOICES], trk_len[4], rand_density, rand_style;
    skr_euclid_t eucl[SKR_EUCL_SLOTS];
    /* Full 64-step 4-track pattern data + per-step P-Locks */
    skr_seq_step_t   steps[SKR_SEQ_STEPS];
    uint8_t          drum_steps[SKR_SEQ_STEPS];
    skr_drum_plock_t drum_plock[SKR_SEQ_STEPS];
    skr_bass_step_t  bass_steps[SKR_SEQ_STEPS];
    skr_lead_step_t  lead_steps[SKR_SEQ_STEPS];
} skr_save_v7_t;

_Static_assert(sizeof(skr_save_v7_t) == 1700u, "the v7 trunk is FROZEN: projects stored by 1.2.0 depend on this exact size");
_Static_assert(sizeof(skr_save_v7_t) <= SECTOR_MAX, "v7 must fit inside 1 flash sector");
/* The trunk is FROZEN: `proj_load_slot` reads a legacy record only when its length is *exactly*
 * sizeof(skr_save_v7_t) (`blob_load`), so adding, removing or reordering a field here makes every 1.2.0
 * project unreadable instead of silently misparsed. Treat this struct as an on-disk format, not as RAM.
 * The size was measured once by writing it into a const probe array and reading it out of the built image
 * (a RAM delta lies: symbol alignment pads it). */
/* The trunk is FROZEN: `proj_load_slot` reads a legacy record only when its length is *exactly*
 * sizeof(skr_save_v7_t) (`blob_load`), so adding, removing or reordering a field here makes every 1.2.0
 * project unreadable instead of silently misparsed. Treat this struct as an on-disk format, not as RAM. */

/* ---- v8: the v7 trunk plus a reserved tail. A v7 record is migrated in RAM on load (copy the trunk,
 * mark it v8, ext_len = 0) and applied as if it were v8, so 1.2.0 projects keep working forever. */
typedef struct {
    skr_save_v7_t base;         /* byte-identical trunk: the version marker lives in base.ver */
    uint16_t ext_len;           /* how many bytes of ext are meaningful (0 on a migrated v7) */
    uint8_t ext[SKR_SAVE_EXT];
} skr_save_v8_t;

_Static_assert(sizeof(skr_save_v8_t) <= SECTOR_MAX, "v8 must fit inside 1 flash sector");

/* ---- Project store: two A/B copies per slot inside the 128 KiB slots window (store.h SLOTS_AT, already in
 * the flash allow-list and unused by 1.2.0). Each copy is one 4 KiB sector: 16 B header + the record, with
 * the header written LAST, so a save cut short leaves the other copy (and therefore the previous project)
 * intact. This also fixes the old blobs living outside the documented windows of fm1_flash_map.h. */
#define PROJ_HDR_MAGIC 0x38524B53u          /* "SKR8" */
#define PROJ_HDR_BYTES 16u
#define PROJ_COPY_OFS  0x1000u              /* copy B = one sector after copy A */
_Static_assert(PROJ_HDR_BYTES + sizeof(skr_save_v8_t) <= PROJ_COPY_OFS, "header + record must fit one copy");

static uint32_t proj_at(uint32_t slot, uint32_t copy)
{
    return SLOTS_AT + (slot & 7u) * (SLOT_SECT * 0x1000u) + copy * PROJ_COPY_OFS;
}

/* header only: 0 = valid, -1 = nothing there (or another format's length) */
static int proj_head(uint32_t slot, uint32_t copy, uint32_t h[4])
{
    if (st_read(proj_at(slot, copy), h, PROJ_HDR_BYTES) != 0) return -1;
    if (h[0] != PROJ_HDR_MAGIC) return -1;
    /* A record written by an older build carries a SHORTER tail (it has grown 96 -> 624 -> 2166 -> 2326 ->
     * 2358). Requiring sizeof() made those projects read as "empty". Accept anything that holds at least the
     * frozen v7 trunk and fits the copy; the missing tail is zeroed on read. */
    if (h[2] < (uint32_t)sizeof(skr_save_v7_t) || h[2] > (uint32_t)sizeof(skr_save_v8_t)) return -1;
    return 0;
}

static int proj_read_copy(uint32_t slot, uint32_t copy, skr_save_v8_t *out, uint32_t *gen)
{
    uint32_t h[4], at = proj_at(slot, copy);
    static skr_save_v8_t tmp;
    if (proj_head(slot, copy, h) != 0) return -1;
    memset(&tmp, 0, sizeof(tmp));
    if (st_read(at + PROJ_HDR_BYTES, &tmp, h[2]) != 0) return -1;
    if (crc32((const uint8_t *)&tmp, h[2]) != h[3]) return -1;
    memcpy(out, &tmp, sizeof(*out));      /* an older record leaves its missing tail at zero */
    if (out->ext_len > SKR_SAVE_EXT) out->ext_len = SKR_SAVE_EXT;
    {   /* the tail can only claim the bytes the record really carried (trunk + ext_len field = 1702) */
        uint32_t avail = h[2] > (uint32_t)(sizeof(out->base) + 2u) ? h[2] - (uint32_t)(sizeof(out->base) + 2u) : 0u;
        if ((uint32_t)out->ext_len > avail) out->ext_len = (uint16_t)avail;
    }
    if (gen) *gen = h[1];
    return 0;
}

static int proj_write_copy(uint32_t slot, uint32_t copy, const skr_save_v8_t *rec, uint32_t gen)
{
    uint32_t at = proj_at(slot, copy), h[4], took;
    int rc;
    if (!flash_ok || PROJ_HDR_BYTES + sizeof(*rec) > PROJ_COPY_OFS) return -1;
    h[0] = PROJ_HDR_MAGIC; h[1] = gen; h[2] = (uint32_t)sizeof(*rec);
    h[3] = crc32((const uint8_t *)rec, sizeof(*rec));
    fm1_wdt_feed();
    if ((rc = fl_erase4k(at, &took)) != 0) return rc;
    if ((rc = fl_write(at + PROJ_HDR_BYTES, (const uint8_t *)rec, sizeof(*rec))) != 0) return rc;
    /* Read it back before saying "saved": a bad sector is the failure mode that loses a project.
     * A second write+verify after a short settle is what makes the newer flash parts (UC25HQ80 and
     * similar) reliable: the first program of a fresh 4 KiB sector sometimes lands late there. */
    if ((rc = st_verify(at + PROJ_HDR_BYTES, (const uint8_t *)rec, sizeof(*rec))) != 0) {
        fm1_wdt_feed();
        fm1_delay_ms(5);
        if ((rc = fl_write(at + PROJ_HDR_BYTES, (const uint8_t *)rec, sizeof(*rec))) != 0) return rc;
        if ((rc = st_verify(at + PROJ_HDR_BYTES, (const uint8_t *)rec, sizeof(*rec))) != 0) return rc;
    }
    return fl_write(at, (const uint8_t *)h, PROJ_HDR_BYTES);   /* the header last: a cut save stays invalid */
}

/* the newest valid copy of a slot (one payload read; a bad CRC falls back to the other copy) */
static int proj_read_slot(uint32_t slot, skr_save_v8_t *out, uint32_t *gen)
{
    uint32_t ha[4], hb[4];
    int va = (proj_head(slot, 0u, ha) == 0), vb = (proj_head(slot, 1u, hb) == 0);
    if (!va && !vb) return -1;
    if (va && (!vb || ha[1] >= hb[1])) {
        if (proj_read_copy(slot, 0u, out, gen) == 0) return 0;
        return proj_read_copy(slot, 1u, out, gen);
    }
    if (proj_read_copy(slot, 1u, out, gen) == 0) return 0;
    return proj_read_copy(slot, 0u, out, gen);
}

/* write to the copy that does NOT hold the newest project, with the next generation number */
static int proj_save_slot(uint32_t slot, const skr_save_v8_t *rec)
{
    uint32_t ha[4], hb[4], gen = 1u, copy = 0u;
    int va = (proj_head(slot, 0u, ha) == 0), vb = (proj_head(slot, 1u, hb) == 0);
    if (va && vb) { gen = (ha[1] > hb[1] ? ha[1] : hb[1]) + 1u; copy = (ha[1] <= hb[1]) ? 0u : 1u; }
    else if (va)  { gen = ha[1] + 1u; copy = 1u; }
    else if (vb)  { gen = hb[1] + 1u; copy = 0u; }
    return proj_write_copy(slot, copy, rec, gen);
}

/* v8 if there is one, else a legacy v7 blob migrated in RAM. 1 = *rec holds a project to apply. */
static uint8_t proj_load_slot(uint32_t slot, skr_save_v8_t *rec)
{
    static skr_save_v7_t old;
    if (proj_read_slot(slot, rec, 0) == 0) return 1u;
    if (blob_load(slot & 7u, &old, sizeof(old)) == 0 && old.ver == SKR_SAVE_VER_V7) {
        memset(rec, 0, sizeof(*rec));
        memcpy(&rec->base, &old, sizeof(old));
        rec->base.ver = SKR_SAVE_VER;       /* migrated: the trunk is the same, only the marker changes */
        rec->ext_len = 0u;
        return 1u;
    }
    return 0u;
}

typedef struct {
    uint8_t ver, ch, oct, preset, user_slot, viz_mode, scale_id, ui_theme;
    uint16_t bpm;
    uint8_t midi_mode, midi_base;   /* 0 = note routing follows the screen, 1 = per MIDI channel (base..base+3) */
    uint8_t lfx_p[LFX_COUNT][4];    /* live FX parameters survive power-off (own sector, no project change) */
} skr_settings_t;
static skr_settings_t g_set = { SKR_SAVE_VER, 0, 0, 0, 0, 0, 1, 0, 120u };
static skr_settings_t settings_shadow;   /* what the sector really holds: a save writes only when it differs */
static uint32_t set_dirty_ms;            /* debounce for the settings autosave (audit A-3) */
static uint8_t cur_preset = 0u;

static void sanitize_name(char dst[10], const char *src)
{
    uint32_t i;
    for (i = 0u; i < 8u; i++) {
        char c = src ? src[i] : ' ';
        if (c == 0) {
            while (i < 8u) dst[i++] = ' ';
            break;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ' ') {
            dst[i] = c;
        } else if (c >= 'a' && c <= 'z') {
            dst[i] = (char)(c - 'a' + 'A');
        } else {
            dst[i] = ' ';
        }
    }
    dst[8] = 0;
    dst[9] = 0;
}

static void scan_flash_slots(void)
{
    static skr_save_v8_t tmp;
    uint32_t i;
    for (i = 0u; i < NBLOB; i++) {
        /* a valid project with an empty name must still be listed (it was invisible before) */
        if (proj_load_slot(i, &tmp)) {
            slot_used[i] = 1u;
            sanitize_name(slot_names[i], tmp.base.name[0] ? tmp.base.name : "PROJECT ");
        } else {
            slot_used[i] = 0u;
            sanitize_name(slot_names[i], "--EMPTY-");
        }
    }
}

typedef struct {
    uint8_t valid;
    uint8_t drm_len[DRM_NUM_VOICES], trk_len[4];
    skr_euclid_t     eucl[SKR_EUCL_SLOTS];
    uint8_t          drum_steps[SKR_SEQ_STEPS];
    skr_seq_step_t   steps[SKR_SEQ_STEPS];
    skr_drum_plock_t drum_plock[SKR_SEQ_STEPS];
    skr_bass_step_t  bass_steps[SKR_SEQ_STEPS];
    skr_lead_step_t  lead_steps[SKR_SEQ_STEPS];
} skr_undo_t;
static skr_undo_t undo_snap;

static void undo_capture(void)
{
    uint32_t i;
    for (i = 0u; i < DRM_NUM_VOICES; i++) undo_snap.drm_len[i] = g_mod.drm_len[i];
    for (i = 0u; i < 4u; i++) undo_snap.trk_len[i] = g_mod.trk_len[i];
    for (i = 0u; i < SKR_EUCL_SLOTS; i++) undo_snap.eucl[i] = g_mod.eucl[i];
    for (i = 0u; i < SKR_SEQ_STEPS; i++) {
        undo_snap.steps[i]      = g_mod.steps[i];
        undo_snap.drum_steps[i] = g_mod.drum_steps[i];
        undo_snap.drum_plock[i] = g_mod.drum_plock[i];
        undo_snap.bass_steps[i] = g_mod.bass_steps[i];
        undo_snap.lead_steps[i] = g_mod.lead_steps[i];
    }
    undo_snap.valid = 1u;
}

static uint8_t undo_restore(void)
{
    uint32_t i;
    if (!undo_snap.valid) return 0u;
    for (i = 0u; i < DRM_NUM_VOICES; i++) g_mod.drm_len[i] = undo_snap.drm_len[i];
    for (i = 0u; i < 4u; i++) g_mod.trk_len[i] = undo_snap.trk_len[i];
    for (i = 0u; i < SKR_EUCL_SLOTS; i++) g_mod.eucl[i] = undo_snap.eucl[i];
    for (i = 0u; i < SKR_SEQ_STEPS; i++) {
        g_mod.steps[i]      = undo_snap.steps[i];
        g_mod.drum_steps[i] = undo_snap.drum_steps[i];
        g_mod.drum_plock[i] = undo_snap.drum_plock[i];
        g_mod.bass_steps[i] = undo_snap.bass_steps[i];
        g_mod.lead_steps[i] = undo_snap.lead_steps[i];
    }
    undo_snap.valid = 0u;       /* one level, by design */
    return 1u;
}

/* ---- Song mode: a chain of up to 16 pattern banks with repeats, switched exactly at the pattern cycle
 * boundary (never mid-bar). It lives in the v8 record's reserved tail, so no format change is needed: a
 * project without a chain just stores a one-link chain. */
typedef struct { uint8_t bank, reps; } skr_chain_link_t;
static skr_chain_link_t chain[16];
static uint8_t chain_len = 1u, chain_sel, chain_on, chain_pos, chain_rep = 1u;
static uint8_t chain_pend;          /* started mid-bar: enter link 0 exactly on the next bar line */
static uint32_t chain_last_cyc;

static void song_reset(void)
{
    uint32_t i;
    memset(chain, 0, sizeof(chain));
    for (i = 0u; i < 16u; i++) chain[i].reps = 1u;
    chain_len = 1u; chain_sel = 0u; chain_on = 0u; chain_pos = 0u; chain_rep = 1u;
    chain_pend = 0u;
    chain_last_cyc = 0u;
}

/* ext layout: [0] = chain_len, then (bank, reps) per link. ext_len says how many bytes are meaningful. */
static void song_store_ext(skr_save_v8_t *rec)
{
    uint32_t i, n = chain_len ? chain_len : 1u;
    if (n > 16u) n = 16u;
    rec->ext[0] = (uint8_t)n;
    for (i = 0u; i < n; i++) {
        rec->ext[1u + i * 2u] = (uint8_t)(chain[i].bank & 3u);
        rec->ext[2u + i * 2u] = (uint8_t)(chain[i].reps ? chain[i].reps : 1u);
    }
    /* ext_len is set once by ext_pack(), which also stores the macro motion after the chain */
}

static void song_load_ext(const skr_save_v8_t *rec)
{
    uint32_t i, n;
    song_reset();
    if (rec->ext_len < 1u) return;                  /* a v7 migration carries no chain */
    n = rec->ext[0];
    if (n < 1u) n = 1u;
    if (n > 16u) n = 16u;
    if ((uint32_t)rec->ext_len < 1u + n * 2u) return;   /* truncated tail: keep the default chain */
    for (i = 0u; i < n; i++) {
        chain[i].bank = (uint8_t)(rec->ext[1u + i * 2u] & 3u);
        chain[i].reps = (uint8_t)(rec->ext[2u + i * 2u] & 7u);
        if (chain[i].reps < 1u) chain[i].reps = 1u;
    }
    chain_len = (uint8_t)n;
}

/* Settings: read a shorter (older) record instead of rejecting it, so adding a field never resets the
 * user's tempo / MIDI channel / theme again. A longer record (a future firmware) is refused: better the
 * defaults than a half-understood struct. */
static int settings_load_n(void *p, uint32_t n)
{
    uint32_t h[3], got;
    if (!flash_ok) return -1;
    if (st_read(SETTINGS_AT, h, sizeof h)) return -1;
    if (h[0] != STORE_MAGIC) return -1;
    got = h[1];
    if (got < 1u || got > n) return -1;
    memset(p, 0, n);
    if (st_read(SETTINGS_AT + sizeof h, p, got)) return -1;
    return crc32((const uint8_t *)p, got) == h[2] ? 0 : -1;
}

/* ---- Macro motion: while armed, the four macros (PTCH/CUT/DEL/FLOW) are written into the current step
 * of the pattern; on playback they are pushed back into the patch, so a gesture becomes part of the loop.
 * Stored in the reserved tail, after the song chain. */
#define EXT_CHAIN_AT   0u
#define EXT_MOTION_AT  40u
#define EXT_MOTION_LEN (1u + 4u * SKR_SEQ_STEPS * 2u)     /* flags + 4 macros x 64 steps x 16 bit */
#define EXT_NUDGE_AT   (EXT_MOTION_AT + EXT_MOTION_LEN)   /* 553: drum microtiming, 1 byte per step */
#define EXT_NUDGE_LEN  SKR_SEQ_STEPS
#define EXT_ROUTE_AT   (EXT_NUDGE_AT + EXT_NUDGE_LEN)     /* 617: per-track rack routing (1 byte) */
#define EXT_SENDS_AT   (EXT_ROUTE_AT + 1u)                 /* 618: delay sends x3, reverb sends x3 (u16) */
#define EXT_LANEPL_AT  (EXT_SENDS_AT + 12u)                /* 630: per-lane drum P-locks (6 x 64 x 4 B) */
#define EXT_LANEPL_LEN (DRM_NUM_VOICES * SKR_SEQ_STEPS * 4u)
#define EXT_HOLD_AT    (EXT_LANEPL_AT + EXT_LANEPL_LEN)    /* 2166: note LENGTH in steps, one byte per step */
#define EXT_HOLD_LEN   (3u * SKR_SEQ_STEPS)                /* 192 B: SKRW, bass, lead */

static void ext_pack(skr_save_v8_t *rec)
{
    uint32_t n;
    song_store_ext(rec);                                   /* writes EXT_CHAIN_AT */
    rec->ext[EXT_MOTION_AT] = motion_on;
    for (n = 0u; n < 4u; n++)
        memcpy(&rec->ext[EXT_MOTION_AT + 1u + n * SKR_SEQ_STEPS * 2u], motion[n], SKR_SEQ_STEPS * 2u);
    memcpy(&rec->ext[EXT_NUDGE_AT], g_mod.drm_nudge, EXT_NUDGE_LEN);
    rec->ext[EXT_ROUTE_AT] = (uint8_t)(fx_route & 7u);
    memcpy(&rec->ext[EXT_SENDS_AT], send_del_lvl, 6u);
    memcpy(&rec->ext[EXT_SENDS_AT + 6u], send_rev_lvl, 6u);
    memcpy(&rec->ext[EXT_LANEPL_AT], g_mod.drum_plock_lane, EXT_LANEPL_LEN);
    memcpy(&rec->ext[EXT_HOLD_AT], g_mod.hold, EXT_HOLD_LEN);
    rec->ext[EXT_MOTIONCFG_AT] = motion_lane_mask;
    rec->ext[EXT_MOTIONCFG_AT + 1u] = morph_mode;
    rec->ext[EXT_CHORD_AT] = lead_chord_type;
    rec->ext_len = (uint16_t)(EXT_CHORD_AT + 1u);
}

static void ext_unpack(const skr_save_v8_t *rec)
{
    song_load_ext(rec);                                    /* checks ext_len before touching the chain */
    if (rec->ext_len >= EXT_MOTION_AT + EXT_MOTION_LEN) {   /* motion tables */
        uint32_t n;
        motion_on = rec->ext[EXT_MOTION_AT] & 0x0Fu;
        for (n = 0u; n < 4u; n++)
            memcpy(motion[n], &rec->ext[EXT_MOTION_AT + 1u + n * SKR_SEQ_STEPS * 2u], SKR_SEQ_STEPS * 2u);
    } else {                                               /* a project from before motion: no inherit */
        memset(motion, 0, sizeof(motion));
        motion_on = 0u;
    }
    if (rec->ext_len >= EXT_NUDGE_AT + EXT_NUDGE_LEN)
        memcpy(g_mod.drm_nudge, &rec->ext[EXT_NUDGE_AT], EXT_NUDGE_LEN);
    else
        memset(g_mod.drm_nudge, 0, EXT_NUDGE_LEN);
    fx_route = (rec->ext_len >= EXT_ROUTE_AT + 1u) ? (uint8_t)(rec->ext[EXT_ROUTE_AT] & 7u) : 0x07u;
    if (rec->ext_len >= EXT_SENDS_AT + 12u) {
        uint32_t k;
        memcpy(send_del_lvl, &rec->ext[EXT_SENDS_AT], 6u);
        memcpy(send_rev_lvl, &rec->ext[EXT_SENDS_AT + 6u], 6u);
        for (k = 0u; k < 3u; k++) {                 /* sanitize what flash gave us */
            if (send_del_lvl[k] > 1023u) send_del_lvl[k] = 1023u;
            if (send_rev_lvl[k] > 1023u) send_rev_lvl[k] = 1023u;
        }
    } else {
        uint32_t k;
        for (k = 0u; k < 3u; k++) { send_del_lvl[k] = 1023u; send_rev_lvl[k] = 1023u; }
    }
    if (rec->ext_len >= EXT_LANEPL_AT + EXT_LANEPL_LEN) {
        memcpy(g_mod.drum_plock_lane, &rec->ext[EXT_LANEPL_AT], EXT_LANEPL_LEN);
    } else {
        /* a record from before per-lane P-locks: the shared (track-step) plock was what every lane read, so
         * copying it into the six lanes reproduces the old sound exactly. */
        uint32_t s, l;
        for (s = 0u; s < SKR_SEQ_STEPS; s++)
            for (l = 0u; l < DRM_NUM_VOICES; l++)
                g_mod.drum_plock_lane[l][s] = g_mod.drum_plock[s];
    }
    if (rec->ext_len >= EXT_HOLD_AT + EXT_HOLD_LEN) memcpy(g_mod.hold, &rec->ext[EXT_HOLD_AT], EXT_HOLD_LEN);
    else memset(g_mod.hold, 0, sizeof(g_mod.hold));   /* old project: gate fractions, as before */
    if (rec->ext_len >= EXT_MOTIONCFG_AT + 2u) {
        motion_lane_mask = (uint8_t)(rec->ext[EXT_MOTIONCFG_AT] & 0x0Fu);
        morph_mode = (uint8_t)(rec->ext[EXT_MOTIONCFG_AT + 1u] % 4u);
    } else {                                          /* a project from before the motion page */
        motion_lane_mask = 0x0Fu;
        morph_mode = 1u;
    }
    g_eng.morph_mode = morph_mode;
    if (rec->ext_len >= EXT_CHORD_AT + 1u) lead_chord_type = (uint8_t)(rec->ext[EXT_CHORD_AT] & 7u);
    else lead_chord_type = 0u;                 /* projects from before the chord page */
    g_syn.chord_type = lead_chord_type;
}

static uint8_t safe_save_user(uint32_t slot)
{
    static skr_save_v7_t blob;   /* the trunk: the field writes below stay exactly as 1.2.0 had them */
    /* H-6: silence the engine BEFORE photographing the state, or a live recording can leave the record
     * half-written (motion / live-rec still running while we read it). */
    saving_mute = 1u;
    RING_PUBLISH();
    fm1_delay_ms(10);
    uint32_t i, s = slot & 7u;
    int rc;
    memset(&blob, 0, sizeof(blob));
    blob.ver = SKR_SAVE_VER_V7;   /* the trunk keeps its v7 shape; the container says v8 */
    blob.preset_idx = cur_preset;
    blob.ch = g_set.ch; blob.oct = g_set.oct;
    blob.user_slot = (uint8_t)s; blob.viz_mode = g_set.viz_mode;
    blob.scale_id = g_mod.scale_id; blob.ui_theme = ui_theme;
    blob.perf_keys_mode = perf_keys_mode;
    blob.pat_len = g_mod.pat_len; blob.swing = g_mod.swing;
    blob.step_prob = g_mod.step_prob; blob.bank_follow = g_mod.bank_follow;
    blob.drums_to_fx = g_drums.to_fx; blob.synths_to_fx = g_syn.to_fx;
    blob.sync_int = (uint8_t)(clk_sync_int ? 1u : 0u);
    blob.bpm = g_mod.bpm; blob.chaos_drift = g_mod.chaos_drift; blob.morph_speed = g_eng.morph_speed;
    sanitize_name(cur_proj_name, cur_proj_name);
    sanitize_name(blob.name, cur_proj_name);
    blob.bass_preset = g_syn.bass_preset;
    blob.lead_preset = g_syn.lead_preset;
    capture_scene(&blob.scene);
    for (i = 0; i < SKR_NUM_LFOS; i++) blob.lfo[i] = g_mod.lfo[i];
    blob.env_mode = g_mod.env.mode; blob.env_atk = g_mod.env.attack; blob.env_dec = g_mod.env.decay;
    blob.env_sus = g_mod.env.sustain; blob.env_rel = g_mod.env.release; blob.env_flow = g_mod.env.env_to_flow;
    blob.arp_mode = g_mod.arp.mode; blob.arp_div = g_mod.arp.div_idx; blob.arp_oct = g_mod.arp.octaves;

    for (i = 0u; i < DRM_NUM_VOICES; i++) {
        blob.drm_tune[i]  = g_drums.v_tune[i];
        blob.drm_decay[i] = g_drums.v_decay[i];
        blob.drm_tone[i]  = g_drums.v_tone[i];
        blob.drm_lvl[i]   = g_drums.v_lvl[i];
        blob.drm_len[i]   = g_mod.drm_len[i];
    }
    for (i = 0u; i < 4u; i++) blob.trk_len[i] = g_mod.trk_len[i];
    for (i = 0u; i < SKR_EUCL_SLOTS; i++) blob.eucl[i] = g_mod.eucl[i];
    blob.rand_density = g_mod.rand_density;
    blob.rand_style = g_mod.rand_style;
    blob.drum_tune = g_drums.tune; blob.drum_drv = g_drums.drive; blob.sidechain = g_drums.sidechain;
    blob.bass_cut = g_syn.bass_cut; blob.bass_res = g_syn.bass_res; blob.bass_atk = g_syn.bass_atk;
    blob.bass_dec = g_syn.bass_dec; blob.bass_sus = g_syn.bass_sus; blob.bass_fenv = g_syn.bass_fenv_amt; blob.bass_sub = g_syn.bass_sub;
    blob.lead_cut = g_syn.lead_cut; blob.lead_res = g_syn.lead_res; blob.lead_det = g_syn.lead_det;
    blob.lead_atk = g_syn.lead_atk; blob.lead_rel = g_syn.lead_rel; blob.lead_fenv = g_syn.lead_fenv_amt;

    for (i = 0; i < SKR_SEQ_STEPS; i++) {
        blob.steps[i] = g_mod.steps[i];
        blob.drum_steps[i] = g_mod.drum_steps[i];
        blob.drum_plock[i] = g_mod.drum_plock[i];
        blob.bass_steps[i] = g_mod.bass_steps[i];
        blob.lead_steps[i] = g_mod.lead_steps[i];
    }

    /* the v8 container: the v7 trunk plus the reserved tail (nothing uses ext yet) */
    static skr_save_v8_t rec;
    memset(&rec, 0, sizeof(rec));
    memcpy(&rec.base, &blob, sizeof(blob));
    rec.base.ver = SKR_SAVE_VER;
    rec.ext_len = 0u;
    ext_pack(&rec);             /* the reserved tail: song chain + macro motion */

    g_set.user_slot = (uint8_t)s;
    g_set.midi_mode = midi_mode;    /* the routing lives in early globals: fold it into the settings record */
    g_set.midi_base = midi_base;
    rc = proj_save_slot(s, &rec);
    if (rc == 0) {
        /* settings live in their own sector: rewrite them only when they really changed, so a project
         * save is ONE sector erase instead of two (half the audio gap) */
        if (memcmp(&g_set, &settings_shadow, sizeof(g_set)) != 0 &&
            settings_save(&g_set, sizeof(g_set)) == 0)
            settings_shadow = g_set;
        slot_used[s] = 1u;
        sanitize_name(slot_names[s], cur_proj_name);
    }
    RING_PUBLISH();
    saving_mute = 0u;
    return (uint8_t)(rc == 0);
}

static void apply_theme(uint8_t t);

static uint8_t safe_load_user(uint32_t slot)
{
    static skr_save_v8_t rec;
    static skr_save_v7_t blob;
    uint32_t i, s = slot & 7u;
    if (proj_load_slot(s, &rec)) {
        blob = rec.base;            /* v8, or a v7 migrated in RAM: the trunk is the same either way */
        saving_mute = 1u;
        RING_PUBLISH();
        fm1_delay_ms(10);
        g_set.user_slot = (uint8_t)s;
        apply_scene(&blob.scene);
        g_syn.bass_preset = (uint8_t)(blob.bass_preset % SYN_NUM_BPRESETS);
        g_syn.lead_preset = (uint8_t)(blob.lead_preset % SYN_NUM_LPRESETS);
        g_syn.bass_wave   = (uint8_t)(blob.scene.bass_wave % SYN_NUM_BWAVES);
        g_syn.lead_wave   = (uint8_t)(blob.scene.lead_wave % SYN_NUM_LWAVES);
        sanitize_name(cur_proj_name, blob.name[0] ? blob.name : "PROJECT ");
        sanitize_name(slot_names[s], cur_proj_name);
        slot_used[s] = 1u;
        for (i = 0; i < SKR_NUM_LFOS; i++) g_mod.lfo[i] = blob.lfo[i];
        g_mod.env.mode = blob.env_mode; g_mod.env.attack = blob.env_atk; g_mod.env.decay = blob.env_dec;
        g_mod.env.sustain = blob.env_sus; g_mod.env.release = blob.env_rel; g_mod.env.env_to_flow = blob.env_flow;
        g_mod.arp.mode = blob.arp_mode; g_mod.arp.div_idx = blob.arp_div; g_mod.arp.octaves = blob.arp_oct;
        g_mod.scale_id = blob.scale_id % 7u;
    g_set.ch = blob.ch > 16u ? 0u : blob.ch;          /* H-4: the MIDI channel was saved but never applied */
    midi_ch = midi_mode ? 0u : g_set.ch;
    g_set.oct = ((int8_t)blob.oct < -2 || (int8_t)blob.oct > 2) ? 0u : blob.oct;
    g_set.viz_mode = (uint8_t)(blob.viz_mode % 4u);   /* 4 visualizers (VIZ_COUNT is declared later) */
        ui_theme = blob.ui_theme % THEME_COUNT;
        g_set.ui_theme = ui_theme;
        apply_theme(ui_theme);
        perf_keys_mode = blob.perf_keys_mode & 1u;
        g_mod.pat_len = (blob.pat_len == 16u || blob.pat_len == 32u || blob.pat_len == 48u || blob.pat_len == 64u) ? blob.pat_len : 16u;
        g_mod.swing = blob.swing > 50u ? 50u : blob.swing;
        g_mod.step_prob = (blob.step_prob < 10u || blob.step_prob > 100u) ? 100u : blob.step_prob;
        g_mod.bank_follow = blob.bank_follow & 1u;
        g_mod.chaos_drift = blob.chaos_drift;
        g_eng.morph_speed = blob.morph_speed < 20u ? 240u : blob.morph_speed;
        g_drums.to_fx = blob.drums_to_fx & 1u;
        g_syn.to_fx = blob.synths_to_fx & 1u;
        clock_set_sync(blob.sync_int);

        for (i = 0u; i < DRM_NUM_VOICES; i++) {
            g_drums.v_tune[i]  = blob.drm_tune[i]  <= 1023u ? blob.drm_tune[i]  : 512u;
            g_drums.v_decay[i] = blob.drm_decay[i] <= 1023u ? blob.drm_decay[i] : 512u;
            g_drums.v_tone[i]  = blob.drm_tone[i]  <= 1023u ? blob.drm_tone[i]  : 512u;
            g_drums.v_lvl[i]   = blob.drm_lvl[i]   <= 1023u ? blob.drm_lvl[i]   : 820u;
            g_mod.drm_len[i]   = (blob.drm_len[i] >= 1u && blob.drm_len[i] <= SKR_SEQ_STEPS) ? blob.drm_len[i] : 16u;
        }
        for (i = 0u; i < 4u; i++) {
            g_mod.trk_len[i] = (blob.trk_len[i] >= 1u && blob.trk_len[i] <= SKR_SEQ_STEPS) ? blob.trk_len[i] : g_mod.pat_len;
        }
        for (i = 0u; i < SKR_EUCL_SLOTS; i++) {
            g_mod.eucl[i] = blob.eucl[i];
            if (g_mod.eucl[i].steps < 1u || g_mod.eucl[i].steps > SKR_SEQ_STEPS) g_mod.eucl[i].steps = 16u;
            if (g_mod.eucl[i].pulses > g_mod.eucl[i].steps) g_mod.eucl[i].pulses = g_mod.eucl[i].steps;
        }
        g_mod.rand_density = (blob.rand_density >= 10u && blob.rand_density <= 100u) ? blob.rand_density : 50u;
        g_mod.rand_style = (uint8_t)(blob.rand_style % SKR_NUM_STYLES);
        g_drums.tune = blob.drum_tune <= 1023u ? blob.drum_tune : 512u;
        g_drums.drive = blob.drum_drv; g_drums.sidechain = blob.sidechain;
        g_syn.bass_cut = blob.bass_cut; g_syn.bass_res = blob.bass_res; g_syn.bass_atk = blob.bass_atk;
        g_syn.bass_dec = blob.bass_dec; g_syn.bass_sus = blob.bass_sus; g_syn.bass_fenv_amt = blob.bass_fenv; g_syn.bass_sub = blob.bass_sub;
        g_syn.lead_cut = blob.lead_cut; g_syn.lead_res = blob.lead_res; g_syn.lead_det = blob.lead_det;
        g_syn.lead_atk = blob.lead_atk; g_syn.lead_rel = blob.lead_rel; g_syn.lead_fenv_amt = blob.lead_fenv;

        for (i = 0; i < SKR_SEQ_STEPS; i++) {
            g_mod.steps[i] = blob.steps[i];
            g_mod.drum_steps[i] = blob.drum_steps[i];
            g_mod.drum_plock[i] = blob.drum_plock[i];
            g_mod.bass_steps[i] = blob.bass_steps[i];
            g_mod.lead_steps[i] = blob.lead_steps[i];
        }
        g_mod.bpm = blob.bpm < 40u ? 120u : (blob.bpm > 240u ? 240u : blob.bpm);
        g_set.bpm = g_mod.bpm;      /* keep the boot copy in sync, else the next power-on restores an old tempo */
        clk_tempo = g_mod.bpm;
        ext_unpack(&rec);           /* one-link chain and no motion if the project predates them */
        /* Nothing that was already in flight belongs to the project that has just been loaded: a pending
         * drum hit, a ratchet, queued synth events and a half-written motion recording would all leak
         * into it (audit A-2). */
        motion_rec = 0u;
        g_mod.drum_pend_left = 0u;
        g_mod.retrig_rem = 0u;
        syn_q_r = syn_q_w;
        syn_q_reset = 0u;
        drm_mbx_r = drm_mbx_w;
        RING_PUBLISH();
        cur_preset = blob.preset_idx % SKR_NUM_PRESETS;
    g_set.preset = (uint8_t)cur_preset;   /* keep the settings record in sync with what was loaded */
        undo_snap.valid = 0u;       /* a loaded project starts a fresh undo history */
        RING_PUBLISH();
        saving_mute = 0u;
        return 1u;
    }
    return 0u;
}

static void safe_delete_user(uint32_t slot)
{
    uint32_t s = slot & 7u, z[4] = { 0u, 0u, 0u, 0u };
    saving_mute = 1u;
    RING_PUBLISH();
    fm1_delay_ms(10);
    /* invalidate both headers by programming zeros: no sector erase, so no audio gap and no wear */
    if (flash_ok) {
        static const skr_save_v7_t dead;   /* all zeros: ver 0, so the legacy loader rejects it */
        (void)fl_write(proj_at(s, 0u), (const uint8_t *)z, PROJ_HDR_BYTES);
        (void)fl_write(proj_at(s, 1u), (const uint8_t *)z, PROJ_HDR_BYTES);
        /* H-5: without this, a deleted 1.2.0 project came back after a reboot through the legacy blob */
        (void)blob_save(s, &dead, sizeof(dead));
    }
    slot_used[s] = 0u;
    sanitize_name(slot_names[s], "--EMPTY-");
    RING_PUBLISH();
    saving_mute = 0u;
}

/* ---- One-level undo of the pattern. The destructive tools (clear, styles, randomizers, Euclidean)
 * snapshot the pattern before touching it and HOME + OCT+ puts it back. Step edits are not snapshotted:
 * pressing the step again is its own undo. (The buffer is declared before the store code below.) */
/* every pattern-mutating tool of the UI goes through this, so no path can skip the snapshot */
#define UNDO_THEN(call) do { undo_capture(); call; } while (0)

/* Two-step confirmation for anything that throws the current session away (2 s window). A single
 * stray key press can no longer load a project over your work. */
static uint32_t arm_load, arm_new;

static uint8_t confirm_two_step(uint32_t *stamp)
{
    uint32_t now = fm1_ms;
    if (*stamp && (now - *stamp) < 2000u) { *stamp = 0u; return 1u; }
    *stamp = now ? now : 1u;
    return 0u;
}

static void init_new_project(void)
{
    saving_mute = 1u;
    RING_PUBLISH();
    fm1_delay_ms(10);
    cur_preset = 0u;
    skr_load_preset(&g_eng, 0u);
    skr_fx_init(&g_fx, skr_stut_pool, skr_del_pool, skr_rev_pool, skr_chorus_pool);
    skr_drums_load_kit(&g_drums, DRM_KIT_MINIMAL);
    g_drums.mute_mask = 0u; g_drums.sidechain = 0u; g_drums.master_lvl = 880u;
    skr_synth_load_bass_preset(&g_syn, 0u);
    skr_synth_load_lead_preset(&g_syn, 0u);
    g_syn.bass_lvl = 840u; g_syn.lead_lvl = 780u;
    skr_mod_clear_all(&g_mod);
    undo_snap.valid = 0u;       /* NEW wipes the pattern: do not let an old snapshot resurrect it */
    memset(motion, 0, sizeof(motion));   /* ... and the recorded macro motion goes with it */
    memset(g_mod.drm_nudge, 0, SKR_SEQ_STEPS);
    motion_on = 0u; motion_rec = 0u;
    g_mod.env.mode = ENV_MODE_GATE;    /* a fresh project must not drone */
    g_mod.drum_pend_left = 0u; g_mod.retrig_rem = 0u;
    song_reset();                        /* NEW also drops the song chain of the previous project */
    skr_mod_sync_lengths(&g_mod, 16u);
    g_mod.track_mute_mask = 0u; g_eng.voice_mute_mask = 0u;
    g_mod.bpm = 120u; clk_tempo = 120u;
    skrw_mix_lvl = 880u;               /* a new project must have the Skrewell audible */
    sanitize_name(cur_proj_name, "NEW PROJ");
    RING_PUBLISH();
    saving_mute = 0u;
}

/* The drum grid is drawn and edited on the TRACK step, but the engine reads the LANE step
 * (drum_step[lane], period drm_len[lane]). With per-lane lengths the two diverge, which is why hits
 * "did not stick" on lanes whose LLEN was not 16. Everything that reads or writes a drum step goes
 * through this macro so the cell you press is the cell that plays. */
#define DRUM_STEP_AT(lane_, s_) \
    (g_mod.drum_steps[((s_) % ((g_mod.drm_len[(lane_)] >= 1u && g_mod.drm_len[(lane_)] <= SKR_SEQ_STEPS) ? \
                               (uint32_t)g_mod.drm_len[(lane_)] : 16u))])

/* ---- Colours, Themes, Pages & String Helpers */
enum { VIZ_XY = 0, VIZ_VECTOR = 1, VIZ_SCOPE = 2, VIZ_SPEC = 3, VIZ_COUNT = 4 };

static const uint8_t SUB_COUNT[8] = {4u, 3u, 6u, 3u, 8u, 5u, 6u, 7u};

static const char *const PAGE_TAG[8]   = {"HM", "ED", "FX", "LF", "EN", "AR", "SQ", "GL"};
static const char *const TOPO_NAME[5]  = {"LOOP", "PRE ", "BARE", "FOLD", "SHP"};
static const char *const BAR_NAME[8]   = {"PITCH", "FM", "AMP", "AM", "CUT/HP", "TYP/LP", "TIME", "FBK"};
static const char *const LFO_WNAME[5]  = {"SIN", "TRI", "SAW", "SQR", "CHS"};
static const char *const MOD_DNAME[9]  = {"OFF", "FLOW", "PTCH", "CUT", "DEL", "TILT", "DRV", "BASS", "LEAD"};
static const char *const ENV_MNAME[3]  = {"DRONE", "GATE", "TRIG"};
static const char *const ARP_MNAME[6]  = {"OFF", "UP", "DOWN", "UPDN", "RAND", "CHAOS"};
static const char *const ARP_DNAME[4]  = {"1/4", "1/8", "1/16", "1/32"};
static const char *const SCALE_NAME[7] = {"CHROM", "MINOR", "DORIAN", "PHRYG", "PENT", "WHOLE", "5THS"};
static const char *const GATE_NAME[6]  = {"OFF", "1/8", "1/16", "1/32", "EUCL", "CHS"};
static const char *const LIVE_NAME[8]  = {"OFF", "ST1/4", "ST1/8", "ST1/16", "ST1/32", "FREEZ", "REV", "TAPE"};
static const char *const KIT_NAME[DRM_NUM_KITS] = {
    "MINIML", "DRKTCH", "909CLB", "808SUB", "DNBBRK", "INDUS",
    "DUBTCH", "IDMGLC", "AMBNT",  "ACIDHR", "ELCTRO", "LOFIDB"
};
static const char *const STYLE_NAME[SKR_NUM_STYLES] = {"MINIMAL", "DRKTECH", "DNB", "DUBTECH", "INDUS", "IDM", "AMBIENT", "ACID"};
static const char *const CHORD_NAME[8] = {"TRIAD", "MIN", "MAJ", "SUS2", "SUS4", "POWER", "MIN7", "MAJ7"};
static const char *const BWAVE_NAME[SYN_NUM_BWAVES] = {"ACID", "303SQ", "SUB808", "REESE", "FMBAS", "GRITBS"};
static const char *const LWAVE_NAME[SYN_NUM_LWAVES] = {"SUPRSW", "DRKPAD", "DUBCHD", "EPKEYS", "FMBELL", "PLUCK", "ORGAN", "METSTB"};
static const char *const BPRST_NAME[SYN_NUM_BPRESETS] = {
    "ACID303", "DEEPSUB", "RUMBLE",  "REESEDB", "FMLATLY", "MINPLK",  "DRKSAW",  "HOLLOW",
    "SUB808",  "TECHGRT", "DUBSUB",  "NEURORS", "DONKFM",  "WOBBLE",  "INDUSBS", "SILKSUB"
};
static const char *const LPRST_NAME[SYN_NUM_LPRESETS] = {
    "DUBSTAB", "DRKPAD",  "SUPERSW", "DXRHODS", "GLASBEL", "MINPLK",  "CYBORG",  "INDSTAB",
    "ICEPAD",  "ACIDLD",  "CHRDTEC", "BELLPAD", "ORGAN8",  "RESPLK",  "VOIDDRN", "IDMKEY"
};
static const char *const VEL_NAME[4]       = {"NORM", "GHST", "ACC", "HARD"};
static const char *const SK_GATE_NAME[6]   = {"AUTO", "25%", "50%", "100%", "2-ST", "TIE"};
static const char *const SY_GATE_NAME[6]   = {"AUTO", "25%", "50%", "95%", "2-ST", "4-ST"};
static const char *const BMODE_NAME[4]     = {"NORM", "SLID", "ACC", "SL+A"};
static const char *const DSYNC_NAME[5] = {"FREE", "1/16", "1/8", "3/16", "1/4"};
static const char *const TRK_NAME[5]   = {"SKRW", "DRUM", "BASS", "LEAD", "ALL"};
static const char *const LANE_NAME[6]  = {"BD", "SD", "CH", "OH", "CP", "PC"};
static const char *const EUCL_NAME[SKR_EUCL_SLOTS] = {"BD", "SD", "CH", "OH", "CP", "PC", "SKRW", "BASS", "LEAD"};
static const char *const TOOL_TGT_NAME[6] = {"DR.LN", "SKRW", "DRUM", "BASS", "LEAD", "ALL"};
static const char *const THEME_NAME[THEME_COUNT] = {"CRIMSON", "CYBER", "AMBER", "ICE", "MONO"};
static const char *const VIZ_NAME[4]   = {"XY", "VEC", "SCP", "SPC"};

static uint16_t SK_BG, SK_HDR, SK_PANEL, SK_CARD, SK_BDR;
static uint16_t SK_ACC, SK_CYA, SK_AMB, SK_PNK, SK_TXT, SK_DIM, SK_RED;
static uint16_t SK_CRIMSON, SK_CRIM_DIM;
static uint16_t VCOL[4], VCOL_DIM[4], VCOL_MID[4];

static uint16_t rgb_scale(uint16_t c, uint32_t a)
{
    uint32_t r = (((c >> 11) & 31u) * a) >> 8;
    uint32_t g = (((c >> 5) & 63u) * a) >> 8;
    uint32_t b = ((c & 31u) * a) >> 8;
    if (r > 31u) r = 31u;
    if (g > 63u) g = 63u;
    if (b > 31u) b = 31u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint16_t rgb_lerp(uint16_t a, uint16_t b, uint32_t t)
{
    uint32_t inv = 255u - t;
    uint32_t r = ((((a >> 11) & 31u) * inv) + (((b >> 11) & 31u) * t) + 127u) >> 8;
    uint32_t g = ((((a >> 5) & 63u) * inv) + (((b >> 5) & 63u) * t) + 127u) >> 8;
    uint32_t bl = (((a & 31u) * inv) + ((b & 31u) * t) + 127u) >> 8;
    if (r > 31u) r = 31u;
    if (g > 63u) g = 63u;
    if (bl > 31u) bl = 31u;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static inline void cv_pset_a(int32_t x, int32_t y, uint16_t fg, uint32_t a4)
{
    int32_t sy;
    if (a4 == 0u) return;
    if (a4 >= 15u) { cv_pset(x, y, fg); return; }
    sy = y + cv_oy;
    if ((uint32_t)x < cv_w && (uint32_t)sy < cv_h) {
        uint32_t idx = (uint32_t)sy * cv_w + (uint32_t)x;
        uint16_t bg = swap16(cv_px[idx]);
        uint32_t inv = 15u - a4;
        uint32_t r = (((bg >> 11) & 31u) * inv + ((fg >> 11) & 31u) * a4 + 7u) / 15u;
        uint32_t g = (((bg >> 5) & 63u) * inv + ((fg >> 5) & 63u) * a4 + 7u) / 15u;
        uint32_t b = ((bg & 31u) * inv + (fg & 31u) * a4 + 7u) / 15u;
        cv_px[idx] = swap16((uint16_t)((r << 11) | (g << 5) | b));
    }
}

static int32_t cv_text_over(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t fg)
{
    for (; *s; s++) {
        uint32_t gi = glyph(f, (uint8_t)*s), gx, gy, w, bpr;
        const uint8_t *gd;
        w = f->bw[gi];
        bpr = (w + 1u) / 2u;
        gd = f->data + f->off[gi];
        for (gy = 0; gy < f->h; gy++) {
            for (gx = 0; gx < w; gx++) {
                uint32_t v = gd[gy * bpr + (gx >> 1)];
                v = (gx & 1u) ? (v & 15u) : (v >> 4);
                if (v) cv_pset_a(x - (int32_t)f->pad + (int32_t)gx, y + (int32_t)gy, fg, v);
            }
        }
        x += f->adv[gi];
    }
    return x;
}

static void cv_text_cx(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t fg)
{
    int32_t tw = text_w(f, s);
    cv_text_over(cx - (tw >> 1), y, f, s, fg);
}

static void cv_pill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t fill, uint16_t bdr)
{
    if (w < 4 || h < 4) return;
    cv_rect(x + 1, y, w - 2, h, fill);
    cv_rect(x, y + 1, 1, h - 2, fill);
    cv_rect(x + w - 1, y + 1, 1, h - 2, fill);
    if (bdr != fill) {
        cv_rect(x + 1, y, w - 2, 1, bdr);
        cv_rect(x + 1, y + h - 1, w - 2, 1, bdr);
        cv_rect(x, y + 1, 1, h - 2, bdr);
        cv_rect(x + w - 1, y + 1, 1, h - 2, bdr);
    }
}

static void cv_line_thick(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
    cv_line(x0, y0, x1, y1, c);
    if (dx >= dy) cv_line(x0, y0 + 1, x1, y1 + 1, c);
    else          cv_line(x0 + 1, y0, x1 + 1, y1, c);
}

static void cv_hex(int32_t cx, int32_t cy, int32_t r, uint8_t rot,
                   uint16_t c, uint8_t thick, uint8_t dots, uint16_t dot_c)
{
    int32_t vx[6], vy[6];
    uint32_t i;
    if (r < 2) return;
    for (i = 0u; i < 6u; i++) {
        uint8_t ang = (uint8_t)(((i * 256u + 3u) / 6u + rot) & 255u);
        vx[i] = cx + (((int32_t)SKR_SINE_Q15[ang] * r) >> 15);
        vy[i] = cy - (((int32_t)SKR_SINE_Q15[(ang + 64u) & 255u] * r) >> 15);
    }
    for (i = 0u; i < 6u; i++) {
        uint32_t j = (i + 1u) % 6u;
        if (thick) cv_line_thick(vx[i], vy[i], vx[j], vy[j], c);
        else       cv_line(vx[i], vy[i], vx[j], vy[j], c);
    }
    if (dots) {
        for (i = 0u; i < 6u; i++) cv_rect(vx[i] - 1, vy[i] - 1, 3, 3, dot_c);
    }
}

static void apply_theme(uint8_t t)
{
    uint32_t i;
    t %= THEME_COUNT;
    SK_CRIMSON = RGB(236, 32, 50);
    SK_CRIM_DIM = RGB(92, 12, 22);
    SK_RED = RGB(255, 68, 84);
    if (t == 1u) { /* CYBER */
        SK_BG = RGB(5, 6, 10); SK_HDR = RGB(14, 17, 26);
        SK_PANEL = RGB(10, 12, 18); SK_CARD = RGB(18, 22, 34); SK_BDR = RGB(38, 44, 66);
        SK_CYA = RGB(75, 225, 195); SK_ACC = RGB(180, 140, 255);
        SK_AMB = RGB(255, 180, 84); SK_PNK = RGB(255, 107, 157);
        SK_TXT = RGB(236, 240, 248); SK_DIM = RGB(104, 114, 140);
    } else if (t == 2u) { /* AMBER */
        SK_BG = RGB(7, 5, 4); SK_HDR = RGB(22, 15, 10);
        SK_PANEL = RGB(14, 10, 7); SK_CARD = RGB(26, 18, 12); SK_BDR = RGB(58, 40, 26);
        SK_CYA = RGB(255, 195, 75); SK_ACC = RGB(255, 128, 64);
        SK_AMB = RGB(255, 224, 120); SK_PNK = RGB(230, 92, 68);
        SK_TXT = RGB(250, 238, 215); SK_DIM = RGB(138, 108, 84);
    } else if (t == 3u) { /* ICE */
        SK_BG = RGB(4, 7, 12); SK_HDR = RGB(10, 20, 32);
        SK_PANEL = RGB(8, 14, 24); SK_CARD = RGB(14, 24, 38); SK_BDR = RGB(32, 54, 82);
        SK_CYA = RGB(110, 238, 255); SK_ACC = RGB(96, 160, 255);
        SK_AMB = RGB(215, 244, 255); SK_PNK = RGB(165, 130, 255);
        SK_TXT = RGB(238, 248, 255); SK_DIM = RGB(96, 124, 156);
    } else if (t == 4u) { /* MONO */
        SK_BG = RGB(5, 5, 6); SK_HDR = RGB(18, 18, 22);
        SK_PANEL = RGB(11, 11, 14); SK_CARD = RGB(22, 22, 27); SK_BDR = RGB(48, 48, 56);
        SK_CYA = RGB(242, 242, 248); SK_ACC = RGB(175, 175, 190);
        SK_AMB = RGB(255, 255, 255); SK_PNK = RGB(145, 145, 158);
        SK_TXT = RGB(244, 244, 248); SK_DIM = RGB(118, 118, 130);
    } else { /* 0: CRIMSON (Signature Minimalist Red + Obsidian) */
        SK_BG = RGB(6, 7, 10); SK_HDR = RGB(14, 15, 22);
        SK_PANEL = RGB(11, 13, 19); SK_CARD = RGB(18, 20, 29); SK_BDR = RGB(42, 46, 62);
        SK_CYA = RGB(236, 36, 56); SK_ACC = RGB(96, 225, 210);
        SK_AMB = RGB(255, 186, 82); SK_PNK = RGB(185, 130, 255);
        SK_TXT = RGB(244, 246, 252); SK_DIM = RGB(116, 122, 144);
    }
    VCOL[0] = SK_CYA; VCOL[1] = SK_ACC; VCOL[2] = SK_AMB; VCOL[3] = SK_PNK;
    for (i = 0u; i < 4u; i++) {
        VCOL_DIM[i] = rgb_scale(VCOL[i], 112u);
        VCOL_MID[i] = VCOL[i];
    }
}

static uint16_t spec_peak[SKR_SPEC_BANDS];

static char *put_str(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *put_u32(char *p, uint32_t v)
{
    char b[12];
    uint32_t n = 0u;
    do { b[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static char *put_i32(char *p, int32_t v)
{
    if (v < 0) { *p++ = '-'; v = -v; }
    return put_u32(p, (uint32_t)v);
}

static int32_t enc_step(int32_t val, int32_t d, int32_t step, int32_t lo, int32_t hi)
{
    val += d * step;
    return val < lo ? lo : (val > hi ? hi : val);
}

/* Continuous 10-bit parameters edit in PERCENT: one detent = 1% (so the numbers read 0..100 instead of
 * 0..1023 with a 16-step jump), and a fast spin steps 5% so a full sweep stays reachable. The stored value
 * is still the 10-bit one, so every consumer keeps its full resolution. */
static int32_t enc_pctr(int32_t raw, int32_t d, int32_t lo, int32_t hi)
{
    int32_t span = hi - lo;
    int32_t pct;
    if (span <= 0) return lo;
    pct = ((raw - lo) * 100 + span / 2) / span;
    if (d >= 2 || d <= -2) pct += d * 5; else pct += d;
    if (pct < 0) pct = 0; else if (pct > 100) pct = 100;
    return lo + (pct * span + 50) / 100;
}

static int32_t enc_pct(int32_t raw, int32_t d) { return enc_pctr(raw, d, 0, 1023); }

static uint32_t edit_fn = 0u;
static uint32_t seq_bank = 0u;      /* 0..3 (A..D = 16 steps each) */

/* ---- Song chain runtime (needs seq_bank, so it lives here). The switch happens on the pattern cycle
 * boundary: the step counter is monotonic and the audio ISR owns it, so app_main only has to watch which
 * cycle it is in. Nothing here touches the audio path. */
static void song_start(void)
{
    chain_on = 1u;
    chain_pos = 0u;
    chain_rep = chain[0].reps ? chain[0].reps : 1u;
    chain_last_cyc = g_mod.pat_len ? (g_mod.step_count / g_mod.pat_len) : 0u;
    if (g_mod.seq_playing && g_mod.pat_len) {
        chain_pend = 1u;                    /* never switch the bank mid-bar: wait for the next bar line */
    } else {
        chain_pend = 0u;
        seq_bank = chain[0].bank & 3u;
        g_mod.bank_follow = 0u;
    }
}

static uint8_t song_advance(void)
{
    uint32_t cyc;
    if (!chain_on || !g_mod.seq_playing || !g_mod.pat_len) return 0u;
    cyc = g_mod.step_count / g_mod.pat_len;
    if (cyc == chain_last_cyc) return 0u;
    chain_last_cyc = cyc;
    if (chain_pend) {                       /* the deferred start lands exactly on the bar line */
        chain_pend = 0u;
        seq_bank = chain[0].bank & 3u;
        g_mod.bank_follow = 0u;
        return 1u;
    }
    if (chain_len <= 1u) return 0u;         /* a one-link chain just repeats forever */
    if (chain_rep > 1u) { chain_rep--; return 0u; }
    chain_pos = (uint8_t)((chain_pos + 1u) % chain_len);
    chain_rep = chain[chain_pos].reps ? chain[chain_pos].reps : 1u;
    seq_bank = chain[chain_pos].bank & 3u;
    g_mod.bank_follow = 0u;
    return 1u;
}

static uint32_t seq_step_ofs = 0u;  /* 0..15 within current bank */
static uint8_t  scene_sel = 0u;     /* 0..7 */
static uint32_t help_page = 0u;
static uint32_t banner_ms = 0u;
static char banner_txt[28] = "";
static uint8_t dirty_hdr = 1u, dirty_stage = 1u, dirty_dock = 1u;

/* name of a per-step trig condition (the P-lock PROB field doubles as the condition selector) */
static const char *cond_name(uint8_t p)
{
    switch (p) {
    case 11u: return "1:2";
    case 12u: return "1:4";
    case 13u: return "1:8";
    case 14u: return "PRE";
    case 15u: return "NEI";
    case 16u: return "FILL";
    default:  return 0;
    }
}

static void set_banner(const char *msg)
{
    uint32_t i = 0u;
    while (msg[i] && i < 26u) { banner_txt[i] = msg[i]; i++; }
    banner_txt[i] = 0;
    banner_ms = fm1_ms;
    viz_hud_ms = fm1_ms;
    dirty_dock = 1u;
}

/* ---- Minimalist Animated Crimson Hexagon Boot Intro (~5.2 s): T-BROTHERS x GoM ---- */
static void draw_gom_hero(int32_t cx, int32_t cy, uint16_t main_c, uint16_t red_c,
                          uint16_t bg_c, int32_t clip_half_w)
{
    cv_text_over(cx - 30, cy - 16, &FONT_L, "G", main_c);
    cv_hex(cx, cy + 2, 9, 0u, red_c, 1u, 0u, red_c);
    cv_rect(cx - 1, cy + 1, 2, 2, main_c);
    cv_text_over(cx + 15, cy - 16, &FONT_L, "M", main_c);

    if (clip_half_w >= 0 && clip_half_w < 46) {
        int32_t lx = cx - clip_half_w;
        int32_t rx = cx + clip_half_w;
        if (lx > cx - 48) cv_rect(cx - 48, cy - 18, lx - (cx - 48), 36, bg_c);
        if (rx < cx + 48) cv_rect(rx, cy - 18, (cx + 48) - rx, 36, bg_c);
        if (clip_half_w > 1) {
            cv_rect(lx, cy - 12, 1, 24, red_c);
            cv_rect(rx, cy - 12, 1, 24, red_c);
        }
    }
}

static void run_boot_intro(void)
{
    const uint16_t INTRO_BG = RGB(5, 5, 8);
    uint32_t t_start = fm1_ms;
    uint32_t prev_btn = fm1_in.buttons;
    uint32_t prev_nts = fm1_in.notes;

    lcd_fill(0u, 0u, 240u, 240u, INTRO_BG);

    while ((uint32_t)(fm1_ms - t_start) < 5200u) {
        uint32_t el = fm1_ms - t_start;
        uint32_t new_press, strip;
        uint32_t fade = 255u;

        platform_poll();
        fm1_wdt_feed();
        new_press = (fm1_in.buttons & ~prev_btn) | (fm1_in.notes & ~prev_nts);
        prev_btn = fm1_in.buttons;
        prev_nts = fm1_in.notes;
        if (el >= 800u && new_press != 0u) break;

        if (el > 4450u) {
            uint32_t rem = 5200u - el;
            fade = (rem * 255u) / 750u;
            if (fade > 255u) fade = 255u;
        }

        for (strip = 0u; strip < 3u; strip++) {
            uint32_t sy = strip * 80u;
            cv_begin(240u, 80u, INTRO_BG);
            cv_oy = -(int32_t)sy;

            if (el < 1400u) {
                uint32_t p = (el * 255u) / 1400u;
                uint32_t inv = 255u - p;
                uint32_t e = 255u - ((inv * inv) >> 8);
                int32_t rad = 10 + (int32_t)((e * 68u) / 255u);
                uint8_t rot = (uint8_t)((42u * (255u - e)) / 255u);
                uint16_t hex_c = rgb_lerp(SK_CRIM_DIM, SK_CRIMSON, e);
                uint16_t ghost_c = rgb_scale(RGB(78, 12, 20), e);

                if (rad > 20) cv_hex(120, 118, rad - 13, (uint8_t)(255u - (rot >> 1)), ghost_c, 0u, 0u, ghost_c);
                cv_hex(120, 118, rad, rot, hex_c, 1u, 1u, C_WHITE);

                if (el > 300u) {
                    uint32_t tp = ((el - 300u) * 255u) / 1100u;
                    int32_t hw;
                    if (tp > 255u) tp = 255u;
                    hw = (int32_t)((tp * 44u) / 255u);
                    cv_text_cx(120, 98, &FONT_S, "T-BROTHERS", rgb_scale(C_WHITE, tp));
                    if (hw > 1) cv_rect(120 - hw, 118, hw * 2, 1, rgb_scale(SK_CRIMSON, tp));
                    cv_text_cx(120, 124, &FONT_S, "PRESENTS", rgb_scale(RGB(145, 152, 172), tp));
                }
            } else if (el < 2600u) {
                uint32_t p = ((el - 1400u) * 255u) / 1200u;
                uint32_t inv = 255u - p;
                uint32_t e = 255u - ((inv * inv) >> 8);
                int32_t rad = 78 + (int32_t)((e * 8u) / 255u);
                int32_t tb_y = 98 - (int32_t)((e * 80u) / 255u);
                int32_t clip_hw = (int32_t)((e * 48u) / 255u);
                int32_t div_hw = (int32_t)((e * 42u) / 255u);

                cv_hex(120, 118, rad + 7, 0u, rgb_scale(RGB(56, 8, 15), e), 0u, 0u, 0u);
                cv_hex(120, 118, rad, 0u, SK_CRIMSON, 1u, 1u, RGB(255, 195, 200));

                cv_text_cx(120, tb_y, &FONT_S, "T-BROTHERS", rgb_lerp(C_WHITE, RGB(205, 212, 226), e));
                draw_gom_hero(120, 106, C_WHITE, SK_CRIMSON, INTRO_BG, clip_hw);
                if (div_hw > 1) cv_rect(120 - div_hw, 129, div_hw * 2, 1, SK_CRIMSON);
                if (p > 96u) {
                    uint32_t sp = ((p - 96u) * 255u) / 159u;
                    cv_text_cx(120, 136, &FONT_S, "S K R E W E L L", rgb_scale(RGB(232, 236, 246), sp));
                }
            } else {
                uint32_t phase_el = el - 2600u;
                uint8_t br_ang = (uint8_t)((el >> 3) & 255u);
                int32_t rad = 86 + (((int32_t)SKR_SINE_Q15[br_ang] * 2) >> 15);
                uint16_t red_m  = rgb_scale(SK_CRIMSON, fade);
                uint16_t red_e  = rgb_scale(RGB(64, 10, 18), fade);
                uint16_t txt_hi = rgb_scale(C_WHITE, fade);
                uint16_t txt_md = rgb_scale(RGB(198, 206, 224), fade);
                uint16_t txt_dm = rgb_scale(RGB(122, 130, 150), fade);
                uint16_t glint  = rgb_scale(RGB(255, 150, 160), fade);

                uint32_t pos = (phase_el * 60u) / 310u;
                uint32_t ei = (pos / 100u) % 6u;
                uint32_t ej = (ei + 1u) % 6u;
                uint32_t t0 = pos % 100u;
                uint32_t t1 = t0 + 38u;
                uint8_t a0 = (uint8_t)(((ei * 256u + 3u) / 6u) & 255u);
                uint8_t a1 = (uint8_t)(((ej * 256u + 3u) / 6u) & 255u);
                int32_t vx0 = 120 + (((int32_t)SKR_SINE_Q15[a0] * rad) >> 15);
                int32_t vy0 = 118 - (((int32_t)SKR_SINE_Q15[(a0 + 64u) & 255u] * rad) >> 15);
                int32_t vx1 = 120 + (((int32_t)SKR_SINE_Q15[a1] * rad) >> 15);
                int32_t vy1 = 118 - (((int32_t)SKR_SINE_Q15[(a1 + 64u) & 255u] * rad) >> 15);
                int32_t pw;
                if (t1 > 100u) t1 = 100u;

                cv_hex(120, 118, rad + 7, 0u, red_e, 0u, 0u, red_e);
                cv_hex(120, 118, rad, 0u, red_m, 1u, 1u, glint);
                cv_line_thick(vx0 + ((vx1 - vx0) * (int32_t)t0) / 100, vy0 + ((vy1 - vy0) * (int32_t)t0) / 100,
                              vx0 + ((vx1 - vx0) * (int32_t)t1) / 100, vy0 + ((vy1 - vy0) * (int32_t)t1) / 100, glint);

                cv_text_cx(120, 18, &FONT_S, "T-BROTHERS", txt_md);
                draw_gom_hero(120, 106, txt_hi, red_m, INTRO_BG, -1);
                cv_rect(78, 129, 84, 1, red_m);
                cv_text_cx(120, 136, &FONT_S, "S K R E W E L L", txt_hi);
                cv_text_cx(120, 208, &FONT_S, "FM-1 WORKSTATION", txt_dm);

                pw = (int32_t)((el * 120u) / 5200u);
                if (pw > 120) pw = 120;
                cv_rect(60, 230, 120, 2, rgb_scale(RGB(26, 28, 38), fade));
                cv_rect(60, 230, pw, 2, red_m);
            }
            cv_blit(0u, sy);
        }
        fm1_delay_ms(4);
    }

    cv_oy = 0;
    lcd_sync();
    lcd_fill(0u, 0u, 240u, 240u, SK_BG);
}

/* ---- Boutique Hardware Header (240x32): Badge + Sub-page Segments + 4-Track LEDs ---- */
/* Close the Live-FX parameter page and persist the values. The page LATCHES: it opens with effect+SEL and
 * stays after both are released, so you can use all your fingers on the knobs. It closes on SEL (or the
 * same effect key) pressed again, or when leaving the surface. */
static void lfx_close_edit(void)
{
    if (lfx_edit == LFX_NONE) return;
    lfx_edit = LFX_NONE;
    memcpy(g_set.lfx_p, lfx_p, sizeof(lfx_p));
    if (memcmp(&g_set, &settings_shadow, sizeof(g_set)) != 0 &&
        settings_save(&g_set, sizeof(g_set)) == 0)
        settings_shadow = g_set;
    dirty_hdr = dirty_dock = 1u;
}

/* Name of the momentary live-FX that is sounding right now, for the on-screen feedback. */
static const char *lfx_active_name(void)
{
    uint32_t i;
    for (i = 0u; i < LFX_COUNT; i++) if (lfx_mom[i].env != 0u) return LFX_NAME[i];
    return 0;
}

static void draw_header(void)
{
    char s[24], *p;
    uint32_t i, n_sub, cur_sub;
    uint32_t cpu_pct = (cpu_us_last * 100u) / 5800u;
    if (cpu_pct > 99u) cpu_pct = 99u;

    cv_begin(240u, 32u, SK_HDR);

    cv_pill(4, 3, 30, 17, SK_CYA, SK_CYA);
    cv_text_cx(19, 3, &FONT_S, "GoM", SK_BG);

    cv_text_over(38, 4, &FONT_S, skr_preset_name(cur_preset), SK_TXT);

    cv_pill(122, 3, 38, 17, SK_CARD, SK_ACC);
    cv_text_cx(141, 3, &FONT_S, TOPO_NAME[g_eng.patch.topology % 5u], SK_ACC);

    p = put_str(s, PAGE_TAG[page & 7u]);
    *p++ = (char)('1' + (sub[page & 7u] % SUB_COUNT[page & 7u]));
    *p = 0;
    cv_text_over(163, 4, &FONT_S, s, SK_DIM);

    if (lfx_active_name()) {
        /* the effect you are holding is named in the header: no more blind "LIVE" */
        cv_pill(194, 3, 42, 17, SK_RED, SK_RED);
        cv_text_cx(215, 3, &FONT_S, lfx_active_name(), C_WHITE);
    } else if (g_fx.live_mode > 0u || g_fx.perf_flags) {
        cv_pill(194, 3, 42, 17, SK_RED, SK_RED);
        cv_text_cx(215, 3, &FONT_S, "LIVE", C_WHITE);
    } else if (g_mod.live_rec && g_mod.seq_playing) {
        cv_pill(194, 3, 42, 17, SK_RED, SK_RED);
        cv_text_cx(215, 3, &FONT_S, "REC!", C_WHITE);
    } else if (g_mod.ext_clk_active) {
        cv_pill(194, 3, 42, 17, SK_CARD, SK_ACC);
        cv_text_cx(215, 3, &FONT_S, "EXT", SK_ACC);
    } else if (cpu_guard_skip_rev || cpu_guard_skip_lead) {
        /* show the real load in tenths of a millisecond ("58!" = 5.8 ms of the 5.8 available) so the
         * number is readable instead of a blind CPU! */
        p = put_u32(s, cpu_us_last / 100u);
        *p++ = '!'; *p = 0;
        cv_pill(194, 3, 42, 17, SK_RED, SK_RED);
        cv_text_cx(215, 3, &FONT_S, s, C_WHITE);
    } else {
        uint16_t cpu_c = (cpu_pct < 60u) ? SK_ACC : (cpu_pct < 82u ? SK_AMB : SK_RED);
        int32_t bw = (int32_t)((cpu_pct * 36u) / 100u);
        p = put_u32(s, cpu_pct); put_str(p, "%");
        cv_pill(194, 3, 42, 17, SK_CARD, SK_BDR);
        cv_text_cx(215, 2, &FONT_S, s, SK_TXT);
        cv_rect(197, 17, bw, 2, cpu_c);
    }

    n_sub = SUB_COUNT[page & 7u];
    cur_sub = sub[page & 7u] % n_sub;
    {
        int32_t sw = (116 - (int32_t)(n_sub - 1u) * 2) / (int32_t)n_sub;
        for (i = 0u; i < n_sub; i++) {
            int32_t sx = 4 + (int32_t)i * (sw + 2);
            cv_rect(sx, 24, sw, 4, (i == cur_sub) ? SK_CYA : SK_BDR);
        }
    }

    cv_rect(128, 23, 6, 6, g_mod.seq_playing ? SK_ACC : SK_DIM);
    for (i = 0u; i < 4u; i++) {
        uint8_t in_len = (i * 16u < g_mod.pat_len) ? 1u : 0u;
        uint16_t bc = (i == seq_bank && page == PAGE_SEQ) ? SK_AMB : (in_len ? SK_DIM : SK_PANEL);
        cv_rect(140 + (int32_t)i * 7, 24, 5, 4, bc);
    }

    {
        uint32_t sk_act = ((uint32_t)g_eng.voice_lvl[0] + g_eng.voice_lvl[1] +
                           g_eng.voice_lvl[2] + g_eng.voice_lvl[3]) > 800u;
        uint32_t dr_act = ((g_drums.bd_env | g_drums.sd_env | g_drums.ch_env |
                            g_drums.oh_env | g_drums.cp_env | g_drums.pc_env) > 400);
        uint32_t bs_act = (g_syn.bass_env > 400);
        uint32_t ld_act = (g_syn.lead_env > 400);
        uint8_t act[4] = {(uint8_t)sk_act, (uint8_t)dr_act, (uint8_t)bs_act, (uint8_t)ld_act};
        for (i = 0u; i < 4u; i++) {
            uint16_t tc = ((g_mod.track_mute_mask >> i) & 1u) ? SK_RED : (act[i] ? VCOL[i] : SK_CARD);
            cv_rect(182 + (int32_t)i * 14, 24, 11, 4, tc);
        }
    }

    cv_rect(0, 31, 240, 1, SK_BDR);
    cv_blit(0u, 0u);
}

static void draw_reticle_box(int32_t x, int32_t y, int32_t w, int32_t h)
{
    cv_pill(x, y, w, h, SK_PANEL, SK_BDR);
    cv_rect(x + 2, y + 2, 5, 1, SK_DIM); cv_rect(x + 2, y + 2, 1, 5, SK_DIM);
    cv_rect(x + w - 7, y + 2, 5, 1, SK_DIM); cv_rect(x + w - 3, y + 2, 1, 5, SK_DIM);
    cv_rect(x + 2, y + h - 3, 5, 1, SK_DIM); cv_rect(x + 2, y + h - 7, 1, 5, SK_DIM);
    cv_rect(x + w - 7, y + h - 3, 5, 1, SK_DIM); cv_rect(x + w - 3, y + h - 7, 1, 5, SK_DIM);
}

/* Vector side panel: three airy performance pills in the free strip right of the
 * triangular radar (triangle ends at x 117, panel 118..236). FONT_S on one line,
 * centred: the 118 px width leaves a 6 px margin for the longest variants. */
static void draw_vector_side_panel(void)
{
    char b[20];
    char *p;
    uint32_t row;
    const int32_t cx = 177;                 /* panel 118..236, centred text */
    const char *lfx = lfx_active_name();

    for (row = 0u; row < 3u; row++)
        cv_pill(118, 6 + (int32_t)row * 34, 118, 26, SK_CARD, SK_BDR);

    /* 1. What the DRUMS are: the kit is the whole character of the beat, and it is not shown anywhere
     * else while you play. */
    p = put_str(b, "KIT ");
    put_str(p, KIT_NAME[g_drums.kit_id % DRM_NUM_KITS]);
    cv_text_cx(cx, 12, &FONT_S, b, SK_ACC);

    /* 2. The BASS sound loaded (preset name), the other half of the low end. */
    p = put_str(b, "BAS ");
    put_str(p, BPRST_NAME[g_syn.bass_preset % SYN_NUM_BPRESETS]);
    cv_text_cx(cx, 46, &FONT_S, b, SK_CYA);

    /* 3. The live effect if one is sounding, else the LEAD preset and its chord type: this is the only
     * place that shows which lead sound and which chord colour are active. */
    if (lfx) {
        cv_text_cx(cx, 80, &FONT_S, lfx, SK_PNK);
    } else {
        p = put_str(b, "LED ");
        put_str(p, LPRST_NAME[g_syn.lead_preset % SYN_NUM_LPRESETS]);
        p = put_str(p, " ");
        put_str(p, CHORD_NAME[lead_chord_type % 8u]);
        cv_text_cx(cx, 80, &FONT_S, b, SK_TXT);
    }
}

/* ---- Stage (240x104 at y = 32): 4 Framed AGC Visualizers; VEC adds a live side panel ---- */

static void draw_visualizer_stage(void)
{
    uint32_t i, v;
    cv_begin(240u, 104u, SK_BG);

    if (g_set.viz_mode == VIZ_XY) {
        int16_t rx[SKR_SCOPE_PTS][SKR_NV], ry[SKR_SCOPE_PTS][SKR_NV];
        uint32_t idx0 = g_eng.scope_idx;
        int32_t peak = 1800;

        for (i = 0u; i < SKR_SCOPE_PTS; i++) {
            uint32_t p = (idx0 + i) & (SKR_SCOPE_PTS - 1u);
            for (v = 0u; v < SKR_LIVE_VOICES; v++) {
                int16_t x = g_eng.scope_ring_x[p][v];
                int16_t y = g_eng.scope_ring_y[p][v];
                int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
                rx[i][v] = x; ry[i][v] = y;
                if (ax > peak) peak = ax;
                if (ay > peak) peak = ay;
            }
        }

        draw_reticle_box(6, 4, 166, 96);
        for (i = 10u; i < 168u; i += 5u) cv_pset((int32_t)i, 52, SK_BDR);
        for (i = 8u; i < 96u; i += 5u)   cv_pset(89, (int32_t)i, SK_BDR);

        for (v = 0u; v < SKR_LIVE_VOICES; v++) {
            int32_t px0 = 89, py0 = 52;
            if ((g_eng.voice_mute_mask >> v) & 1u) continue;
            for (i = 0u; i < SKR_SCOPE_PTS; i++) {
                int32_t px1 = 89 + ((int32_t)rx[i][v] * 73) / peak;
                int32_t py1 = 52 - ((int32_t)ry[i][v] * 41) / peak;
                if (px1 < 9) px1 = 9; else if (px1 > 168) px1 = 168;
                if (py1 < 7) py1 = 7; else if (py1 > 96)  py1 = 96;
                if (i > 0u) {
                    uint16_t col = (i >= 18u) ? VCOL[v] : VCOL_DIM[v];
                    cv_line(px0, py0, px1, py1, col);
                }
                px0 = px1; py0 = py1;
            }
            cv_rect(px0 - 1, py0 - 1, 3, 3, C_WHITE);
        }

        for (v = 0u; v < SKR_LIVE_VOICES; v++) {
            /* the three bars share the 60 px strip (178..238): no empty slot where the 4th used to be */
            int32_t pitch = 60 / (int32_t)SKR_LIVE_VOICES;
            int32_t bw = pitch - 3;
            int32_t bx = 178 + (int32_t)v * pitch;
            int32_t segs = ((int32_t)g_eng.voice_lvl[v] * 22) / peak;
            int32_t s;
            if (segs > 22) segs = 22;
            cv_pill(bx - 1, 4, bw, 96, SK_PANEL, SK_BDR);
            if ((g_eng.voice_mute_mask >> v) & 1u) {
                cv_rect(bx + 1, 88, bw - 4, 8, SK_RED);
            } else {
                for (s = 0; s < 22; s++) {
                    int32_t sy = 94 - s * 4;
                    uint16_t sc = (s < segs) ? ((s == segs - 1) ? C_WHITE : VCOL[v]) : SK_CARD;
                    cv_rect(bx + 1, sy, bw - 4, 3, sc);
                }
            }
        }
    } else if (g_set.viz_mode == VIZ_VECTOR) {
        /* Three voices = three axes 120 deg apart (triangular radar). Replaces the old diamond
         * vectorscope, which the user rejected: no rhombus, no crossing beams. */
        int32_t peak = 1800, cx = 59, cy = 52, R = 40;
        int32_t px[3], py[3], vx[3], vy[3];
        const int32_t ax[3] = {0, -866, 866}, ay[3] = {-1000, 500, 500};   /* x1000, y grows down */
        draw_reticle_box(6, 4, 112, 96);
        for (v = 0u; v < 3u; v++) {
            vx[v] = cx + (ax[v] * R) / 1000;
            vy[v] = cy + (ay[v] * R) / 1000;
            if (vx[v] < 10) vx[v] = 10; else if (vx[v] > 108) vx[v] = 108;
            if (vy[v] < 8) vy[v] = 8; else if (vy[v] > 94) vy[v] = 94;
        }
        for (v = 0u; v < 3u; v++) {
            uint32_t n = (v + 1u) % 3u;
            cv_line(vx[v], vy[v], vx[n], vy[n], SK_BDR);
            cv_line(cx + (ax[v] * (R / 2)) / 1000, cy + (ay[v] * (R / 2)) / 1000,
                    cx + (ax[n] * (R / 2)) / 1000, cy + (ay[n] * (R / 2)) / 1000, SK_CARD);
            cv_line(cx, cy, vx[v], vy[v], SK_CARD);
        }
        for (v = 0u; v < SKR_LIVE_VOICES; v++)
            if ((int32_t)g_eng.voice_lvl[v] > peak) peak = (int32_t)g_eng.voice_lvl[v];
        for (v = 0u; v < SKR_LIVE_VOICES; v++) {
            int32_t mag = ((g_eng.voice_mute_mask >> v) & 1u) ? 4 : (8 + ((int32_t)g_eng.voice_lvl[v] * (R - 8)) / peak);
            px[v] = cx + (ax[v] * mag) / 1000;
            py[v] = cy + (ay[v] * mag) / 1000;
            if (px[v] < 10) px[v] = 10; else if (px[v] > 108) px[v] = 108;
            if (py[v] < 8) py[v] = 8; else if (py[v] > 94) py[v] = 94;
        }
        for (v = 0u; v < SKR_LIVE_VOICES; v++) {
            uint32_t n = (v + 1u) % SKR_LIVE_VOICES;
            cv_line_thick(px[v], py[v], px[n], py[n], SK_CYA);
        }
        for (v = 0u; v < SKR_LIVE_VOICES; v++)
            cv_rect(px[v] - 2, py[v] - 2, 4, 4, ((g_eng.voice_mute_mask >> v) & 1u) ? SK_RED : VCOL[v]);

        draw_vector_side_panel();
    } else if (g_set.viz_mode == VIZ_SCOPE) {
        int16_t wl[64], wr[64];
        uint32_t trig = 0u;
        int32_t peak = 1800;
        for (i = 0u; i < 64u; i++) {
            int32_t al, ar;
            wl[i] = wave_snap_l[i]; wr[i] = wave_snap_r[i];
            al = wl[i] < 0 ? -wl[i] : wl[i]; ar = wr[i] < 0 ? -wr[i] : wr[i];
            if (al > peak) peak = al;
            if (ar > peak) peak = ar;
            if (!trig && i > 0u && i < 28u && wl[i - 1u] < 0 && wl[i] >= 0) trig = i;
        }
        draw_reticle_box(6, 4, 228, 96);
        for (i = 10u; i < 230u; i += 6u) cv_pset((int32_t)i, 52, SK_BDR);
        for (i = 60u; i < 230u; i += 58u) {
            uint32_t y;
            for (y = 8u; y < 96u; y += 6u) cv_pset((int32_t)i, (int32_t)y, SK_CARD);
        }
        for (i = 0u; i < 35u; i++) {
            uint32_t s0 = trig + i, s1 = trig + i + 1u;
            if (s1 >= 64u) break;
            int32_t x0 = 10 + (int32_t)(i * 220u / 35u);
            int32_t x1 = 10 + (int32_t)((i + 1u) * 220u / 35u);
            int32_t yl0 = 52 - ((int32_t)wl[s0] * 40) / peak;
            int32_t yl1 = 52 - ((int32_t)wl[s1] * 40) / peak;
            int32_t yr0 = 52 - ((int32_t)wr[s0] * 40) / peak;
            int32_t yr1 = 52 - ((int32_t)wr[s1] * 40) / peak;
            cv_line(x0, yr0, x1, yr1, VCOL_DIM[1]);
            cv_line_thick(x0, yl0, x1, yl1, SK_CYA);
        }
    } else if (g_set.viz_mode == VIZ_SPEC) {
        int16_t wl[64], wr[64];
        int32_t peak = 2000;
        for (i = 0u; i < 64u; i++) { wl[i] = wave_snap_l[i]; wr[i] = wave_snap_r[i]; }
        skr_fx_update_spec(&g_fx, wl, wr, 64u);
        for (i = 0u; i < SKR_SPEC_BANDS; i++) {
            uint16_t cur = g_fx.spec_band[i];
            if ((int32_t)cur > peak) peak = (int32_t)cur;
            if (cur > spec_peak[i]) spec_peak[i] = cur;
            else if (spec_peak[i] > 280u) spec_peak[i] -= 280u;
            else spec_peak[i] = 0u;
            if ((int32_t)spec_peak[i] > peak) peak = (int32_t)spec_peak[i];
        }
        draw_reticle_box(6, 4, 228, 96);
        for (i = 0u; i < SKR_SPEC_BANDS; i++) {
            int32_t bx = 11 + (int32_t)i * 18;
            int32_t segs = ((int32_t)g_fx.spec_band[i] * 21) / peak;
            int32_t pseg = ((int32_t)spec_peak[i] * 21) / peak;
            int32_t s;
            uint16_t col = i < 4u ? SK_ACC : (i < 8u ? SK_CYA : SK_AMB);
            if (segs > 21) segs = 21;
            if (pseg > 21) pseg = 21;
            for (s = 0; s < 21; s++) {
                int32_t sy = 92 - s * 4;
                cv_rect(bx, sy, 13, 3, (s < segs) ? col : SK_CARD);
            }
            if (pseg > 0) cv_rect(bx, 92 - (pseg - 1) * 4, 13, 2, C_WHITE);
        }
    }

    cv_blit(0u, 32u);
}

/* ---- Fullscreen 240x240 Reactive Visualizer (3x 240x80 strips = 0 extra .pool) ---- */
static void draw_visualizer_fullscreen(void)
{
    int16_t rx[SKR_SCOPE_PTS][SKR_NV], ry[SKR_SCOPE_PTS][SKR_NV];
    int16_t wl[64], wr[64];
    uint16_t vlvl[SKR_NV];
    int32_t peak = 1800, peak_wave = 1800;
    uint32_t idx0 = g_eng.scope_idx, i, v, strip, trig = 0u;
    uint8_t show_hud = (viz_hud_ms && (fm1_ms - viz_hud_ms < 1600u)) ? 1u : 0u;
    uint8_t show_ban = (banner_ms && (fm1_ms - banner_ms < 1300u)) ? 1u : 0u;
    int32_t kick_pulse = g_drums.bd_env >> 10; /* 0..31 */
    uint8_t trk_act[4];

    for (v = 0u; v < SKR_LIVE_VOICES; v++) {
        vlvl[v] = g_eng.voice_lvl[v];
        if ((int32_t)vlvl[v] > peak) peak = (int32_t)vlvl[v];
    }
    for (i = 0u; i < SKR_SCOPE_PTS; i++) {
        uint32_t p = (idx0 + i) & (SKR_SCOPE_PTS - 1u);
        for (v = 0u; v < SKR_LIVE_VOICES; v++) {
            int16_t x = g_eng.scope_ring_x[p][v], y = g_eng.scope_ring_y[p][v];
            int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
            rx[i][v] = x; ry[i][v] = y;
            if (ax > peak) peak = ax;
            if (ay > peak) peak = ay;
        }
    }
    for (i = 0u; i < 64u; i++) {
        int32_t al, ar;
        wl[i] = wave_snap_l[i]; wr[i] = wave_snap_r[i];
        al = wl[i] < 0 ? -wl[i] : wl[i]; ar = wr[i] < 0 ? -wr[i] : wr[i];
        if (al > peak_wave) peak_wave = al;
        if (ar > peak_wave) peak_wave = ar;
        if (!trig && i > 0u && i < 28u && wl[i - 1u] < 0 && wl[i] >= 0) trig = i;
    }
    if (g_set.viz_mode == VIZ_SPEC) {
        skr_fx_update_spec(&g_fx, wl, wr, 64u);
        for (i = 0u; i < SKR_SPEC_BANDS; i++) {
            uint16_t cur = g_fx.spec_band[i];
            if (cur > spec_peak[i]) spec_peak[i] = cur;
            else if (spec_peak[i] > 280u) spec_peak[i] -= 280u;
            else spec_peak[i] = 0u;
        }
    }
    trk_act[0] = ((uint32_t)vlvl[0] + vlvl[1] + vlvl[2] + vlvl[3]) > 800u;
    trk_act[1] = ((g_drums.bd_env | g_drums.sd_env | g_drums.ch_env | g_drums.oh_env | g_drums.cp_env | g_drums.pc_env) > 400);
    trk_act[2] = (g_syn.bass_env > 400);
    trk_act[3] = (g_syn.lead_env > 400);

    for (strip = 0u; strip < 3u; strip++) {
        uint32_t sy = strip * 80u;
        cv_begin(240u, 80u, SK_BG);
        cv_oy = -(int32_t)sy;

        /* Top Slim Header (y = 0..17) */
        cv_rect(0, 0, 240, 17, SK_HDR);
        cv_pill(3, 2, 26, 13, SK_CYA, SK_CYA);
        cv_text_cx(16, 1, &FONT_S, "GoM", SK_BG);
        cv_text_over(33, 2, &FONT_S, skr_preset_name(cur_preset), SK_TXT);
        cv_pill(116, 2, 34, 13, SK_CARD, SK_ACC);
        cv_text_cx(133, 1, &FONT_S, TOPO_NAME[g_eng.patch.topology % 5u], SK_ACC);
        cv_pill(153, 2, 30, 13, SK_CARD, SK_CYA);
        cv_text_cx(168, 1, &FONT_S, VIZ_NAME[g_set.viz_mode % VIZ_COUNT], SK_CYA);
        for (i = 0u; i < 4u; i++) {
            uint16_t tc = ((g_mod.track_mute_mask >> i) & 1u) ? SK_RED : (trk_act[i] ? VCOL[i] : SK_CARD);
            cv_rect(188 + (int32_t)i * 12, 6, 9, 5, tc);
        }
        cv_rect(0, 17, 240, 1, SK_BDR);

        /* Reactive Main Canvas (y = 18..236) */
        if (g_set.viz_mode == VIZ_XY) {
            int32_t cy = 126, cx = 120;
            for (i = 16u; i < 224u; i += 8u) cv_pset((int32_t)i, cy, SK_CARD);
            for (i = 26u; i < 226u; i += 8u) cv_pset(cx, (int32_t)i, SK_CARD);
            cv_hex(cx, cy, 42 + (kick_pulse >> 1), (uint8_t)(fm1_ms >> 5), SK_BDR, 0u, 0u, SK_BDR);
            for (v = 0u; v < SKR_LIVE_VOICES; v++) {
                int32_t px0 = cx, py0 = cy;
                if ((g_eng.voice_mute_mask >> v) & 1u) continue;
                for (i = 0u; i < SKR_SCOPE_PTS; i++) {
                    int32_t px1 = cx + ((int32_t)rx[i][v] * 104) / peak;
                    int32_t py1 = cy - ((int32_t)ry[i][v] * 92) / peak;
                    if (px1 < 6) px1 = 6; else if (px1 > 233) px1 = 233;
                    if (py1 < 22) py1 = 22; else if (py1 > 230) py1 = 230;
                    if (i > 0u) cv_line(px0, py0, px1, py1, (i >= 18u) ? VCOL[v] : VCOL_DIM[v]);
                    px0 = px1; py0 = py1;
                }
                cv_rect(px0 - 2, py0 - 2, 4, 4, C_WHITE);
            }
        } else if (g_set.viz_mode == VIZ_VECTOR) {
            int32_t cx = 120, cy = 126, px0 = cx, py0 = cy;
            cv_line(cx, 24, 224, cy, SK_BDR); cv_line(224, cy, cx, 228, SK_BDR);
            cv_line(cx, 228, 16, cy, SK_BDR); cv_line(16, cy, cx, 24, SK_BDR);
            for (i = 0u; i < 64u; i++) {
                int32_t ms = (wl[i] + wr[i]) >> 1, sd = (wl[i] - wr[i]) >> 1;
                int32_t px1 = cx + (ms * 102) / peak_wave;
                int32_t py1 = cy - (sd * 92) / peak_wave;
                if (px1 < 8) px1 = 8; else if (px1 > 232) px1 = 232;
                if (py1 < 22) py1 = 22; else if (py1 > 230) py1 = 230;
                if (i > 0u) cv_line(px0, py0, px1, py1, i >= 32u ? SK_CYA : SK_ACC);
                px0 = px1; py0 = py1;
            }
            cv_rect(px0 - 2, py0 - 2, 4, 4, C_WHITE);
        } else if (g_set.viz_mode == VIZ_SCOPE) {
            int32_t cy = 126;
            for (i = 10u; i < 230u; i += 8u) cv_pset((int32_t)i, cy, SK_BDR);
            for (i = 0u; i < 35u; i++) {
                uint32_t s0 = trig + i, s1 = trig + i + 1u;
                int32_t x0, x1, yl0, yl1, yr0, yr1;
                if (s1 >= 64u) break;
                x0 = 8 + (int32_t)(i * 224u / 35u);
                x1 = 8 + (int32_t)((i + 1u) * 224u / 35u);
                yl0 = cy - ((int32_t)wl[s0] * 92) / peak_wave;
                yl1 = cy - ((int32_t)wl[s1] * 92) / peak_wave;
                yr0 = cy - ((int32_t)wr[s0] * 92) / peak_wave;
                yr1 = cy - ((int32_t)wr[s1] * 92) / peak_wave;
                cv_line(x0, yr0, x1, yr1, VCOL_DIM[1]);
                cv_line_thick(x0, yl0, x1, yl1, SK_CYA);
            }
        } else if (g_set.viz_mode == VIZ_SPEC) {
            int32_t sp_pk = 2000;
            for (i = 0u; i < SKR_SPEC_BANDS; i++) if ((int32_t)spec_peak[i] > sp_pk) sp_pk = (int32_t)spec_peak[i];
            for (i = 0u; i < SKR_SPEC_BANDS; i++) {
                int32_t bx = 9 + (int32_t)i * 19;
                int32_t segs = ((int32_t)g_fx.spec_band[i] * 34) / sp_pk;
                int32_t pseg = ((int32_t)spec_peak[i] * 34) / sp_pk;
                int32_t s;
                uint16_t col = i < 4u ? SK_ACC : (i < 8u ? SK_CYA : SK_AMB);
                if (segs > 34) segs = 34; if (pseg > 34) pseg = 34;
                for (s = 0; s < 34; s++) cv_rect(bx, 224 - s * 6, 15, 4, (s < segs) ? col : SK_CARD);
                if (pseg > 0) cv_rect(bx, 224 - (pseg - 1) * 6, 15, 2, C_WHITE);
            }
        }

        /* Auto-hiding bottom modulation HUD (y = 204..238) */
        if (show_ban) {
            cv_pill(8, 212, 224, 22, SK_AMB, SK_AMB);
            cv_text_cx(120, 214, &FONT_S, banner_txt, SK_BG);
        } else if (show_hud) {
            uint16_t vals[4] = {g_eng.patch.macro_pitch, g_eng.patch.macro_cutoff, g_eng.patch.macro_delay, g_eng.patch.flow};
            const char *lbl[4] = {"PTC", "CUT", "DEL", "FLW"};
            cv_pill(4, 204, 232, 32, SK_PANEL, SK_BDR);
            for (i = 0u; i < 4u; i++) {
                int32_t x = 10 + (int32_t)i * 56, bw = ((int32_t)vals[i] * 46) / 1023;
                cv_text_over(x, 207, &FONT_S, lbl[i], VCOL[i]);
                cv_rect(x, 224, 46, 5, SK_CARD);
                if (bw > 0) cv_rect(x, 224, bw, 5, VCOL[i]);
            }
        }
        cv_blit(0u, sy);
    }
    cv_oy = 0;
}

/* ---- Boutique Hardware Parameter Dock (240x104 at y = 136) ---- */
typedef struct {
    const char *lbl;
    int32_t val, lo, hi;
    const char *str;
    uint8_t hi_flag;
} dock_card_t;

static const char *drop_label(uint8_t flags)
{
    if (flags == 0u) return "OFF";
    if (flags == PERF_LP_DIVE) return "LP";
    if (flags == PERF_HP_DROP) return "HP";
    if (flags == PERF_CRUSH_BLAST) return "CRSH";
    if (flags == PERF_ECHO_THROW) return "ECHO";
    return "MIX";
}

static void note_name_str(uint8_t note, char *out)
{
    static const char *const N12[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char *p = put_str(out, N12[note % 12u]);
    int32_t oct = (int32_t)(note / 12u) - 1;
    put_i32(p, oct);
}

/* ---- Full parameter names on screen --------------------------------------------------------------
 * The dock cards use short labels so they fit; when a value changes (any knob that goes through the dock),
 * its full name is announced in the banner. One place instead of sixty call sites. */
/* ---- Full parameter names on screen ------------------------------------------------------------
 * The dock cards use short labels so they fit; when a value changes, its FULL name is announced in the
 * banner. One place instead of sixty call sites. Every label used by a dock card must be here. */
static const struct { const char *abbr, *full; } PARAM_FULL[] = {
    {"ACC", "ACCENT"},
    {"ACT", "ACTIVE"},
    {"ALL", "ALL TRACKS"},
    {"ATK", "ATTACK"},
    {"AUTO", "AUTO"},
    {"BASE", "BASE NOTE"},
    {"BASS", "BASS LEVEL"},
    {"BD", "KICK"},
    {"BFOL", "BANK FOLLOW"},
    {"BIT", "BIT DEPTH"},
    {"BNK", "BANK"},
    {"BPM", "TEMPO"},
    {"BUS", "SEND BUS"},
    {"CHOR", "CHORUS"},
    {"CHRD", "CHORD TYPE"},
    {"CRSH", "BIT CRUSH"},
    {"CUT", "CUTOFF"},
    {"CUT%", "CUTOFF"},
    {"DCAY", "DECAY"},
    {"DEC", "DECAY"},
    {"DEL", "DELAY"},
    {"DEL%", "DELAY MIX"},
    {"DENS", "DENSITY"},
    {"DEP", "DEPTH"},
    {"DEST", "DESTINATION"},
    {"DET", "DETUNE"},
    {"DIV", "DIVISION"},
    {"DPTH", "DEPTH"},
    {"DRFT", "CHROMA DRIFT"},
    {"DRIV", "DRIVE"},
    {"DRM", "DRUM LEVEL"},
    {"DRONE", "DRONE MODE"},
    {"DRUM", "DRUM LEVEL"},
    {"DRV", "DRIVE"},
    {"DST", "DESTINATION"},
    {"EUCL", "EUCLIDEAN"},
    {"FENV", "FILTER ENVELOPE"},
    {"FLOW", "FLOW MACRO"},
    {"FLOW%", "FLOW MACRO"},
    {"FOLD", "FOLD"},
    {"FREE", "FREEZE"},
    {"FREQ", "FREQUENCY"},
    {"GATE", "GATE TIME"},
    {"GLEN", "GATE LENGTH"},
    {"GLUE", "MASTER GLUE"},
    {"GT", "GATE MODE"},
    {"KIT", "DRUM KIT"},
    {"LANE", "LANE"},
    {"LANES", "MOTION LANES"},
    {"LAN", "LANE"},
    {"LEAD", "LEAD LEVEL"},
    {"LEN", "LENGTH"},
    {"LENGTH", "NOTE LENGTH"},
    {"LLEN", "LANE LENGTH"},
    {"LNK", "CHAIN LINK"},
    {"LOOP", "LOOP TOPOLOGY"},
    {"LVL", "LEVEL"},
    {"MAST", "MASTER LEVEL"},
    {"MIX", "MIX"},
    {"MODE", "MODE"},
    {"MORPH", "MORPH MODE"},
    {"MOTION", "MOTION"},
    {"MRPH", "MORPH MODE"},
    {"MSPD", "MORPH SPEED"},
    {"NAME", "NAME"},
    {"NOTE", "NOTE"},
    {"NUDGE", "MICROTIMING"},
    {"OCT", "OCTAVE"},
    {"PAN", "PAN"},
    {"PITCH", "PITCH"},
    {"PKEY", "PERFORMANCE KEYS"},
    {"PLEN", "PATTERN LENGTH"},
    {"PROB", "PROBABILITY"},
    {"PRST", "PRESET"},
    {"PTC", "PITCH"},
    {"PTCH", "PITCH MACRO"},
    {"PTCH%", "PITCH MACRO"},
    {"PULS", "PULSES"},
    {"RAT", "RATCHET"},
    {"RATC", "RATCHET"},
    {"RATE", "RATE"},
    {"REL", "RELEASE"},
    {"RES", "RESONANCE"},
    {"RND", "RANDOM"},
    {"ROT", "ROTATION"},
    {"RPT", "REPEATS"},
    {"SCAL", "SCALE"},
    {"SCEN", "SCENE"},
    {"SHIM", "SHIMMER"},
    {"SKRW", "SKRWELL LEVEL"},
    {"SLID", "SLIDE"},
    {"SLOT", "FLASH SLOT"},
    {"SONG", "SONG CHAIN"},
    {"SPD", "SPEED"},
    {"SPEED", "MORPH SPEED"},
    {"STPS", "STEPS"},
    {"STYL", "RANDOM STYLE"},
    {"SUB", "SUB OSCILLATOR"},
    {"SURG", "FLOW SURGE"},
    {"SUS", "SUSTAIN"},
    {"SWING", "SWING"},
    {"SWNG", "SWING"},
    {"SYNC", "CLOCK SYNC"},
    {"SYNT", "SYNTH LEVEL"},
    {"TGT", "TARGET"},
    {"THM", "THEME"},
    {"TILT", "TILT"},
    {"TLEN", "TRACK LENGTH"},
    {"TONE", "TONE"},
    {"TOPO", "TOPOLOGY"},
    {"TRIG", "TRIGGER LEVEL"},
    {"TRK", "TRACK"},
    {"TRNS", "TRANSPOSE"},
    {"TUNE", "TUNE"},
    {"VEL", "VELOCITY"},
    {"VIZ", "VISUALIZER"},
    {"VOZ", "VOICE"},
    {"WAVE", "WAVEFORM"},
    {"WID", "WIDTH"},
    {"WIDT", "STEREO WIDTH"},
    {"XY", "XY SCOPE"},
    {"NORM", "NORMAL"},
    {"HIT", "HIT"},
    {"HM", "HOME"},
    {"OFF", "OFF"},
    {"PITCH2", "PITCH"},
    {"BAS", "BASS LEVEL"},
    {"D>FX", "DRUMS TO FX"},
    {"S>FX", "SYNTHS TO FX"},
    {"DDMP", "DELAY DAMPING"},
    {"DEN", "DENSITY"},
    {"V1", "VOICE 1 LEVEL"},
    {"V2", "VOICE 2 LEVEL"},
    {"V3", "VOICE 3 LEVEL"},
    {"V4", "VOICE 4 LEVEL"},
    {"DTIM", "DELAY TIME"},
    {"DFBK", "DELAY FEEDBACK"},
    {"DMIX", "DELAY MIX"},
    {"DMP", "DELAY DAMPING"},
    {"DLY", "DELAY MIX"},
    {"RDMP", "REVERB DAMPING"},
    {"RMIX", "REVERB MIX"},
    {"RSIZ", "REVERB SIZE"},
    {"SIZ", "SIZE"},
    {"TRES", "TILT RESONANCE"},
    {"CH.R", "CHORUS RATE"},
    {"CH.D", "CHORUS DEPTH"},
    {"CH.M", "CHORUS MIX"},
    {"CH.FB", "CHORUS FEEDBACK"},
    {"SC.D", "SIDECHAIN DEPTH"},
    {"SWP", "SWEEP"},
    {"DUK", "DUCKING"},
    {"CRH", "CRUSH AMOUNT"},
    {"FBK", "FEEDBACK"},
    {"GL.T", "GATE TIME"},
    {"TON", "TONE"},
    {"TRG", "TRIGGER"},
    {"HZ", "HERTZ"},
    {"AMT", "AMOUNT"},
    {"FLW", "FLOW"},
    {"GAT", "GATE LENGTH"},
    {"GHST", "GHOST NOTE"},
    {"MT", "MUTE"},
    {"D.LV", "DRUM LEVEL"},
    {"D.SY", "DRUM SYNC"},
    {"DR.LN", "DRUM LANE"},
    {"M.CH", "MIDI CHANNEL"},
    {"M.V1", "MOD VOICE 1"},
    {"M.V2", "MOD VOICE 2"},
    {"M.V3", "MOD VOICE 3"},
    {"M.V4", "MOD VOICE 4"},
    {"R.FN", "RANDOM FUNCTION"},
    {"VEC", "VECTOR SCOPE"},
    {"SCP", "SCOPE"},
    {"SPC", "SPECTRUM"},
    {"STY", "STYLE"},
    {"AR", "ARP MODE"},
    {"FM", "FM DEPTH"},
    {"AM", "AM DEPTH"},
    {"AMP", "AMPLITUDE"},
    {"FBK2", "FEEDBACK"},
    {"PRESENTS", "PRESENCE"},
    {"TGT2", "TARGET"},
    {"TEMP", "TEMPO"},
};

static uint8_t str_same(const char *a, const char *b)
{
    if (!a || !b) return 0u;
    while (*a && *b) { if (*a != *b) return 0u; a++; b++; }
    return (uint8_t)(*a == *b);
}

static const char *param_full_name(const char *abbr)
{
    uint32_t i;
    if (!abbr) return "";
    for (i = 0u; i < sizeof(PARAM_FULL) / sizeof(PARAM_FULL[0]); i++)
        if (str_same(PARAM_FULL[i].abbr, abbr)) return PARAM_FULL[i].full;
    return abbr;   /* unknown label: show it, never blank */
}

static dock_card_t last_cards[4];
static uint8_t last_cards_ok, last_page, last_sub;
static uint32_t last_draw_ms;

static void draw_dock_cards(const char *status, const dock_card_t c[4])
{
    char b[24];
    uint32_t i;

    cv_begin(240u, 104u, SK_BG);
    cv_rect(0, 0, 240, 1, SK_BDR);

    if (banner_ms && (fm1_ms - banner_ms < 1300u)) {
        cv_pill(4, 3, 232, 18, SK_AMB, SK_AMB);
        cv_text_cx(120, 4, &FONT_S, banner_txt, SK_BG);
    } else {
        cv_rect(0, 1, 240, 20, SK_PANEL);
        cv_rect(4, 4, 3, 14, SK_CYA);
        cv_text_over(11, 3, &FONT_S, status, SK_TXT);
    }

    for (i = 0u; i < 4u; i++) {
        int32_t x = 4 + (int32_t)i * 59;
        uint8_t hi = c[i].hi_flag ? 1u : 0u;
        uint16_t card_bdr = hi ? SK_AMB : SK_BDR;
        uint16_t top_col  = hi ? SK_AMB : VCOL[i];
        int32_t span = c[i].hi - c[i].lo;
        int32_t clamped, segs, sg;
        if (span <= 0) span = 1;
        clamped = c[i].val < c[i].lo ? c[i].lo : (c[i].val > c[i].hi ? c[i].hi : c[i].val);
        if (c[i].lo == 0 && c[i].hi == 1) segs = c[i].val ? 9 : 0;
        else segs = ((clamped - c[i].lo) * 9 + (span >> 1)) / span;
        if (segs > 9) segs = 9;

        cv_pill(x, 24, 55, 76, SK_CARD, card_bdr);
        cv_rect(x + 2, 25, 51, 2, top_col);
        cv_text_cx(x + 28, 31, &FONT_S, c[i].lbl, SK_DIM);

        for (sg = 0; sg < 9; sg++) {
            int32_t sx = x + 5 + sg * 5;
            uint16_t sc = (sg < segs) ? ((sg == segs - 1) ? C_WHITE : VCOL[i]) : SK_PANEL;
            cv_rect(sx, 53, 4, 7, sc);
        }

        if (c[i].str) {
            cv_text_cx(x + 28, 71, &FONT_S, c[i].str, hi ? SK_AMB : SK_TXT);
        } else {
            put_i32(b, c[i].val);
            cv_text_cx(x + 28, 71, &FONT_S, b, hi ? SK_AMB : SK_TXT);
        }
    }
    cv_blit(0u, 136u);

    /* announce what changed: full parameter name in the banner (this is the only place that needs to know) */
    if (last_cards_ok && last_page == (uint8_t)(page & 7u) && last_sub == sub[page & 7u] &&
        (uint32_t)(fm1_ms - last_draw_ms) < 300u) {
        for (i = 0u; i < 4u; i++) {
            if (c[i].lbl && last_cards[i].lbl &&
                last_cards[i].val != c[i].val && c[i].lbl[0] != '-') {
                const char *fn = param_full_name(c[i].lbl);
                char msg[24], *mp = put_str(msg, fn);
                if (c[i].str && c[i].str[0] && c[i].str[0] != 'N') { *mp++ = ' '; put_str(mp, c[i].str); }
                set_banner(msg);
                dirty_dock = 1u;   /* one more paint so the banner (drawn at the top) actually shows */
                break;
            }
        }
    }
    for (i = 0u; i < 4u; i++) last_cards[i] = c[i];
    last_cards_ok = 1u;
    last_page = (uint8_t)(page & 7u);
    last_sub = sub[page & 7u];
    last_draw_ms = fm1_ms;
}

static void draw_dock(const char *status, const char *n1, int32_t v1,
                      const char *n2, int32_t v2, const char *n3, int32_t v3,
                      const char *n4, int32_t v4, int32_t maxv)
{
    dock_card_t c[4] = {
        {n1, v1, 0, maxv, 0, 0u},
        {n2, v2, 0, maxv, 0, 0u},
        {n3, v3, 0, maxv, 0, 0u},
        {n4, v4, 0, maxv, 0, 0u},
    };
    draw_dock_cards(status, c);
}

static void draw_mixer_stage(void)
{
    uint16_t lvls[4] = {skrw_mix_lvl, g_drums.master_lvl, g_syn.bass_lvl, g_syn.lead_lvl};
    int32_t envs[4];
    uint32_t i;
    envs[0] = ((int32_t)g_eng.voice_lvl[0] + (int32_t)g_eng.voice_lvl[1] +
               (int32_t)g_eng.voice_lvl[2] + (int32_t)g_eng.voice_lvl[3]) >> 2;
    envs[1] = (g_drums.bd_env | g_drums.sd_env | g_drums.ch_env |
               g_drums.oh_env | g_drums.cp_env | g_drums.pc_env);
    envs[2] = g_syn.bass_env;
    envs[3] = g_syn.lead_env;

    cv_begin(240u, 104u, SK_BG);
    cv_text_over(6, 2, &FONT_S, "4-TRACK MIXER", SK_CYA);
    cv_text_over(114, 2, &FONT_S, g_mod.fill_active ? "FILL 1/32!" : (g_eng.comb_freeze ? "FREEZE ON" : "HOME+W1-4:QM"),
                 (g_mod.fill_active || g_eng.comb_freeze) ? SK_AMB : SK_DIM);

    for (i = 0u; i < 4u; i++) {
        int32_t x = 6 + (int32_t)i * 58;
        uint8_t muted = (uint8_t)((g_mod.track_mute_mask >> i) & 1u);
        uint8_t soloed = (uint8_t)((solo_track_mask >> i) & 1u);
        int32_t h = ((int32_t)lvls[i] * 42) / 1023;
        int32_t mh = (envs[i] > 32767 ? 32767 : envs[i]) * 42 / 32767;
        cv_pill(x, 19, 54, 70, SK_PANEL, muted ? SK_RED : (soloed ? SK_AMB : VCOL[i]));
        cv_text_cx(x + 27, 21, &FONT_S, TRK_NAME[i], muted ? SK_RED : (soloed ? SK_AMB : VCOL[i]));
        if (muted) {
            cv_pill(x + 6, 46, 42, 18, SK_RED, SK_RED);
            cv_text_cx(x + 27, 47, &FONT_S, "MUTE", C_WHITE);
        } else {
            cv_rect(x + 8, 83 - h, 20, h, VCOL_DIM[i]);
            if (h > 1) cv_rect(x + 6, 82 - h, 24, 2, C_WHITE);
            cv_rect(x + 34, 83 - mh, 12, mh, soloed ? SK_AMB : VCOL[i]);
            if (soloed) cv_rect(x + 4, 21, 5, 5, SK_AMB);
        }
    }
    cv_text_cx(120, 90, &FONT_S, "W1-4:MUT B1-4:SOL W5:ALL W7:FRZ", SK_DIM);
    cv_blit(0u, 32u);
}

static const char *drm_fx_label(uint8_t mask)
{
    if (mask & DRM_FX_RATCHET) return "RATCHET";
    if (mask & DRM_FX_FILL)    return "FILL32";
    if (mask & DRM_FX_NOKICK)  return "NOKICK";
    if (mask & DRM_FX_CRUSH)   return "GRIT";
    if (mask & DRM_FX_SLAM)    return "SLAM!";
    return 0;
}

static uint8_t eucl_slot_active(uint8_t slot, uint32_t abs_s)
{
    uint32_t s = abs_s & 63u;
    if (slot < DRM_NUM_VOICES) return (uint8_t)((g_mod.drum_steps[s] >> slot) & 1u);
    if (slot == 6u) return g_mod.steps[s].active;
    if (slot == 7u) return (g_mod.bass_steps[s].flags & STEP_BASS_ACT) ? 1u : 0u;
    return (g_mod.lead_steps[s].flags & STEP_LEAD_ACT) ? 1u : 0u;
}

static uint8_t eucl_slot_len(uint8_t slot)
{
    uint8_t l;
    if (slot < DRM_NUM_VOICES) l = g_mod.drm_len[slot];
    else if (slot == 6u) l = g_mod.trk_len[0];
    else if (slot == 7u) l = g_mod.trk_len[2];
    else l = g_mod.trk_len[3];
    return (l >= 1u && l <= SKR_SEQ_STEPS) ? l : 16u;
}

static uint8_t eucl_slot_play(uint8_t slot)
{
    if (slot < DRM_NUM_VOICES) return g_mod.drm_step[slot] & 63u;
    if (slot == 6u) return g_mod.trk_step[0] & 63u;
    if (slot == 7u) return g_mod.trk_step[2] & 63u;
    return g_mod.trk_step[3] & 63u;
}

static void eucl_slot_audition(uint8_t slot)
{
    if (slot < DRM_NUM_VOICES) {
        req_drum((uint8_t)(1u << slot), 0u);
    } else if (slot == 6u) {
        trig_env_req = 1u; RING_PUBLISH();
    } else if (slot == 7u) {
        int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st;
        if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
        req_bass_aud((uint8_t)bn, 0u, 0u);
    } else {
        int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st;
        if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
        req_lead_aud((uint8_t)ln, 0u);
    }
}

static void draw_drum_stage(void)
{
    char b[28], *p;
    const char *dfx = drm_fx_label(g_drums.live_fx_mask);
    uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
    int32_t envs[6];
    uint32_t i;
    envs[0] = g_drums.bd_env;
    envs[1] = g_drums.sd_env > g_drums.sd_n_env ? g_drums.sd_env : g_drums.sd_n_env;
    envs[2] = g_drums.ch_env;
    envs[3] = g_drums.oh_env;
    envs[4] = g_drums.cp_env;
    envs[5] = g_drums.pc_env;

    cv_begin(240u, 104u, SK_BG);
    cv_pill(6, 2, 66, 17, SK_CARD, SK_ACC);
    cv_text_cx(39, 2, &FONT_S, KIT_NAME[g_drums.kit_id % DRM_NUM_KITS], SK_ACC);

    p = put_str(b, LANE_NAME[ln]);
    if (g_mod.eucl[ln].enabled) {
        p = put_str(p, " E"); p = put_u32(p, g_mod.eucl[ln].pulses);
        *p++ = '/'; put_u32(p, g_mod.eucl[ln].steps);
    } else {
        p = put_str(p, " L"); put_u32(p, g_mod.drm_len[ln]);
    }
    cv_pill(76, 2, 74, 17, SK_CARD, SK_AMB);
    cv_text_cx(113, 2, &FONT_S, b, SK_AMB);

    if (dfx) {
        cv_pill(154, 2, 80, 17, SK_RED, SK_RED);
        cv_text_cx(194, 2, &FONT_S, dfx, C_WHITE);
    } else if (g_mod.fill_active) {
        cv_pill(154, 2, 80, 17, SK_RED, SK_RED);
        cv_text_cx(194, 2, &FONT_S, "FILL32", C_WHITE);
    } else if (g_mod.live_rec) {
        cv_pill(154, 2, 80, 17, SK_RED, SK_RED);
        cv_text_cx(194, 2, &FONT_S, "OVERDUB", C_WHITE);
    } else {
        cv_text_over(156, 3, &FONT_S, STYLE_NAME[g_mod.rand_style % SKR_NUM_STYLES], SK_DIM);
    }

    for (i = 0u; i < 6u; i++) {
        uint32_t col = i % 3u, row = i / 3u;
        int32_t x = 6 + (int32_t)col * 77;
        int32_t y = 22 + (int32_t)row * 33;
        uint8_t muted = (uint8_t)((g_drums.mute_mask >> i) & 1u);
        uint8_t hit = (!muted && envs[i] > 600) ? 1u : 0u;
        uint8_t sel = (i == ln) ? 1u : 0u;
        int32_t mw = muted ? 0 : ((envs[i] > 32767 ? 32767 : envs[i]) * 65) / 32767;
        uint16_t fill = muted ? SK_BG : (hit ? SK_ACC : SK_CARD);
        uint16_t bdr  = sel ? C_WHITE : (muted ? SK_RED : SK_BDR);
        p = put_str(b, "L"); put_u32(p, g_mod.drm_len[i]);
        cv_pill(x, y, 73, 29, fill, bdr);
        cv_text_over(x + 6, y + 4, &FONT_S, LANE_NAME[i], muted ? SK_RED : (hit ? SK_BG : (sel ? SK_AMB : SK_TXT)));
        cv_text_over(x + 38, y + 4, &FONT_S, muted ? "MT" : b,
                     muted ? SK_RED : (hit ? SK_BG : (sel ? SK_CYA : SK_DIM)));
        if (g_mod.eucl[i].enabled) cv_rect(x + 65, y + 4, 4, 4, hit ? SK_BG : SK_CYA);
        if (mw > 0) cv_rect(x + 4, y + 23, mw, 3, hit ? SK_BG : SK_ACC);
    }
    cv_text_cx(120, 89, &FONT_S, "B1-6:SEL W:PAD W15:RSND W16:RKIT", SK_DIM);
    cv_blit(0u, 32u);
}

static const char *syn_fx_label(uint8_t mask)
{
    if (mask & SYN_FX_SCREAM) return "ACID!";
    if (mask & SYN_FX_OPEN)   return "OPEN!";
    if (mask & SYN_FX_OCT)    return "OCT+1";
    if (mask & SYN_FX_DRIVE)  return "DRIVE";
    if (mask & SYN_FX_ECHO)   return "ECHO!";
    return 0;
}

static void draw_synth_stage(uint8_t is_lead)
{
    char b[28], nbuf[8], *p;
    const char *sfx = syn_fx_label(g_syn.live_fx_mask);
    int32_t env_w, cut_w, res_w;
    uint16_t col = is_lead ? SK_PNK : SK_AMB;
    const char *wname = is_lead ? LWAVE_NAME[g_syn.lead_wave % SYN_NUM_LWAVES] : BWAVE_NAME[g_syn.bass_wave % SYN_NUM_BWAVES];
    const char *pname = is_lead ? LPRST_NAME[g_syn.lead_preset % SYN_NUM_LPRESETS] : BPRST_NAME[g_syn.bass_preset % SYN_NUM_BPRESETS];
    int32_t env_v = is_lead ? g_syn.lead_env : g_syn.bass_env;
    int32_t cut_v = is_lead ? g_syn.lead_cut : g_syn.bass_cut;
    int32_t res_v = is_lead ? g_syn.lead_res : g_syn.bass_res;

    note_name_str(last_syn_note, nbuf);
    env_w = (env_v * 140) / 32767; if (env_w > 140) env_w = 140;
    cut_w = (cut_v * 140) / 1023;  if (cut_w > 140) cut_w = 140;
    res_w = (res_v * 140) / 1023;  if (res_w > 140) res_w = 140;

    cv_begin(240u, 104u, SK_BG);
    cv_pill(4, 3, 62, 18, col, col);
    cv_text_cx(35, 4, &FONT_S, pname, SK_BG);
    cv_pill(70, 3, 60, 18, SK_CARD, col);
    cv_text_cx(100, 4, &FONT_S, wname, col);
    if (sfx) {
        cv_pill(136, 3, 98, 18, SK_RED, SK_RED);
        cv_text_cx(185, 4, &FONT_S, sfx, C_WHITE);
    } else {
        p = put_str(b, nbuf);
        if (syn_acc_lock) put_str(p, is_lead ? " CHD" : " ACC");
        cv_pill(136, 3, 98, 18, g_mod.live_rec ? SK_RED : SK_CARD, syn_acc_lock ? SK_AMB : SK_BDR);
        cv_text_cx(185, 4, &FONT_S, b, g_mod.live_rec ? C_WHITE : (syn_acc_lock ? SK_AMB : SK_TXT));
    }

    draw_reticle_box(6, 25, 228, 60);
    cv_text_over(14, 30, &FONT_S, "ENV", SK_DIM);
    cv_rect(64, 34, 140, 8, SK_CARD);
    if (env_w > 0) cv_rect(64, 34, env_w, 8, col);
    if (is_lead) {
        uint32_t vi;
        for (vi = 0u; vi < SYN_LEAD_VOICES; vi++) {
            uint16_t vc = (g_syn.lv[vi].stage != SYN_ST_IDLE) ? col : SK_CARD;
            cv_rect(210 + (int32_t)vi * 7, 34, 5, 8, vc);
        }
    }

    cv_text_over(14, 47, &FONT_S, "CUT", SK_DIM);
    cv_rect(64, 51, 140, 8, SK_CARD);
    if (cut_w > 0) cv_rect(64, 51, cut_w, 8, SK_ACC);

    cv_text_over(14, 64, &FONT_S, "RES", SK_DIM);
    cv_rect(64, 68, 140, 8, SK_CARD);
    if (res_w > 0) cv_rect(64, 68, res_w, 8, SK_CYA);

    cv_text_cx(120, 89, &FONT_S, is_lead ? "W:PLAY B1-6:WV SEL:RND B7-11:FX" : "W:PLAY B1-6:WV SEL:RND B7-11:FX", SK_DIM);
    cv_blit(0u, 32u);
}

static void draw_edit_stage(void)
{
    char b[36], *p;
    uint32_t v;
    cv_begin(240u, 104u, SK_BG);

    cv_pill(6, 3, 98, 17, SK_CARD, SK_ACC);
    p = put_str(b, "BAR:"); put_str(p, BAR_NAME[edit_fn & 7u]);
    cv_text_cx(55, 3, &FONT_S, b, SK_ACC);
    cv_text_over(112, 4, &FONT_S, "EDIT+K1..4=MUTE", SK_DIM);

    for (v = 0u; v < SKR_LIVE_VOICES; v++) {
        int32_t bx = 12 + (int32_t)v * 56;
        int32_t h = ((int32_t)g_eng.patch.bars[edit_fn][v] * 68) / 1023;
        uint8_t muted = (uint8_t)((g_eng.voice_mute_mask >> v) & 1u);
        cv_pill(bx, 24, 46, 76, SK_PANEL, SK_BDR);
        cv_rect(bx + 2, 41, 4, 1, SK_BDR);
        cv_rect(bx + 2, 58, 6, 1, SK_BDR);
        cv_rect(bx + 2, 75, 4, 1, SK_BDR);
        if (muted) {
            cv_rect(bx + 8, 86, 30, 8, SK_RED);
        } else if (h > 0) {
            cv_rect(bx + 8, 94 - h, 30, h, VCOL[v]);
            cv_rect(bx + 6, 93 - h, 34, 2, C_WHITE);
        }
    }
    cv_blit(0u, 32u);
}

static uint8_t seq_last_trk = 0u;

static void draw_euclid_stage(uint8_t slot)
{
    char b[28], *p;
    const skr_euclid_t *eq = &g_mod.eucl[slot % SKR_EUCL_SLOTS];
    uint8_t n = eucl_slot_len(slot);
    uint8_t play_s = eucl_slot_play(slot);
    uint32_t bank_ofs = seq_bank * 16u;
    int32_t cx = 48, cy = 45, R = 30;
    int32_t hx0 = -1, hy0 = -1, hpx = -1, hpy = -1;
    uint32_t i;

    cv_begin(240u, 104u, SK_BG);

    /* Left: Circular Euclidean Geometry Visualizer */
    draw_reticle_box(4, 2, 88, 86);
    for (i = 0u; i < n; i++) {
        uint8_t ang = (uint8_t)((i * 256u) / n);
        int32_t vx = cx + (((int32_t)SKR_SINE_Q15[ang] * R) >> 15);
        int32_t vy = cy - (((int32_t)SKR_SINE_Q15[(ang + 64u) & 255u] * R) >> 15);
        uint8_t act = eucl_slot_active(slot, i);
        if (act) {
            if (hpx >= 0) cv_line(hpx, hpy, vx, vy, eq->enabled ? SK_CYA : SK_ACC);
            else { hx0 = vx; hy0 = vy; }
            hpx = vx; hpy = vy;
        }
    }
    if (hpx >= 0 && hx0 >= 0 && (hpx != hx0 || hpy != hy0)) {
        cv_line(hpx, hpy, hx0, hy0, eq->enabled ? SK_CYA : SK_ACC);
    }
    for (i = 0u; i < n; i++) {
        uint8_t ang = (uint8_t)((i * 256u) / n);
        int32_t vx = cx + (((int32_t)SKR_SINE_Q15[ang] * R) >> 15);
        int32_t vy = cy - (((int32_t)SKR_SINE_Q15[(ang + 64u) & 255u] * R) >> 15);
        uint8_t act = eucl_slot_active(slot, i);
        uint8_t is_p = (g_mod.seq_playing && i == play_s) ? 1u : 0u;
        if (is_p)      cv_rect(vx - 2, vy - 2, 5, 5, C_WHITE);
        else if (act)  cv_rect(vx - 1, vy - 1, 3, 3, eq->enabled ? SK_AMB : SK_ACC);
        else if (n <= 24u) cv_pset(vx, vy, SK_DIM);
    }

    /* Right: Slot badge + E(k,n,r) readout + 16-step bank strip */
    cv_pill(96, 2, 46, 18, slot < 6u ? SK_ACC : VCOL[(slot == 6u) ? 0u : (slot == 7u ? 2u : 3u)],
            slot < 6u ? SK_ACC : VCOL[(slot == 6u) ? 0u : (slot == 7u ? 2u : 3u)]);
    cv_text_cx(119, 3, &FONT_S, EUCL_NAME[slot % SKR_EUCL_SLOTS], SK_BG);

    p = put_str(b, "E("); p = put_u32(p, eq->pulses);
    *p++ = ','; p = put_u32(p, eq->steps);
    *p++ = ','; p = put_u32(p, eq->rot); put_str(p, ")");
    cv_pill(146, 2, 90, 18, SK_CARD, eq->enabled ? SK_CYA : SK_BDR);
    cv_text_cx(191, 3, &FONT_S, b, eq->enabled ? SK_CYA : SK_TXT);

    p = put_str(b, eq->enabled ? "EUCL:ON  BNK:" : "MANUAL   BNK:");
    b[13] = (char)('A' + (seq_bank & 3u)); b[14] = 0;
    cv_text_over(98, 25, &FONT_S, b, eq->enabled ? SK_ACC : SK_DIM);

    for (i = 0u; i < 16u; i++) {
        uint32_t abs_s = bank_ofs + i;
        int32_t sx = 98 + (int32_t)i * 8;
        uint8_t in_len = (abs_s < n) ? 1u : 0u;
        uint8_t act = in_len ? eucl_slot_active(slot, abs_s) : 0u;
        uint8_t is_p = (g_mod.seq_playing && abs_s == play_s) ? 1u : 0u;
        uint16_t col = is_p ? (act ? C_WHITE : SK_AMB) :
                       !in_len ? SK_BG :
                       act ? SK_CYA : ((i & 3u) == 0u ? SK_CARD : SK_PANEL);
        cv_rect(sx, 48, 6, 32, col);
        if (in_len && abs_s + 1u == n) cv_rect(sx + 5, 46, 2, 36, SK_AMB);
    }

    cv_text_cx(120, 90, &FONT_S, "W:STEP B1-9:SLT B10:RND B11:CLR", SK_DIM);
    cv_blit(0u, 32u);
}

static void draw_seq_stage(void)
{
    char b[36], nbuf[8], *p;
    uint32_t i;
    uint32_t trk = (sub[PAGE_SEQ] < 4u) ? sub[PAGE_SEQ] : seq_last_trk;
    uint32_t bank_ofs = seq_bank * 16u;
    uint32_t cur_idx = bank_ofs + seq_step_ofs;

    if (sub[PAGE_SEQ] == 4u) {
        draw_euclid_stage(eucl_slot);
        return;
    }

    cv_begin(240u, 104u, SK_BG);

    if (seq_hold_edit && seq_hold_wi >= 0 && sub[PAGE_SEQ] < 4u) {
        uint32_t h_abs = bank_ofs + (uint32_t)seq_hold_wi;
        draw_reticle_box(4, 2, 232, 99);
        cv_pill(10, 6, 118, 17, VCOL[trk], VCOL[trk]);
        p = put_str(b, TRK_NAME[trk]);
        p = put_str(p, " STEP "); put_u32(p, h_abs + 1u);
        cv_text_cx(69, 7, &FONT_S, b, SK_BG);
        cv_pill(134, 6, 96, 17, SK_CARD, SK_AMB);
        cv_text_cx(182, 7, &FONT_S, "HOLD-KEY EDIT", SK_AMB);

        if (trk == 0u) {
            const skr_seq_step_t *sq = &g_mod.steps[h_abs];
            p = put_str(b, "NOTE: "); p = put_i32(p, sq->note_offset); put_str(p, " st");
            cv_pill(10, 28, 108, 26, SK_CARD, SK_CYA); cv_text_cx(64, 34, &FONT_S, b, SK_TXT);
            p = put_str(b, "GATE: "); put_str(p, SK_GATE_NAME[sq->gate % 6u]);
            cv_pill(122, 28, 108, 26, SK_CARD, SK_ACC); cv_text_cx(176, 34, &FONT_S, b, SK_ACC);
            if (sq->flow_lock < 0) put_str(b, "FLOW: OFF"); else { p = put_str(b, "FLOW: "); put_u32(p, (uint32_t)sq->flow_lock); }
            cv_pill(10, 58, 108, 26, SK_CARD, SK_AMB); cv_text_cx(64, 64, &FONT_S, b, SK_AMB);
            p = put_str(b, "STUT: "); put_str(p, LIVE_NAME[sq->stutter_lock % 5u]);
            cv_pill(122, 58, 108, 26, SK_CARD, SK_PNK); cv_text_cx(176, 64, &FONT_S, b, SK_PNK);
            p = put_str(b, "SEL:ACC("); p = put_str(p, sq->accent ? "ON" : "OF");
            p = put_str(p, ")  B5:PRB("); if (!sq->prob) put_str(p, "GLB)"); else if (cond_name(sq->prob)) { p = put_str(p, cond_name(sq->prob)); put_str(p, ")"); } else { p = put_u32(p, (uint32_t)sq->prob * 10u); put_str(p, "%)"); }
            cv_text_cx(120, 88, &FONT_S, b, SK_DIM);
        } else if (trk == 1u) {
            const skr_drum_plock_t *dp = &g_mod.drum_plock_lane[seq_drum_lane % DRM_NUM_VOICES][drum_lane_plock_idx(h_abs)];
            p = put_str(b, "VEL: "); put_str(p, VEL_NAME[dp->vel & 3u]);
            cv_pill(10, 28, 108, 26, SK_CARD, SK_AMB); cv_text_cx(64, 34, &FONT_S, b, SK_AMB);
            p = put_str(b, "RATCH: "); p = put_u32(p, (uint32_t)(dp->ratchet & 3u) + 1u); put_str(p, "X");
            cv_pill(122, 28, 108, 26, SK_CARD, SK_CYA); cv_text_cx(176, 34, &FONT_S, b, SK_CYA);
            p = put_str(b, "PTCH: "); p = put_i32(p, dp->pitch); put_str(p, " st");
            cv_pill(10, 58, 108, 26, SK_CARD, SK_ACC); cv_text_cx(64, 64, &FONT_S, b, SK_ACC);
            if (!dp->prob) put_str(b, "PROB: GLB"); else if (cond_name(dp->prob)) { p = put_str(b, "COND: "); put_str(p, cond_name(dp->prob)); } else { p = put_str(b, "PROB: "); p = put_u32(p, (uint32_t)dp->prob * 10u); put_str(p, "%"); }
            cv_pill(122, 58, 108, 26, SK_CARD, SK_PNK); cv_text_cx(176, 64, &FONT_S, b, SK_PNK);
            cv_text_cx(120, 88, &FONT_S, "K1-4 EDIT  RELEASE KEY TO DONE", SK_DIM);
        } else if (trk == 2u) {
            const skr_bass_step_t *bs = &g_mod.bass_steps[h_abs];
            uint8_t bm = (uint8_t)(((bs->flags & STEP_BASS_SLIDE) ? 1u : 0u) | ((bs->flags & STEP_BASS_ACC) ? 2u : 0u));
            note_name_str((uint8_t)(41 + g_eng.patch.transpose_st + bs->note), nbuf);
            p = put_str(b, "NOTE: "); p = put_str(p, nbuf); p = put_str(p, " "); put_i32(p, bs->note);
            cv_pill(10, 28, 108, 26, SK_CARD, SK_AMB); cv_text_cx(64, 34, &FONT_S, b, SK_AMB);
            p = put_str(b, "GATE: "); put_str(p, SY_GATE_NAME[bs->gate % 6u]);
            cv_pill(122, 28, 108, 26, SK_CARD, SK_ACC); cv_text_cx(176, 34, &FONT_S, b, SK_ACC);
            p = put_str(b, "MODE: "); put_str(p, BMODE_NAME[bm]);
            cv_pill(10, 58, 108, 26, SK_CARD, SK_CYA); cv_text_cx(64, 64, &FONT_S, b, SK_CYA);
            if (!bs->prob) put_str(b, "PROB: GLB"); else if (cond_name(bs->prob)) { p = put_str(b, "COND: "); put_str(p, cond_name(bs->prob)); } else { p = put_str(b, "PROB: "); p = put_u32(p, (uint32_t)bs->prob * 10u); put_str(p, "%"); }
            cv_pill(122, 58, 108, 26, SK_CARD, SK_PNK); cv_text_cx(176, 64, &FONT_S, b, SK_PNK);
            cv_text_cx(120, 88, &FONT_S, "K1-4 EDIT  RELEASE KEY TO DONE", SK_DIM);
        } else {
            const skr_lead_step_t *ls = &g_mod.lead_steps[h_abs];
            note_name_str((uint8_t)(65 + g_eng.patch.transpose_st + ls->note), nbuf);
            p = put_str(b, "NOTE: "); p = put_str(p, nbuf); p = put_str(p, " "); put_i32(p, ls->note);
            cv_pill(10, 28, 108, 26, SK_CARD, SK_PNK); cv_text_cx(64, 34, &FONT_S, b, SK_PNK);
            p = put_str(b, "GATE: "); put_str(p, SY_GATE_NAME[ls->gate % 6u]);
            cv_pill(122, 28, 108, 26, SK_CARD, SK_ACC); cv_text_cx(176, 34, &FONT_S, b, SK_ACC);
            p = put_str(b, "CHRD: "); put_str(p, (ls->flags & STEP_LEAD_CHORD) ? "TRIAD" : "MONO");
            cv_pill(10, 58, 108, 26, SK_CARD, SK_AMB); cv_text_cx(64, 64, &FONT_S, b, SK_AMB);
            if (!ls->prob) put_str(b, "PROB: GLB"); else if (cond_name(ls->prob)) { p = put_str(b, "COND: "); put_str(p, cond_name(ls->prob)); } else { p = put_str(b, "PROB: "); p = put_u32(p, (uint32_t)ls->prob * 10u); put_str(p, "%"); }
            cv_pill(122, 58, 108, 26, SK_CARD, SK_CYA); cv_text_cx(176, 64, &FONT_S, b, SK_CYA);
            cv_text_cx(120, 88, &FONT_S, "K1-4 EDIT  RELEASE KEY TO DONE", SK_DIM);
        }
        cv_blit(0u, 32u);
        return;
    }

    if (sub[PAGE_SEQ] >= 5u) {
        const char *tgt_lbl = (seq_tool_tgt == 0u) ? LANE_NAME[seq_drum_lane % 6u] : TOOL_TGT_NAME[seq_tool_tgt % 6u];
        p = put_str(b, "TGT:"); put_str(p, tgt_lbl);
        cv_pill(4, 2, 74, 18, SK_CARD, SK_AMB);
        cv_text_cx(41, 3, &FONT_S, b, SK_AMB);

        p = put_str(b, "D:"); p = put_u32(p, g_mod.rand_density); put_str(p, "%");
        cv_pill(82, 2, 62, 18, SK_CARD, SK_CYA);
        cv_text_cx(113, 3, &FONT_S, b, SK_CYA);

        cv_pill(148, 2, 88, 18, SK_CARD, SK_ACC);
        cv_text_cx(192, 3, &FONT_S, STYLE_NAME[g_mod.rand_style % SKR_NUM_STYLES], SK_ACC);

        cv_pill(6, 24, 110, 28, SK_CARD, SK_ACC);
        cv_text_cx(61, 29, &FONT_S, "W1-8:STYLES", SK_ACC);
        cv_pill(124, 24, 110, 28, SK_CARD, SK_AMB);
        cv_text_cx(179, 29, &FONT_S, "W9:RAND TGT", SK_AMB);
        cv_pill(6, 56, 110, 28, SK_CARD, SK_RED);
        cv_text_cx(61, 61, &FONT_S, "W10:CLR TGT", SK_RED);
        cv_pill(124, 56, 110, 28, SK_RED, SK_RED);
        cv_text_cx(179, 61, &FONT_S, "W11:CLR ALL", C_WHITE);

        cv_text_cx(120, 89, &FONT_S, "W12:CP W13:REC W15:SYN W16:ALL", SK_DIM);
        cv_blit(0u, 32u);
        return;
    }

    /* Top Sequencer Header + Bank Tabs [A][B][C][D] */
    {
        uint8_t hdr_len = (trk == 1u) ? g_mod.drm_len[seq_drum_lane % 6u] : g_mod.trk_len[trk & 3u];
        uint8_t hdr_play = (trk == 1u) ? g_mod.drm_step[seq_drum_lane % 6u] : g_mod.trk_step[trk & 3u];
        if (hdr_len < 1u || hdr_len > SKR_SEQ_STEPS) hdr_len = 16u;
        cv_pill(4, 2, 46, 17, VCOL[trk], VCOL[trk]);
        cv_text_cx(27, 2, &FONT_S, TRK_NAME[trk], SK_BG);

        for (i = 0u; i < 4u; i++) {
            int32_t bx = 54 + (int32_t)i * 20;
            uint8_t in_len = (i * 16u < hdr_len) ? 1u : 0u;
            uint8_t is_cur = (i == seq_bank) ? 1u : 0u;
            uint8_t is_play_b = (g_mod.seq_playing && ((hdr_play >> 4) & 3u) == i) ? 1u : 0u;
            char bk[2];
            bk[0] = (char)('A' + i); bk[1] = 0;
            cv_pill(bx, 2, 18, 17, is_cur ? SK_CYA : (in_len ? SK_CARD : SK_BG), is_cur ? SK_CYA : SK_BDR);
            cv_text_cx(bx + 9, 2, &FONT_S, bk, is_cur ? SK_BG : (in_len ? SK_TXT : SK_DIM));
            if (is_play_b) cv_rect(bx + 6, 2, 6, 2, C_WHITE);
        }
    }

    if (trk == 1u) {
        /* 6-Lane Polymetric Drum Piano Roll (BD..PC x 16 steps + per-lane len) */
        const char *dfx = drm_fx_label(g_drums.live_fx_mask);
        uint32_t lane;
        if (dfx) {
            cv_pill(138, 2, 96, 17, SK_RED, SK_RED);
            cv_text_cx(186, 2, &FONT_S, dfx, C_WHITE);
        } else {
            uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
            p = put_str(b, LANE_NAME[ln]);
            p = put_str(p, " S"); p = put_u32(p, cur_idx + 1u);
            p = put_str(p, "/"); put_u32(p, g_mod.drm_len[ln]);
            cv_pill(138, 2, 96, 17, SK_CARD, SK_AMB);
            cv_text_cx(186, 2, &FONT_S, b, SK_AMB);
        }

        for (lane = 0u; lane < DRM_NUM_VOICES; lane++) {
            int32_t ry = 22 + (int32_t)lane * 13;
            uint8_t sel_l = (lane == (seq_drum_lane % 6u)) ? 1u : 0u;
            uint8_t muted = (uint8_t)((g_drums.mute_mask >> lane) & 1u);
            uint8_t llen = g_mod.drm_len[lane];
            uint8_t lplay = g_mod.drm_step[lane] & 63u;
            if (llen < 1u || llen > SKR_SEQ_STEPS) llen = 16u;
            if (sel_l) cv_rect(2, ry, 234, 12, SK_PANEL);
            cv_text_over(4, ry - 1, &FONT_S, LANE_NAME[lane], muted ? SK_RED : (sel_l ? SK_AMB : SK_DIM));
            if (g_mod.eucl[lane].enabled) cv_rect(20, ry + 4, 2, 4, SK_CYA);
            for (i = 0u; i < 16u; i++) {
                uint32_t abs_s = bank_ofs + i;
                int32_t cx = 24 + (int32_t)i * 13;
                uint8_t dm = DRUM_STEP_AT(lane, abs_s);
                uint8_t on = (dm >> lane) & 1u;
                uint8_t acc = (dm & DRM_BIT_ACC) ? 1u : 0u;
                uint8_t is_play = (g_mod.seq_playing && abs_s == lplay) ? 1u : 0u;
                uint8_t in_len = (abs_s < llen) ? 1u : 0u;
                uint16_t cell_c = is_play ? (on ? C_WHITE : SK_CARD) :
                                  !in_len ? SK_BG :
                                  on ? (sel_l ? SK_AMB : SK_ACC) : ((i & 3u) == 0u ? SK_CARD : SK_PANEL);
                if (i == seq_step_ofs && sel_l) {
                    cv_rect(cx, ry + 1, 11, 10, C_WHITE);
                    cv_rect(cx + 1, ry + 2, 9, 8, cell_c);
                } else {
                    cv_rect(cx + 1, ry + 2, 9, 8, cell_c);
                }
                if (in_len && abs_s + 1u == llen) cv_rect(cx + 11, ry + 1, 1, 10, SK_AMB);
                if (on && in_len && acc && !is_play) cv_rect(cx + 4, ry + 4, 3, 2, C_WHITE);
            }
        }
    } else {
        /* 16-Column Polymetric Melodic Piano Roll (SKRW / BASS / LEAD) */
        const char *sfx = syn_fx_label(g_syn.live_fx_mask);
        uint8_t tlen = g_mod.trk_len[trk & 3u];
        uint8_t tplay = g_mod.trk_step[trk & 3u] & 63u;
        int32_t prev_py = -1;
        if (tlen < 1u || tlen > SKR_SEQ_STEPS) tlen = 32u;
        if (trk != 0u && sfx) {
            cv_pill(138, 2, 96, 17, SK_RED, SK_RED);
            cv_text_cx(186, 2, &FONT_S, sfx, C_WHITE);
        } else {
            int32_t sel_st = 0;
            uint8_t sel_act = 0u, sel_sp = 0u;
            if (trk == 0u) {
                sel_act = g_mod.steps[cur_idx].active;
                sel_st = g_mod.steps[cur_idx].note_offset;
                sel_sp = g_mod.steps[cur_idx].accent;
                note_name_str((uint8_t)(60 + sel_st), nbuf);
            } else if (trk == 2u) {
                sel_act = (g_mod.bass_steps[cur_idx].flags & STEP_BASS_ACT) ? 1u : 0u;
                sel_st = g_mod.bass_steps[cur_idx].note;
                sel_sp = (g_mod.bass_steps[cur_idx].flags & (STEP_BASS_SLIDE | STEP_BASS_ACC)) ? 1u : 0u;
                note_name_str((uint8_t)(41 + g_eng.patch.transpose_st + sel_st), nbuf);
            } else {
                sel_act = (g_mod.lead_steps[cur_idx].flags & STEP_LEAD_ACT) ? 1u : 0u;
                sel_st = g_mod.lead_steps[cur_idx].note;
                sel_sp = (g_mod.lead_steps[cur_idx].flags & STEP_LEAD_CHORD) ? 1u : 0u;
                note_name_str((uint8_t)(65 + g_eng.patch.transpose_st + sel_st), nbuf);
            }
            p = put_str(b, "S"); p = put_u32(p, cur_idx + 1u);
            p = put_str(p, ":"); put_str(p, sel_act ? nbuf : "---");
            cv_pill(138, 2, 96, 17, SK_CARD, sel_sp ? SK_AMB : SK_BDR);
            cv_text_cx(186, 2, &FONT_S, b, sel_act ? VCOL[trk] : SK_DIM);
        }

        draw_reticle_box(4, 21, 232, 70);
        cv_rect(6, 44, 228, 1, SK_CARD);
        cv_rect(6, 68, 228, 1, SK_BDR);

        for (i = 0u; i < 16u; i++) {
            uint32_t abs_s = bank_ofs + i;
            int32_t cx = 8 + (int32_t)i * 14;
            uint8_t is_act = 0u, is_sp = 0u, is_chd = 0u;
            int32_t note_v = 0, py;
            uint8_t is_play = (g_mod.seq_playing && abs_s == tplay) ? 1u : 0u;
            uint8_t in_len = (abs_s < tlen) ? 1u : 0u;

            if (trk == 0u) {
                is_act = g_mod.steps[abs_s].active;
                note_v = g_mod.steps[abs_s].note_offset;
                is_sp  = (uint8_t)(g_mod.steps[abs_s].accent || g_mod.steps[abs_s].stutter_lock > 0u);
            } else if (trk == 2u) {
                uint8_t fl = g_mod.bass_steps[abs_s].flags;
                is_act = (fl & STEP_BASS_ACT) ? 1u : 0u;
                is_sp  = (fl & (STEP_BASS_ACC | STEP_BASS_SLIDE)) ? 1u : 0u;
                note_v = g_mod.bass_steps[abs_s].note;
            } else {
                uint8_t fl = g_mod.lead_steps[abs_s].flags;
                is_act = (fl & STEP_LEAD_ACT) ? 1u : 0u;
                is_chd = (fl & STEP_LEAD_CHORD) ? 1u : 0u;
                note_v = g_mod.lead_steps[abs_s].note;
            }

            if ((i & 3u) == 0u) cv_rect(cx - 1, 23, 1, 66, SK_CARD);
            if (!in_len)         cv_rect(cx, 23, 12, 66, SK_BG);
            if (in_len && abs_s + 1u == tlen) cv_rect(cx + 12, 23, 2, 66, SK_AMB);
            if (is_play)         cv_rect(cx, 23, 12, 66, SK_CARD);
            if (i == seq_step_ofs) {
                cv_rect(cx, 23, 12, 2, C_WHITE);
                cv_rect(cx, 87, 12, 2, C_WHITE);
            }

            py = 68 - (((note_v + 12) * 58) / 36);
            if (py < 24) py = 24; else if (py > 82) py = 82;

            if (in_len && is_act) {
                uint16_t nc = is_play ? C_WHITE : (is_sp ? SK_AMB : VCOL[trk]);
                if (trk == 2u && (g_mod.bass_steps[abs_s].flags & STEP_BASS_SLIDE) && prev_py >= 0) {
                    cv_line(cx - 4, prev_py + 2, cx, py + 2, SK_AMB);
                }
                if (is_chd) {
                    cv_rect(cx + 1, py - 5, 10, 3, VCOL_DIM[trk]);
                    cv_rect(cx + 1, py - 9, 10, 3, VCOL_DIM[trk]);
                }
                {
                    uint8_t ln_steps = (trk == 0u) ? g_mod.hold[0][abs_s]
                                     : (trk == 2u) ? g_mod.hold[1][abs_s] : g_mod.hold[2][abs_s];
                    int32_t bar_w = 10;
                    if (ln_steps > 1u) {
                        bar_w = 10 + ((int32_t)(ln_steps > 63u ? 63u : ln_steps) - 1) * 14;
                        if (cx + 1 + bar_w > 232) bar_w = 232 - (cx + 1);
                        if (bar_w < 10) bar_w = 10;
                    }
                    cv_rect(cx + 1, py, bar_w, 5, nc);   /* the roll shows how many steps the note holds */
                }
                if (trk == 0u && g_mod.steps[abs_s].stutter_lock > 0u) cv_rect(cx + 4, py + 1, 4, 2, C_WHITE);
                prev_py = py;
            } else {
                prev_py = -1;
            }
        }
        cv_text_cx(120, 91, &FONT_S, "W:STEP HOLD-W:P-LOCK B1-4:PTCH", SK_DIM);
    }

    cv_blit(0u, 32u);
}

/* ---- Hold-HOME 3-Page Boutique Help Overlay ---- */
static void draw_help_row(int32_t y, const char *keycap, const char *desc, uint16_t key_c)
{
    cv_pill(6, y, 80, 18, SK_CARD, SK_BDR);
    cv_text_cx(46, y + 1, &FONT_S, keycap, key_c);
    cv_text_over(92, y + 1, &FONT_S, desc, SK_TXT);
}

static void draw_help_overlay(void)
{
    uint32_t hp = help_page % 3u, i;
    const char *hdr_txt = (hp == 0u) ? "HELP: SECTIONS" :
                          (hp == 1u) ? "HELP: 64-SEQ" : "HELP: LIVE/COMBO";

    cv_begin(240u, 28u, SK_HDR);
    cv_pill(4, 4, 142, 19, SK_CARD, SK_AMB);
    cv_text_over(10, 5, &FONT_S, hdr_txt, SK_AMB);
    for (i = 0u; i < 3u; i++) {
        char pn[2]; pn[0] = (char)('1' + i); pn[1] = 0;
        cv_pill(160 + (int32_t)i * 25, 4, 21, 19, (i == hp) ? SK_CYA : SK_CARD, (i == hp) ? SK_CYA : SK_BDR);
        cv_text_cx(170 + (int32_t)i * 25, 5, &FONT_S, pn, (i == hp) ? SK_BG : SK_DIM);
    }
    cv_rect(0, 27, 240, 1, SK_BDR);
    cv_blit(0u, 0u);

    if (hp == 0u) {
        cv_begin(240u, 96u, SK_BG);
        draw_help_row(6,  "HOME 1-4", "SEL=VIZ HM+SEL=FULL", SK_CYA);
        draw_help_row(28, "HM+W1-4",  "QUICK MUTE ANYWHER", SK_AMB);
        draw_help_row(50, "ARP 2-5",  "DRM VOICE/STYL/EUC", SK_ACC);
        draw_help_row(72, "ENV 3-6",  "BASS+POLY LEAD", SK_ACC);
        cv_blit(0u, 28u);

        cv_begin(240u, 96u, SK_BG);
        draw_help_row(4,  "SEQ 1-4",  "POLYMETRIC ROLLS", SK_TXT);
        draw_help_row(26, "SEQ 5/6",  "EUCLID ENGINE/VOICE", SK_TXT);
        draw_help_row(48, "SEQ 6/6",  "RAND/STYLES/TOOLS", SK_AMB);
        draw_help_row(70, "HM+OCT+", "UNDO LAST TOOL", SK_DIM);
        cv_blit(0u, 124u);
    } else if (hp == 1u) {
        cv_begin(240u, 96u, SK_BG);
        draw_help_row(6,  "SEQ 1-4",  "W1-16=STEP B1-6=ED", SK_CYA);
        draw_help_row(28, "SQ2 DRUM", "K4=LANE LEN 1..64", SK_AMB);
        draw_help_row(50, "SQ5 EUCL", "B1-9=SLT B10=RND", SK_TXT);
        draw_help_row(72, "SQ6 TOOL", "W1:RND W2:STYL W8", SK_ACC);
        cv_blit(0u, 28u);

        cv_begin(240u, 96u, SK_BG);
        draw_help_row(4,  "OCT-/+",   "BANK A / B / C / D", SK_TXT);
        draw_help_row(26, "HOME 2/4", "W1-4=MUT B1-4=SOLO", SK_TXT);
        draw_help_row(48, "REC BTN",  "OVERDUB / GEN / TP", SK_TXT);
        draw_help_row(70, "ARP W15",  "W15:RND LN W16:ALL", SK_DIM);
        cv_blit(0u, 124u);
    } else {
        cv_begin(240u, 96u, SK_BG);
        draw_help_row(6,  "FX+K1-12", "STUT/DROP/SURG", SK_PNK);
        draw_help_row(28, "PKEY=ON", "1-HAND LIVE FX", SK_AMB);
        draw_help_row(50, "SV+K1-8", "SAVE RAM SCENE", SK_CYA);
        draw_help_row(72, "SL+K1-8", "LOAD RAM SCENE", SK_TXT);
        cv_blit(0u, 28u);

        cv_begin(240u, 96u, SK_BG);
        draw_help_row(4,  "ED+K1-4", "MUTE VOICES 1-4", SK_TXT);
        draw_help_row(26, "PLAY+REC", "PANIC ALL NOTES", SK_CRIMSON);
        draw_help_row(48, "GL1+REC", "TAP TEMPO BPM", SK_TXT);
        draw_help_row(70, "OCT-PWR", "USB RESCUE MODE", SK_RED);
        cv_blit(0u, 124u);
    }
    cv_begin(240u, 20u, SK_HDR);
    cv_rect(0, 0, 240, 1, SK_BDR);
    cv_text_cx(120, 2, &FONT_S, "TURN SELECT = PAGE 1..3", SK_DIM);
    cv_blit(0u, 220u);
}

static void draw_page_dock(void)
{
    char st[36], *p;
    uint8_t sp = sub[page & 7u];

    /* Live-FX parameter page: while an effect key is held together with SEL this is the only dock that
     * exists (K1..K4 edit the held effect's four parameters), so it is drawn before any page branch. */
    if (lfx_edit != LFX_NONE && page == PAGE_HOME && sp == 1u) {
        const lfx_pdef_t *pd = &LFX_PDEF[lfx_edit];
        dock_card_t c[4];
        uint32_t i;
        p = put_str(st, "LFX ");
        p = put_str(p, LFX_NAME[lfx_edit]);
        put_str(p, " K1-4");
        for (i = 0u; i < 4u; i++) {
            c[i].lbl = pd->lbl[i];
            c[i].val = (int32_t)lfx_p[lfx_edit][i];
            c[i].lo = (int32_t)pd->lo[i];
            c[i].hi = (int32_t)pd->hi[i];
            c[i].str = 0;
            c[i].hi_flag = 0u;
        }
        draw_dock_cards(st, c);
        return;
    }

    if (page == PAGE_HOME) {
        if (sp == 4u) {
            static const char *const LANE_NAME[5] = { "ALL", "PITCH", "CUT", "DLY", "FLOW" };
            static const char *const MM_NAME[4]   = { "OFF", "SMOOTH", "STEP", "RND" };
            uint8_t li = 0u;
            if (motion_lane_mask != 0x0Fu) {
                if (motion_lane_mask & 1u) li = 1u;
                else if (motion_lane_mask & 2u) li = 2u;
                else if (motion_lane_mask & 4u) li = 3u;
                else if (motion_lane_mask & 8u) li = 4u;
            }
            p = put_str(st, "HOME 5/5 ");
            put_str(p, motion_rec ? "REC..." : (motion_on ? "MOTION ON" : "MOTION OFF"));
            dock_card_t c[4] = {
                {"MOTION", motion_on ? 1 : 0, 0, 1, motion_on ? "ON" : "OFF", (uint8_t)motion_on},
                {"LANES",  (int32_t)li, 0, 4, LANE_NAME[li], 0u},
                {"SPEED",  g_eng.morph_speed, 1, 1023, 0, 0u},
                {"MORPH",  morph_mode, 0, 3, MM_NAME[morph_mode % 4u], morph_mode},
            };
            draw_dock_cards(st, c);
        } else if (sp == 0u) {
            if (g_fx.live_mode > 0u) {
                p = put_str(st, "HOME 1/4 FX:"); put_str(p, LIVE_NAME[g_fx.live_mode & 7u]);
            } else {
                if (motion_rec) put_str(st, "HOME 1/4 MOTION REC");
            else if (motion_on) put_str(st, "HOME 1/4 MOTION PLAY");
            else put_str(st, "HOME 1/4 SEL:VIZ HM+SEL:FL");
            }
            /* percentages, not the internal 0..1023: "16" next to a 0..1023 bar read as broken */
            dock_card_t c[4] = {
                {"PTCH%", (int32_t)g_eng.patch.macro_pitch  * 100 / 1023, 0, 100, 0, 0u},
                {"CUT%",  (int32_t)g_eng.patch.macro_cutoff * 100 / 1023, 0, 100, 0, 0u},
                {"DEL%",  (int32_t)g_eng.patch.macro_delay  * 100 / 1023, 0, 100, 0, 0u},
                {"FLOW%", (int32_t)g_eng.patch.flow         * 100 / 1023, 0, 100, 0, 1u},
            };
            draw_dock_cards(st, c);
        } else if (sp == 1u) {
            draw_dock("HOME 2/4 MIX (W1-4=M B1-4=S)", "SKRW", skrw_mix_lvl, "DRUM", g_drums.master_lvl,
                      "BASS", g_syn.bass_lvl, "LEAD", g_syn.lead_lvl, 1023);
        } else if (sp == 2u) {
            dock_card_t c[4] = {
                {"SC.D", g_drums.sidechain, 0, 1023, 0, 0u},
                {"GLUE", g_fx.master_glue,  0, 1023, 0, 0u},
                {"WID",  g_eng.stereo_width,0, 1023, 0, 0u},
                {"PKEY", perf_keys_mode,    0, 1, perf_keys_mode ? "ON" : "OFF", perf_keys_mode},
            };
            draw_dock_cards("HOME 3/4 MASTER & PKEY", c);
        } else {
            p = put_str(st, "HOME 4/4 "); put_str(p, g_eng.morph_active ? "MORPH ACTIVE" : "SEL=RAND");
            dock_card_t c[4] = {
                {"R.FN", (int32_t)edit_fn,    0, 7, BAR_NAME[edit_fn & 7u], 0u},
                {"MRPH", g_eng.morph_active,  0, 1, g_eng.morph_active ? "ON" : "OFF", g_eng.morph_active},
                {"MSPD", g_eng.morph_speed,   20, 900, 0, 0u},
                {"DRFT", g_mod.chaos_drift,   0, 1023, 0, 0u},
            };
            draw_dock_cards(st, c);
        }
    } else if (page == PAGE_EDIT) {
        if (sp == 0u) {
            draw_dock("EDIT 1/3 BARS (SEL=RND)", "V1", g_eng.patch.bars[edit_fn][0],
                      "V2", g_eng.patch.bars[edit_fn][1],
                      "V3", g_eng.patch.bars[edit_fn][2],
                      "V4", g_eng.patch.bars[edit_fn][3], 1023);
        } else if (sp == 1u) {
            uint8_t mm = g_eng.voice_mute_mask & 15u;
            dock_card_t c[4] = {
                {"M.V1", (mm >> 0) & 1u, 0, 1, (mm & 1u) ? "MUTE" : "ON", (mm >> 0) & 1u},
                {"M.V2", (mm >> 1) & 1u, 0, 1, (mm & 2u) ? "MUTE" : "ON", (mm >> 1) & 1u},
                {"M.V3", (mm >> 2) & 1u, 0, 1, (mm & 4u) ? "MUTE" : "ON", (mm >> 2) & 1u},
                {"M.V4", (mm >> 3) & 1u, 0, 1, (mm & 8u) ? "MUTE" : "ON", (mm >> 3) & 1u},
            };
            draw_dock_cards("EDIT 2/3 VOICE MUTES", c);
        } else {
            p = put_str(st, "EDIT 3/3 "); put_str(p, TOPO_NAME[g_eng.patch.topology % 5u]);
            dock_card_t c[4] = {
                {"TOPO", g_eng.patch.topology,      0, 4, TOPO_NAME[g_eng.patch.topology % 5u], 1u},
                {"TRNS", g_eng.patch.transpose_st, -24, 24, 0, 0u},
                {"MAST", g_eng.patch.master_q15 >> 5, 0, 1023, 0, 0u},
                {"DRFT", g_mod.chaos_drift,         0, 1023, 0, 0u},
            };
            draw_dock_cards(st, c);
        }
    } else if (page == PAGE_SEQ) {
        uint32_t abs_s = seq_bank * 16u + seq_step_ofs;
        if (seq_hold_edit && seq_hold_wi >= 0 && sp < 4u) {
            uint32_t hs = seq_bank * 16u + (uint32_t)seq_hold_wi;
            p = put_str(st, "P-LOCK "); p = put_str(p, TRK_NAME[sp]); p = put_str(p, " S"); p = put_u32(p, hs + 1u);
            if (sp == 1u) {
                if (g_mod.drm_nudge[hs]) {
                    p = put_str(p, " DLY"); p = put_u32(p, g_mod.drm_nudge[hs]);
                }
                p = put_str(p, " T"); p = put_u32(p, (uint32_t)(p_lock_tab ? 2u : 1u));
                p = put_str(p, " "); put_str(p, LANE_NAME[seq_drum_lane % 6u]);   /* the plock is per lane */
            } else if (sp == 0u) {
                p = put_str(p, p_lock_tab ? " T2 GATE/ACC/ACT/MODE" : " T1 NOTE/LENGTH/VEL/PROB");
            } else {
                p = put_str(p, p_lock_tab ? " T2 GATE/ACC/ACT/MODE" : " T1 NOTE/LENGTH/VEL/PROB");
            }
            if (sp == 0u) {
                const skr_seq_step_t *sq = &g_mod.steps[hs];
                if (p_lock_tab) {
                    dock_card_t c2[4] = {
                        {"GATE", sq->gate,          0,  5, SK_GATE_NAME[sq->gate % 6u], 1u},
                        {"ACC",  sq->accent,        0,  1, sq->accent ? "ON" : "OFF", sq->accent},
                        {"ACT",  sq->active,        0,  1, sq->active ? "ON" : "OFF", sq->active},
                        {"MODE", sq->stutter_lock,  0,  4, LIVE_NAME[sq->stutter_lock % 5u], 0u},
                    };
                    draw_dock_cards(st, c2);
                } else {
                    dock_card_t c[4] = {
                        {"NOTE",   sq->note_offset, -24, 24, 0, 0u},
                        {"LENGTH", g_mod.hold[0][hs], 0, 64, g_mod.hold[0][hs] ? 0 : "AUTO", 0u},
                        {"VEL",    0, 0, 0, "N/A", 0u},
                        {"PROB",   sq->prob,   0, 16, sq->prob ? cond_name(sq->prob) : "GLB", 0u},
                    };
                    draw_dock_cards(st, c);
                }
            } else if (sp == 1u) {
                const skr_drum_plock_t *dp = &g_mod.drum_plock_lane[seq_drum_lane % DRM_NUM_VOICES][drum_lane_plock_idx(hs)];
                if (p_lock_tab) {
                    dock_card_t c2[4] = {
                        {"GATE", 0, 0, 0, "N/A", 0u},
                        {"ACC",  (g_mod.drum_steps[drum_lane_plock_idx(hs)] & DRM_BIT_ACC) ? 1 : 0, 0, 1, 0, 0u},
                        {"ACT",  ((g_mod.drum_steps[drum_lane_plock_idx(hs)] >> (seq_drum_lane % 6u)) & 1u) ? 1 : 0, 0, 1, 0, 0u},
                        {"MODE", (int32_t)dp->ratchet + 1, 1, 4, 0, dp->ratchet ? 1u : 0u},
                    };
                    draw_dock_cards(st, c2);
                } else {
                    dock_card_t c[4] = {
                        {"NOTE",   dp->pitch, -12, 12, 0, 0u},
                        {"LENGTH", 0, 0, 0, "N/A", 0u},
                        {"VEL",    dp->vel,   0,  3, VEL_NAME[dp->vel & 3u], 1u},
                        {"PROB",   dp->prob,  0, 16, dp->prob ? cond_name(dp->prob) : "GLB", 0u},
                    };
                    draw_dock_cards(st, c);
                }
            } else if (sp == 2u) {
                const skr_bass_step_t *bs = &g_mod.bass_steps[hs];
                if (p_lock_tab) {
                    dock_card_t c2[4] = {
                        {"GATE", bs->gate,   0,  5, SY_GATE_NAME[bs->gate % 6u], 1u},
                        {"ACC",  (bs->flags & STEP_BASS_ACC) ? 1 : 0, 0, 1, 0, 0u},
                        {"ACT",  (bs->flags & STEP_BASS_ACT) ? 1 : 0, 0, 1, 0, 0u},
                        {"MODE", (bs->flags & STEP_BASS_SLIDE) ? 1 : 0, 0, 1,
                                 (bs->flags & STEP_BASS_SLIDE) ? "SLIDE" : "OFF", 0u},
                    };
                    draw_dock_cards(st, c2);
                } else {
                dock_card_t c[4] = {
                    {"NOTE",   bs->note, -12, 24, 0, 0u},
                    {"LENGTH", g_mod.hold[1][hs], 0, 64, g_mod.hold[1][hs] ? 0 : "AUTO", 0u},
                    {"VEL",    0, 0, 0, "N/A", 0u},
                    {"PROB",   bs->prob, 0, 16, bs->prob ? cond_name(bs->prob) : "GLB", 0u},
                };
                draw_dock_cards(st, c);
                }
            } else {
                const skr_lead_step_t *ls = &g_mod.lead_steps[hs];
                uint8_t chd = (ls->flags & STEP_LEAD_CHORD) ? 1u : 0u;
                if (p_lock_tab) {
                    dock_card_t c2[4] = {
                        {"GATE", ls->gate,   0,  5, SY_GATE_NAME[ls->gate % 6u], 1u},
                        {"ACC",  0, 0, 0, "N/A", 0u},
                        {"ACT",  (ls->flags & STEP_LEAD_ACT) ? 1 : 0, 0, 1, 0, 0u},
                        {"MODE", chd, 0, 1, chd ? "CHORD" : "MONO", 0u},
                    };
                    draw_dock_cards(st, c2);
                } else {
                dock_card_t c[4] = {
                    {"NOTE",   ls->note, -12, 24, 0, 0u},
                    {"LENGTH", g_mod.hold[2][hs], 0, 64, g_mod.hold[2][hs] ? 0 : "AUTO", 0u},
                    {"VEL",    0, 0, 0, "N/A", 0u},
                    {"PROB",   ls->prob, 0, 16, ls->prob ? cond_name(ls->prob) : "GLB", 0u},
                };
                draw_dock_cards(st, c);
                }
            }
        } else if (sp == 0u) {
            const skr_seq_step_t *sq = &g_mod.steps[abs_s];
            dock_card_t c[4] = {
                {"ACT",  sq->active,        0, 1, sq->active ? "ON" : "OFF", sq->active},
                {"NOTE", sq->note_offset, -12, 12, 0, 0u},
                {"FLOW", sq->flow_lock,    -1, 1023, sq->flow_lock < 0 ? "OFF" : 0, 0u},
                {"TLEN", g_mod.trk_len[0],  1, 64, 0, 0u},
            };
            draw_dock_cards("SEQ 1/6 SKRW (REC=RAND)", c);
        } else if (sp == 1u) {
            uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
            uint8_t dm = DRUM_STEP_AT(ln, abs_s);
            uint8_t hit = (dm >> ln) & 1u;
            uint8_t acc = (dm >> 6) & 1u;
            p = put_str(st, "SEQ 2/6 DRUM "); put_str(p, LANE_NAME[ln]);
            dock_card_t c[4] = {
                {"LANE", ln,                 0, 5, LANE_NAME[ln], 0u},
                {"HIT",  hit,                0, 1, hit ? "ON" : "OFF", hit},
                {"ACC",  acc,                0, 1, acc ? "ON" : "OFF", acc},
                {"LLEN", g_mod.drm_len[ln],  1, 64, 0, 1u},
            };
            draw_dock_cards(st, c);
        } else if (sp == 2u) {
            const skr_bass_step_t *bs = &g_mod.bass_steps[abs_s];
            uint8_t act = (bs->flags & STEP_BASS_ACT) ? 1u : 0u;
            uint8_t sld = (bs->flags & STEP_BASS_SLIDE) ? 1u : 0u;
            dock_card_t c[4] = {
                {"ACT",  act,              0, 1, act ? "ON" : "OFF", act},
                {"NOTE", bs->note,       -12, 24, 0, 0u},
                {"SLID", sld,              0, 1, sld ? "ON" : "OFF", sld},
                {"TLEN", g_mod.trk_len[2], 1, 64, 0, 1u},
            };
            draw_dock_cards("SEQ 3/6 BASS (REC=RAND)", c);
        } else if (sp == 3u) {
            const skr_lead_step_t *ls = &g_mod.lead_steps[abs_s];
            uint8_t act = (ls->flags & STEP_LEAD_ACT) ? 1u : 0u;
            uint8_t chd = (ls->flags & STEP_LEAD_CHORD) ? 1u : 0u;
            dock_card_t c[4] = {
                {"ACT",  act,              0, 1, act ? "ON" : "OFF", act},
                {"NOTE", ls->note,       -12, 24, 0, 0u},
                {"CHRD", chd,              0, 1, chd ? "ON" : "OFF", chd},
                {"TLEN", g_mod.trk_len[3], 1, 64, 0, 1u},
            };
            draw_dock_cards("SEQ 4/6 LEAD (REC=RAND)", c);
        } else if (sp == 4u) {
            const skr_euclid_t *eq = &g_mod.eucl[eucl_slot % SKR_EUCL_SLOTS];
            p = put_str(st, "SEQ 5/6 EUCLID "); put_str(p, EUCL_NAME[eucl_slot % SKR_EUCL_SLOTS]);
            dock_card_t c[4] = {
                {"EUCL", eq->enabled, 0, 1, eq->enabled ? "ON" : "OFF", eq->enabled},
                {"PULS", eq->pulses,  0, (int32_t)eq->steps, 0, 0u},
                {"STPS", eq->steps,   1, 64, 0, 0u},
                {"ROT",  eq->rot,     0, (int32_t)(eq->steps > 1u ? eq->steps - 1u : 0u), 0, 0u},
            };
            draw_dock_cards(st, c);
        } else {
            const char *tgt_str = (seq_tool_tgt == 0u) ? LANE_NAME[seq_drum_lane % 6u] : TOOL_TGT_NAME[seq_tool_tgt % 6u];
            dock_card_t c[4] = {
                {"TGT",  seq_tool_tgt,      0, 5, tgt_str, 1u},
                {"DENS", g_mod.rand_density,10, 100, 0, 0u},
                {"STYL", g_mod.rand_style,  0, (int32_t)SKR_NUM_STYLES - 1, STYLE_NAME[g_mod.rand_style % SKR_NUM_STYLES], 1u},
                {"GLEN", g_mod.pat_len,     16, 64, 0, 0u},
            };
            draw_dock_cards("SEQ 6/6 RAND & STYLES", c);
        }
    } else if (page == PAGE_FX) {
        if (sp == 0u) {
            draw_dock("FX 1/6 DRIVE & TILT", "DRV", g_fx.drive, "FOLD", g_fx.fold,
                      "CRSH", g_fx.crush, "TILT", g_fx.tilt, 1023);
        } else if (sp == 1u) {
            draw_dock("FX 2/6 PING-PONG DELAY", "TRES", g_fx.tilt_res, "DTIM", g_fx.delay_time,
                      "DFBK", g_fx.delay_fbk, "DMIX", g_fx.delay_mix, 1023);
        } else if (sp == 2u) {
            draw_dock("FX 3/6 DAMP & REVERB", "DDMP", g_fx.delay_damp, "RSIZ", g_fx.rev_size,
                      "RDMP", g_fx.rev_damp, "RMIX", g_fx.rev_mix, 1023);
        } else if (sp == 3u) {
            draw_dock("FX 4/6 CHORUS & SHIMMER", "CH.R", g_fx.chorus_rate, "CH.D", g_fx.chorus_depth,
                      "CH.M", g_fx.chorus_mix, "SHIM", g_fx.shimmer, 1023);
        } else if (sp == 4u) {
            dock_card_t c[4] = {
                {"GATE", g_fx.gate_mode, 0, 5, GATE_NAME[g_fx.gate_mode % 6u], g_fx.gate_mode ? 1u : 0u},
                {"PAN",  g_fx.autopan,   0, 1023, 0, 0u},
                {"D>FX", g_drums.to_fx,  0, 1, g_drums.to_fx ? "PRE" : "POST", g_drums.to_fx},
                {"S>FX", g_syn.to_fx,    0, 1, g_syn.to_fx   ? "PRE" : "POST", g_syn.to_fx},
            };
            draw_dock_cards("FX 5/6 GATE & ROUTING", c);
        } else {
            dock_card_t c[4] = {
                {"D.SY",  g_fx.delay_sync,  0, 4, DSYNC_NAME[g_fx.delay_sync % 5u], g_fx.delay_sync ? 1u : 0u},
                {"CH.FB", g_fx.chorus_fbk,  0, 1023, 0, 0u},
                {"SC.D",  g_drums.sidechain,0, 1023, 0, 0u},
                {"GLUE",  g_fx.master_glue, 0, 1023, 0, 0u},
            };
            draw_dock_cards("FX 6/6 SYNC, FLANGE & GLUE", c);
        }
    } else if (page == PAGE_LFO) {
        if (sp < 2u) {
            const skr_lfo_t *l = &g_mod.lfo[sp];
            p = put_str(st, "LFO"); p = put_u32(p, (uint32_t)sp + 1u);
            p = put_str(p, "/3 "); p = put_str(p, LFO_WNAME[l->wave % 5u]);
            p = put_str(p, "->"); put_str(p, MOD_DNAME[l->dst % MOD_DST_COUNT]);
            dock_card_t c[4] = {
                {"WAVE", l->wave,  0, 4, LFO_WNAME[l->wave % 5u], 0u},
                {"DEST", l->dst,   0, (int32_t)MOD_DST_COUNT - 1, MOD_DNAME[l->dst % MOD_DST_COUNT], l->dst ? 1u : 0u},
                {"RATE", l->rate,  0, 1023, 0, 0u},
                {"DPTH", l->depth,-512, 511, 0, 0u},
            };
            draw_dock_cards(st, c);
        } else {
            dock_card_t c[4] = {
                {"PROB", g_mod.step_prob,   10, 100, 0, 0u},
                {"SWNG", g_mod.swing,        0, 50, 0, 0u},
                {"PLEN", g_mod.pat_len,     16, 64, 0, 0u},
                {"BFOL", g_mod.bank_follow,  0, 1, g_mod.bank_follow ? "ON" : "OFF", g_mod.bank_follow},
            };
            draw_dock_cards("LFO 3/3 GROOVE MOD", c);
        }
    } else if (page == PAGE_ENV) {
        if (sp == 0u) {
            p = put_str(st, "ENV 1/6 "); put_str(p, ENV_MNAME[g_mod.env.mode % 3u]);
            dock_card_t c[4] = {
                {"MODE", g_mod.env.mode,    0, 2, ENV_MNAME[g_mod.env.mode % 3u], 1u},
                {"ATK",  g_mod.env.attack,  0, 1023, 0, 0u},
                {"DEC",  g_mod.env.decay,   0, 1023, 0, 0u},
                {"REL",  g_mod.env.release, 0, 1023, 0, 0u},
            };
            draw_dock_cards(st, c);
        } else if (sp == 1u) {
            dock_card_t c[4] = {
                {"SUS",  g_mod.env.sustain,     0, 1023, 0, 0u},
                {"->FL", g_mod.env.env_to_flow,-512, 511, 0, 0u},
                {"TRIG", (int32_t)(g_mod.env.level_q15 >> 5), 0, 1023, "HIT", 0u},
                {"SURG", g_mod.flow_surge,      0, 1, g_mod.flow_surge ? "ON" : "OFF", g_mod.flow_surge},
            };
            draw_dock_cards("ENV 2/6 SUS, TRIG & FLOW", c);
        } else if (sp == 2u) {
            dock_card_t c[4] = {
                {"PRST", g_syn.bass_preset, 0, (int32_t)SYN_NUM_BPRESETS - 1, BPRST_NAME[g_syn.bass_preset % SYN_NUM_BPRESETS], 1u},
                {"WAVE", g_syn.bass_wave,   0, (int32_t)SYN_NUM_BWAVES - 1,   BWAVE_NAME[g_syn.bass_wave % SYN_NUM_BWAVES], 0u},
                {"CUT",  g_syn.bass_cut,    0, 1023, 0, 0u},
                {"RES",  g_syn.bass_res,    0, 1023, 0, 0u},
            };
            draw_dock_cards("ENV 3/6 BASS (SEL=RND SND)", c);
        } else if (sp == 3u) {
            draw_dock("ENV 4/6 BASS ENV (B6=ATK)", "FENV", g_syn.bass_fenv_amt, "DEC", g_syn.bass_dec,
                      "SUS", g_syn.bass_sus, "SUB", g_syn.bass_sub, 1023);
        } else if (sp == 4u) {
            dock_card_t c[4] = {
                {"PRST", g_syn.lead_preset, 0, (int32_t)SYN_NUM_LPRESETS - 1, LPRST_NAME[g_syn.lead_preset % SYN_NUM_LPRESETS], 1u},
                {"WAVE", g_syn.lead_wave,   0, (int32_t)SYN_NUM_LWAVES - 1,   LWAVE_NAME[g_syn.lead_wave % SYN_NUM_LWAVES], 0u},
                {"CUT",  g_syn.lead_cut,    0, 1023, 0, 0u},
                {"RES",  g_syn.lead_res,    0, 1023, 0, 0u},
            };
            draw_dock_cards("ENV 5/6 LEAD (SEL=RND SND)", c);
        } else if (sp == 5u) {
            draw_dock("ENV 6/8 LEAD ENV (B6=CHD)", "DET", g_syn.lead_det, "ATK", g_syn.lead_atk,
                      "REL", g_syn.lead_rel, "FENV", g_syn.lead_fenv_amt, 1023);
        } else if (sp == 6u) {
            static const char *const CH_NAME[8] = {"TRIAD", "MIN", "MAJ", "SUS2", "SUS4", "POWER", "MIN7", "MAJ7"};
            dock_card_t c[4] = {
                {"ATK", g_syn.bass_atk, 0, 1023, 0, 0u},
                {"LVL", g_syn.bass_lvl, 0, 1023, 0, 0u},
                {"CHRD", lead_chord_type, 0, 7, CH_NAME[lead_chord_type % 8u], 0u},
                {"--", 0, 0, 0, "N/A", 0u},
            };
            draw_dock_cards("ENV 7/8 BASS II (ATK, LVL, CHORD)", c);
        } else {
            static const char *const CH_NAME2[8] = {"TRIAD", "MIN", "MAJ", "SUS2", "SUS4", "POWER", "MIN7", "MAJ7"};
            dock_card_t c[4] = {
                {"CHRD", lead_chord_type, 0, 7, CH_NAME2[lead_chord_type % 8u], 0u},
                {"LVL", g_syn.lead_lvl, 0, 1023, 0, 0u},
                {"DET", g_syn.lead_det, 0, 1023, 0, 0u},
                {"--", 0, 0, 0, "N/A", 0u},
            };
            draw_dock_cards("ENV 8/8 LEAD II (CHORD, LVL, DET)", c);
        }
    } else if (page == PAGE_ARP) {
        uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
        if (sp == 0u) {
            dock_card_t c[4] = {
                {"MODE", g_mod.arp.mode,    0, 5, ARP_MNAME[g_mod.arp.mode % 6u], g_mod.arp.mode ? 1u : 0u},
                {"DIV",  g_mod.arp.div_idx, 0, 3, ARP_DNAME[g_mod.arp.div_idx & 3u], 0u},
                {"OCT",  g_mod.arp.octaves, 1, 3, 0, 0u},
                {"SCAL", g_mod.scale_id,    0, 6, SCALE_NAME[g_mod.scale_id % 7u], 0u},
            };
            draw_dock_cards("ARP 1/5 QUANTIZER", c);
        } else if (sp == 1u) {
            dock_card_t c[4] = {
                {"KIT",  g_drums.kit_id,     0, (int32_t)DRM_NUM_KITS - 1, KIT_NAME[g_drums.kit_id % DRM_NUM_KITS], 1u},
                {"VOZ",  ln,                 0, 5, LANE_NAME[ln], 0u},
                {"LLEN", g_mod.drm_len[ln],  1, 64, 0, 0u},
                {"D.LV", g_drums.master_lvl, 0, 1023, 0, 0u},
            };
            draw_dock_cards("ARP 2/5 KIT (W15/16=RND SND)", c);
        } else if (sp == 2u) {
            p = put_str(st, "ARP 3/5 EDIT "); put_str(p, LANE_NAME[ln]);
            dock_card_t c[4] = {
                {"TUNE", g_drums.v_tune[ln],  0, 1023, 0, 0u},
                {"DCAY", g_drums.v_decay[ln], 0, 1023, 0, 0u},
                {"TONE", g_drums.v_tone[ln],  0, 1023, 0, 0u},
                {"LVL",  g_drums.v_lvl[ln],   0, 1023, 0, 1u},
            };
            draw_dock_cards(st, c);
        } else if (sp == 3u) {
            dock_card_t c[4] = {
                {"GL.T", g_drums.tune,      0, 1023, 0, 0u},
                {"DRV",  g_drums.drive,     0, 1023, 0, 0u},
                {"SC.D", g_drums.sidechain, 0, 1023, 0, 0u},
                {"D>FX", g_drums.to_fx,     0, 1, g_drums.to_fx ? "PRE" : "POST", g_drums.to_fx},
            };
            draw_dock_cards("ARP 4/5 DRUM BUS & FX", c);
        } else {
            const skr_euclid_t *eq = &g_mod.eucl[ln];
            p = put_str(st, "ARP 5/5 EUCL "); put_str(p, LANE_NAME[ln]);
            dock_card_t c[4] = {
                {"EUCL", eq->enabled, 0, 1, eq->enabled ? "ON" : "OFF", eq->enabled},
                {"PULS", eq->pulses,  0, (int32_t)eq->steps, 0, 0u},
                {"STPS", eq->steps,   1, 64, 0, 0u},
                {"ROT",  eq->rot,     0, (int32_t)(eq->steps > 1u ? eq->steps - 1u : 0u), 0, 0u},
            };
            draw_dock_cards(st, c);
        }
    } else {
        if (sp == 0u) {
            dock_card_t c[4] = {
                {"BPM", g_mod.bpm, 20, 400, 0, 0u},
                {"M.CH", g_set.ch,      0, 16, 0, 0u},
                {"SYNC", clk_sync_int,  0, 1, clk_sync_int ? "INT" : (g_mod.ext_clk_active ? "EXT" : "AUTO"), clk_sync_int ? 0u : 1u},
                {"PLEN", g_mod.pat_len, 16, 64, 0, 0u},
            };
            draw_dock_cards("v" APP_VER " GLO 1/7 TEMPO", c);
        } else if (sp == 1u) {
            dock_card_t c[4] = {
                {"VIZ",  g_set.viz_mode,    0, (int32_t)VIZ_COUNT - 1, VIZ_NAME[g_set.viz_mode % VIZ_COUNT], 0u},
                {"THM",  ui_theme,          0, (int32_t)(THEME_COUNT - 1u), THEME_NAME[ui_theme % THEME_COUNT], 1u},
                {"PKEY", perf_keys_mode,    0, 1, perf_keys_mode ? "ON" : "OFF", perf_keys_mode},
                {"BFOL", g_mod.bank_follow, 0, 1, g_mod.bank_follow ? "ON" : "OFF", g_mod.bank_follow},
            };
            draw_dock_cards("GLO 2/7 UI (REC=INTRO)", c);
        } else if (sp == 2u) {
            dock_card_t c[4] = {
                {"SLOT", g_set.user_slot,  0, 7, 0, 0u},
                {"SCEN", scene_sel + 1u,   1, 8, 0, 0u},
                {"MSPD", g_eng.morph_speed,20, 900, 0, 0u},
                {"DRFT", g_mod.chaos_drift,0, 1023, 0, 0u},
            };
            draw_dock_cards("GLO 3/7 FLASH (SAVE/SEL)", c);
        } else if (sp == 3u) {
            dock_card_t c[4] = {
                {"LNK",  (int32_t)chain_sel + 1, 1, (int32_t)chain_len, 0, 0u},
                {"BNK",  chain[chain_sel].bank,  0, 3, 0, 0u},
                {"RPT",  chain[chain_sel].reps,  1, 8, 0, 0u},
                {"SONG", chain_on, 0, 1, chain_on ? "PLAY" : "STOP", chain_on},
            };
            draw_dock_cards("GLO 4/7 SONG (B1-:LEN+ B2:LEN)", c);
        } else if (sp == 4u) {
            dock_card_t c[4] = {
                {"MODE", midi_mode, 0, 1, midi_mode ? "CHAN" : "PAGE", midi_mode},
                {"BASE", (int32_t)(midi_base & 15u) + 1, 1, 13, 0, 0u},
                {"M.CH", g_set.ch, 0, 16, g_set.ch ? 0 : "OMNI", 0u},
                {"TRK",  4, 4, 4, "1-4", 0u},
            };
            draw_dock_cards("GLO 5/7 MIDI ROUTING", c);
        } else if (sp == 5u) {
            dock_card_t c[4] = {
                {"SKRW", (int32_t)(fx_route & 1u), 0, 1, (fx_route & 1u) ? "FX" : "DIR", 0u},
                {"DRUM", (int32_t)((fx_route >> 1) & 1u), 0, 1, ((fx_route >> 1) & 1u) ? "FX" : "DIR", 0u},
                {"SYNT", (int32_t)((fx_route >> 2) & 1u), 0, 1, ((fx_route >> 2) & 1u) ? "FX" : "DIR", 0u},
                {"ALL",  (fx_route == 7u) ? 1 : 0, 0, 1, (fx_route == 7u) ? "FX" : "DIR", 1u},
            };
            draw_dock_cards("GLO 6/7 FX ROUTE (DIR=no rack)", c);
        } else {
            const uint16_t *lv = send_sel_bus ? send_rev_lvl : send_del_lvl;
            dock_card_t c[4] = {
                {"SKRW", lv[0], 0, 1023, 0, 0u},
                {"DRUM", lv[1], 0, 1023, 0, 0u},
                {"SYNT", lv[2], 0, 1023, 0, 0u},
                {"BUS",  send_sel_bus, 0, 1, send_sel_bus ? "REV" : "DLY", 1u},
            };
            draw_dock_cards(send_sel_bus ? "GLO 7/7 SENDS: REVERB" : "GLO 7/7 SENDS: DELAY", c);
        }
    }
}

/* GLO 4/7 SONG: the chain as 16 boxes (bank letter + repeats). Cursor = white, playing link = accent. */
static void draw_song_stage(void)
{
    uint32_t i;
    char t[8], *p;
    cv_begin(240u, 104u, SK_BG);
    cv_text_over(6, 2, &FONT_S, "SONG: K1 LINK K2 BANK K3 REPS K4 PLAY", SK_DIM);
    for (i = 0u; i < 16u; i++) {
        int32_t x = 6 + (int32_t)(i % 8u) * 29;
        int32_t y = 22 + (int32_t)(i / 8u) * 42;
        uint8_t used = (uint8_t)(i < chain_len);
        uint8_t sel  = (uint8_t)(i == chain_sel);
        uint8_t pos  = (uint8_t)(chain_on && i == chain_pos);
        uint16_t fill = sel ? C_WHITE : (pos ? SK_ACC : SK_CARD);
        cv_pill(x, y, 26, 34, fill, sel ? C_WHITE : SK_BDR);
        t[0] = used ? (char)('A' + (chain[i].bank & 3u)) : '-';
        t[1] = 0;
        cv_text_cx(x + 13, y + 3, &FONT_S, t, (sel || pos) ? SK_BG : (used ? SK_TXT : SK_DIM));
        p = put_str(t, "x");
        p = put_u32(p, used ? chain[i].reps : 1u);
        cv_text_cx(x + 13, y + 18, &FONT_S, t, (sel || pos) ? SK_BG : (used ? SK_DIM : SK_BDR));
    }
    cv_blit(0u, 32u);
}

static uint8_t stage_is_static(void)
{
    return (uint8_t)(!viz_fullscreen && ((page == PAGE_EDIT && sub[PAGE_EDIT] == 0u) || page == PAGE_SEQ));
}

static void draw_active_stage(void)
{
    if (viz_fullscreen) draw_visualizer_fullscreen();
    else if (page == PAGE_EDIT) draw_edit_stage();
    else if (page == PAGE_SEQ) draw_seq_stage();
    else if (page == PAGE_HOME && sub[PAGE_HOME] == 1u) draw_mixer_stage();
    else if (page == PAGE_ARP && sub[PAGE_ARP] >= 1u) draw_drum_stage();
    else if (page == PAGE_ENV && sub[PAGE_ENV] >= 2u) draw_synth_stage(sub[PAGE_ENV] >= 4u);
    else if (page == PAGE_GLO && sub[PAGE_GLO] == 3u) draw_song_stage();
    else draw_visualizer_stage();
}

static char name_char_step(char c, int32_t d)
{
    static const char ALPH[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ";
    int32_t n = (int32_t)(sizeof(ALPH) - 1u), idx = n - 1, i;
    for (i = 0; i < n; i++) if (ALPH[i] == c) { idx = i; break; }
    idx = (idx + d) % n;
    if (idx < 0) idx += n;
    return ALPH[idx];
}

/* Leaving the SAVE Manager drops every gesture that was in flight: an armed delete/load/new must
 * never survive into the next time a screen is opened, and the inline rename is cancelled
 * (edit_name is only a scratch buffer; the slot keeps whatever was last written). */
static void save_mgr_exit(void)
{
    save_mgr_open = 0u;
    save_del_arm = 0u;
    save_rename = 0u;
    arm_load = 0u;
    arm_new = 0u;
}

/* true while a two-step confirmation stamp is still inside its 2 s window (same rule as confirm_two_step) */
static uint8_t save_armed(uint32_t stamp)
{
    return (uint8_t)(stamp && (fm1_ms - stamp) < 2000u);
}

static void draw_save_screen(void)
{
    char b[32], *p;
    uint32_t i;
    uint8_t ban = (uint8_t)(banner_ms && (fm1_ms - banner_ms) < 1300u);

    /* Header: title, the project that W2 would save, and the selected slot number. */
    cv_begin(240u, 32u, SK_HDR);
    cv_pill(4, 4, 72, 20, SK_CYA, SK_CYA);
    cv_text_cx(40, 5, &FONT_S, "SAVE MGR", SK_BG);
    p = put_str(b, "CUR:"); put_str(p, cur_proj_name);
    cv_text_over(84, 6, &FONT_S, b, SK_TXT);
    p = put_str(b, "S"); put_u32(p, (uint32_t)save_sel_slot + 1u);
    cv_text_over(218, 6, &FONT_S, b, SK_AMB);
    cv_rect(0, 31, 240, 1, SK_BDR);
    cv_blit(0u, 0u);

    /* The 8 slots. While renaming, the selected row becomes the inline 8-character field with the
     * cursor cell reversed: K2 moves it, K1 changes the letter, W4/W5 write the name to the slot. */
    cv_begin(240u, 104u, SK_BG);
    for (i = 0u; i < 8u; i++) {
        int32_t x = ((i & 1u) ? 122 : 6);
        int32_t y = 2 + (int32_t)(i >> 1) * 25;
        uint8_t sel = (i == save_sel_slot) ? 1u : 0u;
        cv_pill(x, y, 112, 22, sel ? SK_CYA : SK_CARD, sel ? C_WHITE : (slot_used[i] ? SK_ACC : SK_BDR));
        if (sel && save_rename) {
            uint32_t c;
            for (c = 0u; c < 8u; c++) {
                char ch[2];
                int32_t cx = x + 7 + (int32_t)c * 12 + 6;
                ch[0] = edit_name[c]; ch[1] = 0;
                if (c == name_cur) cv_pill(cx - 6, y + 3, 12, 16, SK_AMB, SK_AMB);
                cv_text_cx(cx, y + 3, &FONT_S, ch, SK_BG);
            }
        } else {
            p = put_str(b, "0"); p = put_u32(p, i + 1u); *p++ = ':'; put_str(p, slot_names[i]);
            cv_text_over(x + 5, y + 3, &FONT_S, b, sel ? SK_BG : (slot_used[i] ? SK_TXT : SK_DIM));
        }
    }
    cv_blit(0u, 32u);

    /* Bottom: the live banner (or the persistent state/help line) plus the two-line key map. */
    cv_begin(240u, 104u, SK_BG);
    cv_rect(0, 0, 240, 1, SK_BDR);
    if (ban) {
        cv_pill(4, 3, 232, 20, SK_AMB, SK_AMB);
        cv_text_cx(120, 5, &FONT_S, banner_txt, SK_BG);
    } else {
        char st[28];
        uint16_t col = SK_DIM;
        if (save_rename) { put_str(st, "RENAME: K2 POS  K1 CHR"); col = SK_PNK; }
        else if (save_del_arm) { put_str(st, "W5 AGAIN TO DELETE"); col = SK_RED; }
        else put_str(st, "SEL/K1: SLOT  W4: RENAME");
        cv_pill(4, 3, 232, 20, SK_PANEL, SK_BDR);
        cv_text_cx(120, 5, &FONT_S, st, col);
    }
    cv_text_cx(120, 30, &FONT_S, "W1 LOAD  W2 SAVE  W3 NEW", SK_TXT);
    cv_text_cx(120, 52, &FONT_S, "W4 RENAME  W5 DEL  W6 EXIT", SK_TXT);
    cv_text_cx(120, 78, &FONT_S, save_rename ? "W4/W5: WRITE NAME TO SLOT" : "HOME: EXIT  SLOTS 1-8 FLASH", SK_DIM);
    cv_blit(0u, 136u);
}

static void draw_screen_full(void)
{
    if (save_mgr_open) {
        draw_save_screen();
    } else if (viz_fullscreen) {
        draw_visualizer_fullscreen();
    } else {
        draw_header();
        draw_active_stage();
        draw_page_dock();
    }
}

/* ---- Main Loop & Panel Handling */
static uint32_t idle_ok;
static void app_idle(void)
{
    if (idle_ok) midi_poll(1);
}

static void handle_section_btn(uint32_t target_pg, uint32_t b_mask, uint32_t bit)
{
    if (b_mask & (1u << bit)) {
        if (viz_fullscreen) {
            viz_fullscreen = 0u;
            lcd_fill(0u, 0u, 240u, 240u, SK_BG);
            page = target_pg;
        } else if (page == target_pg) {
            sub[target_pg] = (uint8_t)((sub[target_pg] + 1u) % SUB_COUNT[target_pg]);
        } else {
            page = target_pg;
        }
        dirty_hdr = dirty_stage = dirty_dock = 1u;
    }
}

static void audition_seq_step(uint32_t trk, uint32_t abs_s)
{
    if (trk == 0u) {
        if (g_mod.steps[abs_s].active) { trig_env_req = 1u; RING_PUBLISH(); }
    } else if (trk == 1u) {
        if ((DRUM_STEP_AT(seq_drum_lane, abs_s) >> seq_drum_lane) & 1u) {
            req_drum((uint8_t)(1u << seq_drum_lane), (uint8_t)((DRUM_STEP_AT(seq_drum_lane, abs_s) & DRM_BIT_ACC) ? 1u : 0u));
        }
    } else if (trk == 2u) {
        const skr_bass_step_t *bs = &g_mod.bass_steps[abs_s];
        if (bs->flags & STEP_BASS_ACT) {
            int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st + (int32_t)bs->note;
            if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
            req_bass_aud((uint8_t)bn, (uint8_t)((bs->flags & STEP_BASS_ACC) ? 1u : 0u),
                         (uint8_t)((bs->flags & STEP_BASS_SLIDE) ? 1u : 0u));
        }
    } else {
        const skr_lead_step_t *ls = &g_mod.lead_steps[abs_s];
        if (ls->flags & STEP_LEAD_ACT) {
            int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st + (int32_t)ls->note;
            if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
            req_lead_aud((uint8_t)ln, (uint8_t)((ls->flags & STEP_LEAD_CHORD) ? 1u : 0u));
        }
    }
}

/* Hold-SEL section help: one page of context per section, shown while SEL is held and nothing else was
 * pressed. Using a SEL combo (SEL+K1..8 scenes, HOME+SEL fullscreen) cancels it, so it never fights them. */
static void draw_section_help(void)
{
    static const char *const T[8] = {"HOME", "EDIT", "FX", "LFO", "ENV", "ARP", "SEQ", "GLO"};
    static const char *const L[8][4] = {
        {"K1-4 MACROS   SEL VIZ   HM+SEL FULLSCREEN",
         "W1-4 QUICK MUTE  W5 UNMUTE  W6 COMB FREEZE",
         "REC MOTION (HOLD WIPES)   2/5 MIXER",
         "3/5 SCENES   4/5 RANDOM   5/5 MOTION PAGE"},
        {"K1-4 BARS OF THE PATCH   SELECT BAR/CURVE",
         "W1-16 STEP CURSOR   REC RECORD",
         "2/3 TOPOLOGY (LOOP/PRE/BARE/FOLD/SHP)",
         "3/3 SHAPE PRESETS   HM+SEL FULLSCREEN"},
        {"K1-4 RACK PARAMS   SELECT PAGE 1..6",
         "FX W1-7 LIVE CORE (STUT/FREEZ/REV/TAPE)",
         "FX B6-B11 COLOURS (CRUSH/CHOP/RING/PUMP)",
         "W1 PKEY ONE-HAND MODE"},
        {"K1-4 RATE/DEPTH/DST/WAVE   B1-3 LFO 1-3",
         "REC RECORDS THE KNOB GESTURE",
         "DEPTH 0 = LFO OFF FOR THAT SLOT",
         "HM+SEL FULLSCREEN VISUALIZER"},
        {"K1-4 ADSR   REC TRIG ENV   SELECT MODE",
         "MODE: DRONE / GATE / TRIG",
         "ENV DESTINATION: FLOW OR MACRO",
         "DRONE NEVER STOPS: USE GATE LIVE"},
        {"K1-4 STYLE/ROOT/OCT/DIV   REC RANDOM",
         "MODE OFF/UP/DOWN/UPDN/RAND/CHAOS",
         "SEL CHORD/HOLD LATCH FOR THE SYNTHS",
         "W15 W16 RANDOM LINE / ALL"},
        {"W1-16 STEPS   SELECT TRACK 1..4 / EXTRA",
         "K1-4 EDIT STEP   HOLD STEP + SELECT PAGE",
         "REC LIVE REC   B1-B11 LANE / TOOL",
         "5/6 EUCLID   6/6 TOOLS AND STYLES"},
        {"1/7 TEMPO  2/7 VIZ  3/7 SLOT AND MORPH",
         "4/7 SONG CHAIN  5/7 MIDI MODE/CH/BASE",
         "6/7 FX ROUTE PER TRACK   7/7 SENDS",
         "REC TAP TEMPO ON 1/7"}
    };
    char b[44], *p;
    uint32_t pg = page & 7u, i;
    p = put_str(b, T[pg]); p = put_str(p, "  "); put_u32(p, (uint32_t)sub[pg] + 1u);
    p = put_str(p, "/"); put_u32(p, (uint32_t)SUB_COUNT[pg]);
    cv_begin(240u, 240u, SK_BG);
    cv_rect(0, 0, 240, 20, SK_PANEL);
    cv_text_cx(120, 3, &FONT_S, b, SK_CYA);
    cv_text_cx(120, 22, &FONT_S, "SECTION HELP", SK_DIM);
    for (i = 0u; i < 4u; i++)
        cv_text_over(8, 44 + (int32_t)i * 26, &FONT_S, L[pg][i], SK_TXT);
    cv_text_cx(120, 156, &FONT_S, "TURN SELECT: SUB-PAGES", SK_AMB);
    cv_text_cx(120, 178, &FONT_S, "HOLD HOME: FULL HELP", SK_AMB);
    cv_text_cx(120, 212, &FONT_S, "RELEASE SEL TO CLOSE", SK_DIM);
    cv_blit(0u, 0u);
}

/* ---- Live Performance FX one-shots (W15 random fill, W16 filtered panic) ---- */
static void lfx_do_rand_fill(void)
{
    uint8_t dens = lfx_p[LFXI_RAND_FILL][0];
    uint8_t lane = lfx_p[LFXI_RAND_FILL][2];
    uint8_t old_dens = g_mod.rand_density, old_style = g_mod.rand_style;
    if (dens < 10u) dens = 10u;
    if (dens > 100u) dens = 100u;
    /* the two generator settings are borrowed for the one shot and put back: the fill reads them, but the
     * user's saved density/style are not permanently modified by a momentary key */
    g_mod.rand_density = dens;
    g_mod.rand_style = (uint8_t)(lfx_p[LFXI_RAND_FILL][1] % SKR_NUM_STYLES);
    if (lane < DRM_NUM_VOICES) UNDO_THEN(skr_mod_rand_drum_lane(&g_mod, lane, dens));
    else                       UNDO_THEN(skr_mod_gen_track(&g_mod, 1u));
    g_mod.rand_density = old_dens;
    g_mod.rand_style = old_style;
    if (lfx_p[LFXI_RAND_FILL][3]) req_drum((uint8_t)(1u << (lane < DRM_NUM_VOICES ? lane : 0u)), 0u);
    set_banner("RANDOM FILL");
    dirty_stage = dirty_dock = 1u;
}

static void lfx_do_panic(void)
{
    if (lfx_p[LFXI_PANIC][3]) {
        on_midi_panic();
    } else {
        if (lfx_p[LFXI_PANIC][0]) req_lead_rel(0xFFu);
        if (lfx_p[LFXI_PANIC][1]) req_bass_rel();
        if (lfx_p[LFXI_PANIC][2]) {
            g_mod.manual_live_fx = 0u;
            g_fx.perf_flags = 0u;
            g_fx.live_mask = 0u;
        }
    }
    set_banner("FILTERED PANIC");
    dirty_hdr = dirty_stage = dirty_dock = 1u;
}

static void app_main(void)
{
    uint32_t prev_keys = 0u, k, last_viz = 0u, last_hdr = 0u, tap_prev = 0u;
    uint32_t home_down_ms = 0u, help_active = 0u, save_combo_used = 0u, sel_combo_used = 0u;
    uint32_t sel_help_ms = 0u;
    uint8_t  sel_help_on = 0u;
    uint32_t fx_combo_used = 0u, edit_combo_used = 0u, home_combo_used = 0u, syn_held_mask = 0u;
    uint32_t prev_step_count = 0xFFFFFFFFu;
    uint8_t prev_seq_play = 0u, had_banner = 0u, prev_live = 0u;
    uint8_t prev_sub = 0u;
    uint8_t prev_kled[27];
    int32_t e;

    memset(prev_kled, 0xFFu, sizeof(prev_kled));

    apply_theme(0u);
    audio_ready = 0u;
    RING_PUBLISH();

    skr_init(&g_eng, skr_comb_pool, 0x534B5257u);
    skr_fx_init(&g_fx, skr_stut_pool, skr_del_pool, skr_rev_pool, skr_chorus_pool);
    skr_drums_init(&g_drums, 0xB00B5723u);
    skr_synth_init(&g_syn);
    skr_mod_init(&g_mod, 0x9E3779B9u);
    song_reset();

    scan_flash_slots();
    if (settings_load_n(&g_set, sizeof(g_set)) == 0 &&
        (g_set.ver == SKR_SAVE_VER || g_set.ver == SKR_SAVE_VER_V7)) {
        if (g_set.ch > 16u) g_set.ch = 0u;
        if ((int8_t)g_set.oct < -2 || (int8_t)g_set.oct > 2) g_set.oct = 0u;
        if (g_set.bpm >= 40u && g_set.bpm <= 240u) g_mod.bpm = g_set.bpm;
        g_mod.scale_id = g_set.scale_id % 7u;
        ui_theme = g_set.ui_theme % THEME_COUNT;
        apply_theme(ui_theme);
        cur_preset = g_set.preset % SKR_NUM_PRESETS;
        skr_load_preset(&g_eng, cur_preset);
        g_set.ver = SKR_SAVE_VER;   /* a v7 settings record is upgraded on the next write */
    }
    settings_shadow = g_set;   /* what the sector holds now: unchanged settings are never rewritten */
    {   /* restore the live FX parameters saved last session, but only if the record really carries any:
         * an older/shorter settings blob would otherwise zero them all and leave the effects dead. */
        uint32_t ip, nz = 0u;
        for (ip = 0u; ip < (uint32_t)sizeof(lfx_p); ip++) nz |= ((const uint8_t *)lfx_p)[ip];
        if (nz == 0u) {
            uint32_t ip2, nz2 = 0u;
            for (ip2 = 0u; ip2 < (uint32_t)sizeof(g_set.lfx_p); ip2++) nz2 |= g_set.lfx_p[0][ip2];
            if (nz2) memcpy(lfx_p, g_set.lfx_p, sizeof(lfx_p));
        }
    }
    /* Boot with clean blank piano rolls ready for user composition (load slots via SAVE menu) */
    midi_mode = g_set.midi_mode ? 1u : 0u;
    midi_base = (g_set.midi_base <= 12u) ? g_set.midi_base : 0u;
    midi_ch = midi_mode ? 0u : g_set.ch;
    clk_tempo = g_mod.bpm;

    /* Run Spectacular 3-Act T-BROTHERS x GoM Boot Intro */
    run_boot_intro();

    draw_screen_full();
    dirty_hdr = dirty_stage = dirty_dock = 0u;
    last_hdr = last_viz = fm1_ms;
    RING_PUBLISH();
    audio_ready = 1u;

    for (;;) {
        uint32_t keys, down, up, rel, b, prev_page = page;
        uint32_t fx_held, save_held, sel_held, edit_held, home_held;
        uint32_t live_mask_held = 0u;

        if (mirror_poll()) {
            lcd_fill(0u, 0u, 240u, 240u, SK_BG);
            if (help_active) draw_help_overlay();
            else             draw_screen_full();
        }
        if (backup_poll()) { platform_poll(); continue; }
        platform_poll();
        clock_poll();
        g_mod.ext_clk_active = (!clk_sync_int && clk_ext()) ? 1u : 0u;
        if (g_mod.ext_clk_active) {
            g_mod.seq_playing = (uint8_t)(clk_run ? 1u : 0u);
            g_mod.bpm = (uint16_t)(clock_bpm10() / 10u);
        }
        midi_poll(0);

        /* song chain: one switch per pattern cycle, evaluated here so the audio path stays untouched */
        if (song_advance()) dirty_hdr = dirty_stage = dirty_dock = 1u;

        /* Settings autosave (audit A-3): tempo, MIDI channel, theme and the rest must survive a power
         * cycle even if the user never saves a project. Only while nothing is playing and after the value
         * has been stable for a moment, so a knob sweep or a tap-tempo does not rewrite the sector. */
        if (!saving_mute && !g_mod.seq_playing) {
            g_set.midi_mode = midi_mode;
            g_set.midi_base = midi_base;
            if (memcmp(&g_set, &settings_shadow, sizeof(g_set)) != 0) {
                if (!set_dirty_ms) set_dirty_ms = fm1_ms ? fm1_ms : 1u;
                else if (fm1_ms - set_dirty_ms > 1200u) {
                    if (settings_save(&g_set, sizeof(g_set)) == 0) settings_shadow = g_set;
                    set_dirty_ms = 0u;
                }
            } else {
                set_dirty_ms = 0u;
            }
        }

        keys = fm1_in.notes;
        down = keys & ~prev_keys;
        up   = prev_keys & ~keys;
        prev_keys = keys;

        fx_held   = (fm1_in.buttons >> BTN_FX) & 1u;
        save_held = (fm1_in.buttons >> BTN_SAVE) & 1u;
        sel_held  = (fm1_in.buttons >> BTN_SEL) & 1u;
        edit_held = (fm1_in.buttons >> BTN_EDIT) & 1u;
        home_held = (fm1_in.buttons >> BTN_HOME) & 1u;

        b = fm1_input_edges(&rel);

        /* A momentary Live-FX exists only while its key is down on the HOME 2/4 surface: leaving the page,
         * opening a modal, entering the fullscreen or holding FX/SAVE/EDIT/HOME releases it cleanly. The
         * envelope then ramps back to the user's value in the audio ISR (no click, nothing left modified). */
        {
            uint32_t lfx_ok = (!viz_fullscreen && !fx_held && !save_mgr_open && !home_held &&
                               !save_held && !edit_held && page == PAGE_HOME &&
                               sub[PAGE_HOME] == 1u) ? 1u : 0u;
            for (k = 0u; k < LFX_COUNT; k++) {
                if (!lfx_ok || !((keys >> (uint32_t)lfx_key_of((uint8_t)k)) & 1u)) {
                    if (lfx_mom[k].on) lfx_mom[k].on = 0u;
                }
            }
            if (lfx_edit != LFX_NONE && !lfx_ok) {
                lfx_close_edit();
                dirty_dock = 1u;   /* the page dock comes back */
            }
        }

        /* PANIC: PLAY + REC at once. Until now the only all-notes-off needed a MIDI cable, so a stuck
         * note (or a scene with comb freeze) had no keyboard escape. */
        if (((fm1_in.buttons >> BTN_PLAY) & 1u) && ((fm1_in.buttons >> BTN_REC) & 1u)) {
            b &= ~((1u << BTN_PLAY) | (1u << BTN_REC));
            on_midi_panic();
            g_mod.seq_playing = 0u;
            clock_stop();
            set_banner("PANIC: ALL NOTES OFF");
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }

        /* Hold-HOME Help (>350ms), Tap HOME, or Global HOME + White Keys (Quick-Mute & Fullscreen!) */
        if (b & (1u << BTN_HOME)) {
            home_down_ms = fm1_ms;
            help_active = 0u;
            home_combo_used = 0u;
        }
        if (b & (1u << BTN_SEL)) {
            sel_help_ms = fm1_ms;
            sel_combo_used = 0u;   /* a fresh hold: a combo from the previous one must not block help */
            sel_help_on = 0u;
            /* SEL alone closes the latched Live-FX parameter page (with an effect key down it opens it) */
            if (lfx_edit != LFX_NONE && !lfx_key_down(keys)) lfx_close_edit();
        }
        /* HOME + OCT+ = undo the last destructive tool (clear / style / randomize). The snapshot is taken
         * right before the tool runs, so this never restores a state the user did not have. */
        if (home_held && (b & (1u << BTN_OCT_UP))) {
            b &= ~(1u << BTN_OCT_UP);
            home_combo_used = 1u;
            set_banner(undo_restore() ? "UNDO: PATTERN BACK" : "NOTHING TO UNDO");
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        if (home_held && (b & (1u << BTN_SEL))) {
            home_combo_used = 1u;
            sel_combo_used = 1u;
            help_active = 0u;
            viz_fullscreen ^= 1u;
            viz_hud_ms = fm1_ms;
            lcd_fill(0u, 0u, 240u, 240u, SK_BG);
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        if (home_held && down && !help_active) {
            for (k = 0u; k < 27u; k++) {
                if ((down >> k) & 1u) {
                    int32_t wi = key_to_white(k), bi = key_to_black(k);
                    if (wi >= 0 && wi < 4) {
                        uint8_t bit = (uint8_t)(1u << (uint32_t)wi);
                        char msg[24], *p;
                        g_mod.track_mute_mask ^= bit;
                        if (!(g_mod.track_mute_mask & bit)) solo_track_mask &= (uint8_t)~bit;
                        p = put_str(msg, TRK_NAME[wi]);
                        put_str(p, ((g_mod.track_mute_mask >> wi) & 1u) ? " MUTED" : " ON");
                        set_banner(msg);
                        home_combo_used = 1u;
                    } else if (wi == 4) {
                        g_mod.track_mute_mask = 0u; solo_track_mask = 0u;
                        set_banner("ALL TRACKS ON");
                        home_combo_used = 1u;
                    } else if (wi == 5) {
                        g_eng.comb_freeze ^= 1u;
                        set_banner(g_eng.comb_freeze ? "COMB FREEZE ON" : "COMB FREEZE OFF");
                        home_combo_used = 1u;
                    } else if (wi == 6) {
                        viz_fullscreen ^= 1u;
                        viz_hud_ms = fm1_ms;
                        lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                        home_combo_used = 1u;
                    } else if (bi == 9) {
                        uint32_t c_trk = (page == PAGE_SEQ && sub[PAGE_SEQ] < 4u) ? (sub[PAGE_SEQ] & 3u) : seq_last_trk;
                        UNDO_THEN(skr_mod_clear_track(&g_mod, c_trk));
                        set_banner("TRACK CLEARED");
                        home_combo_used = 1u;
                    } else if (bi == 10) {
                        UNDO_THEN(skr_mod_clear_all(&g_mod));
                        set_banner("ALL PATTERNS CLEARED");
                        home_combo_used = 1u;
                    }
                    dirty_hdr = dirty_stage = dirty_dock = 1u;
                }
            }
        }
        /* Hold-HOME help is suppressed while the SAVE Manager is up: HOME is its exit key, and opening
         * the overlay on a long press would leave the manager open behind it. */
        if (home_held && !help_active && !home_combo_used && !save_mgr_open &&
            (fm1_ms - home_down_ms > 350u)) {
            help_active = 1u;
            draw_help_overlay();
        }
        /* Hold SEL with no combo: section help. Any SEL combination sets sel_combo_used and cancels it. */
        if (((fm1_in.buttons >> BTN_SEL) & 1u) && !sel_help_on && !sel_combo_used && !help_active &&
            !save_mgr_open && !viz_fullscreen && (fm1_ms - sel_help_ms > 500u)) {
            sel_help_on = 1u;
            draw_section_help();
        }
        /* a long REC hold on the macro page wipes the recorded motion (a tap only arms it) */
        if (((rel >> BTN_REC) & 1u) && page == PAGE_HOME && sub[PAGE_HOME] == 0u &&
            motion_tap_ms && (fm1_ms - motion_tap_ms) > 800u) {
            memset(motion, 0, sizeof(motion));
            motion_on = 0u; motion_rec = 0u;
            set_banner("MOTION CLEARED");
            dirty_hdr = dirty_dock = 1u;
        }
        if (((rel >> BTN_SEL) & 1u) && sel_help_on) {
            sel_help_on = 0u;
            lcd_fill(0u, 0u, 240u, 240u, SK_BG);
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        if ((rel >> BTN_HOME) & 1u) {
            if (help_active) {
                help_active = 0u;
                lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if (save_mgr_open) {
                /* HOME closes the SAVE Manager. A rename in progress is dropped (it is only a scratch
                 * buffer); nothing is written unless W4/W5 was used on the list. */
                save_mgr_exit();
                lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if (!home_combo_used) {
                if (viz_fullscreen) {
                    viz_fullscreen = 0u;
                    lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                    page = PAGE_HOME;
                } else if (page == PAGE_HOME) {
                    sub[PAGE_HOME] = (uint8_t)((sub[PAGE_HOME] + 1u) % SUB_COUNT[PAGE_HOME]);
                } else {
                    page = PAGE_HOME;
                }
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            }
        }

        if (b & (1u << BTN_SAVE)) save_combo_used = 0u;

        /* ---- SAVE Project Manager: ONE screen, no modal editor. Every action is a WHITE KEY press
         * (down), because those always reach this loop; the SAVE/SEL button edges do not. SAVE opens the
         * screen; W6 and HOME (release) close it. ---- */
        if (save_mgr_open && !help_active && !home_held) {
            uint8_t kled[27];
            memset(kled, 0, sizeof(kled));
            if ((b & (1u << BTN_PLAY))) {
                if (g_mod.seq_playing) { g_mod.seq_playing = 0u; clock_stop(); }
                else { skr_mod_start_seq(&g_mod); clock_start(); }
            }

            /* Timed states: the banner and the 2 s delete arm must expire on their own, with a repaint. */
            {
                uint8_t ban = (uint8_t)(banner_ms && (fm1_ms - banner_ms) < 1300u);
                if (ban != save_ban_on) { save_ban_on = ban; dirty_dock = 1u; }
                if (save_del_arm && !save_armed(save_del_ms)) {
                    save_del_arm = 0u;
                    dirty_stage = dirty_dock = 1u;
                }
            }

            /* Two knobs only: SEL/K1 selects the slot on the list (or changes the letter while renaming)
             * and K2 moves the character position while renaming. K3/K4 are drained and stay free. */
            {
                int32_t k1 = fm1_enc_take(ENC_SELECT) + fm1_enc_take(ENC_KNOB1);
                int32_t k2 = fm1_enc_take(ENC_KNOB2);
                (void)fm1_enc_take(ENC_KNOB3);
                (void)fm1_enc_take(ENC_KNOB4);
                if (save_rename) {
                    if (k1) { edit_name[name_cur] = name_char_step(edit_name[name_cur], k1); dirty_stage = 1u; }
                    if (k2) {
                        name_cur = (uint8_t)(((int32_t)name_cur + (k2 > 0 ? 1 : -1)) & 7);
                        dirty_stage = 1u;
                    }
                } else if (k1) {
                    save_sel_slot = (uint8_t)(((int32_t)save_sel_slot + k1) & 7);
                    save_del_arm = 0u;   /* the arm belongs to one slot only */
                    save_rename = 0u;
                    dirty_stage = dirty_dock = 1u;
                }
            }

            if (save_rename) {
                /* Inline name edit: W4 (or W5) writes the name into the slot NOW, so it cannot be lost. */
                if (((down >> WHITE_KEYS[3]) & 1u) || ((down >> WHITE_KEYS[4]) & 1u)) {
                    char msg[24], *mp;
                    uint8_t ok;
                    sanitize_name(cur_proj_name, edit_name);
                    ok = safe_save_user(save_sel_slot);
                    save_rename = 0u;
                    mp = put_str(msg, ok ? "SAVED " : "SAVE FAILED ");
                    put_str(mp, cur_proj_name);
                    set_banner(msg);
                    dirty_hdr = dirty_stage = dirty_dock = 1u;
                } else if ((down >> WHITE_KEYS[5]) & 1u) {
                    save_mgr_exit();
                    lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                    dirty_hdr = dirty_stage = dirty_dock = 1u;
                }
            } else if ((down >> WHITE_KEYS[0]) & 1u) {
                if (!confirm_two_step(&arm_load)) {
                    set_banner("LOAD? AGAIN");
                } else if (safe_load_user(save_sel_slot)) {
                    set_banner("PROJECT LOADED");
                } else {
                    set_banner("SLOT IS EMPTY");
                }
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if ((down >> WHITE_KEYS[1]) & 1u) {
                char msg[24], *mp;
                uint8_t ok = safe_save_user(save_sel_slot);
                mp = put_str(msg, ok ? "SAVED " : "SAVE FAILED ");
                if (ok) put_str(mp, cur_proj_name);
                set_banner(msg);
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if ((down >> WHITE_KEYS[2]) & 1u) {
                if (!confirm_two_step(&arm_new)) {
                    set_banner("NEW? AGAIN");
                } else {
                    init_new_project();
                    set_banner("NEW BLANK PROJECT");
                }
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if ((down >> WHITE_KEYS[3]) & 1u) {
                sanitize_name(edit_name, slot_used[save_sel_slot] ? slot_names[save_sel_slot] : cur_proj_name);
                name_cur = 0u;
                save_rename = 1u;
                save_del_arm = 0u;
                set_banner("RENAME: K2 POS K1 CHR");
                dirty_stage = dirty_dock = 1u;
            } else if ((down >> WHITE_KEYS[4]) & 1u) {
                if (!slot_used[save_sel_slot]) {
                    save_del_arm = 0u;
                    set_banner("SLOT EMPTY");
                } else if (!save_del_arm) {
                    save_del_arm = 1u;
                    save_del_ms = fm1_ms ? fm1_ms : 1u;
                    set_banner("DEL? AGAIN");
                } else {
                    safe_delete_user(save_sel_slot);
                    save_del_arm = 0u;
                    set_banner("SLOT DELETED");
                }
                dirty_stage = dirty_dock = 1u;
            } else if ((down >> WHITE_KEYS[5]) & 1u) {
                save_mgr_exit();
                lcd_fill(0u, 0u, 240u, 240u, SK_BG);
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            }

            for (k = 0u; k < 6u; k++) kled[WHITE_KEYS[k]] = 1u;
            if (save_armed(arm_load)) kled[WHITE_KEYS[0]] = 2u;
            if (save_armed(arm_new))  kled[WHITE_KEYS[2]] = 2u;
            if (save_rename)          kled[WHITE_KEYS[3]] = 2u;
            if (save_del_arm)         kled[WHITE_KEYS[4]] = 2u;
            fm1_led_key(BTN_SAVE, 1u);
            fm1_led_key(BTN_HOME, 1u);
            for (k = 0u; k < 27u; k++) {
                if (kled[k] != prev_kled[k]) {
                    set_key_led(KEY_LED(k), kled[k]);
                    prev_kled[k] = kled[k];
                }
            }
            if (save_mgr_open) {
                if (dirty_hdr || dirty_stage || dirty_dock) {
                    draw_save_screen();
                    dirty_hdr = dirty_stage = dirty_dock = 0u;
                }
            } else {
                draw_screen_full();
                dirty_hdr = dirty_stage = dirty_dock = 0u;
            }
            continue;
        }
        if (b & (1u << BTN_SEL)) {
            if (seq_hold_edit && page == PAGE_SEQ && sub[PAGE_SEQ] < 4u) {
                /* switch P-lock page without letting go of the step (audit: SELECT on release was unreliable) */
                p_lock_tab ^= 1u;
                set_banner(p_lock_tab ? "P-LOCK: PAGE 2" : "P-LOCK: PAGE 1");
                dirty_hdr = dirty_dock = 1u;
                sel_combo_used = 1u;          /* the release must not run the old page action */
            } else {
                sel_combo_used = 0u;
            }
        }
        if (b & (1u << BTN_FX))   fx_combo_used = 0u;
        if (b & (1u << BTN_EDIT)) edit_combo_used = 0u;
        g_mod.arp_target = (page == PAGE_ENV && (sub[PAGE_ENV] == 2u || sub[PAGE_ENV] == 3u)) ? 1u
                         : ((page == PAGE_ENV && sub[PAGE_ENV] >= 4u) ? 2u : 0u);
        syn_held_mask &= keys;

        /* Momentary Black-Key FX (auto-cleared cleanly when keys released or changing mode/combo) */
        if (!viz_fullscreen && !fx_held && !save_held && !sel_held && !edit_held && !home_held &&
            ((page == PAGE_ARP && sub[PAGE_ARP] >= 1u) || (page == PAGE_SEQ && sub[PAGE_SEQ] == 1u))) {
            uint8_t dfx = 0u;
            for (k = 0u; k < 5u; k++) if ((keys >> BLACK_KEYS[6u + k]) & 1u) dfx |= (uint8_t)(1u << k);
            if (dfx != g_drums.live_fx_mask) { g_drums.live_fx_mask = dfx; dirty_stage = 1u; }
            g_drums.ratchet_lane = seq_drum_lane;
        } else if (g_drums.live_fx_mask != 0u) {
            g_drums.live_fx_mask = 0u; dirty_stage = 1u;
        }

        if (!viz_fullscreen && !fx_held && !save_held && !sel_held && !edit_held && !home_held &&
            ((page == PAGE_ENV && sub[PAGE_ENV] >= 2u) ||
             (page == PAGE_SEQ && (sub[PAGE_SEQ] == 0u || sub[PAGE_SEQ] == 2u || sub[PAGE_SEQ] == 3u)))) {
            uint8_t sfx = 0u;
            for (k = 0u; k < 5u; k++) if ((keys >> BLACK_KEYS[6u + k]) & 1u) sfx |= (uint8_t)(1u << k);
            if (sfx != g_syn.live_fx_mask) { g_syn.live_fx_mask = sfx; dirty_stage = 1u; }
        } else if (g_syn.live_fx_mask != 0u) {
            g_syn.live_fx_mask = 0u; dirty_stage = 1u;
        }

        /* Live Performance FX (FX + Keys 1..12 OR One-hand PKEY on HOME!=MIX, FX, LFO, GLO) */
        {
            uint8_t pkey_ok = (uint8_t)(perf_keys_mode &&
                ((page == PAGE_HOME && sub[PAGE_HOME] != 1u) || page == PAGE_FX || page == PAGE_LFO || page == PAGE_GLO));
            live_mask_held = fx_held || (pkey_ok && !save_held && !sel_held && !edit_held && !home_held);
            if (fx_held && (keys & 0x0FFFu)) fx_combo_used = 1u;
            if (fx_held || (live_mask_held && (keys & 0x0FFFu))) {
                uint8_t new_live = FX_LIVE_OFF, new_surge = 0u, new_perf = 0u;
                uint32_t new_mask = 0u;
                /* core keys 1..7 (stutter 1/4..1/32, freeze, reverse, tape stop) */
                if ((keys >> 0u) & 1u) new_mask |= LFX_STUT4;
                if ((keys >> 1u) & 1u) new_mask |= LFX_STUT8;
                if ((keys >> 2u) & 1u) new_mask |= LFX_STUT16;
                if ((keys >> 3u) & 1u) new_mask |= LFX_STUT32;
                if ((keys >> 4u) & 1u) new_mask |= LFX_FREEZE;
                if ((keys >> 5u) & 1u) new_mask |= LFX_REVERSE;
                if ((keys >> 6u) & 1u) new_mask |= LFX_TAPE;
                /* colour keys: the six black keys B6..B11 and two free whites, so a core and a colour can be
                 * held together (STUT32 + CRUSH is the combination this mask exists for) */
                if (fx_held) {
                    if ((keys >> BLACK_KEYS[5]) & 1u)  new_mask |= LFX_CRUSH;   /* B6 */
                    if ((keys >> BLACK_KEYS[6]) & 1u)  new_mask |= LFX_CHOP;    /* B7 */
                    if ((keys >> BLACK_KEYS[7]) & 1u)  new_mask |= LFX_RING;    /* B8 */
                    if ((keys >> BLACK_KEYS[8]) & 1u)  new_mask |= LFX_LPF;     /* B9 */
                    if ((keys >> BLACK_KEYS[9]) & 1u)  new_mask |= LFX_HPF;     /* B10 */
                    if ((keys >> BLACK_KEYS[10]) & 1u) new_mask |= LFX_PUMP;    /* B11 */
                }
                new_live = skr_fx_live_core(new_mask);
                if ((keys >> 7u) & 1u)  new_surge = 1u;
                if ((keys >> 8u) & 1u)  new_perf |= PERF_LP_DIVE;
                if ((keys >> 9u) & 1u)  new_perf |= PERF_HP_DROP;
                if ((keys >> 10u) & 1u) new_perf |= PERF_CRUSH_BLAST;
                if ((keys >> 11u) & 1u) new_perf |= PERF_ECHO_THROW;
                g_mod.manual_live_fx = new_live;
                g_fx.live_mask = new_mask;
                g_mod.flow_surge = new_surge;
                g_fx.perf_flags = new_perf;
                viz_hud_ms = fm1_ms;
            } else if (pkey_ok && up && !fx_held) {
                g_mod.manual_live_fx = FX_LIVE_OFF;
                g_fx.live_mask = 0u;
                g_mod.flow_surge = 0u;
                g_fx.perf_flags = 0u;
            }
        }

        if ((rel >> BTN_FX) & 1u) {
            g_mod.manual_live_fx = FX_LIVE_OFF;
            g_fx.live_mask = 0u;
            g_mod.flow_surge = 0u;
            g_fx.perf_flags = 0u;
            if (!fx_combo_used) handle_section_btn(PAGE_FX, (1u << BTN_FX), BTN_FX);
            dirty_hdr = dirty_dock = 1u;
        }
        if (((rel >> BTN_EDIT) & 1u) && !edit_combo_used) {
            handle_section_btn(PAGE_EDIT, (1u << BTN_EDIT), BTN_EDIT);
        }

        /* Combos & Context White/Black Key Handling */
        if (home_held) {
            /* Consumed by Global Quick-Mute / Fullscreen above */
        } else if (save_held && down) {
            for (k = 0u; k < 8u; k++) {
                if ((down >> k) & 1u) {
                    char msg[24], *p = put_str(msg, "SAVED SCENE ");
                    capture_scene(&ram_scenes[k]);
                    scene_sel = (uint8_t)k;
                    put_u32(p, k + 1u);
                    set_banner(msg);
                    save_combo_used = 1u;
                }
            }
        } else if (sel_held && down && !((down & 0xFFu) == 0u && lfx_key_down(down))) {
            /* SEL + W1-4/B1-3 recalls a scene. SEL + a Live-FX key (B5..B11, W8..W16) is the parameter
             * page of that effect, so those edges must fall through to the HOME 2/4 handler below. */
            for (k = 0u; k < 8u; k++) {
                if ((down >> k) & 1u && ram_scenes[k].valid) {
                    char msg[24], *p = put_str(msg, "SCENE ");
                    apply_scene(&ram_scenes[k]);
                    scene_sel = (uint8_t)k;
                    put_u32(p, k + 1u);
                    set_banner(msg);
                    sel_combo_used = 1u;
                }
            }
        } else if (edit_held && down) {
            edit_combo_used = 1u;
            for (k = 0u; k < 4u; k++) {
                if ((down >> k) & 1u) {
                    g_eng.voice_mute_mask ^= (uint8_t)(1u << k);
                    set_banner("VOICE MUTE TOGGLED");
                    dirty_hdr = dirty_dock = 1u;
                    if (page == PAGE_EDIT) dirty_stage = 1u;
                }
            }
        } else if (!viz_fullscreen && page == PAGE_HOME && sub[PAGE_HOME] == 1u && !fx_held && (down || up)) {
            /* HOME 2/4 Mixer: W1-4 Mute, B1-4 Solo, W5 All On, W6 Fill Hold, W7 Freeze.
             * Fullscreen lives on HOME+SEL (and GLO 2/7): W8 is free for live parameters. */
            if (down) {
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        int32_t wi = key_to_white(k), bi = key_to_black(k);
                        if (wi >= 0 && wi < 4) {
                            uint8_t bit = (uint8_t)(1u << (uint32_t)wi);
                            g_mod.track_mute_mask ^= bit;
                            if (!(g_mod.track_mute_mask & bit)) solo_track_mask &= (uint8_t)~bit;
                            dirty_hdr = dirty_stage = dirty_dock = 1u;
                        } else if (bi >= 0 && bi < 4) {
                            uint8_t bit = (uint8_t)(1u << (uint32_t)bi);
                            if (solo_track_mask == bit) { solo_track_mask = 0u; g_mod.track_mute_mask = 0u; }
                            else { solo_track_mask = bit; g_mod.track_mute_mask = (uint8_t)(0x0Fu & ~bit); }
                            dirty_hdr = dirty_stage = dirty_dock = 1u;
                        } else if (wi == 4) {
                            g_mod.track_mute_mask = 0u; solo_track_mask = 0u;
                            set_banner("ALL TRACKS ON");
                            dirty_hdr = dirty_stage = dirty_dock = 1u;
                        } else if (wi == 6) {
                            g_eng.comb_freeze ^= 1u;
                            set_banner(g_eng.comb_freeze ? "COMB FREEZE ON" : "COMB FREEZE OFF");
                            dirty_stage = dirty_dock = 1u;
                        }
                    }
                }
            }
            /* Momentary Live-FX keys of this page: B5..B11 and W8..W16 (the mixer keys keep W1-7/B1-4).
             * SEL + one of them opens that effect's four-parameter page; W15/W16 are one-shots. */
            for (k = 0u; k < LFX_COUNT; k++) {
                if (!((down >> (uint32_t)lfx_key_of((uint8_t)k)) & 1u)) continue;
                if (k == LFXI_RAND_FILL)  lfx_do_rand_fill();
                else if (k == LFXI_PANIC) lfx_do_panic();
                else                     lfx_mom[k].on = 1u;
                set_banner(LFX_NAME[k]);   /* immediate feedback: the name of what you just pressed */
                dirty_hdr = 1u;
                if (sel_held) {
                    if (lfx_edit == (uint8_t)k) {
                        lfx_close_edit();      /* same key again: close the latched page */
                    } else {
                        lfx_edit = (uint8_t)k;
                        sel_combo_used = 1u;
                        sel_help_on = 0u;
                        dirty_hdr = dirty_stage = dirty_dock = 1u;
                    }
                } else {
                    dirty_dock = 1u;
                }
            }
            if ((down >> WHITE_KEYS[5]) & 1u) { g_mod.fill_active = 1u; dirty_stage = dirty_dock = 1u; }
            if ((up >> WHITE_KEYS[5]) & 1u)   { g_mod.fill_active = 0u; dirty_stage = dirty_dock = 1u; }
        } else if (!viz_fullscreen && page == PAGE_ARP && sub[PAGE_ARP] >= 1u && !fx_held && (down || up)) {
            /* Drum Machine (FM-1 standard): B1-6=Select BD..PC, B7-11=Live FX, W1-6=Hit, W7-12=Acc, W13-16=Mut/Sol/RndLn/RndKit */
            if (down) {
                uint8_t mask = 0u, acc = 0u;
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        int32_t wi = key_to_white(k), bi = key_to_black(k);
                        if (bi >= 0 && bi < 6) {
                            seq_drum_lane = (uint8_t)bi;
                            eucl_slot = (uint8_t)bi;
                            req_drum((uint8_t)(1u << bi), 0u);
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi >= 0 && wi < 6) {
                            mask |= (uint8_t)(1u << (uint32_t)wi);
                            seq_drum_lane = (uint8_t)wi;
                            eucl_slot = (uint8_t)wi;
                        } else if (wi >= 6 && wi < 12) {
                            uint32_t ln = (uint32_t)(wi - 6);
                            mask |= (uint8_t)(1u << ln); acc = 1u;
                            seq_drum_lane = (uint8_t)ln;
                            eucl_slot = (uint8_t)ln;
                        } else if (wi == 12) {
                            g_drums.mute_mask ^= (uint8_t)(1u << seq_drum_lane);
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 13) {
                            if (g_drums.mute_mask == 0u) {
                                g_drums.mute_mask = (uint8_t)(0x3Fu & ~(1u << seq_drum_lane));
                                set_banner("DRUM LANE SOLO");
                            } else {
                                g_drums.mute_mask = 0u;
                                set_banner("ALL DRUMS ON");
                            }
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 14) {
                            char msg[24], *mp = put_str(msg, "RND SND ");
                            skr_drums_rand_voice(&g_drums, seq_drum_lane);
                            req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                            put_str(mp, LANE_NAME[seq_drum_lane % 6u]);
                            set_banner(msg);
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 15) {
                            skr_drums_rand_kit(&g_drums);
                            req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                            set_banner("RANDOM KIT SOUND!");
                            dirty_stage = dirty_dock = 1u;
                        }
                    }
                }
                if (mask) {
                    req_drum(mask, acc);
                    if (g_mod.live_rec && g_mod.seq_playing) {
                        uint8_t lbit;
                        for (lbit = 0u; lbit < DRM_NUM_VOICES; lbit++) {
                            if ((mask >> lbit) & 1u) {
                                g_mod.drum_steps[g_mod.drm_step[lbit] & 63u] |= (uint8_t)((1u << lbit) | (acc ? DRM_BIT_ACC : 0u));
                            }
                        }
                    }
                    dirty_stage = dirty_dock = 1u;
                }
            }
        } else if (!viz_fullscreen && page == PAGE_ENV && sub[PAGE_ENV] >= 2u && !fx_held && (down || up)) {
            /* Companion Synths (ENV 3..4 = Bass, ENV 5..6 = 3-Voice Poly Lead):
             *   Bass: B1-6=Wave (0..5), SEL=Rand Sound, B7-11=Live FX, W1-16=Gate/Slide Play
             *   Lead: B1-6=Wave (0..5), SEL=Rand Sound, B7-11=Live FX, W1-16=Poly Play */
            uint8_t is_lead = (sub[PAGE_ENV] >= 4u) ? 1u : 0u;
            if (down) {
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        int32_t wi = key_to_white(k), bi = key_to_black(k);
                        if (bi >= 0 && bi < 6) {
                            if (!is_lead) {
                                int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st;
                                if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                                g_syn.bass_wave = (uint8_t)(bi % SYN_NUM_BWAVES);
                                /* silent preset change */
                            } else {
                                int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st;
                                if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                                g_syn.lead_wave = (uint8_t)(bi % SYN_NUM_LWAVES);
                                /* silent preset change */
                            }
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi >= 0) {
                            int8_t q = scale_degree_semitone(wi - 7, g_mod.scale_id);
                            uint8_t had_prev = (syn_held_mask != 0u) ? 1u : 0u;
                            syn_held_mask |= (1u << k);
                            if (g_mod.arp.mode != ARP_OFF) {
                                panel_held_mask |= (1u << k);
                                sync_held_mask();
                            } else if (!is_lead) {
                                int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st + (int32_t)q;
                                if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                                req_bass((uint8_t)bn, syn_acc_lock, had_prev);
                                if (g_mod.live_rec && g_mod.seq_playing) {
                                    uint8_t bs_idx = g_mod.trk_step[2] & 63u;
                                    g_mod.bass_steps[bs_idx].note = q;
                                    g_mod.bass_steps[bs_idx].flags = (uint8_t)(STEP_BASS_ACT | (syn_acc_lock ? STEP_BASS_ACC : 0u) | (had_prev ? STEP_BASS_SLIDE : 0u));
                                }
                            } else {
                                int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st + (int32_t)q;
                                if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                                lead_key_note[k] = (uint8_t)ln;
                                req_lead((uint8_t)ln, syn_acc_lock);
                                /* if the lead is silent because it is muted or its level is zero, say so:
                                 * "it does not sound" was reaching us as a mystery instead of a message */
                                if (g_mod.track_mute_mask & 8u) set_banner("LEAD MUTED (HOME 2/4)");
                                else if (g_syn.lead_lvl == 0u)  set_banner("LEAD LEVEL 0 (ARP 5/5)");
                                if (g_mod.live_rec && g_mod.seq_playing) {
                                    uint8_t ls_idx = g_mod.trk_step[3] & 63u;
                                    g_mod.lead_steps[ls_idx].note = q;
                                    g_mod.lead_steps[ls_idx].flags = (uint8_t)(STEP_LEAD_ACT | (syn_acc_lock ? STEP_LEAD_CHORD : 0u));
                                }
                            }
                            dirty_stage = 1u;
                        }
                    }
                }
            }
            if (up) {
                if (g_mod.arp.mode != ARP_OFF) {
                    for (k = 0u; k < 27u; k++) if ((up >> k) & 1u) panel_held_mask &= ~(1u << k);
                    sync_held_mask();
                } else if (!is_lead) {
                    if (syn_held_mask == 0u && !chord_latch) {
                        req_bass_rel();
                        dirty_stage = 1u;
                    }
                } else {
                    for (k = 0u; k < 27u; k++) {
                        if (((up >> k) & 1u) && lead_key_note[k]) {
                            if (chord_latch) {
                                syn_latch_mask |= (uint8_t)(1u << k);   /* HOLD: the note stays sounding */
                            } else {
                                req_lead_rel(syn_acc_lock ? 0xFFu : lead_key_note[k]);
                                lead_key_note[k] = 0u;
                            }
                            dirty_stage = 1u;
                        }
                    }
                }
            }
        } else if (!viz_fullscreen && page == PAGE_SEQ && !fx_held) {
            if (sub[PAGE_SEQ] < 4u) {
                uint32_t trk = sub[PAGE_SEQ] & 3u;
                uint32_t bank_ofs = seq_bank * 16u;
                seq_last_trk = (uint8_t)trk;
                if (seq_hold_wi >= 0) {
                    if (!((keys >> WHITE_KEYS[(uint32_t)seq_hold_wi]) & 1u)) {
                        uint32_t h_abs = bank_ofs + (uint32_t)seq_hold_wi;
                        if (!seq_hold_edit && seq_hold_was_act) {
                            if (trk == 0u)      g_mod.steps[h_abs].active = 0u;
                            else if (trk == 1u) DRUM_STEP_AT(seq_drum_lane, h_abs) &= (uint8_t)~(1u << seq_drum_lane);
                            else if (trk == 2u) g_mod.bass_steps[h_abs].flags &= (uint8_t)~STEP_BASS_ACT;
                            else                g_mod.lead_steps[h_abs].flags &= (uint8_t)~STEP_LEAD_ACT;
                        }
                        seq_hold_wi = -1;
                        seq_hold_edit = 0u;
                        dirty_stage = dirty_dock = 1u;
                    } else if (!seq_hold_edit && (fm1_ms - seq_hold_ms >= 220u)) {
                        seq_hold_edit = 1u;
                        p_lock_tab = 0u;      /* always start a new edit on page 1, never inherit the tab */
                        dirty_stage = dirty_dock = 1u;
                    }
                }
                if (down) {
                    for (k = 0u; k < 27u; k++) {
                        if ((down >> k) & 1u) {
                            int32_t wi = key_to_white(k), bi = key_to_black(k);
                            if (wi >= 0) {
                                uint32_t abs_s = bank_ofs + (uint32_t)wi;
                                uint8_t cur_on = 0u;
                                seq_step_ofs = (uint32_t)wi;
                                if (trk == 0u)      cur_on = g_mod.steps[abs_s].active;
                                else if (trk == 1u) cur_on = (uint8_t)((DRUM_STEP_AT(seq_drum_lane, abs_s) >> seq_drum_lane) & 1u);
                                else if (trk == 2u) cur_on = (uint8_t)((g_mod.bass_steps[abs_s].flags & STEP_BASS_ACT) ? 1u : 0u);
                                else                cur_on = (uint8_t)((g_mod.lead_steps[abs_s].flags & STEP_LEAD_ACT) ? 1u : 0u);

                                seq_hold_wi = (int8_t)wi;
                                seq_hold_ms = fm1_ms;
                                seq_hold_edit = 0u;
                                seq_hold_was_act = cur_on;
                                if (!cur_on) {
                                    if (trk == 0u)      g_mod.steps[abs_s].active = 1u;
                                    else if (trk == 1u) DRUM_STEP_AT(seq_drum_lane, abs_s) |= (uint8_t)(1u << seq_drum_lane);
                                    else if (trk == 2u) g_mod.bass_steps[abs_s].flags |= STEP_BASS_ACT;
                                    else                g_mod.lead_steps[abs_s].flags |= STEP_LEAD_ACT;
                                    audition_seq_step(trk, abs_s);
                                }
                                dirty_stage = dirty_dock = 1u;
                            } else if (trk == 1u && bi >= 0 && bi < 6) {
                                seq_drum_lane = (uint8_t)bi;
                                eucl_slot = (uint8_t)bi;
                                req_drum((uint8_t)(1u << (uint32_t)bi), 0u);
                                dirty_stage = dirty_dock = 1u;
                            } else if (trk != 1u && bi >= 0 && bi < 6) {
                                uint32_t abs_s = bank_ofs + seq_step_ofs;
                                static const int8_t PDELTA[4] = {-1, 1, -12, 12};
                                if (bi < 4) {
                                    int32_t dp = PDELTA[bi];
                                    if (trk == 0u) {
                                        int32_t nv = (int32_t)g_mod.steps[abs_s].note_offset + dp;
                                        g_mod.steps[abs_s].note_offset = (int8_t)(nv < -24 ? -24 : (nv > 24 ? 24 : nv));
                                        g_mod.steps[abs_s].active = 1u;
                                    } else if (trk == 2u) {
                                        int32_t nv = (int32_t)g_mod.bass_steps[abs_s].note + dp;
                                        g_mod.bass_steps[abs_s].note = (int8_t)(nv < -12 ? -12 : (nv > 24 ? 24 : nv));
                                        g_mod.bass_steps[abs_s].flags |= STEP_BASS_ACT;
                                    } else {
                                        int32_t nv = (int32_t)g_mod.lead_steps[abs_s].note + dp;
                                        g_mod.lead_steps[abs_s].note = (int8_t)(nv < -12 ? -12 : (nv > 24 ? 24 : nv));
                                        g_mod.lead_steps[abs_s].flags |= STEP_LEAD_ACT;
                                    }
                                    audition_seq_step(trk, abs_s);
                                } else if (bi == 4) {
                                    if (trk == 0u && seq_hold_edit) {
                                        g_mod.steps[abs_s].prob = (uint8_t)((g_mod.steps[abs_s].prob + 1u) % 17u);
                                    } else if (trk == 0u) g_mod.steps[abs_s].accent ^= 1u;
                                    else if (trk == 2u) g_mod.bass_steps[abs_s].flags ^= STEP_BASS_SLIDE;
                                    else                g_mod.lead_steps[abs_s].flags ^= STEP_LEAD_CHORD;
                                    audition_seq_step(trk, abs_s);
                                } else {
                                    if (trk == 0u)      g_mod.steps[abs_s].stutter_lock = (uint8_t)((g_mod.steps[abs_s].stutter_lock + 1u) % 5u);
                                    else if (trk == 2u) g_mod.bass_steps[abs_s].flags ^= STEP_BASS_ACC;
                                    else                g_syn.lead_wave = (uint8_t)((g_syn.lead_wave + 1u) % SYN_NUM_LWAVES);
                                    audition_seq_step(trk, abs_s);
                                }
                                dirty_stage = dirty_dock = 1u;
                            }
                        }
                    }
                }
            } else if (sub[PAGE_SEQ] == 4u && down) {
                /* SEQ 5/6 Euclid: B1-6=BD..PC, B7-9=SKRW/BASS/LEAD, B10=Rand Slot, B11=Clear Slot, W1-16=Manual Step */
                uint32_t bank_ofs = seq_bank * 16u;
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        int32_t wi = key_to_white(k), bi = key_to_black(k);
                        if (bi >= 0 && bi < (int32_t)SKR_EUCL_SLOTS) {
                            eucl_slot = (uint8_t)bi;
                            if (bi < 6) seq_drum_lane = (uint8_t)bi;
                            eucl_slot_audition(eucl_slot);
                            dirty_stage = dirty_dock = 1u;
                        } else if (bi == 9) {
                            char msg[24], *mp = put_str(msg, "RAND ");
                            if (eucl_slot < 6u) UNDO_THEN(skr_mod_rand_drum_lane(&g_mod, eucl_slot, g_mod.rand_density));
                            else UNDO_THEN(skr_mod_gen_track(&g_mod, (eucl_slot == 6u) ? 0u : ((eucl_slot == 7u) ? 2u : 3u)));
                            put_str(mp, EUCL_NAME[eucl_slot % SKR_EUCL_SLOTS]);
                            set_banner(msg);
                            dirty_stage = dirty_dock = 1u;
                        } else if (bi == 10) {
                            char msg[24], *mp = put_str(msg, "CLR ");
                            if (eucl_slot < 6u) UNDO_THEN(skr_mod_clear_drum_lane(&g_mod, eucl_slot));
                            else skr_mod_clear_track(&g_mod, (eucl_slot == 6u) ? 0u : ((eucl_slot == 7u) ? 2u : 3u));
                            g_mod.eucl[eucl_slot].enabled = 0u;
                            put_str(mp, EUCL_NAME[eucl_slot % SKR_EUCL_SLOTS]);
                            set_banner(msg);
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi >= 0) {
                            uint32_t abs_s = bank_ofs + (uint32_t)wi;
                            g_mod.eucl[eucl_slot].enabled = 0u;
                            if (eucl_slot < DRM_NUM_VOICES)      g_mod.drum_steps[abs_s] ^= (uint8_t)(1u << eucl_slot);
                            else if (eucl_slot == 6u)            g_mod.steps[abs_s].active ^= 1u;
                            else if (eucl_slot == 7u)            g_mod.bass_steps[abs_s].flags ^= STEP_BASS_ACT;
                            else                                 g_mod.lead_steps[abs_s].flags ^= STEP_LEAD_ACT;
                            if (eucl_slot_active(eucl_slot, abs_s)) eucl_slot_audition(eucl_slot);
                            dirty_stage = dirty_dock = 1u;
                        }
                    }
                }
            } else if (sub[PAGE_SEQ] >= 5u && down) {
                /* SEQ 6/6 Tools & Styles: B1-6=DR.LN, B7-11=SKRW/DRUM/BASS/LEAD/ALL, W1-8=Load Style, W9-16 Tools */
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        int32_t wi = key_to_white(k), bi = key_to_black(k);
                        if (bi >= 0 && bi < 6) {
                            seq_tool_tgt = 0u;
                            seq_drum_lane = (uint8_t)bi;
                            eucl_slot = (uint8_t)bi;
                            req_drum((uint8_t)(1u << (uint32_t)bi), 0u);
                            dirty_stage = dirty_dock = 1u;
                        } else if (bi >= 6 && bi < 11) {
                            seq_tool_tgt = (uint8_t)(1 + (bi - 6));
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi >= 0 && wi < 8) {
                            UNDO_THEN(skr_mod_load_style(&g_mod, &g_drums, (uint8_t)wi, 4u));
                            set_banner(STYLE_NAME[wi % SKR_NUM_STYLES]);
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 8) {
                            if (seq_tool_tgt == 0u) UNDO_THEN(skr_mod_rand_drum_lane(&g_mod, seq_drum_lane, g_mod.rand_density));
                            else UNDO_THEN(skr_mod_gen_track(&g_mod, (uint32_t)(seq_tool_tgt - 1u)));
                            set_banner("PATTERN RANDOMIZED");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 9) {
                            if (seq_tool_tgt == 0u) UNDO_THEN(skr_mod_clear_drum_lane(&g_mod, seq_drum_lane));
                            else UNDO_THEN(skr_mod_clear_track(&g_mod, (uint32_t)(seq_tool_tgt - 1u)));
                            set_banner("CLEARED TARGET");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 10) {
                            UNDO_THEN(skr_mod_clear_all(&g_mod));
                            set_banner("ALL PATTERNS CLEARED");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 11) {
                            uint32_t cp_t = (seq_tool_tgt == 0u) ? 1u : (uint32_t)(seq_tool_tgt - 1u);
                            UNDO_THEN(skr_mod_copy_bank(&g_mod, cp_t, seq_bank, -1));
                            set_banner("BANK COPIED A..D");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 12) {
                            g_mod.live_rec ^= 1u;
                            set_banner(g_mod.live_rec ? "LIVE OVERDUB ON" : "LIVE OVERDUB OFF");
                            dirty_hdr = dirty_stage = dirty_dock = 1u;
                        } else if (wi == 13) {
                            g_mod.bank_follow ^= 1u;
                            set_banner(g_mod.bank_follow ? "BANK FOLLOW ON" : "BANK FOLLOW OFF");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 14) {
                            skr_mod_sync_lengths(&g_mod, g_mod.pat_len);
                            set_banner("SYNCED ALL LENGTHS");
                            dirty_stage = dirty_dock = 1u;
                        } else if (wi == 15) {
                            UNDO_THEN(skr_mod_gen_track(&g_mod, 4u));
                            set_banner("FULL GROOVE RAND!");
                            dirty_stage = dirty_dock = 1u;
                        }
                    }
                }
            }
        } else if (!viz_fullscreen && page == PAGE_GLO && sub[PAGE_GLO] == 3u && !fx_held && down) {
            /* SONG: B1/B2 shorten/lengthen the chain, the 16 white keys pick a link directly */
            for (k = 0u; k < 27u; k++) {
                if ((down >> k) & 1u) {
                    int32_t wi = key_to_white(k), bi = key_to_black(k);
                    if (bi == 0) {
                        if (chain_len > 1u) { chain_len--; if (chain_sel >= chain_len) chain_sel = (uint8_t)(chain_len - 1u); }
                        set_banner("CHAIN SHORTER");
                    } else if (bi == 1) {
                        if (chain_len < 16u) chain_len++;
                        set_banner("CHAIN LONGER");
                    } else if (wi >= 0 && wi < 16 && (uint32_t)wi < chain_len) {
                        chain_sel = (uint8_t)wi;
                    }
                    dirty_stage = dirty_dock = 1u;
                }
            }
        } else if (!fx_held && !(live_mask_held && (keys & 0x0FFFu))) {
            if (down) {
                for (k = 0u; k < 27u; k++) {
                    if ((down >> k) & 1u) {
                        uint8_t mnote = (uint8_t)(53 + (int32_t)k + (int8_t)g_set.oct * 12);
                        uint32_t bit = (1u << k);
                        if (chord_latch) panel_held_mask ^= bit;
                        else             panel_held_mask |= bit;
                        if (panel_held_mask & bit) midi_send((uint8_t)(0x90u | midi_out_ch()), mnote, 100u);
                        else                       midi_send((uint8_t)(0x80u | midi_out_ch()), mnote, 0u);
                    }
                }
                sync_held_mask();
            }
            if (up && !chord_latch) {
                for (k = 0u; k < 27u; k++) {
                    if ((up >> k) & 1u) {
                        uint8_t mnote = (uint8_t)(53 + (int32_t)k + (int8_t)g_set.oct * 12);
                        panel_held_mask &= ~(1u << k);
                        midi_send((uint8_t)(0x80u | midi_out_ch()), mnote, 0u);
                    }
                }
                sync_held_mask();
            }
        }

        /* Section Buttons (EDIT & FX handled on release so hold-combos don't steal page!) */
        handle_section_btn(PAGE_LFO,  b, BTN_LFO);
        handle_section_btn(PAGE_ENV,  b, BTN_ENV);
        handle_section_btn(PAGE_ARP,  b, BTN_ARP);
        handle_section_btn(PAGE_SEQ,  b, BTN_SEQ);
        handle_section_btn(PAGE_GLO,  b, BTN_GLO);

        /* OCT- / OCT+ (Switch Banks A/B/C/D when in SEQ, else Octave Transpose) */
        if (b & (1u << BTN_OCT_DOWN)) {
            if (page == PAGE_SEQ) {
                seq_bank = (seq_bank + 3u) & 3u;
                g_mod.bank_follow = 0u;
                dirty_stage = dirty_dock = 1u;
            } else {
                int8_t o = (int8_t)g_set.oct;
                if (o > -2) { g_set.oct = (uint8_t)(o - 1); g_eng.patch.transpose_st = (int8_t)(o - 1) * 12; }
                dirty_dock = 1u;
            }
        }
        if (b & (1u << BTN_OCT_UP)) {
            if (page == PAGE_SEQ) {
                seq_bank = (seq_bank + 1u) & 3u;
                g_mod.bank_follow = 0u;
                dirty_stage = dirty_dock = 1u;
            } else {
                int8_t o = (int8_t)g_set.oct;
                if (o < 2) { g_set.oct = (uint8_t)(o + 1); g_eng.patch.transpose_st = (int8_t)(o + 1) * 12; }
                dirty_dock = 1u;
            }
        }

        if (b & (1u << BTN_PLAY)) {
            if (g_mod.seq_playing) {
                g_mod.seq_playing = 0u;
                clock_stop();
            } else {
                skr_mod_start_seq(&g_mod);
                clock_start();
            }
            dirty_hdr = dirty_stage = 1u;
        }
        if (b & (1u << BTN_REC)) {
            if (page == PAGE_GLO && sub[PAGE_GLO] == 0u) {
                uint32_t now = fm1_ms;
                if (tap_prev && (now - tap_prev > 200u) && (now - tap_prev < 1600u)) {
                    uint32_t nbpm = 60000u / (now - tap_prev);
                    g_mod.bpm = (uint16_t)(nbpm < 40u ? 40u : (nbpm > 240u ? 240u : nbpm));
                    g_set.bpm = g_mod.bpm;
                    clk_tempo = g_mod.bpm;
                }
                tap_prev = now;
                set_banner("TAP TEMPO");
            } else if (page == PAGE_GLO && sub[PAGE_GLO] == 1u) {
                run_boot_intro();
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if (page == PAGE_HOME && (sub[PAGE_HOME] == 0u || sub[PAGE_HOME] == 4u)) {
                /* macro motion: tap REC to arm/disarm the recording (hold it to wipe what was recorded) */
                motion_rec ^= 1u;
                motion_tap_ms = fm1_ms;
                if (motion_rec) {
                    if (!g_mod.seq_playing) set_banner("MOTION REC: PLAY");
                    else                    set_banner("MOTION REC ON");
                } else {
                    motion_on = 0x0Fu;   /* playback only after the gesture is captured: arming it earlier
                                          * fed the just-written zeros back into the macros */
                    set_banner("MOTION ON");
                }
                dirty_hdr = dirty_dock = 1u;
            } else if (page == PAGE_HOME && sub[PAGE_HOME] == 4u) {
                int32_t e1 = fm1_enc_take(ENC_KNOB1), e2 = fm1_enc_take(ENC_KNOB2);
                int32_t e3 = fm1_enc_take(ENC_KNOB3), e4 = fm1_enc_take(ENC_KNOB4);
                if (e1) {
                    motion_on ^= 1u;
                    set_banner(motion_on ? "MOTION ON" : "MOTION OFF");
                }
                if (e2) {
                    static const uint8_t MS[5] = {0x0Fu, 0x01u, 0x02u, 0x04u, 0x08u};
                    uint32_t i, idx = 0u;
                    for (i = 0u; i < 5u; i++) if (MS[i] == motion_lane_mask) idx = i;
                    idx = (idx + 1u) % 5u;
                    motion_lane_mask = MS[idx];
                }
                if (e3) g_eng.morph_speed = (uint16_t)enc_pct((int32_t)g_eng.morph_speed, e3);
                if (e4) {
                    morph_mode = (uint8_t)((morph_mode + 1u) % 4u);
                    g_eng.morph_active = morph_mode ? 1u : 0u;
                    set_banner(morph_mode ? "MORPH ON" : "MORPH OFF");
                }
                dirty_hdr = dirty_dock = 1u;
            } else if (page == PAGE_EDIT || (page == PAGE_HOME && sub[PAGE_HOME] == 3u)) {
                skr_randomize(&g_eng, -1);
                set_banner("RANDOMIZED ALL!");
                dirty_stage = dirty_dock = 1u;
            } else if ((page == PAGE_ARP && sub[PAGE_ARP] >= 1u) ||
                       (page == PAGE_ENV && sub[PAGE_ENV] >= 2u) ||
                       (page == PAGE_SEQ && sub[PAGE_SEQ] >= 5u)) {
                g_mod.live_rec ^= 1u;
                set_banner(g_mod.live_rec ? "LIVE OVERDUB ON" : "LIVE OVERDUB OFF");
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            } else if (page == PAGE_SEQ && sub[PAGE_SEQ] == 4u) {
                char msg[24], *mp = put_str(msg, "RAND ");
                if (eucl_slot < 6u) UNDO_THEN(skr_mod_rand_drum_lane(&g_mod, eucl_slot, g_mod.rand_density));
                else UNDO_THEN(skr_mod_gen_track(&g_mod, (eucl_slot == 6u) ? 0u : ((eucl_slot == 7u) ? 2u : 3u)));
                put_str(mp, EUCL_NAME[eucl_slot % SKR_EUCL_SLOTS]);
                set_banner(msg);
                dirty_stage = dirty_dock = 1u;
            } else if (page == PAGE_SEQ) {
                uint32_t trk = sub[PAGE_SEQ] & 3u;
                if (trk == 1u) {
                    char msg[24], *mp = put_str(msg, "RAND ");
                    UNDO_THEN(skr_mod_rand_drum_lane(&g_mod, seq_drum_lane, g_mod.rand_density));
                    put_str(mp, LANE_NAME[seq_drum_lane % 6u]);
                    set_banner(msg);
                } else {
                    UNDO_THEN(skr_mod_gen_track(&g_mod, trk));
                    set_banner("TRACK PATTERN GEN!");
                }
                dirty_stage = dirty_dock = 1u;
            } else {
                g_eng.morph_active ^= 1u;
                if (g_eng.morph_active) skr_morph_trigger(&g_eng);
                set_banner(g_eng.morph_active ? "MORPH ON" : "MORPH OFF");
            }
        }
        if ((rel >> BTN_SEL) & 1u) {
            /* the Live-FX page is latched: releasing SEL does NOT close it (see lfx_close_edit) */
        }
        if (((rel >> BTN_SEL) & 1u) && !sel_combo_used) {
            if (viz_fullscreen || (page == PAGE_HOME && sub[PAGE_HOME] != 3u)) {
                char msg[20], *mp = put_str(msg, "VIZ: ");
                g_set.viz_mode = (uint8_t)((g_set.viz_mode + 1u) % VIZ_COUNT);
                put_str(mp, VIZ_NAME[g_set.viz_mode % VIZ_COUNT]);
                set_banner(msg);
            } else if (page == PAGE_HOME && sub[PAGE_HOME] == 3u) {
                skr_randomize(&g_eng, (int)edit_fn);
                set_banner("BAR RANDOMIZED");
            } else if (page == PAGE_ARP) {
                if (sub[PAGE_ARP] == 0u) {
                    chord_latch ^= 1u;
                    if (!chord_latch) {
                        panel_held_mask = 0u;
                        sync_held_mask();
                        req_lead_rel(0xFFu);   /* HOLD off always releases every latched note */
                        req_bass_rel();
                        syn_latch_mask = 0u;
                    }
                    set_banner(chord_latch ? "CHORD/HOLD LATCH ON" : "CHORD/HOLD LATCH OFF");
                } else if (sub[PAGE_ARP] == 1u) {
                    req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                } else if (sub[PAGE_ARP] == 2u) {
                    skr_drums_rand_voice(&g_drums, seq_drum_lane);
                    req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                    set_banner("RND VOICE SOUND");
                } else if (sub[PAGE_ARP] == 4u) {
                    uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
                    g_mod.eucl[ln].enabled ^= 1u;
                    if (g_mod.eucl[ln].enabled) skr_euclid_apply(&g_mod, ln);
                    set_banner(g_mod.eucl[ln].enabled ? "EUCLID ON" : "EUCLID OFF");
                } else {
                    req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                }
            } else if (page == PAGE_EDIT) {
                skr_randomize(&g_eng, (int)edit_fn);
                set_banner("BAR RANDOMIZED");
            } else if (page == PAGE_FX) {
                sub[PAGE_FX] = (uint8_t)((sub[PAGE_FX] + 1u) % SUB_COUNT[PAGE_FX]);
            } else if (page == PAGE_LFO) {
                sub[PAGE_LFO] = (uint8_t)((sub[PAGE_LFO] + 1u) % SUB_COUNT[PAGE_LFO]);
            } else if (page == PAGE_ENV) {
                if (sub[PAGE_ENV] == 2u) {
                    int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st;
                    if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                    skr_synth_rand_bass(&g_syn);
                    set_banner("RND BASS SOUND!");
                } else if (sub[PAGE_ENV] == 3u) {
                    syn_acc_lock ^= 1u;
                    set_banner(syn_acc_lock ? "BASS ACCENT ON" : "BASS ACCENT OFF");
                } else if (sub[PAGE_ENV] == 4u) {
                    int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st;
                    if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                    skr_synth_rand_lead(&g_syn);
                    set_banner("RND LEAD SOUND!");
                } else if (sub[PAGE_ENV] >= 5u) {
                    syn_acc_lock ^= 1u;
                    set_banner(syn_acc_lock ? "LEAD CHORD ON" : "LEAD CHORD OFF");
                } else {
                    sub[PAGE_ENV] = (uint8_t)((sub[PAGE_ENV] + 1u) % SUB_COUNT[PAGE_ENV]);
                }
            } else if (page == PAGE_SEQ) {
                if (seq_hold_edit && seq_hold_wi >= 0 && sub[PAGE_SEQ] < 4u) {
                    uint32_t hs = seq_bank * 16u + (uint32_t)seq_hold_wi;
                    if (sub[PAGE_SEQ] == 1u) {
                        p_lock_tab ^= 1u;       /* drum step: SOUND page <-> SEQUENCE page */
                        set_banner(p_lock_tab ? "P-LOCK: SEQ PAGE" : "P-LOCK: SOUND PAGE");
                    } else if (sub[PAGE_SEQ] == 0u) g_mod.steps[hs].accent ^= 1u;
                    else if (sub[PAGE_SEQ] == 2u) g_mod.bass_steps[hs].prob = 0u;
                    else g_mod.lead_steps[hs].prob = 0u;
                } else if (sub[PAGE_SEQ] == 4u) {
                    g_mod.eucl[eucl_slot].enabled ^= 1u;
                    if (g_mod.eucl[eucl_slot].enabled) skr_euclid_apply(&g_mod, eucl_slot);
                    set_banner(g_mod.eucl[eucl_slot].enabled ? "EUCLID ON" : "EUCLID OFF");
                } else if (sub[PAGE_SEQ] >= 5u) {
                    seq_tool_tgt = (uint8_t)((seq_tool_tgt + 1u) % 6u);
                } else if ((sub[PAGE_SEQ] & 3u) == 1u) {
                    seq_drum_lane = (uint8_t)((seq_drum_lane + 1u) % DRM_NUM_VOICES);
                    eucl_slot = seq_drum_lane;
                    req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                } else if ((sub[PAGE_SEQ] & 3u) == 0u) {
                    g_mod.steps[seq_bank * 16u + seq_step_ofs].accent ^= 1u;
                } else {
                    g_mod.bank_follow ^= 1u;
                }
            } else if (page == PAGE_GLO) {
                if (!confirm_two_step(&arm_load))                 set_banner("LOAD? PRESS AGAIN");
                else if (safe_load_user(g_set.user_slot))         set_banner("LOADED FLASH SLOT");
                else                                             set_banner("SLOT IS EMPTY");
            }
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        if (((rel >> BTN_SAVE) & 1u) && !save_combo_used) {
            /* Opening the manager is the one SAVE edge the unit delivers reliably; everything inside it
             * is driven by white keys. Seed the selection with the last used slot and start clean. */
            save_sel_slot = g_set.user_slot & 7u;
            save_del_arm = 0u;
            save_rename = 0u;
            arm_load = 0u;
            arm_new = 0u;
            save_ban_on = 0u;
            save_mgr_open = 1u;
            lcd_fill(0u, 0u, 240u, 240u, SK_BG);
            draw_save_screen();
            dirty_hdr = dirty_stage = dirty_dock = 0u;
            continue;
        }

        /* SEL pressed after the effect key: open that effect's parameter page too */
        if (sel_held && lfx_edit == LFX_NONE && !viz_fullscreen && !fx_held &&
            !save_mgr_open && page == PAGE_HOME && sub[PAGE_HOME] == 1u) {
            for (k = 0u; k < LFX_COUNT; k++) {
                if (!((keys >> (uint32_t)lfx_key_of((uint8_t)k)) & 1u)) continue;
                if (k == LFXI_RAND_FILL || k == LFXI_PANIC || lfx_mom[k].on) {
                    lfx_edit = (uint8_t)k;
                    sel_combo_used = 1u;
                    sel_help_on = 0u;
                    dirty_hdr = dirty_stage = dirty_dock = 1u;
                    break;
                }
            }
        }

        /* Live-FX parameter page: while it is up the four context knobs belong to the held effect, so they
         * are consumed here and the page handlers below see zeros (they can never double-apply). */
        if (lfx_edit != LFX_NONE) {
            const lfx_pdef_t *pd = &LFX_PDEF[lfx_edit];
            int32_t kk[4];
            uint32_t i;
            uint8_t chg = 0u;
            kk[0] = fm1_enc_take(ENC_KNOB1);
            kk[1] = fm1_enc_take(ENC_KNOB2);
            kk[2] = fm1_enc_take(ENC_KNOB3);
            kk[3] = fm1_enc_take(ENC_KNOB4);
            for (i = 0u; i < 4u; i++) {
                int32_t v;
                if (!kk[i]) continue;
                v = (int32_t)lfx_p[lfx_edit][i];
                if ((int32_t)pd->hi[i] - (int32_t)pd->lo[i] <= 8)
                    v = enc_step(v, kk[i], 1, (int32_t)pd->lo[i], (int32_t)pd->hi[i]);
                else
                    v = enc_pctr(v, kk[i], (int32_t)pd->lo[i], (int32_t)pd->hi[i]);
                lfx_p[lfx_edit][i] = (uint8_t)v;
                chg = 1u;
            }
            if (chg) { dirty_dock = 1u; viz_hud_ms = fm1_ms; }
        }

        /* Encoders */
        if ((e = fm1_enc_take(ENC_ALGORITHM)) != 0) {
            int32_t t = (((int32_t)g_eng.patch.topology + e) % 5 + 5) % 5;
            g_eng.patch.topology = (uint8_t)t;
            viz_hud_ms = fm1_ms;
            dirty_hdr = dirty_dock = 1u;
        }
        if ((e = fm1_enc_take(ENC_PRESETS)) != 0) {
            int32_t pr = ((int32_t)cur_preset + e) % (int32_t)SKR_NUM_PRESETS;
            if (pr < 0) pr += (int32_t)SKR_NUM_PRESETS;
            cur_preset = (uint8_t)pr;
            g_set.preset = cur_preset;
            pend_preset_val = cur_preset;
            pend_preset_seq++;   /* the ISR takes the newest value: no read-modify-write, no lost request */
            RING_PUBLISH();
            viz_hud_ms = fm1_ms;
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        if ((e = fm1_enc_take(ENC_SELECT)) != 0) {
            viz_hud_ms = fm1_ms;
            if (help_active) {
                help_page = (help_page + 1u) % 3u;
                draw_help_overlay();
            } else if (viz_fullscreen) {
                g_set.viz_mode = (uint8_t)(((int32_t)g_set.viz_mode + e + (int32_t)VIZ_COUNT) % (int32_t)VIZ_COUNT);
                dirty_stage = 1u;
            } else if (page == PAGE_EDIT && sub[PAGE_EDIT] == 0u) {
                edit_fn = (uint32_t)(((int32_t)edit_fn + e + 8) & 7);
                dirty_stage = dirty_dock = 1u;
            } else if (seq_hold_edit && page == PAGE_SEQ && sub[PAGE_SEQ] < 4u) {
                /* SELECT is an ENCODER on this panel: turning it while a step is held is what switches the
                 * P-lock page (the button path exists too, but nobody turns a button). */
                p_lock_tab ^= 1u;
                set_banner(p_lock_tab ? "P-LOCK: PAGE 2" : "P-LOCK: PAGE 1");
                dirty_hdr = dirty_dock = 1u;
            } else if (page == PAGE_SEQ && sub[PAGE_SEQ] < 4u) {
                seq_step_ofs = (uint32_t)(((int32_t)seq_step_ofs + e + 16) & 15);
                dirty_stage = dirty_dock = 1u;
            } else if (page == PAGE_SEQ && sub[PAGE_SEQ] == 4u) {
                eucl_slot = (uint8_t)(((int32_t)eucl_slot + e + (int32_t)SKR_EUCL_SLOTS) % (int32_t)SKR_EUCL_SLOTS);
                if (eucl_slot < DRM_NUM_VOICES) seq_drum_lane = eucl_slot;
                dirty_stage = dirty_dock = 1u;
            } else if (page == PAGE_SEQ && sub[PAGE_SEQ] >= 5u) {
                seq_tool_tgt = (uint8_t)(((int32_t)seq_tool_tgt + e + 6) % 6);
                dirty_stage = dirty_dock = 1u;
            } else {
                int32_t ns = ((int32_t)sub[page] + e) % (int32_t)SUB_COUNT[page];
                if (ns < 0) ns += (int32_t)SUB_COUNT[page];
                sub[page] = (uint8_t)ns;
                dirty_hdr = dirty_stage = dirty_dock = 1u;
            }
        }

        /* 4 Context Parameter Encoders */
        {
            int32_t k1 = fm1_enc_take(ENC_KNOB1);
            int32_t k2 = fm1_enc_take(ENC_KNOB2);
            int32_t k3 = fm1_enc_take(ENC_KNOB3);
            int32_t k4 = fm1_enc_take(ENC_KNOB4);
            if (k1 || k2 || k3 || k4) {
                uint8_t sp = sub[page & 7u];
                viz_hud_ms = fm1_ms;
                dirty_dock = 1u;
                if (page == PAGE_EDIT || page == PAGE_SEQ ||
                    (page == PAGE_HOME && sp == 1u) ||
                    (page == PAGE_ARP && sp >= 1u) ||
                    (page == PAGE_ENV && sp >= 2u)) {
                    dirty_stage = 1u;
                }

                if (viz_fullscreen || page == PAGE_HOME) {
                    if (viz_fullscreen || sp == 0u) {
                        /* 1% per detent, 5% on a fast spin (see enc_pct) */
                        g_eng.patch.macro_pitch  = (uint16_t)enc_pct(g_eng.patch.macro_pitch,  k1);
                        g_eng.patch.macro_cutoff = (uint16_t)enc_pct(g_eng.patch.macro_cutoff, k2);
                        g_eng.patch.macro_delay  = (uint16_t)enc_pct(g_eng.patch.macro_delay,  k3);
                        g_eng.patch.flow         = (uint16_t)enc_pct(g_eng.patch.flow,         k4);
                        /* Write-through: touching a macro while motion is playing writes it into the table at
                         * the CURRENT step. Without this the playback overwrote every edit on the next block,
                         * which is why the knobs "did nothing" and the value snapped back to 16/32. */
                        if ((k1 || k2 || k3 || k4) && motion_on && g_mod.seq_playing && !motion_rec) {
                            uint8_t ms = (uint8_t)(g_mod.seq_step & 63u);
                            motion[0][ms] = g_eng.patch.macro_pitch;
                            motion[1][ms] = g_eng.patch.macro_cutoff;
                            motion[2][ms] = g_eng.patch.macro_delay;
                            motion[3][ms] = g_eng.patch.flow;
                        }
                    } else if (sp == 1u) {
                        skrw_mix_lvl       = (uint16_t)enc_pctr(skrw_mix_lvl, k1, 0, 1023);
                        g_drums.master_lvl = (uint16_t)enc_pctr(g_drums.master_lvl, k2, 0, 1023);
                        g_syn.bass_lvl     = (uint16_t)enc_pctr(g_syn.bass_lvl, k3, 0, 1023);
                        g_syn.lead_lvl     = (uint16_t)enc_pctr(g_syn.lead_lvl, k4, 0, 1023);
                    } else if (sp == 2u) {
                        g_drums.sidechain  = (uint16_t)enc_pctr(g_drums.sidechain, k1, 0, 1023);
                        g_fx.master_glue   = (uint16_t)enc_pctr(g_fx.master_glue, k2, 0, 1023);
                        g_eng.stereo_width = (uint16_t)enc_pctr(g_eng.stereo_width, k3, 0, 1023);
                        perf_keys_mode     = (uint8_t)enc_step(perf_keys_mode,      k4, 1, 0, 1);
                        dirty_hdr = 1u;
                    } else {
                        edit_fn             = (uint32_t)enc_step((int32_t)edit_fn,       k1, 1, 0, 7);
                        g_eng.morph_active  = (uint8_t)enc_step(g_eng.morph_active,      k2, 1, 0, 1);
                        if (k2 && g_eng.morph_active) skr_morph_trigger(&g_eng);
                        g_eng.morph_speed   = (uint16_t)enc_pctr(g_eng.morph_speed, k3, 20, 900);
                        g_mod.chaos_drift   = (uint16_t)enc_pctr(g_mod.chaos_drift, k4, 0, 1023);
                    }
                } else if (page == PAGE_EDIT) {
                    if (sp == 0u) {
                        g_eng.patch.bars[edit_fn][0] = (uint16_t)enc_pctr(g_eng.patch.bars[edit_fn][0], k1, 0, 1023);
                        g_eng.patch.bars[edit_fn][1] = (uint16_t)enc_pctr(g_eng.patch.bars[edit_fn][1], k2, 0, 1023);
                        g_eng.patch.bars[edit_fn][2] = (uint16_t)enc_pctr(g_eng.patch.bars[edit_fn][2], k3, 0, 1023);
                        g_eng.patch.bars[edit_fn][3] = (uint16_t)enc_pctr(g_eng.patch.bars[edit_fn][3], k4, 0, 1023);
                    } else if (sp == 1u) {
                        if (k1 > 0) g_eng.voice_mute_mask |= 1u; else if (k1 < 0) g_eng.voice_mute_mask &= (uint8_t)~1u;
                        if (k2 > 0) g_eng.voice_mute_mask |= 2u; else if (k2 < 0) g_eng.voice_mute_mask &= (uint8_t)~2u;
                        if (k3 > 0) g_eng.voice_mute_mask |= 4u; else if (k3 < 0) g_eng.voice_mute_mask &= (uint8_t)~4u;
                        if (k4 > 0) g_eng.voice_mute_mask |= 8u; else if (k4 < 0) g_eng.voice_mute_mask &= (uint8_t)~8u;
                    } else {
                        g_eng.patch.topology     = (uint8_t)enc_step(g_eng.patch.topology,     k1, 1, 0, 4);
                        g_eng.patch.transpose_st = (int8_t)enc_step(g_eng.patch.transpose_st,  k2, 1, -24, 24);
                        g_eng.patch.master_q15   = (uint16_t)(enc_pctr(g_eng.patch.master_q15 >> 5, k3, 0, 1023) << 5);
                        g_mod.chaos_drift        = (uint16_t)enc_pctr(g_mod.chaos_drift, k4, 0, 1023);
                        dirty_hdr = 1u;
                    }
                } else if (page == PAGE_FX) {
                    if (sp == 0u) {
                        g_fx.drive = (uint16_t)enc_pctr(g_fx.drive, k1, 0, 1023);
                        g_fx.fold  = (uint16_t)enc_pctr(g_fx.fold, k2, 0, 1023);
                        g_fx.crush = (uint16_t)enc_pctr(g_fx.crush, k3, 0, 1023);
                        g_fx.tilt  = (uint16_t)enc_pctr(g_fx.tilt, k4, 0, 1023);
                    } else if (sp == 1u) {
                        g_fx.tilt_res   = (uint16_t)enc_pctr(g_fx.tilt_res, k1, 0, 1023);
                        g_fx.delay_time = (uint16_t)enc_pctr(g_fx.delay_time, k2, 0, 1023);
                        g_fx.delay_fbk  = (uint16_t)enc_pctr(g_fx.delay_fbk, k3, 0, 950);
                        g_fx.delay_mix  = (uint16_t)enc_pctr(g_fx.delay_mix, k4, 0, 1023);
                    } else if (sp == 2u) {
                        g_fx.delay_damp = (uint16_t)enc_pctr(g_fx.delay_damp, k1, 0, 1023);
                        g_fx.rev_size   = (uint16_t)enc_pctr(g_fx.rev_size, k2, 0, 1023);
                        g_fx.rev_damp   = (uint16_t)enc_pctr(g_fx.rev_damp, k3, 0, 1023);
                        g_fx.rev_mix    = (uint16_t)enc_pctr(g_fx.rev_mix, k4, 0, 1023);
                    } else if (sp == 3u) {
                        g_fx.chorus_rate  = (uint16_t)enc_pctr(g_fx.chorus_rate, k1, 0, 1023);
                        g_fx.chorus_depth = (uint16_t)enc_pctr(g_fx.chorus_depth, k2, 0, 1023);
                        g_fx.chorus_mix   = (uint16_t)enc_pctr(g_fx.chorus_mix, k3, 0, 1023);
                        g_fx.shimmer      = (uint16_t)enc_pctr(g_fx.shimmer, k4, 0, 1023);
                    } else if (sp == 4u) {
                        g_fx.gate_mode = (uint8_t)enc_step(g_fx.gate_mode,  k1, 1, 0, 5);
                        g_fx.autopan   = (uint16_t)enc_pctr(g_fx.autopan, k2, 0, 1023);
                        g_drums.to_fx  = (uint8_t)enc_step(g_drums.to_fx,   k3, 1, 0, 1);
                        g_syn.to_fx    = (uint8_t)enc_step(g_syn.to_fx,     k4, 1, 0, 1);
                    } else {
                        g_fx.delay_sync    = (uint8_t)enc_step(g_fx.delay_sync,    k1, 1, 0, 4);
                        g_fx.chorus_fbk    = (uint16_t)enc_pctr(g_fx.chorus_fbk, k2, 0, 1023);
                        g_drums.sidechain  = (uint16_t)enc_pctr(g_drums.sidechain, k3, 0, 1023);
                        g_fx.master_glue   = (uint16_t)enc_pctr(g_fx.master_glue, k4, 0, 1023);
                    }
                } else if (page == PAGE_LFO) {
                    if (sp < 2u) {
                        skr_lfo_t *l = &g_mod.lfo[sp];
                        l->wave  = (uint8_t)enc_step(l->wave, k1, 1, 0, 4);
                        l->dst   = (uint8_t)enc_step(l->dst,  k2, 1, 0, (int32_t)MOD_DST_COUNT - 1);
                        l->rate  = (uint16_t)enc_pctr(l->rate, k3, 0, 1023);
                        l->depth = (int16_t)enc_pctr(l->depth, k4, -512, 511);
                    } else {
                        g_mod.step_prob   = (uint8_t)enc_step(g_mod.step_prob, k1, 5, 10, 100);
                        g_mod.swing       = (uint8_t)enc_step(g_mod.swing,     k2, 2, 0, 50);
                        if (k3) g_mod.pat_len = (uint8_t)(enc_step((int32_t)(g_mod.pat_len >> 4), k3, 1, 1, 4) << 4);
                        g_mod.bank_follow = (uint8_t)enc_step(g_mod.bank_follow, k4, 1, 0, 1);
                    }
                } else if (page == PAGE_ENV) {
                    if (sp == 0u) {
                        g_mod.env.mode    = (uint8_t)enc_step(g_mod.env.mode,     k1, 1, 0, 2);
                        g_mod.env.attack  = (uint16_t)enc_pctr(g_mod.env.attack, k2, 0, 1023);
                        g_mod.env.decay   = (uint16_t)enc_pctr(g_mod.env.decay, k3, 0, 1023);
                        g_mod.env.release = (uint16_t)enc_pctr(g_mod.env.release, k4, 0, 1023);
                    } else if (sp == 1u) {
                        g_mod.env.sustain     = (uint16_t)enc_pctr(g_mod.env.sustain, k1, 0, 1023);
                        g_mod.env.env_to_flow = (int16_t)enc_pctr(g_mod.env.env_to_flow, k2, -512, 511);
                        if (k3) { trig_env_req = 1u; RING_PUBLISH(); }
                        if (k4) { g_mod.flow_surge = (uint8_t)enc_step(g_mod.flow_surge, k4, 1, 0, 1); dirty_hdr = 1u; }
                    } else if (sp == 2u) {
                        if (k1) {
                            int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st;
                            uint8_t bp = (uint8_t)enc_step(g_syn.bass_preset, k1, 1, 0, (int32_t)SYN_NUM_BPRESETS - 1);
                            if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                            skr_synth_load_bass_preset(&g_syn, bp);
                            /* silent preset change */
                        }
                        if (k2) {
                            int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st;
                            if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                            g_syn.bass_wave = (uint8_t)enc_step(g_syn.bass_wave, k2, 1, 0, (int32_t)SYN_NUM_BWAVES - 1);
                            /* silent preset change */
                        }
                        g_syn.bass_cut = (uint16_t)enc_pctr(g_syn.bass_cut, k3, 0, 1023);
                        g_syn.bass_res = (uint16_t)enc_pctr(g_syn.bass_res, k4, 0, 1023);
                    } else if (sp == 3u) {
                        g_syn.bass_fenv_amt = (uint16_t)enc_pctr(g_syn.bass_fenv_amt, k1, 0, 1023);
                        g_syn.bass_dec      = (uint16_t)enc_pctr(g_syn.bass_dec, k2, 0, 1023);
                        g_syn.bass_sus      = (uint16_t)enc_pctr(g_syn.bass_sus, k3, 0, 1023);
                        g_syn.bass_sub      = (uint16_t)enc_pctr(g_syn.bass_sub, k4, 0, 1023);
                    } else if (sp == 4u) {
                        if (k1) {
                            int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st;
                            uint8_t lp = (uint8_t)enc_step(g_syn.lead_preset, k1, 1, 0, (int32_t)SYN_NUM_LPRESETS - 1);
                            if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                            skr_synth_load_lead_preset(&g_syn, lp);
                            /* silent preset change */
                        }
                        if (k2) {
                            int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st;
                            if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                            g_syn.lead_wave = (uint8_t)enc_step(g_syn.lead_wave, k2, 1, 0, (int32_t)SYN_NUM_LWAVES - 1);
                            /* silent preset change */
                        }
                        g_syn.lead_cut = (uint16_t)enc_pctr(g_syn.lead_cut, k3, 0, 1023);
                        g_syn.lead_res = (uint16_t)enc_pctr(g_syn.lead_res, k4, 0, 1023);
                    } else if (sp == 5u) {
                        g_syn.lead_det      = (uint16_t)enc_pctr(g_syn.lead_det, k1, 0, 1023);
                        g_syn.lead_atk      = (uint16_t)enc_pctr(g_syn.lead_atk, k2, 0, 1023);
                        g_syn.lead_rel      = (uint16_t)enc_pctr(g_syn.lead_rel, k3, 0, 1023);
                        g_syn.lead_fenv_amt = (uint16_t)enc_pctr(g_syn.lead_fenv_amt, k4, 0, 1023);
                    } else if (sp == 6u) {
                        g_syn.bass_atk = (uint16_t)enc_pctr(g_syn.bass_atk, k1, 0, 1023);
                        g_syn.bass_lvl = (uint16_t)enc_pctr(g_syn.bass_lvl, k2, 0, 1023);
                        if (k3) lead_chord_type = (uint8_t)enc_step(lead_chord_type, k3, 1, 0, 7);
                        g_syn.chord_type = lead_chord_type;
                    } else {
                        if (k1) lead_chord_type = (uint8_t)enc_step(lead_chord_type, k1, 1, 0, 7);
                        g_syn.chord_type = lead_chord_type;
                        g_syn.lead_lvl = (uint16_t)enc_pctr(g_syn.lead_lvl, k2, 0, 1023);
                        g_syn.lead_det = (uint16_t)enc_pctr(g_syn.lead_det, k3, 0, 1023);
                    }
                } else if (page == PAGE_ARP) {
                    uint8_t ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
                    if (sp == 0u) {
                        g_mod.arp.mode    = (uint8_t)enc_step(g_mod.arp.mode,    k1, 1, 0, 5);
                        g_mod.arp.div_idx = (uint8_t)enc_step(g_mod.arp.div_idx, k2, 1, 0, 3);
                        g_mod.arp.octaves = (uint8_t)enc_step(g_mod.arp.octaves, k3, 1, 1, 3);
                        g_mod.scale_id    = (uint8_t)enc_step(g_mod.scale_id,    k4, 1, 0, 6);
                        g_set.scale_id    = g_mod.scale_id;
                    } else if (sp == 1u) {
                        if (k1) {
                            uint8_t nk = (uint8_t)enc_step(g_drums.kit_id, k1, 1, 0, (int32_t)DRM_NUM_KITS - 1);
                            char msg[28], *mp;
                            skr_drums_load_kit(&g_drums, nk);
                            /* no audition: choosing a kit must be silent. The name and the fundamental
                             * are still shown so the change is READ. */
                            mp = put_str(msg, KIT_NAME[nk]);
                            mp = put_str(mp, " "); mp = put_u32(mp, (uint32_t)skr_drums_kit_hz(nk));
                            put_str(mp, "HZ");
                            set_banner(msg);
                        }
                        if (k2) {
                            seq_drum_lane = (uint8_t)enc_step(seq_drum_lane, k2, 1, 0, 5);
                            eucl_slot = seq_drum_lane;
                            ln = seq_drum_lane;   /* selecting a lane is silent */
                        }
                        g_mod.drm_len[ln]  = (uint8_t)enc_step(g_mod.drm_len[ln],  k3, 1, 1, 64);
                        g_mod.eucl[ln].steps = g_mod.drm_len[ln];
                        g_drums.master_lvl = (uint16_t)enc_pctr(g_drums.master_lvl, k4, 0, 1023);
                    } else if (sp == 2u) {
                        g_drums.v_tune[ln]  = (uint16_t)enc_pctr(g_drums.v_tune[ln], k1, 0, 1023);
                        g_drums.v_decay[ln] = (uint16_t)enc_pctr(g_drums.v_decay[ln], k2, 0, 1023);
                        g_drums.v_tone[ln]  = (uint16_t)enc_pctr(g_drums.v_tone[ln], k3, 0, 1023);
                        g_drums.v_lvl[ln]   = (uint16_t)enc_pctr(g_drums.v_lvl[ln], k4, 0, 1023);
                    } else if (sp == 3u) {
                        g_drums.tune      = (uint16_t)enc_pctr(g_drums.tune, k1, 0, 1023);
                        g_drums.drive     = (uint16_t)enc_pctr(g_drums.drive, k2, 0, 1023);
                        g_drums.sidechain = (uint16_t)enc_pctr(g_drums.sidechain, k3, 0, 1023);
                        g_drums.to_fx     = (uint8_t)enc_step(g_drums.to_fx,      k4, 1, 0, 1);
                    } else {
                        skr_euclid_t *eq = &g_mod.eucl[ln];
                        if (k1) {
                            eq->enabled = (uint8_t)enc_step(eq->enabled, k1, 1, 0, 1);
                            if (eq->enabled) skr_euclid_apply(&g_mod, ln);
                        }
                        if (k2 || k3 || k4) {
                            eq->steps  = (uint8_t)enc_step(eq->steps,  k3, 1, 1, 64);
                            eq->pulses = (uint8_t)enc_step(eq->pulses, k2, 1, 0, (int32_t)eq->steps);
                            if (eq->pulses > eq->steps) eq->pulses = eq->steps;
                            eq->rot    = (uint8_t)enc_step(eq->rot,    k4, 1, 0, (int32_t)(eq->steps > 1u ? eq->steps - 1u : 0u));
                            eq->enabled = 1u;
                            skr_euclid_apply(&g_mod, ln);
                        }
                    }
                } else if (page == PAGE_SEQ) {
                    uint32_t abs_s = seq_bank * 16u + seq_step_ofs;
                    if (sp < 4u) seq_last_trk = sp;
                    if (sp < 4u && seq_hold_wi >= 0) {
                        uint32_t hs = seq_bank * 16u + (uint32_t)seq_hold_wi;
                        seq_hold_edit = 1u;
                        if (sp == 0u) {
                            skr_seq_step_t *fq = &g_mod.steps[hs];
                            if (p_lock_tab) {
                                fq->gate         = (uint8_t)enc_step(fq->gate,         k1, 1, 0, 5);
                                fq->accent       = (uint8_t)enc_step(fq->accent,       k2, 1, 0, 1);
                                fq->active       = (uint8_t)enc_step(fq->active,       k3, 1, 0, 1);
                                fq->stutter_lock = (uint8_t)enc_step(fq->stutter_lock, k4, 1, 0, 4);
                            } else {
                                fq->active       = 1u;
                                fq->note_offset  = (int8_t)enc_step(fq->note_offset, k1, 1, -24, 24);
                                g_mod.hold[0][hs] = (uint8_t)enc_step(g_mod.hold[0][hs], k2, 1, 0, 64);
                                fq->prob         = (uint8_t)enc_step(fq->prob, k4, 1, 0, 16);
                            }
                        } else if (sp == 1u) {
                            skr_drum_plock_t *fd = &g_mod.drum_plock_lane[seq_drum_lane % DRM_NUM_VOICES][drum_lane_plock_idx(hs)];
                            if (p_lock_tab) {
                                if (k2) g_mod.drum_steps[drum_lane_plock_idx(hs)] ^= DRM_BIT_ACC;
                                if (k3) g_mod.drum_steps[drum_lane_plock_idx(hs)] ^= (uint8_t)(1u << (seq_drum_lane % 6u));
                                fd->ratchet = (uint8_t)enc_step(fd->ratchet, k4, 1, 0, 3);
                            } else {
                                fd->pitch = (int8_t)enc_step(fd->pitch, k1, 1, -12, 12);
                                fd->vel   = (uint8_t)enc_step(fd->vel,  k3, 1, 0, 3);
                                fd->prob  = (uint8_t)enc_step(fd->prob, k4, 1, 0, 16);
                                if (k1 || k3) {
                                    uint8_t dmask = g_mod.drum_steps[drum_lane_plock_idx(hs)] ? g_mod.drum_steps[drum_lane_plock_idx(hs)] : (uint8_t)(1u << (seq_drum_lane % 6u));
                                    req_drum_plock(dmask, fd->vel, fd->pitch);
                                }
                            }
                        } else if (sp == 2u) {
                            skr_bass_step_t *fb = &g_mod.bass_steps[hs];
                            if (p_lock_tab) {
                                fb->gate = (uint8_t)enc_step(fb->gate, k1, 1, 0, 5);
                                if (k2) {
                                    if (enc_step((fb->flags & STEP_BASS_ACC) ? 1 : 0, k2, 1, 0, 1)) fb->flags |= STEP_BASS_ACC;
                                    else fb->flags &= (uint8_t)~STEP_BASS_ACC;
                                }
                                if (k3) {
                                    if (enc_step((fb->flags & STEP_BASS_ACT) ? 1 : 0, k3, 1, 0, 1)) fb->flags |= STEP_BASS_ACT;
                                    else fb->flags &= (uint8_t)~STEP_BASS_ACT;
                                }
                                if (k4) {
                                    if (enc_step((fb->flags & STEP_BASS_SLIDE) ? 1 : 0, k4, 1, 0, 1)) fb->flags |= STEP_BASS_SLIDE;
                                    else fb->flags &= (uint8_t)~STEP_BASS_SLIDE;
                                }
                            } else {
                                fb->flags |= STEP_BASS_ACT;
                                fb->note = (int8_t)enc_step(fb->note, k1, 1, -12, 24);
                                g_mod.hold[1][hs] = (uint8_t)enc_step(g_mod.hold[1][hs], k2, 1, 0, 64);
                                fb->prob = (uint8_t)enc_step(fb->prob, k4, 1, 0, 16);
                                if (k1) audition_seq_step(2u, hs);
                            }
                        } else {
                            skr_lead_step_t *fl = &g_mod.lead_steps[hs];
                            if (p_lock_tab) {
                                fl->gate = (uint8_t)enc_step(fl->gate, k1, 1, 0, 5);
                                if (k3) {
                                    if (enc_step((fl->flags & STEP_LEAD_ACT) ? 1 : 0, k3, 1, 0, 1)) fl->flags |= STEP_LEAD_ACT;
                                    else fl->flags &= (uint8_t)~STEP_LEAD_ACT;
                                }
                                if (k4) {
                                    if (enc_step((fl->flags & STEP_LEAD_CHORD) ? 1 : 0, k4, 1, 0, 1)) fl->flags |= STEP_LEAD_CHORD;
                                    else fl->flags &= (uint8_t)~STEP_LEAD_CHORD;
                                }
                            } else {
                                fl->flags |= STEP_LEAD_ACT;
                                fl->note = (int8_t)enc_step(fl->note, k1, 1, -12, 24);
                                g_mod.hold[2][hs] = (uint8_t)enc_step(g_mod.hold[2][hs], k2, 1, 0, 64);
                                fl->prob = (uint8_t)enc_step(fl->prob, k4, 1, 0, 16);
                                if (k1) audition_seq_step(3u, hs);
                            }
                        }
                    } else if (sp == 0u) {
                        skr_seq_step_t *st = &g_mod.steps[abs_s];
                        if (k1) {
                            int32_t nv = enc_step(st->active, k1, 1, 0, 1);
                            st->active = (uint8_t)nv;
                            if (nv) { trig_env_req = 1u; RING_PUBLISH(); }
                        }
                        st->note_offset = (int8_t)enc_step(st->note_offset, k2, 1, -12, 12);
                        st->flow_lock   = (int16_t)enc_step(st->flow_lock,  k3, 32, -1, 1023);
                        g_mod.trk_len[0] = (uint8_t)enc_step(g_mod.trk_len[0], k4, 1, 1, 64);
                    } else if (sp == 1u) {
                        uint8_t ln;
                        if (k1) {
                            seq_drum_lane = (uint8_t)enc_step(seq_drum_lane, k1, 1, 0, 5);
                            eucl_slot = seq_drum_lane;
                            req_drum((uint8_t)(1u << seq_drum_lane), 0u);
                        }
                        ln = (uint8_t)(seq_drum_lane % DRM_NUM_VOICES);
                        if (k2 > 0) {
                            DRUM_STEP_AT(ln, abs_s) |= (uint8_t)(1u << ln);
                            req_drum((uint8_t)(1u << ln),
                                     (uint8_t)((g_mod.drum_steps[abs_s] & DRM_BIT_ACC) ? 1u : 0u));
                        } else if (k2 < 0) {
                            DRUM_STEP_AT(ln, abs_s) &= (uint8_t)~(1u << ln);
                        }
                        if (k3 > 0)      g_mod.drum_steps[abs_s] |= (uint8_t)DRM_BIT_ACC;
                        else if (k3 < 0) g_mod.drum_steps[abs_s] &= (uint8_t)~DRM_BIT_ACC;
                        g_mod.drm_len[ln] = (uint8_t)enc_step(g_mod.drm_len[ln], k4, 1, 1, 64);
                        g_mod.eucl[ln].steps = g_mod.drm_len[ln];
                    } else if (sp == 2u) {
                        skr_bass_step_t *bs = &g_mod.bass_steps[abs_s];
                        if (k1 > 0)      bs->flags |= STEP_BASS_ACT;
                        else if (k1 < 0) bs->flags &= (uint8_t)~STEP_BASS_ACT;
                        bs->note = (int8_t)enc_step(bs->note, k2, 1, -12, 24);
                        if (k3 > 0)      bs->flags |= STEP_BASS_SLIDE;
                        else if (k3 < 0) bs->flags &= (uint8_t)~STEP_BASS_SLIDE;
                        g_mod.trk_len[2] = (uint8_t)enc_step(g_mod.trk_len[2], k4, 1, 1, 64);
                        if ((k1 > 0 || k2) && (bs->flags & STEP_BASS_ACT)) {
                            int32_t bn = 41 + (int32_t)g_eng.patch.transpose_st + (int32_t)bs->note;
                            if (bn < 24) bn = 24; else if (bn > 84) bn = 84;
                            req_bass_aud((uint8_t)bn, (uint8_t)((bs->flags & STEP_BASS_ACC) ? 1u : 0u),
                                         (uint8_t)((bs->flags & STEP_BASS_SLIDE) ? 1u : 0u));
                        }
                    } else if (sp == 3u) {
                        skr_lead_step_t *ls = &g_mod.lead_steps[abs_s];
                        if (k1 > 0)      ls->flags |= STEP_LEAD_ACT;
                        else if (k1 < 0) ls->flags &= (uint8_t)~STEP_LEAD_ACT;
                        ls->note = (int8_t)enc_step(ls->note, k2, 1, -12, 24);
                        if (k3 > 0)      ls->flags |= STEP_LEAD_CHORD;
                        else if (k3 < 0) ls->flags &= (uint8_t)~STEP_LEAD_CHORD;
                        g_mod.trk_len[3] = (uint8_t)enc_step(g_mod.trk_len[3], k4, 1, 1, 64);
                        if ((k1 > 0 || k2) && (ls->flags & STEP_LEAD_ACT)) {
                            int32_t ln = 65 + (int32_t)g_eng.patch.transpose_st + (int32_t)ls->note;
                            if (ln < 36) ln = 36; else if (ln > 100) ln = 100;
                            req_lead_aud((uint8_t)ln, (uint8_t)((ls->flags & STEP_LEAD_CHORD) ? 1u : 0u));
                        }
                    } else if (sp == 4u) {
                        skr_euclid_t *eq = &g_mod.eucl[eucl_slot % SKR_EUCL_SLOTS];
                        if (k1) {
                            eq->enabled = (uint8_t)enc_step(eq->enabled, k1, 1, 0, 1);
                            if (eq->enabled) skr_euclid_apply(&g_mod, eucl_slot);
                        }
                        if (k2 || k3 || k4) {
                            eq->steps  = (uint8_t)enc_step(eq->steps,  k3, 1, 1, 64);
                            eq->pulses = (uint8_t)enc_step(eq->pulses, k2, 1, 0, (int32_t)eq->steps);
                            if (eq->pulses > eq->steps) eq->pulses = eq->steps;
                            eq->rot    = (uint8_t)enc_step(eq->rot,    k4, 1, 0, (int32_t)(eq->steps > 1u ? eq->steps - 1u : 0u));
                            eq->enabled = 1u;
                            skr_euclid_apply(&g_mod, eucl_slot);
                        }
                    } else {
                        seq_tool_tgt       = (uint8_t)enc_step(seq_tool_tgt,       k1, 1, 0, 5);
                        g_mod.rand_density = (uint8_t)enc_step(g_mod.rand_density, k2, 5, 10, 100);
                        g_mod.rand_style   = (uint8_t)enc_step(g_mod.rand_style,   k3, 1, 0, (int32_t)SKR_NUM_STYLES - 1);
                        if (k4) {
                            uint8_t glen = (uint8_t)(enc_step((int32_t)(g_mod.pat_len >> 4), k4, 1, 1, 4) << 4);
                            skr_mod_sync_lengths(&g_mod, glen);
                        }
                    }
                } else if (page == PAGE_GLO) {
                    if (sp == 0u) {
                        g_mod.bpm = (uint16_t)enc_step(g_mod.bpm, k1, 1, 20, 400);   /* 1 by 1, 20..400 BPM */
                        g_set.bpm = g_mod.bpm; clk_tempo = g_mod.bpm;
                        g_set.ch  = (uint8_t)enc_step(g_set.ch, k2, 1, 0, 16);
                        midi_ch   = midi_mode ? 0u : g_set.ch;
                        if (k3) clock_set_sync((uint32_t)enc_step((int32_t)clk_sync_int, k3, 1, 0, 1));
                        if (k4) g_mod.pat_len = (uint8_t)(enc_step((int32_t)(g_mod.pat_len >> 4), k4, 1, 1, 4) << 4);
                    } else if (sp == 1u) {
                        g_set.viz_mode    = (uint8_t)enc_step(g_set.viz_mode, k1, 1, 0, (int32_t)VIZ_COUNT - 1);
                        ui_theme          = (uint8_t)enc_step(ui_theme,       k2, 1, 0, (int32_t)(THEME_COUNT - 1u));
                        g_set.ui_theme    = ui_theme;
                        apply_theme(ui_theme);
                        perf_keys_mode    = (uint8_t)enc_step(perf_keys_mode, k3, 1, 0, 1);
                        g_mod.bank_follow = (uint8_t)enc_step(g_mod.bank_follow, k4, 1, 0, 1);
                        dirty_hdr = dirty_stage = 1u;
                    } else if (sp == 2u) {
                        g_set.user_slot   = (uint8_t)enc_step(g_set.user_slot,   k1, 1, 0, 7);
                        scene_sel         = (uint8_t)enc_step(scene_sel,         k2, 1, 0, 7);
                        if (k2 && ram_scenes[scene_sel].valid) { apply_scene(&ram_scenes[scene_sel]); dirty_stage = 1u; }
                        g_eng.morph_speed = (uint16_t)enc_pctr(g_eng.morph_speed, k3, 20, 900);
                        g_mod.chaos_drift = (uint16_t)enc_pctr(g_mod.chaos_drift, k4, 0, 1023);
                    } else if (sp == 3u) {
                        /* song chain: pick a link, set its bank and repeats, and start/stop the chain */
                        if (k1) chain_sel = (uint8_t)enc_step(chain_sel, k1, 1, 0, (int32_t)chain_len - 1);
                        if (k2) {
                            chain[chain_sel].bank = (uint8_t)enc_step(chain[chain_sel].bank, k2, 1, 0, 3);
                            dirty_stage = 1u;
                        }
                        if (k3) {
                            chain[chain_sel].reps = (uint8_t)enc_step(chain[chain_sel].reps, k3, 1, 1, 8);
                            dirty_stage = 1u;
                        }
                        if (k4) {
                            if (chain_on) chain_on = 0u;
                            else          song_start();
                            dirty_hdr = dirty_stage = dirty_dock = 1u;
                        }
                    } else if (sp == 4u) {
                        /* MIDI routing: PAGE keeps the old behaviour, CHAN maps base..base+3 to the 4 tracks */
                        if (k1) {
                            midi_mode = (uint8_t)enc_step(midi_mode, k1, 1, 0, 1);
                            midi_ch = midi_mode ? 0u : g_set.ch;
                            set_banner(midi_mode ? "MIDI: PER CHANNEL" : "MIDI: FOLLOWS SCREEN");
                        }
                        if (k2) midi_base = (uint8_t)enc_step(midi_base, k2, 1, 0, 12);
                        if (k3) {
                            g_set.ch = (uint8_t)enc_step(g_set.ch, k3, 1, 0, 16);
                            if (!midi_mode) midi_ch = g_set.ch;
                        }
                        dirty_hdr = dirty_stage = dirty_dock = 1u;
                    } else if (sp == 5u) {
                        /* per-track rack routing: FX = through the rack (gets reverb/delay/drive),
                         * DIR = mixed after it (keeps its sound and level, receives no rack effect) */
                        if (k1) fx_route ^= 1u;
                        if (k2) fx_route ^= 2u;
                        if (k3) fx_route ^= 4u;
                        if (k4) fx_route = (fx_route == 7u) ? 0u : 7u;
                        fx_route &= 7u;
                        set_banner(fx_route == 7u ? "ALL TRACKS IN RACK" :
                                   (fx_route ? "FX ROUTE CHANGED" : "ALL DIRECT"));
                        dirty_hdr = dirty_stage = dirty_dock = 1u;
                    } else {
                        /* auxiliary sends per group, for the delay or the reverb bus (K4 flips the bus) */
                        uint16_t *lv = send_sel_bus ? send_rev_lvl : send_del_lvl;
                        if (k1) lv[0] = (uint16_t)enc_pctr((int32_t)lv[0], k1, 0, 1023);
                        if (k2) lv[1] = (uint16_t)enc_pctr((int32_t)lv[1], k2, 0, 1023);
                        if (k3) lv[2] = (uint16_t)enc_pctr((int32_t)lv[2], k3, 0, 1023);
                        if (k4) send_sel_bus ^= 1u;
                        set_banner(send_sel_bus ? "SENDS: REVERB BUS" : "SENDS: DELAY BUS");
                        dirty_hdr = dirty_stage = dirty_dock = 1u;
                    }
                }
            }
        }

        /* Macro motion capture: whatever the four macros are while the pattern sounds, at the step that is
         * sounding. Arming playback at the same time means you hear the gesture you are recording. */
        if (motion_rec && g_mod.seq_playing) {
            uint8_t ms = (uint8_t)(g_mod.seq_step & 63u);
            motion[0][ms] = g_eng.patch.macro_pitch;
            motion[1][ms] = g_eng.patch.macro_cutoff;
            motion[2][ms] = g_eng.patch.macro_delay;
            motion[3][ms] = g_eng.patch.flow;
            /* no dirty_stage here: marking it every pass redrew the stage continuously and starved the UI,
             * which is what "the menus lock up" was. The step LEDs on HOME 1/4 show the head instead. */
        }

        /* Hardware LEDs (Diff-Only Zero-Flicker 2-Level Dim/Bright Matrix) */
        fm1_led_key(BTN_HOME, page == PAGE_HOME || help_active || viz_fullscreen);
        fm1_led_key(BTN_EDIT, page == PAGE_EDIT && !viz_fullscreen);
        fm1_led_key(BTN_FX,   (!viz_fullscreen && page == PAGE_FX) || g_fx.live_mode > 0u || g_fx.perf_flags || perf_keys_mode);
        fm1_led_key(BTN_LFO,  page == PAGE_LFO && !viz_fullscreen);
        fm1_led_key(BTN_ENV,  page == PAGE_ENV && !viz_fullscreen);
        fm1_led_key(BTN_ARP,  (!viz_fullscreen && page == PAGE_ARP) || g_mod.arp.mode > 0u);
        fm1_led_key(BTN_SEQ,  page == PAGE_SEQ && !viz_fullscreen);
        fm1_led_key(BTN_GLO,  page == PAGE_GLO && !viz_fullscreen);
        fm1_led_key(BTN_PLAY, g_mod.seq_playing && ((g_mod.seq_step & 3u) != 0u));
        fm1_led_key(BTN_REC,  (page == PAGE_ARP && sub[PAGE_ARP] >= 1u) ||
                              (page == PAGE_ENV && sub[PAGE_ENV] >= 2u) ||
                              (page == PAGE_SEQ && sub[PAGE_SEQ] >= 5u)
                              ? g_mod.live_rec : g_eng.morph_active);
        {
            uint8_t kled[27];
            uint8_t blink = (uint8_t)((fm1_ms >> 8) & 1u);
            memset(kled, 0, sizeof(kled));
            if (!viz_fullscreen && page == PAGE_SEQ) {
                uint32_t trk = sub[PAGE_SEQ] & 3u;
                uint32_t bank_ofs = seq_bank * 16u;
                fm1_led_key(BTN_OCT_DOWN, seq_bank > 0u);
                fm1_led_key(BTN_OCT_UP,   seq_bank < 3u);
                if (sub[PAGE_SEQ] < 4u) {
                    uint8_t cur_len  = (trk == 1u) ? g_mod.drm_len[seq_drum_lane % 6u] : g_mod.trk_len[trk & 3u];
                    uint8_t cur_play = (trk == 1u) ? g_mod.drm_step[seq_drum_lane % 6u] : g_mod.trk_step[trk & 3u];
                    if (cur_len < 1u || cur_len > SKR_SEQ_STEPS) cur_len = 16u;
                    for (k = 0u; k < 16u; k++) {
                        uint32_t abs_s = bank_ofs + k;
                        uint8_t in_len = (abs_s < cur_len) ? 1u : 0u;
                        uint8_t on = 0u, m = 0u;
                        if (trk == 0u)      on = g_mod.steps[abs_s].active;
                        else if (trk == 1u) on = (DRUM_STEP_AT(seq_drum_lane, abs_s) >> seq_drum_lane) & 1u;
                        else if (trk == 2u) on = (g_mod.bass_steps[abs_s].flags & STEP_BASS_ACT) ? 1u : 0u;
                        else                on = (g_mod.lead_steps[abs_s].flags & STEP_LEAD_ACT) ? 1u : 0u;
                        if (g_mod.seq_playing && in_len && abs_s == cur_play) m = on ? 0u : 2u;
                        else if (on && in_len)                                m = 2u;
                        else if (k == seq_step_ofs)                           m = blink ? 1u : 0u;
                        else if ((k & 3u) == 0u && in_len)                    m = 1u;
                        kled[WHITE_KEYS[k]] = m;
                    }
                    if (trk == 1u) {
                        for (k = 0u; k < 6u; k++) kled[BLACK_KEYS[k]] = (k == seq_drum_lane) ? 2u : 1u;
                        for (k = 0u; k < 5u; k++) kled[BLACK_KEYS[6u + k]] = ((g_drums.live_fx_mask >> k) & 1u) ? 2u : 1u;
                    } else {
                        for (k = 0u; k < 6u; k++) kled[BLACK_KEYS[k]] = 1u;
                        for (k = 0u; k < 5u; k++) kled[BLACK_KEYS[6u + k]] = (trk != 0u && ((g_syn.live_fx_mask >> k) & 1u)) ? 2u : (trk != 0u ? 1u : 0u);
                    }
                } else if (sub[PAGE_SEQ] == 4u) {
                    uint8_t cur_len  = eucl_slot_len(eucl_slot);
                    uint8_t cur_play = eucl_slot_play(eucl_slot);
                    for (k = 0u; k < 16u; k++) {
                        uint32_t abs_s = bank_ofs + k;
                        uint8_t in_len = (abs_s < cur_len) ? 1u : 0u;
                        uint8_t on = in_len ? eucl_slot_active(eucl_slot, abs_s) : 0u;
                        uint8_t m = 0u;
                        if (g_mod.seq_playing && in_len && abs_s == cur_play) m = on ? 0u : 2u;
                        else if (on)                                          m = 2u;
                        else if ((k & 3u) == 0u && in_len)                    m = 1u;
                        kled[WHITE_KEYS[k]] = m;
                    }
                    for (k = 0u; k < SKR_EUCL_SLOTS; k++) kled[BLACK_KEYS[k]] = (k == eucl_slot) ? 2u : 1u;
                    kled[BLACK_KEYS[9]]  = 1u;
                    kled[BLACK_KEYS[10]] = 1u;
                } else {
                    for (k = 0u; k < 8u; k++)  kled[WHITE_KEYS[k]] = (k == (g_mod.rand_style % SKR_NUM_STYLES)) ? 2u : 1u;
                    for (k = 8u; k < 16u; k++) kled[WHITE_KEYS[k]] = 1u;
                    kled[WHITE_KEYS[12]] = g_mod.live_rec ? 2u : 1u;
                    kled[WHITE_KEYS[13]] = g_mod.bank_follow ? 2u : 1u;
                    for (k = 0u; k < 6u; k++) kled[BLACK_KEYS[k]] = (seq_tool_tgt == 0u && k == seq_drum_lane) ? 2u : 1u;
                    for (k = 0u; k < 5u; k++) kled[BLACK_KEYS[6u + k]] = (seq_tool_tgt == 1u + k) ? 2u : 1u;
                }
            } else if (!viz_fullscreen && page == PAGE_HOME && sub[PAGE_HOME] == 1u) {
                fm1_led_key(BTN_OCT_DOWN, (int8_t)g_set.oct < 0);
                fm1_led_key(BTN_OCT_UP,   (int8_t)g_set.oct > 0);
                for (k = 0u; k < 4u; k++) {
                    kled[WHITE_KEYS[k]] = ((g_mod.track_mute_mask >> k) & 1u) ? 0u : 2u;
                    kled[BLACK_KEYS[k]] = ((solo_track_mask >> k) & 1u) ? 2u : 1u;
                }
                kled[WHITE_KEYS[4]] = 1u;
                kled[WHITE_KEYS[5]] = g_mod.fill_active ? 2u : 1u;
                kled[WHITE_KEYS[6]] = g_eng.comb_freeze ? 2u : 1u;
                kled[WHITE_KEYS[7]] = 1u;
                for (k = 0u; k < 9u; k++)   /* W8..W16: momentary Live-FX of this page */
                    kled[WHITE_KEYS[7u + k]] = ((keys >> WHITE_KEYS[7u + k]) & 1u) ? 2u : 1u;
                for (k = 0u; k < 7u; k++)   /* B5..B11: momentary Live-FX of this page */
                    kled[BLACK_KEYS[4u + k]] = ((keys >> BLACK_KEYS[4u + k]) & 1u) ? 2u : 1u;
            } else if (!viz_fullscreen && page == PAGE_ARP && sub[PAGE_ARP] >= 1u) {
                int32_t envs[6];
                envs[0] = g_drums.bd_env;
                envs[1] = g_drums.sd_env > g_drums.sd_n_env ? g_drums.sd_env : g_drums.sd_n_env;
                envs[2] = g_drums.ch_env;
                envs[3] = g_drums.oh_env;
                envs[4] = g_drums.cp_env;
                envs[5] = g_drums.pc_env;
                fm1_led_key(BTN_OCT_DOWN, (int8_t)g_set.oct < 0);
                fm1_led_key(BTN_OCT_UP,   (int8_t)g_set.oct > 0);
                for (k = 0u; k < 6u; k++) {
                    uint8_t mut = (uint8_t)((g_drums.mute_mask >> k) & 1u);
                    kled[BLACK_KEYS[k]] = mut ? 0u : ((k == seq_drum_lane) ? 2u : 1u);
                    kled[WHITE_KEYS[k]] = mut ? 0u : ((envs[k] > 1500 || k == seq_drum_lane) ? 2u : 1u);
                    kled[WHITE_KEYS[6u + k]] = mut ? 0u : 1u;
                }
                kled[WHITE_KEYS[12]] = ((g_drums.mute_mask >> seq_drum_lane) & 1u) ? 2u : 1u;
                kled[WHITE_KEYS[13]] = (g_drums.mute_mask != 0u) ? 2u : 1u;
                kled[WHITE_KEYS[14]] = 1u;
                kled[WHITE_KEYS[15]] = 1u;
                for (k = 0u; k < 5u; k++) kled[BLACK_KEYS[6u + k]] = ((g_drums.live_fx_mask >> k) & 1u) ? 2u : 1u;
            } else if (!viz_fullscreen && page == PAGE_ENV && sub[PAGE_ENV] >= 2u) {
                uint8_t is_lead = (sub[PAGE_ENV] >= 4u) ? 1u : 0u;
                uint8_t cur_w = is_lead ? (g_syn.lead_wave % SYN_NUM_LWAVES) : (g_syn.bass_wave % SYN_NUM_BWAVES);
                fm1_led_key(BTN_OCT_DOWN, (int8_t)g_set.oct < 0);
                fm1_led_key(BTN_OCT_UP,   (int8_t)g_set.oct > 0);
                for (k = 0u; k < 16u; k++) {
                    uint8_t held = (uint8_t)((syn_held_mask >> WHITE_KEYS[k]) & 1u);
                    kled[WHITE_KEYS[k]] = held ? 2u : ((k == 0u || k == 7u || k == 14u) ? 1u : 0u);
                }
                for (k = 0u; k < 6u; k++) kled[BLACK_KEYS[k]] = (k == cur_w) ? 2u : 1u;
                for (k = 0u; k < 5u; k++) kled[BLACK_KEYS[6u + k]] = ((g_syn.live_fx_mask >> k) & 1u) ? 2u : 1u;
            } else {
                fm1_led_key(BTN_OCT_DOWN, (int8_t)g_set.oct < 0);
                fm1_led_key(BTN_OCT_UP,   (int8_t)g_set.oct > 0);
                for (k = 0u; k < 27u; k++) {
                    kled[k] = ((g_mod.held_mask >> k) & 1u) ? 2u : 0u;
                }
            }
            for (k = 0u; k < 27u; k++) {
                if (kled[k] != prev_kled[k]) {
                    set_key_led(KEY_LED(k), kled[k]);
                    prev_kled[k] = kled[k];
                }
            }
        }

        /* Dirty-Region Split-HUD Refresh (or Fullscreen 240x240 strips) */
        if (page != prev_page || sub[page & 7u] != prev_sub) {
            seq_hold_wi = -1;
            seq_hold_edit = 0u;
            if (prev_page == PAGE_ENV && (page != PAGE_ENV || sub[PAGE_ENV] < 2u)) {
                req_bass_rel();
                req_lead_rel(0xFFu);
                for (k = 0u; k < 27u; k++) lead_key_note[k] = 0u;
                syn_held_mask = 0u;
            }
            prev_sub = sub[page & 7u];
            dirty_hdr = dirty_stage = dirty_dock = 1u;
        }
        {
            uint8_t cur_banner = (banner_ms && (fm1_ms - banner_ms < 1300u)) ? 1u : 0u;
            uint8_t cur_live = (uint8_t)(g_fx.live_mode > 0u || g_fx.perf_flags);
            if (had_banner && !cur_banner) dirty_dock = dirty_stage = 1u;
            had_banner = cur_banner;
            if (cur_live != prev_live) { prev_live = cur_live; dirty_hdr = dirty_dock = 1u; }
        }
        if (g_mod.seq_playing != prev_seq_play || g_mod.step_count != prev_step_count) {
            prev_seq_play = g_mod.seq_playing;
            prev_step_count = g_mod.step_count;
            if (page == PAGE_SEQ && !viz_fullscreen) {
                if (g_mod.bank_follow && g_mod.seq_playing) {
                    uint8_t fol_s = (sub[PAGE_SEQ] == 4u) ? eucl_slot_play(eucl_slot)
                                  : ((sub[PAGE_SEQ] == 1u) ? g_mod.drm_step[seq_drum_lane % 6u]
                                  : ((sub[PAGE_SEQ] < 4u) ? g_mod.trk_step[sub[PAGE_SEQ] & 3u] : g_mod.seq_step));
                    seq_bank = (fol_s >> 4) & 3u;
                }
                dirty_stage = 1u;
            }
        }
        if ((g_eng.morph_active || g_mod.chaos_drift > 0u) && page == PAGE_EDIT && sub[PAGE_EDIT] == 0u && !viz_fullscreen) {
            dirty_stage = dirty_dock = 1u;
        }

        if (!help_active) {
            idle_ok = 1u;
            if (viz_fullscreen) {
                if (dirty_stage || (fm1_ms - last_viz >= 55u)) {
                    last_viz = fm1_ms;
                    draw_visualizer_fullscreen();
                    dirty_stage = dirty_hdr = dirty_dock = 0u;
                }
            } else {
                if (dirty_hdr || (fm1_ms - last_hdr >= 500u)) {
                    last_hdr = fm1_ms;
                    draw_header();
                    dirty_hdr = 0u;
                }
                if (stage_is_static()) {
                    if (dirty_stage) {
                        draw_active_stage();
                        dirty_stage = 0u;
                    }
                } else if (dirty_stage || (fm1_ms - last_viz >= 60u)) {
                    last_viz = fm1_ms;
                    draw_active_stage();
                    dirty_stage = 0u;
                }
                if (dirty_dock) {
                    draw_page_dock();
                    dirty_dock = 0u;
                }
            }
            idle_ok = 0u;
        }
    }
}
