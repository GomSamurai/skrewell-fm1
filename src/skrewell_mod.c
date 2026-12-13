/* SPDX-License-Identifier: GPL-3.0-only */
/* Skrewell-FM1 fixed-point modulation, Arp & Polymetric 64-Step 4-Track Sequencer.
 * Strict JieLi pi32v2 compliance: zero float/double, zero 64-bit div. */
#include "skrewell_mod.h"
#include "skrewell_tables.h"
#ifndef SKR_FREESTANDING
#include <string.h>
#endif

static uint32_t mod_rng(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0xCAFEBABEu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static uint32_t env_rate_step(uint16_t knob_0_1023, uint32_t n_frames)
{
    uint32_t ms = 3u + (((uint32_t)knob_0_1023 * (uint32_t)knob_0_1023) >> 8);
    uint32_t total_samples = ms * 44u;
    uint32_t step = (32767u * n_frames) / (total_samples ? total_samples : 1u);
    return step < 1u ? 1u : step;
}

static const uint16_t SCALE_MASKS[7] = {
    0x0FFFu, /* 0: CHROMATIC */
    0x0AB5u, /* 1: NATURAL MINOR (0,2,3,5,7,8,10) */
    0x0AD5u, /* 2: DORIAN        (0,2,3,5,7,9,10) */
    0x0AB3u, /* 3: PHRYGIAN      (0,1,3,5,7,8,10) */
    0x05A9u, /* 4: MINOR PENT    (0,3,5,7,10) */
    0x0555u, /* 5: WHOLE TONE    (0,2,4,6,8,10) */
    0x0081u  /* 6: FIFTHS        (0,7) */
};

int8_t skr_quantize_st(int32_t st, uint8_t scale_id)
{
    uint16_t mask;
    int32_t oct, semi, best, best_d = 99, d;
    if (scale_id == SCALE_CHROM || scale_id > SCALE_FIFTHS) return (int8_t)st;
    mask = SCALE_MASKS[scale_id];
    oct = st >= 0 ? (st / 12) : -(((-st) + 11) / 12);
    semi = st - oct * 12;
    best = 0;
    for (d = 0; d < 12; d++) {
        if ((mask >> d) & 1u) {
            int32_t dist = d > semi ? (d - semi) : (semi - d);
            if (dist < best_d) { best_d = dist; best = d; }
        }
    }
    return (int8_t)(oct * 12 + best);
}

void skr_euclid_apply(skr_mod_t *m, uint8_t slot)
{
    uint8_t n, k, r, i;
    if (!m || slot >= SKR_EUCL_SLOTS) return;
    n = m->eucl[slot].steps;
    if (n < 1u) n = 1u; else if (n > SKR_SEQ_STEPS) n = SKR_SEQ_STEPS;
    k = m->eucl[slot].pulses;
    if (k > n) k = n;
    r = (uint8_t)(m->eucl[slot].rot % n);
    m->eucl[slot].steps  = n;
    m->eucl[slot].pulses = k;
    m->eucl[slot].rot    = r;

    if (slot < DRM_NUM_VOICES)      m->drm_len[slot] = n;
    else if (slot == 6u)            m->trk_len[0] = n;
    else if (slot == 7u)            m->trk_len[2] = n;
    else                            m->trk_len[3] = n;

    for (i = 0u; i < SKR_SEQ_STEPS; i++) {
        uint8_t hit = 0u;
        uint32_t pos;
        if (i >= n) continue;              /* beyond the length: the other banks keep what they had */
        pos = ((uint32_t)i + (uint32_t)n - (uint32_t)r) % (uint32_t)n;
        if (((pos * (uint32_t)k) % (uint32_t)n) < (uint32_t)k) hit = 1u;   /* k = 0 clears the lane */
        if (slot < DRM_NUM_VOICES) {
            uint8_t bit = (uint8_t)(1u << slot);
            if (hit) m->drum_steps[i] |= bit;
            else     m->drum_steps[i] &= (uint8_t)~bit;
        } else if (slot == 6u) {
            m->steps[i].active = hit;
        } else if (slot == 7u) {
            if (hit) m->bass_steps[i].flags |= STEP_BASS_ACT;
            else     m->bass_steps[i].flags &= (uint8_t)~STEP_BASS_ACT;
        } else {
            if (hit) m->lead_steps[i].flags |= STEP_LEAD_ACT;
            else     m->lead_steps[i].flags &= (uint8_t)~STEP_LEAD_ACT;
        }
    }
}

void skr_mod_sync_lengths(skr_mod_t *m, uint8_t len)
{
    uint32_t i;
    if (!m) return;
    if (len < 1u) len = 1u; else if (len > SKR_SEQ_STEPS) len = SKR_SEQ_STEPS;
    m->pat_len = (len >= 16u && (len & 15u) == 0u) ? len : 32u;
    for (i = 0u; i < DRM_NUM_VOICES; i++) m->drm_len[i] = len;
    for (i = 0u; i < 4u; i++)             m->trk_len[i] = len;
    for (i = 0u; i < SKR_EUCL_SLOTS; i++) m->eucl[i].steps = len;
}

void skr_mod_clear_drum_lane(skr_mod_t *m, uint8_t lane)
{
    uint32_t i;
    uint8_t bit;
    if (!m || lane >= DRM_NUM_VOICES) return;
    bit = (uint8_t)(1u << lane);
    for (i = 0u; i < SKR_SEQ_STEPS; i++) m->drum_steps[i] &= (uint8_t)~bit;
}

void skr_mod_rand_drum_lane(skr_mod_t *m, uint8_t lane, uint8_t density)
{
    uint32_t i, len;
    uint8_t bit, d;
    if (!m || lane >= DRM_NUM_VOICES) return;
    d = density < 10u ? 10u : (density > 100u ? 100u : density);
    len = m->drm_len[lane];
    if (len < 1u || len > SKR_SEQ_STEPS) len = 16u;
    bit = (uint8_t)(1u << lane);
    m->eucl[lane].enabled = 0u;

    for (i = 0u; i < SKR_SEQ_STEPS; i++) {
        uint32_t s = i & 15u;
        uint32_t r = mod_rng(&m->rng);
        uint32_t p = 0u;
        uint8_t hit = 0u;
        if (i < len) {
            if (lane == 0u) {
                /* BD: strong on quarter beats, dark syncopated offbeats on 3/6/10/14 */
                if ((s & 3u) == 0u) p = 75u;
                else if (s == 3u || s == 6u || s == 10u || s == 14u) p = 32u;
                else p = 8u;
            } else if (lane == 1u) {
                /* SD: crisp 4 & 12 anchors + subtle ghost notes */
                if (s == 4u || s == 12u) p = 82u;
                else if (s == 7u || s == 9u || s == 15u) p = 28u;
                else p = 6u;
            } else if (lane == 2u) {
                /* CH: rhythmic offbeats and crisp 16th pockets */
                if ((s & 1u) == 1u) p = 68u;
                else if ((s & 3u) == 2u) p = 52u;
                else p = 24u;
            } else if (lane == 3u) {
                /* OH: driving offbeats (2, 6, 10, 14), avoids downbeat clutter */
                if ((s & 3u) == 2u) p = 48u;
                else p = 10u;
            } else if (lane == 4u) {
                /* CP: backbeat 4/12 + dub delayed hits */
                if (s == 4u || s == 12u) p = 65u;
                else if (s == 15u) p = 22u;
                else p = 5u;
            } else {
                /* PC: polyrhythmic accents & syncopation */
                if (s == 0u || s == 3u || s == 6u || s == 11u || s == 14u) p = 42u;
                else p = 14u;
            }
            p = (p * (uint32_t)d) / 55u;
            if (p > 96u) p = 96u;
            hit = ((r % 100u) < p) ? 1u : 0u;
            if (hit && lane == 0u && s == 0u) m->drum_steps[i] |= (uint8_t)DRM_BIT_ACC;
        }
        if (hit) {
            m->drum_steps[i] |= bit;
            if (((r >> 8) & 7u) == 0u) m->drum_steps[i] |= (uint8_t)DRM_BIT_ACC;
        }
        /* beyond the lane length: leave it alone — those steps are the other banks, and the old clear
         * here silently wiped B/C/D whenever a 16-step lane was randomized */
    }
    /* Guarantee kick or snare stays anchored if density >= 35 and lane is BD/SD */
    if (lane == 0u && d >= 35u && !(m->drum_steps[0] & DRM_BIT_BD)) {
        m->drum_steps[0] |= (uint8_t)(DRM_BIT_BD | DRM_BIT_ACC);
    }
}

void skr_mod_rand_drums_full(skr_mod_t *m, uint8_t density)
{
    uint8_t l;
    if (!m) return;
    for (l = 0u; l < DRM_NUM_VOICES; l++) {
        skr_mod_rand_drum_lane(m, l, density);
    }
    /* Keep CH from colliding with OH on the exact same step */
    {
        uint32_t i;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            if (m->drum_steps[i] & DRM_BIT_OH) m->drum_steps[i] &= (uint8_t)~DRM_BIT_CH;
        }
    }
}

void skr_mod_load_style(skr_mod_t *m, skr_drums_t *drums, uint8_t style_id, uint8_t target)
{
    /* target: 0=SKRW, 1=DRUM, 2=BASS, 3=LEAD, 4+=ALL */
    uint32_t i;
    uint8_t st = (uint8_t)(style_id % SKR_NUM_STYLES);
    uint8_t kit = DRM_KIT_MINIMAL;
    uint8_t dl[6] = {16u, 16u, 16u, 16u, 16u, 16u};
    uint8_t tl[4] = {32u, 32u, 32u, 32u};
    if (!m) return;
    m->rand_style = st;

    if (st == 0u) { kit = DRM_KIT_MINIMAL; dl[5] = 12u; }
    else if (st == 1u) { kit = DRM_KIT_DRKTCH; dl[5] = 14u; }
    else if (st == 2u) { kit = DRM_KIT_DNBBRK; }
    else if (st == 3u) { kit = DRM_KIT_DUBTCH; dl[5] = 15u; }
    else if (st == 4u) { kit = DRM_KIT_INDUS; }
    else if (st == 5u) {
        kit = DRM_KIT_IDMGLC;
        dl[0] = 16u; dl[1] = 15u; dl[2] = 11u; dl[3] = 13u; dl[4] = 16u; dl[5] = 7u;
        tl[0] = 14u; tl[1] = 16u; tl[2] = 14u; tl[3] = 12u;
    } else if (st == 6u) {
        kit = DRM_KIT_AMBNT;
        dl[0] = 32u; dl[1] = 32u; dl[2] = 13u; dl[3] = 24u; dl[4] = 32u; dl[5] = 11u;
        tl[0] = 32u; tl[1] = 32u; tl[2] = 32u; tl[3] = 24u;
    } else {
        kit = DRM_KIT_ACIDHR; dl[5] = 12u;
    }

    if (drums && (target == 1u || target >= 4u)) {
        skr_drums_load_kit(drums, kit);
    }

    if (target == 0u || target >= 4u) {
        static const int8_t SK_NOTES[8][16] = {
            {0, 0, 7, 0, 3, 0, 12, 0, 0, 0, 7, 0, 5, 0, 10, 0},     /* MINIMAL */
            {0, 0, 0, 1, 0, 0, 7, 0, 0, 1, 0, 3, 0, 0, 8, 7},       /* DRKTECH */
            {0, 0, 7, 0, 10, 0, 3, 0, 0, 12, 7, 0, 5, 0, 1, 0},     /* DNB */
            {0, 0, 3, 0, 0, 7, 0, 10, 0, 0, 3, 0, 0, -2, 0, 0},     /* DUBTECH */
            {0, 0, 1, 0, 7, 0, 1, 0, 0, 0, 7, 1, 0, 12, 1, 0},      /* INDUS */
            {0, 7, 3, 10, 0, 12, 5, 0, 1, 8, 3, 12, 7, 0, 5, 10},   /* IDM */
            {0, 0, 0, 0, 7, 0, 0, 0, 3, 0, 0, 0, 10, 0, 0, 0},      /* AMBIENT */
            {0, 12, 0, 3, 7, 0, 10, 0, 0, 12, 1, 0, 7, 3, 12, 0}    /* ACID */
        };
        m->trk_len[0] = tl[0];
        m->eucl[6].enabled = (st == 5u) ? 1u : 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t s = i & 15u;
            uint8_t act = 0u;
            int8_t note = SK_NOTES[st][s];
            if (st == 6u) act = (i == 0u || i == 12u || i == 20u) ? 1u : 0u;
            else if (st == 3u) act = (s == 2u || s == 10u) ? 1u : 0u;
            else if (st == 5u) act = (i < 14u && (i == 0u || i == 3u || i == 5u || i == 8u || i == 11u)) ? 1u : 0u;
            else act = (s == 0u || s == 6u || s == 10u || (st == 4u && (s & 3u) == 0u)) ? 1u : 0u;
            if ((i >> 4) == 1u && s >= 12u) note = (int8_t)(note + 5);
            if ((i >> 4) == 3u && s >= 12u) note = (int8_t)(note + 7);
            m->steps[i].active = act;
            m->steps[i].note_offset = note;
            m->steps[i].flow_lock = (st == 5u && (i & 3u) == 0u) ? (int16_t)(300 + ((i * 53u) & 511u)) : -1;
            m->steps[i].stutter_lock = (st == 5u && i == 11u) ? 3u : 0u;
            m->steps[i].accent = (s == 0u || s == 10u) ? 1u : 0u;
        }
    }

    if (target == 1u || target >= 4u) {
        m->trk_len[1] = tl[1];
        for (i = 0u; i < DRM_NUM_VOICES; i++) {
            m->drm_len[i] = dl[i];
            m->eucl[i].enabled = 0u;
            m->eucl[i].steps = dl[i];
        }
        if (st == 5u) {
            /* IDM: genuine polymetric Euclidean groove across all 6 lanes */
            static const uint8_t idm_k[6] = {5u, 4u, 7u, 3u, 2u, 3u};
            static const uint8_t idm_r[6] = {0u, 3u, 0u, 2u, 4u, 1u};
            for (i = 0u; i < DRM_NUM_VOICES; i++) {
                m->eucl[i].enabled = 1u;
                m->eucl[i].pulses  = idm_k[i];
                m->eucl[i].steps   = dl[i];
                m->eucl[i].rot     = idm_r[i];
                skr_euclid_apply(m, (uint8_t)i);
            }
        } else {
            for (i = 0u; i < SKR_SEQ_STEPS; i++) {
                uint32_t s = i & 15u, bar = (i >> 4) & 3u;
                uint8_t dm = 0u;
                if (st == 0u) {
                    /* MINIMAL: surgical 4/4 kick, micro ghost snares, clean clap, crisp CH + polymetric PC */
                    if ((s & 3u) == 0u || (bar == 3u && s == 15u)) dm |= DRM_BIT_BD;
                    if ((bar & 1u) && (s == 7u || s == 11u)) dm |= DRM_BIT_SD;
                    if (bar == 3u && s == 14u) dm |= DRM_BIT_SD;
                    if (s == 4u || s == 12u) dm |= DRM_BIT_CP;
                    if ((s & 1u) == 1u || s == 2u || s == 10u) dm |= DRM_BIT_CH;
                    if (s == 2u || s == 10u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                    {
                        uint32_t ps = i % dl[5];
                        if (ps == 0u || ps == 3u || ps == 7u || ps == 10u) dm |= DRM_BIT_PC;
                    }
                    if (s == 0u || s == 12u) dm |= DRM_BIT_ACC;
                } else if (st == 1u) {
                    /* DRKTECH: warehouse 4/4 thump, driving offbeat OH, rolling CH, polymetric clang */
                    if ((s & 3u) == 0u || (bar == 3u && s == 3u)) dm |= DRM_BIT_BD;
                    if (s == 4u || s == 12u || ((bar & 1u) && s == 9u)) dm |= DRM_BIT_SD;
                    if ((s & 1u) == 1u) dm |= DRM_BIT_CH;
                    if ((s & 3u) == 2u) dm |= DRM_BIT_OH;
                    if (s == 4u || s == 12u || (bar == 3u && s == 15u)) dm |= DRM_BIT_CP;
                    {
                        uint32_t ps = i % dl[5];
                        if (ps == 0u || ps == 5u || ps == 10u) dm |= DRM_BIT_PC;
                    }
                    if (s == 0u || s == 8u || s == 12u) dm |= DRM_BIT_ACC;
                } else if (st == 2u) {
                    /* DNB: crisp two-step break + ghost snares + rolling 16th hats */
                    if (s == 0u || s == 10u || ((bar & 1u) && s == 6u) || (bar == 3u && s == 14u)) dm |= DRM_BIT_BD;
                    if (s == 4u || s == 12u || s == 7u || s == 9u || s == 15u) dm |= DRM_BIT_SD;
                    if (s != 4u && s != 12u && s != 7u) dm |= DRM_BIT_CH;
                    if (s == 2u || s == 8u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                    if (s == 12u) dm |= DRM_BIT_CP;
                    if ((bar & 1u) && (s == 14u || s == 15u)) dm |= DRM_BIT_PC;
                    if (s == 0u || s == 4u || s == 12u) dm |= DRM_BIT_ACC;
                } else if (st == 3u) {
                    /* DUBTECH: cavernous sub space + dub rim polymeter */
                    if (s == 0u || s == 10u || ((bar & 1u) && s == 6u)) dm |= DRM_BIT_BD;
                    if (s == 12u || ((bar & 1u) && s == 4u)) dm |= DRM_BIT_SD;
                    if (s == 2u || s == 5u || s == 7u || s == 10u || s == 13u || s == 15u) dm |= DRM_BIT_CH;
                    if (s == 6u || s == 14u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                    if (s == 12u) dm |= DRM_BIT_CP;
                    {
                        uint32_t ps = i % dl[5];
                        if (ps == 0u || ps == 3u || ps == 8u || ps == 11u) dm |= DRM_BIT_PC;
                    }
                    if (s == 0u) dm |= DRM_BIT_ACC;
                } else if (st == 4u) {
                    /* INDUS: cold stomping EBM */
                    if ((s & 3u) == 0u || (bar == 3u && (s == 14u || s == 15u))) dm |= DRM_BIT_BD;
                    if (s == 4u || s == 12u || s == 11u) dm |= DRM_BIT_SD;
                    if ((s & 1u) == 0u) dm |= DRM_BIT_CH;
                    if (s == 2u || s == 10u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                    if (s == 4u || s == 12u || s == 15u) dm |= DRM_BIT_CP;
                    if (s == 0u || s == 3u || s == 6u || s == 8u || s == 11u || s == 14u) dm |= DRM_BIT_PC;
                    if ((s & 3u) == 0u) dm |= DRM_BIT_ACC;
                } else if (st == 6u) {
                    /* AMBIENT: ultra-sparse deep pulses & distant clicks */
                    if (i == 0u || i == 18u) dm |= (DRM_BIT_BD | DRM_BIT_ACC);
                    if (i == 12u || i == 28u) dm |= DRM_BIT_SD;
                    {
                        uint32_t c = i % dl[2], p = i % dl[5];
                        if (c == 0u || c == 5u || c == 9u) dm |= DRM_BIT_CH;
                        if (i == 8u || i == 20u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                        if (p == 0u || p == 7u) dm |= DRM_BIT_PC;
                    }
                } else {
                    /* ACID: syncopated electro breakbeat */
                    if (s == 0u || s == 6u || s == 10u || (bar == 3u && s == 14u)) dm |= DRM_BIT_BD;
                    if (s == 4u || s == 12u) dm |= (DRM_BIT_SD | DRM_BIT_CP);
                    if (s == 2u || s == 5u || s == 7u || s == 9u || s == 11u || s == 13u || s == 15u) dm |= DRM_BIT_CH;
                    if (s == 2u || s == 10u) dm = (uint8_t)((dm & ~DRM_BIT_CH) | DRM_BIT_OH);
                    {
                        uint32_t ps = i % dl[5];
                        if (ps == 3u || ps == 8u || ps == 11u) dm |= DRM_BIT_PC;
                    }
                    if (s == 0u || s == 10u) dm |= DRM_BIT_ACC;
                }
                m->drum_steps[i] = dm;
            }
        }
    }

    if (target == 2u || target >= 4u) {
        static const int8_t BS_NOTES[8][16] = {
            {0, 0, 0, 0, 0, 0, 12, 0, 0, 0, 3, 0, 0, 7, 0, 10},       /* MINIMAL */
            {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 3, 0, 0, 0, 1, 0},         /* DRKTECH */
            {0, 0, 0, 3, 0, 1, 0, 0, 0, 0, 5, 3, 0, -2, 0, 1},        /* DNB */
            {0, 0, 0, 7, 0, 0, 3, 0, 0, 0, 0, 5, 0, -2, 0, 0},        /* DUBTECH */
            {0, 0, 12, 0, 0, 12, 1, 0, 0, 0, 12, 0, 3, 0, 7, 1},      /* INDUS */
            {0, 3, 7, 12, 1, 0, 10, 5, 0, -2, 3, 8, 7, 0, 0, 0},      /* IDM */
            {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},         /* AMBIENT */
            {0, 12, 0, 0, 3, 12, 7, 0, 0, 10, 0, 12, 1, 0, -2, 7}     /* ACID */
        };
        static const uint16_t BS_ACT_MASK[8] = {
            0x5455u, /* MINIMAL: 0,2,4,6,10,12,14 */
            0xD77Fu, /* DRKTECH: rolling 16th rumble */
            0x2D37u, /* DNB: heavy neuro bass phrasing */
            0x2449u, /* DUBTECH: sparse deep 808 drops */
            0xFFFFu, /* INDUS: machine 16ths */
            0x35B5u, /* IDM: clipped odd-length bass */
            0x0101u, /* AMBIENT: ultra-slow root drones */
            0xB6DBu  /* ACID: squelchy 303 phrasing */
        };
        static const uint16_t BS_SLD_MASK[8] = {
            0x4040u, 0x0420u, 0x0822u, 0x0040u, 0x0000u, 0x0410u, 0x0000u, 0x2424u
        };
        static const uint16_t BS_ACC_MASK[8] = {
            0x0041u, 0x0401u, 0x0401u, 0x0041u, 0x1111u, 0x0809u, 0x0001u, 0x1421u
        };
        m->trk_len[2] = tl[2];
        m->eucl[7].enabled = 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t s = i & 15u;
            uint8_t fl = ((BS_ACT_MASK[st] >> s) & 1u) ? (uint8_t)STEP_BASS_ACT : 0u;
            if (st == 6u) fl = (i == 0u || i == 16u) ? (uint8_t)STEP_BASS_ACT : 0u;
            if (fl && ((BS_SLD_MASK[st] >> s) & 1u)) fl |= STEP_BASS_SLIDE;
            if (fl && ((BS_ACC_MASK[st] >> s) & 1u)) fl |= STEP_BASS_ACC;
            m->bass_steps[i].flags = fl;
            m->bass_steps[i].note  = BS_NOTES[st][s];
        }
    }

    if (target == 3u || target >= 4u) {
        m->trk_len[3] = tl[3];
        m->eucl[8].enabled = 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t s = i & 15u;
            uint8_t fl = 0u;
            int8_t note = 0;
            if (st == 0u || st == 3u) {
                /* Dub minor chord stabs on offbeats */
                if ((i == 2u || i == 10u || i == 18u || i == 26u || i == 34u || i == 42u || i == 50u || i == 58u)) {
                    fl = STEP_LEAD_ACT | STEP_LEAD_CHORD;
                    note = (s == 10u) ? 5 : 0;
                }
            } else if (st == 1u || st == 4u) {
                if (s == 0u || s == 10u) {
                    fl = STEP_LEAD_ACT | STEP_LEAD_CHORD;
                    note = (s == 10u) ? 1 : 0;
                }
            } else if (st == 2u) {
                if (i == 0u || i == 26u || i == 32u || i == 58u) {
                    fl = STEP_LEAD_ACT | STEP_LEAD_CHORD;
                    note = (i >= 32u) ? 3 : 0;
                }
            } else if (st == 5u) {
                uint32_t ls = i % tl[3];
                if (ls == 0u || ls == 3u || ls == 7u || ls == 10u) {
                    fl = STEP_LEAD_ACT | (ls == 0u ? STEP_LEAD_CHORD : 0u);
                    note = (ls == 3u) ? 7 : ((ls == 7u) ? 10 : ((ls == 10u) ? 3 : 0));
                }
            } else if (st == 6u) {
                if (i == 0u || i == 12u) {
                    fl = STEP_LEAD_ACT | STEP_LEAD_CHORD;
                    note = (i == 12u) ? 3 : 0;
                }
            } else {
                if (s == 2u || s == 14u) {
                    fl = STEP_LEAD_ACT | STEP_LEAD_CHORD;
                    note = (s == 14u) ? 7 : 0;
                }
            }
            m->lead_steps[i].flags = fl;
            m->lead_steps[i].note  = note;
        }
    }
}

void skr_mod_init(skr_mod_t *m, uint32_t seed)
{
    uint32_t i;
    static const uint8_t DEF_PULSES[SKR_EUCL_SLOTS] = {4u, 2u, 8u, 2u, 2u, 3u, 6u, 7u, 3u};
    memset(m, 0, sizeof(*m));
    m->rng = seed ? seed : 0xA5A55A5Au;
    m->bpm = 120u;
    m->pat_len = 16u;
    m->swing = 0u;
    m->step_prob = 100u;
    m->bank_follow = 0u;
    m->chaos_drift = 0u;
    m->scale_id = SCALE_MINOR;
    m->rand_density = 50u;
    m->rand_style = 0u;

    for (i = 0u; i < DRM_NUM_VOICES; i++) m->drm_len[i] = 16u;
    for (i = 0u; i < 4u; i++)             m->trk_len[i] = 16u;
    for (i = 0u; i < SKR_EUCL_SLOTS; i++) {
        m->eucl[i].enabled = 0u;
        m->eucl[i].pulses  = DEF_PULSES[i];
        m->eucl[i].steps   = 16u;
        m->eucl[i].rot     = 0u;
    }

    /* Default LFO 1 & 2 */
    m->lfo[0].wave = LFO_WAVE_SINE;
    m->lfo[0].dst  = MOD_DST_FLOW;
    m->lfo[0].rate = 180u;
    m->lfo[0].depth = 0;

    m->lfo[1].wave = LFO_WAVE_TRI;
    m->lfo[1].dst  = MOD_DST_CUTOFF;
    m->lfo[1].rate = 320u;
    m->lfo[1].depth = 0;

    /* Default Env: DRONE mode so Skrewell breathes immediately */
    m->env.mode = ENV_MODE_GATE;    /* boot silent: DRONE made the Skrewell scream from power-on */
    m->env.attack = 80u;
    m->env.decay = 350u;
    m->env.sustain = 760u;
    m->env.release = 420u;
    m->env.env_to_flow = 180;
    m->env.level_q15 = 32767u;

    /* Default Arp */
    m->arp.mode = ARP_OFF;
    m->arp.div_idx = 2u; /* 1/16 */
    m->arp.octaves = 1u;
    m->arp.dir = 1;

    skr_mod_clear_all(m); /* Clean blank piano rolls on boot */
    m->seq_enabled = 1u;
}

void skr_mod_start_seq(skr_mod_t *m)
{
    uint32_t i;
    uint8_t safe_len;
    if (!m) return;
    safe_len = (m->pat_len >= 16u && m->pat_len <= SKR_SEQ_STEPS) ? m->pat_len : 32u;
    m->step_count = 0xFFFFFFFFu;
    m->seq_step = (uint8_t)(safe_len - 1u);
    for (i = 0u; i < DRM_NUM_VOICES; i++) {
        uint8_t dl = (m->drm_len[i] >= 1u && m->drm_len[i] <= SKR_SEQ_STEPS) ? m->drm_len[i] : 16u;
        m->drm_step[i] = (uint8_t)(dl - 1u);
    }
    for (i = 0u; i < 4u; i++) {
        uint8_t tl = (m->trk_len[i] >= 1u && m->trk_len[i] <= SKR_SEQ_STEPS) ? m->trk_len[i] : safe_len;
        m->trk_step[i] = (uint8_t)(tl - 1u);
    }
    m->step_acc = 100000u;
    m->seq_playing = 1u;
}

void skr_mod_trigger_env(skr_mod_t *m)
{
    m->env.stage = ENV_STAGE_ATK;
    m->env.gate_held = 1u;
}

void skr_mod_gen_track(skr_mod_t *m, uint32_t track_id)
{
    uint32_t i;
    uint8_t sc = m->scale_id ? m->scale_id : (uint8_t)SCALE_MINOR;
    uint8_t dens = (m->rand_density >= 10u && m->rand_density <= 100u) ? m->rand_density : 55u;

    if (track_id == 0u || track_id >= 4u) {
        uint32_t slen = (m->trk_len[0] >= 1u && m->trk_len[0] <= SKR_SEQ_STEPS) ? m->trk_len[0] : 16u;
        uint32_t pulses = 2u + ((slen * (uint32_t)dens) / 150u);
        uint32_t rot = mod_rng(&m->rng) % slen;
        uint32_t bucket = 0u;
        if (pulses > slen) pulses = slen;
        m->eucl[6].enabled = 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t r = mod_rng(&m->rng);
            if (i < slen) {
                uint32_t idx = (i + rot) % slen;
                bucket += pulses;
                if (bucket >= slen) { bucket -= slen; m->steps[idx].active = 1u; }
                else                 { m->steps[idx].active = 0u; }
                m->steps[idx].note_offset = skr_quantize_st((int32_t)(r % 25u) - 12, sc);
                m->steps[idx].accent = ((r >> 8) & 3u) == 0u ? 1u : 0u;
                m->steps[idx].flow_lock = ((r >> 12) & 7u) == 0u ? (int16_t)((r >> 16) & 1023u) : -1;
                m->steps[idx].stutter_lock = ((r >> 26) & 15u) == 0u ? (uint8_t)(1u + (r & 3u)) : 0u;
            }
            /* beyond the track length: the other banks stay as they are */
        }
    }

    if (track_id == 1u || track_id >= 4u) {
        skr_mod_rand_drums_full(m, dens);
    }

    if (track_id == 2u || track_id >= 4u) {
        static const int8_t dark_pool[8] = {0, 0, 0, 3, 5, 7, 10, -2};
        uint32_t blen = (m->trk_len[2] >= 1u && m->trk_len[2] <= SKR_SEQ_STEPS) ? m->trk_len[2] : 16u;
        m->eucl[7].enabled = 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t r = mod_rng(&m->rng);
            if (i < blen) {
                uint8_t hit = ((r % 100u) < dens) || (i == 0u);
                uint8_t fl = hit ? (uint8_t)STEP_BASS_ACT : 0u;
                if (hit && ((r >> 12) & 7u) == 0u) fl |= STEP_BASS_SLIDE;
                if (hit && (((r >> 16) & 7u) == 0u || i == 0u)) fl |= STEP_BASS_ACC;
                m->bass_steps[i].flags = fl;
                m->bass_steps[i].note = skr_quantize_st((int32_t)dark_pool[(r >> 4) & 7u] + (((r >> 8) & 3u) == 0u ? 12 : 0), sc);
            }
            /* beyond the track length: leave the other banks untouched */
        }
    }

    if (track_id == 3u || track_id >= 4u) {
        static const int8_t lead_pool[8] = {0, 3, 7, 10, 12, -5, 5, 0};
        uint32_t llen = (m->trk_len[3] >= 1u && m->trk_len[3] <= SKR_SEQ_STEPS) ? m->trk_len[3] : 16u;
        uint32_t lead_p = (dens * 45u) / 100u;
        if (lead_p < 12u) lead_p = 12u;
        m->eucl[8].enabled = 0u;
        for (i = 0u; i < SKR_SEQ_STEPS; i++) {
            uint32_t r = mod_rng(&m->rng);
            if (i < llen) {
                uint8_t act = ((r % 100u) < lead_p) || ((i & 15u) == 0u) ? 1u : 0u;
                m->lead_steps[i].flags = act ? (uint8_t)(STEP_LEAD_ACT | (((r >> 2) & 1u) ? STEP_LEAD_CHORD : 0u)) : 0u;
                m->lead_steps[i].note = skr_quantize_st((int32_t)lead_pool[(r >> 6) & 7u], sc);
            }
            /* beyond the track length: leave the other banks untouched */
        }
    }
}

void skr_mod_gen_pattern(skr_mod_t *m)
{
    skr_mod_gen_track(m, 0u);
}

void skr_mod_copy_bank(skr_mod_t *m, uint32_t track_id, uint32_t src_bank, int dst_bank)
{
    uint32_t sb = src_bank & 3u, b, i;
    uint32_t src_ofs = sb * 16u;
    for (b = 0u; b < 4u; b++) {
        uint32_t dst_ofs = b * 16u;
        if (b == sb) continue;
        if (dst_bank >= 0 && (uint32_t)dst_bank != b) continue;
        for (i = 0u; i < 16u; i++) {
            if (track_id == 0u || track_id >= 4u) m->steps[dst_ofs + i] = m->steps[src_ofs + i];
            if (track_id == 1u || track_id >= 4u) m->drum_steps[dst_ofs + i] = m->drum_steps[src_ofs + i];
            if (track_id == 2u || track_id >= 4u) m->bass_steps[dst_ofs + i] = m->bass_steps[src_ofs + i];
            if (track_id == 3u || track_id >= 4u) m->lead_steps[dst_ofs + i] = m->lead_steps[src_ofs + i];
        }
    }
}

void skr_mod_clear_track(skr_mod_t *m, uint32_t track_id)
{
    uint32_t i;
    if (!m) return;
    for (i = 0u; i < SKR_SEQ_STEPS; i++) {
        if (track_id == 0u || track_id >= 4u) {
            m->steps[i].active = 0u; m->steps[i].note_offset = 0; m->steps[i].flow_lock = -1;
            m->steps[i].stutter_lock = 0u; m->steps[i].accent = 0u; m->steps[i].gate = 0u; m->steps[i].prob = 0u;
        }
        if (track_id == 1u || track_id >= 4u) {
            m->drum_steps[i] = 0u;
            m->drum_plock[i].vel = 0u; m->drum_plock[i].ratchet = 0u;
            m->drum_plock[i].pitch = 0; m->drum_plock[i].prob = 0u;
        }
        if (track_id == 2u || track_id >= 4u) {
            m->bass_steps[i].flags = 0u; m->bass_steps[i].note = 0;
            m->bass_steps[i].gate = 0u; m->bass_steps[i].prob = 0u;
        }
        if (track_id == 3u || track_id >= 4u) {
            m->lead_steps[i].flags = 0u; m->lead_steps[i].note = 0;
            m->lead_steps[i].gate = 0u; m->lead_steps[i].prob = 0u;
        }
    }
    if (track_id == 0u)      m->eucl[6].enabled = 0u;
    else if (track_id == 1u) { for (i = 0u; i < 6u; i++) m->eucl[i].enabled = 0u; }
    else if (track_id == 2u) m->eucl[7].enabled = 0u;
    else if (track_id == 3u) m->eucl[8].enabled = 0u;
    else                     { for (i = 0u; i < SKR_EUCL_SLOTS; i++) m->eucl[i].enabled = 0u; }
}

void skr_mod_clear_all(skr_mod_t *m)
{
    skr_mod_clear_track(m, 4u);
    m->skrw_gate_rem = 0u;
    m->bass_gate_rem = 0u;
    m->lead_gate_rem = 0u;
    m->retrig_rem = 0u;
}

static void step_lfo(skr_lfo_t *l, uint32_t n_frames, uint32_t *rng)
{
    uint32_t r2 = ((uint32_t)l->rate * (uint32_t)l->rate) >> 6;
    uint32_t inc_per_frame = 4868u + r2 * 119u;
    uint32_t prev = l->phase;
    uint32_t ph = prev + inc_per_frame * n_frames;
    uint32_t top = ph >> 24;
    l->phase = ph;

    if (ph < prev) {
        l->sh_val = (int32_t)(mod_rng(rng) & 0xFFFFu) - 32768;
    }

    switch (l->wave) {
    case LFO_WAVE_SINE:
        l->out_q15 = SKR_SINE_Q15[top & 255u];
        break;
    case LFO_WAVE_TRI: {
        int32_t t = (int32_t)(ph >> 16);
        l->out_q15 = t < 32768 ? (t * 2 - 32767) : (98302 - t * 2);
        break;
    }
    case LFO_WAVE_SAW:
        l->out_q15 = (int32_t)(ph >> 16) - 32768;
        break;
    case LFO_WAVE_SQR:
        l->out_q15 = (ph < 0x80000000u) ? 32767 : -32767;
        break;
    default:
        l->out_q15 = l->sh_val;
        break;
    }
}

static void step_env(skr_env_t *env, uint32_t has_gate, uint32_t n_frames)
{
    uint32_t sus_q15 = ((uint32_t)env->sustain << 15) / 1023u;
    if (env->mode == ENV_MODE_DRONE) {
        env->level_q15 = 32767u;
        env->stage = ENV_STAGE_SUS;
        return;
    }
    if (env->mode == ENV_MODE_GATE) {
        if (has_gate && !env->gate_held) {
            env->gate_held = 1u;
            env->stage = ENV_STAGE_ATK;
        } else if (!has_gate && (env->gate_held || (env->stage != ENV_STAGE_IDLE && env->stage != ENV_STAGE_REL))) {
            env->gate_held = 0u;
            env->stage = ENV_STAGE_REL;
        }
    }

    switch (env->stage) {
    case ENV_STAGE_ATK: {
        uint32_t st = env_rate_step(env->attack, n_frames);
        env->level_q15 += st;
        if (env->level_q15 >= 32767u) {
            env->level_q15 = 32767u;
            env->stage = ENV_STAGE_DEC;
        }
        break;
    }
    case ENV_STAGE_DEC: {
        uint32_t st = env_rate_step(env->decay, n_frames);
        if (env->level_q15 > sus_q15 + st) {
            env->level_q15 -= st;
        } else {
            env->level_q15 = sus_q15;
            env->stage = (env->mode == ENV_MODE_TRIG) ? ENV_STAGE_REL : ENV_STAGE_SUS;
        }
        break;
    }
    case ENV_STAGE_SUS:
        env->level_q15 = sus_q15;
        break;
    case ENV_STAGE_REL: {
        uint32_t st = env_rate_step(env->release, n_frames);
        if (env->level_q15 > st) {
            env->level_q15 -= st;
        } else {
            env->level_q15 = 0u;
            env->stage = ENV_STAGE_IDLE;
        }
        break;
    }
    default:
        env->level_q15 = 0u;
        break;
    }
}

static void step_arp(skr_mod_t *m, const skr_engine_t *e, skr_synth_t *syn, uint32_t arp_div_smp)
{
    int8_t notes[27];
    uint32_t count = 0u, k;
    skr_arp_t *a = &m->arp;

    for (k = 0u; k < 27u; k++) {
        if ((m->held_mask >> k) & 1u) {
            notes[count++] = (int8_t)((int32_t)k - 12);
        }
    }
    if (!count || a->mode == ARP_OFF) {
        a->out_st = 0;
        return;
    }

    switch (a->mode) {
    case ARP_UP:
        a->cur_pos++;
        if (a->cur_pos >= count) {
            a->cur_pos = 0u;
            a->cur_oct = (uint8_t)((a->cur_oct + 1u) % (a->octaves ? a->octaves : 1u));
        }
        break;
    case ARP_DOWN:
        if (a->cur_pos == 0u) {
            a->cur_pos = (uint8_t)(count - 1u);
            a->cur_oct = (uint8_t)((a->cur_oct + 1u) % (a->octaves ? a->octaves : 1u));
        } else {
            a->cur_pos--;
        }
        break;
    case ARP_UPDOWN:
        if (count == 1u) {
            a->cur_pos = 0u;
            a->cur_oct = (uint8_t)((a->cur_oct + 1u) % (a->octaves ? a->octaves : 1u));
        } else {
            int32_t nxt = (int32_t)a->cur_pos + a->dir;
            if (nxt >= (int32_t)count) { a->dir = -1; nxt = (int32_t)count - 2; }
            else if (nxt < 0) { a->dir = 1; nxt = 1; a->cur_oct = (uint8_t)((a->cur_oct + 1u) % (a->octaves ? a->octaves : 1u)); }
            a->cur_pos = (uint8_t)nxt;
        }
        break;
    default: /* RANDOM / CHAOS */
        a->cur_pos = (uint8_t)(mod_rng(&m->rng) % count);
        a->cur_oct = (uint8_t)(mod_rng(&m->rng) % (a->octaves ? a->octaves : 1u));
        break;
    }

    if (a->cur_pos >= count) a->cur_pos = 0u;
    a->out_st = (int8_t)(notes[a->cur_pos] + (int8_t)(a->cur_oct * 12u));
    if (m->env.mode == ENV_MODE_TRIG) {
        skr_mod_trigger_env(m);
    }
    if (syn && m->arp_target == 1u && !(m->track_mute_mask & 4u)) {
        int32_t bnote = 41 + (int32_t)e->patch.transpose_st + (int32_t)a->out_st;
        if (bnote < 24) bnote = 24; else if (bnote > 84) bnote = 84;
        skr_synth_trig_bass(syn, (uint8_t)bnote, 0u, 0u);
        m->bass_gate_rem = (arp_div_smp * 5u) >> 3;
    } else if (syn && m->arp_target == 2u && !(m->track_mute_mask & 8u)) {
        int32_t lnote = 65 + (int32_t)e->patch.transpose_st + (int32_t)a->out_st;
        if (lnote < 36) lnote = 36; else if (lnote > 100) lnote = 100;
        skr_synth_trig_lead(syn, (uint8_t)lnote, 0u, m->scale_id);
        m->lead_gate_rem = (arp_div_smp * 3u) >> 2;
    }
}

/* Fire a drum hit (and its ratchet) now. Used both by the step block and by the pending path, so the
 * microtiming delay cannot diverge from the on-grid trigger. */
static void fire_drums(skr_mod_t *m, skr_drums_t *drums, uint8_t mask, uint8_t vel, int8_t pitch,
                       uint8_t ratchet, uint32_t step_smp)
{
    if (!drums || !mask) return;
    skr_drums_trigger_plock(drums, mask, vel, pitch);
    if (ratchet > 0u) {
        uint8_t rc = ratchet > 3u ? 3u : ratchet;
        uint32_t div = step_smp / (uint32_t)(rc + 1u);
        m->retrig_rem = rc;
        m->retrig_mask = mask;
        m->retrig_vel = vel;
        m->retrig_pitch = pitch;
        m->retrig_div = div < 180u ? 180u : div;
        m->retrig_acc = 0u;
    }
}

/* Per-step behaviour, one byte per step and track (it is the same field the P-lock editor calls PROB, so
 * conditions need no new storage and a 1.2.0 project keeps working):
 *   0        the global probability (STEP_PROB)
 *   1..9     10..90 %
 *   10        always (100 %)
 *   11..13   1:2 / 1:4 / 1:8 — plays on the first loop of every N
 *   14       PRE: only if this track played on the previous step
 *   15       NEI: only if it did NOT (the gap step)
 *   16       FILL: only while the momentary fill is held
 * A step can carry a probability or a condition, not both; that is the price of not adding a field. */
static uint8_t step_gate_ok(skr_mod_t *m, uint8_t code, uint8_t prev_hit)
{
    if (code == 0u || code == 10u) return 1u;
    if (code < 10u) return (uint8_t)((mod_rng(&m->rng) % 100u) < (uint32_t)code * 10u);
    if (code <= 13u) {
        uint32_t n = 2u << (code - 11u);                  /* 2, 4, 8 */
        uint32_t pl = m->pat_len ? m->pat_len : 16u;
        return (uint8_t)(((m->step_count / pl) % n) == 0u);
    }
    if (code == 14u) return prev_hit ? 1u : 0u;
    if (code == 15u) return prev_hit ? 0u : 1u;
    return m->fill_active ? 1u : 0u;                      /* 16: FILL */
}

void skr_mod_tick(skr_mod_t *m, skr_engine_t *e, skr_fx_t *fx,
                  skr_drums_t *drums, skr_synth_t *syn, uint32_t n_frames)
{
    uint32_t i;
    uint32_t bpm = m->bpm < 40u ? 40u : (m->bpm > 240u ? 240u : m->bpm);
    uint32_t base_16 = (44100u * 15u) / bpm;

    /* A delayed drum hit scheduled by the previous step: fire it (per voice, with its lane's values). */
    if (m->drum_pend_left) {
        if (m->drum_pend_left <= n_frames) {
            uint32_t v;
            m->drum_pend_left = 0u;
            for (v = 0u; v < DRM_NUM_VOICES; v++)
                if ((m->drum_pend_mask >> v) & 1u)
                    fire_drums(m, drums, (uint8_t)(1u << v), m->drum_pend_vel[v], m->drum_pend_pitch[v],
                               m->drum_pend_ratchet[v], base_16);
        } else {
            m->drum_pend_left = (uint16_t)(m->drum_pend_left - n_frames);
        }
    }
    uint32_t sw = m->swing > 50u ? 50u : m->swing;
    uint32_t sw_ofs = (base_16 * sw) / 150u;
    uint32_t step_16_smp = ((m->seq_step & 1u) == 0u) ? (base_16 + sw_ofs) : (base_16 - sw_ofs);
    uint32_t arp_div_smp = (44100u * 60u) / bpm;
    uint32_t safe_len = m->pat_len;
    uint32_t new_keys = m->held_mask & ~m->prev_held_mask;
    uint32_t has_gate = (m->held_mask != 0u) ? 1u : 0u;
    int32_t mod_pitch = 0, mod_cut = 0, mod_del = 0, mod_flow = 0, mod_tilt = 0, mod_drv = 0;
    int32_t mod_bass_cut = 0, mod_lead_cut = 0, arp_chaos_flow = 0;

    if (safe_len < 16u || safe_len > SKR_SEQ_STEPS) safe_len = 32u;
    if (step_16_smp < 256u) step_16_smp = 256u;

    if (m->arp.div_idx == 1u) arp_div_smp >>= 1;
    else if (m->arp.div_idx == 2u) arp_div_smp >>= 2;
    else if (m->arp.div_idx >= 3u) arp_div_smp >>= 3;

    if (new_keys) {
        if (m->env.mode == ENV_MODE_TRIG) skr_mod_trigger_env(m);
        if (m->arp.mode == ARP_OFF && m->arp_target == 0u) {
            uint32_t k;
            for (k = 0u; k < 27u; k++) {
                if ((new_keys >> k) & 1u) {
                    e->patch.transpose_st = (int8_t)((int32_t)k - 12);
                    break;
                }
            }
        }
    }
    m->prev_held_mask = m->held_mask;

    if (syn) {
        if (m->bass_gate_rem > 0u) {
            if (m->bass_gate_rem <= n_frames) {
                m->bass_gate_rem = 0u;
                skr_synth_rel_bass(syn);
            } else {
                m->bass_gate_rem -= n_frames;
            }
        }
        if (m->lead_gate_rem > 0u) {
            if (m->lead_gate_rem <= n_frames) {
                m->lead_gate_rem = 0u;
                skr_synth_rel_lead(syn, 0xFFu);
            } else {
                m->lead_gate_rem -= n_frames;
            }
        }
    }

    if (m->chaos_drift > 0u) {
        m->drift_acc += n_frames;
        if (m->drift_acc >= 22050u) {
            uint32_t r = mod_rng(&m->rng);
            uint32_t fn = r & 7u;
            uint32_t vc = (r >> 3) & 3u;
            int32_t span = 4 + (int32_t)(m->chaos_drift >> 5);
            int32_t delta = (int32_t)((r >> 8) % (uint32_t)(span * 2 + 1)) - span;
            int32_t nv = (int32_t)e->patch.bars[fn][vc] + delta;
            if (nv < 0) nv = 0; else if (nv > 1023) nv = 1023;
            e->patch.bars[fn][vc] = (uint16_t)nv;
            m->drift_acc = 0u;
        }
    }

    if (m->arp.mode != ARP_OFF && m->held_mask != 0u) {
        m->arp_acc += n_frames;
        if (m->arp_acc >= arp_div_smp) {
            m->arp_acc -= arp_div_smp;
            step_arp(m, e, syn, arp_div_smp);
        }
        if (m->arp.mode == ARP_CHAOS) {
            arp_chaos_flow = (int32_t)(mod_rng(&m->rng) & 255u) - 64;
        }
    } else {
        m->arp_acc = 0u;
        m->arp.out_st = 0;
    }

    if (drums && !(m->track_mute_mask & 2u)) {
        uint32_t fdiv = base_16 >> 1;
        if (fdiv < 128u) fdiv = 128u;
        if (m->fill_active || (drums->live_fx_mask & DRM_FX_FILL)) {
            m->fill_acc += n_frames;
            if (m->fill_acc >= fdiv) {
                m->fill_acc -= fdiv;
                skr_drums_trigger(drums, (uint8_t)(DRM_BIT_SD | DRM_BIT_CH | DRM_BIT_PC), 1u);
            }
        } else {
            m->fill_acc = 0u;
        }
        if (drums->live_fx_mask & DRM_FX_RATCHET) {
            drums->ratchet_acc += n_frames;
            if (drums->ratchet_acc >= fdiv) {
                drums->ratchet_acc -= fdiv;
                skr_drums_trigger(drums, (uint8_t)(1u << (drums->ratchet_lane % DRM_NUM_VOICES)), 1u);
            }
        } else {
            drums->ratchet_acc = 0u;
        }
        if (m->retrig_rem > 0u) {
            m->retrig_acc += n_frames;
            if (m->retrig_acc >= m->retrig_div) {
                m->retrig_acc -= m->retrig_div;
                m->retrig_rem--;
                skr_drums_trigger_plock(drums, m->retrig_mask, m->retrig_vel, m->retrig_pitch);
            }
        } else {
            m->retrig_acc = 0u;
        }
    } else {
        m->fill_acc = 0u;
        m->retrig_rem = 0u;
        if (drums) drums->ratchet_acc = 0u;
    }

    if (m->skrw_gate_rem > 0u) {
        if (m->skrw_gate_rem <= n_frames) m->skrw_gate_rem = 0u;
        else m->skrw_gate_rem -= n_frames;
    }

    /* Polymetric 64-Step 4-Track Sequencer clock */
    if (m->seq_playing) {
        uint8_t step_adv = 0u;
        if (m->ext_clk_active) {
            if (m->ext_step_pulse) {
                m->ext_step_pulse = 0u;
                step_adv = 1u;
            }
        } else {
            m->step_acc += n_frames;
            if (m->step_acc >= step_16_smp) {
                m->step_acc -= step_16_smp;
                if (m->step_acc >= step_16_smp) m->step_acc = 0u;
                step_adv = 1u;
            }
        }

        if (step_adv) {
            uint8_t pass;
            uint8_t hit_skrw = 0u, hit_drum = 0u, hit_bass = 0u, hit_lead = 0u;
            m->step_count++;
            m->seq_step = (uint8_t)(m->step_count % safe_len);
            for (i = 0u; i < 4u; i++) {
                uint8_t tl = (m->trk_len[i] >= 1u && m->trk_len[i] <= SKR_SEQ_STEPS) ? m->trk_len[i] : (uint8_t)safe_len;
                m->trk_step[i] = (uint8_t)(m->step_count % (uint32_t)tl);
            }
            for (i = 0u; i < DRM_NUM_VOICES; i++) {
                uint8_t dl = (m->drm_len[i] >= 1u && m->drm_len[i] <= SKR_SEQ_STEPS) ? m->drm_len[i] : 16u;
                m->drm_step[i] = (uint8_t)(m->step_count % (uint32_t)dl);
            }

            /* GLOBAL PROBABILITY is an ABSOLUTE filter over the whole pattern (a performance macro): it
             * thins every step, including the ones marked 100 % or carrying a trig condition. That is by
             * design — "play half of this pattern" must not be defeated by a single step — and it is why the
             * per-step code 10 does not bypass this line (audit note resolved by documentation, not code). */
            pass = (m->step_prob >= 100u) || ((mod_rng(&m->rng) % 100u) < m->step_prob);
            if (pass) {
                uint8_t sk_idx = m->trk_step[0] & 63u;
                uint8_t d_idx  = m->trk_step[1] & 63u;
                uint8_t b_idx  = m->trk_step[2] & 63u;
                uint8_t l_idx  = m->trk_step[3] & 63u;
                uint8_t b_len  = (m->trk_len[2] >= 1u && m->trk_len[2] <= SKR_SEQ_STEPS) ? m->trk_len[2] : (uint8_t)safe_len;
                uint8_t dm_out = 0u;
                uint8_t dacc   = (drums && (drums->live_fx_mask & DRM_FX_SLAM)) ? 1u : 0u;
                uint8_t lane_vel[DRM_NUM_VOICES], lane_rat[DRM_NUM_VOICES];
                int8_t  lane_pitch[DRM_NUM_VOICES];
                const skr_seq_step_t  *ss = &m->steps[sk_idx];
                const skr_bass_step_t *bs = &m->bass_steps[b_idx];
                const skr_lead_step_t *ls = &m->lead_steps[l_idx];

                /* Skrewell step trigger + gate + per-step prob */
                if (m->seq_enabled && !(m->track_mute_mask & 1u) && ss->active) {
                    if (step_gate_ok(m, ss->prob, m->last_hit[0])) {
                        hit_skrw = 1u;
                        uint32_t sg = step_16_smp;
                        if (ss->gate == 1u)      sg = step_16_smp >> 2;
                        else if (ss->gate == 2u) sg = step_16_smp >> 1;
                        else if (ss->gate == 3u) sg = step_16_smp;
                        else if (ss->gate == 4u) sg = step_16_smp << 1;
                        else if (ss->gate >= 5u) sg = step_16_smp << 2;
                        else                     sg = (step_16_smp * 3u) >> 2;
                        if (m->hold[0][sk_idx]) sg = (uint32_t)m->hold[0][sk_idx] * step_16_smp;
                        m->skrw_gate_rem = sg;
                        if (m->env.mode == ENV_MODE_TRIG) skr_mod_trigger_env(m);
                    }
                }

                /* Drum polymetric triggers + PER-LANE P-Locks (audit M-05): each voice reads the plock of
                 * the step of its own lane, so polymetric lanes keep their own velocity/pitch/prob. */
                for (i = 0u; i < DRM_NUM_VOICES; i++) {
                    uint8_t dstep = m->drm_step[i] & 63u;
                    uint8_t ds = m->drum_steps[dstep];
                    const skr_drum_plock_t *lp = &m->drum_plock_lane[i][dstep];
                    lane_vel[i] = 0u; lane_pitch[i] = 0; lane_rat[i] = 0u;
                    if ((ds >> i) & 1u) {
                        if (step_gate_ok(m, lp->prob, m->last_hit[1])) {
                            dm_out |= (uint8_t)(1u << i);
                            lane_vel[i] = lp->vel ? lp->vel : (uint8_t)((dacc || (ds & DRM_BIT_ACC)) ? 2u : 0u);
                            lane_pitch[i] = lp->pitch;
                            lane_rat[i] = lp->ratchet;
                        }
                    }
                }
                if (dm_out) hit_drum = 1u;
                if (drums && !(m->track_mute_mask & 2u) && dm_out) {
                    uint32_t dly = ((uint32_t)m->drm_nudge[d_idx] * step_16_smp) / 24u;
                    if (dly > 0u && dly < step_16_smp) {      /* delayed: schedule, fire on a later block */
                        m->drum_pend_left = (uint16_t)dly;
                        m->drum_pend_mask = dm_out;
                        for (i = 0u; i < DRM_NUM_VOICES; i++) {
                            m->drum_pend_vel[i]     = lane_vel[i];
                            m->drum_pend_pitch[i]   = lane_pitch[i];
                            m->drum_pend_ratchet[i] = lane_rat[i];
                        }
                    } else {
                        for (i = 0u; i < DRM_NUM_VOICES; i++)
                            if ((dm_out >> i) & 1u)
                                fire_drums(m, drums, (uint8_t)(1u << i), lane_vel[i],
                                           lane_pitch[i], lane_rat[i], step_16_smp);
                    }
                }

                /* Bass trigger + P-Lock prob & gate */
                if (syn && !(m->track_mute_mask & 4u) && (bs->flags & STEP_BASS_ACT)) {
                    if (step_gate_ok(m, bs->prob, m->last_hit[2])) {
                        hit_bass = 1u;
                        uint8_t nxt = (uint8_t)((b_idx + 1u) % b_len);
                        uint8_t leg = (m->bass_steps[nxt].flags & (STEP_BASS_ACT | STEP_BASS_SLIDE)) == (STEP_BASS_ACT | STEP_BASS_SLIDE);
                        int32_t bnote = 41 + (int32_t)e->patch.transpose_st +
                                        (int32_t)skr_quantize_st(bs->note, m->scale_id);
                        uint32_t bg;
                        if (bnote < 24) bnote = 24; else if (bnote > 84) bnote = 84;
                        skr_synth_trig_bass(syn, (uint8_t)bnote,
                                            (uint8_t)((bs->flags & STEP_BASS_ACC) ? 1u : 0u),
                                            (uint8_t)((bs->flags & STEP_BASS_SLIDE) ? 1u : 0u));
                        if (bs->gate == 1u)      bg = step_16_smp >> 2;
                        else if (bs->gate == 2u) bg = step_16_smp >> 1;
                        else if (bs->gate == 3u) bg = (step_16_smp * 15u) >> 4;
                        else if (bs->gate == 4u) bg = step_16_smp << 1;
                        else if (bs->gate >= 5u) bg = step_16_smp << 2;
                        else                     bg = leg ? ((step_16_smp * 10u) >> 3) : ((step_16_smp * 5u) >> 3);
                        if (m->hold[1][b_idx]) bg = (uint32_t)m->hold[1][b_idx] * step_16_smp;
                        m->bass_gate_rem = bg;
                    }
                }

                /* Lead trigger + P-Lock prob & gate */
                if (syn && !(m->track_mute_mask & 8u) && (ls->flags & STEP_LEAD_ACT)) {
                    if (step_gate_ok(m, ls->prob, m->last_hit[3])) {
                        hit_lead = 1u;
                        int32_t lnote = 65 + (int32_t)e->patch.transpose_st +
                                        (int32_t)skr_quantize_st(ls->note, m->scale_id);
                        uint32_t lg;
                        if (lnote < 36) lnote = 36; else if (lnote > 100) lnote = 100;
                        skr_synth_trig_lead(syn, (uint8_t)lnote,
                                            (uint8_t)((ls->flags & STEP_LEAD_CHORD) ? 1u : 0u), m->scale_id);
                        if (ls->gate == 1u)      lg = step_16_smp >> 2;
                        else if (ls->gate == 2u) lg = step_16_smp >> 1;
                        else if (ls->gate == 3u) lg = step_16_smp;
                        else if (ls->gate == 4u) lg = step_16_smp << 1;
                        else if (ls->gate >= 5u) lg = step_16_smp << 2;
                        else                     lg = (syn->lead_wave == LEAD_WAVE_FMBEL)
                                                      ? step_16_smp : ((step_16_smp * 3u) >> 2);
                        if (m->hold[2][l_idx]) lg = (uint32_t)m->hold[2][l_idx] * step_16_smp;
                        m->lead_gate_rem = lg;
                    }
                }
            }
            m->last_hit[0] = hit_skrw; m->last_hit[1] = hit_drum;
            m->last_hit[2] = hit_bass; m->last_hit[3] = hit_lead;
        }
        if (m->seq_enabled) {
            const skr_seq_step_t *st = &m->steps[m->trk_step[0] & 63u];
            int32_t raw_tr = (int32_t)m->arp.out_st + (st->active ? (int32_t)st->note_offset : 0);
            has_gate |= (m->skrw_gate_rem > 0u) ? 1u : 0u;
            e->mod_transpose = skr_quantize_st(raw_tr, m->scale_id);
            if (st->active && st->flow_lock >= 0) {
                mod_flow += st->flow_lock - (int32_t)e->patch.flow;
            }
            if (st->active && st->accent) {
                mod_flow += 180;
            }
            if (m->manual_live_fx == FX_LIVE_OFF && st->active && st->stutter_lock > 0u) {
                fx->live_mode = st->stutter_lock;
            } else {
                fx->live_mode = m->manual_live_fx;
            }
        } else {
            e->mod_transpose = skr_quantize_st(m->arp.out_st, m->scale_id);
            fx->live_mode = m->manual_live_fx;
        }
    } else {
        e->mod_transpose = skr_quantize_st(m->arp.out_st, m->scale_id);
        fx->live_mode = m->manual_live_fx;
    }

    for (i = 0; i < SKR_NUM_LFOS; i++) {
        int32_t val;
        step_lfo(&m->lfo[i], n_frames, &m->rng);
        val = (m->lfo[i].out_q15 * (int32_t)m->lfo[i].depth) >> 15;
        switch (m->lfo[i].dst) {
        case MOD_DST_FLOW:     mod_flow     += val; break;
        case MOD_DST_PITCH:    mod_pitch    += val; break;
        case MOD_DST_CUTOFF:   mod_cut      += val; break;
        case MOD_DST_DELAY:    mod_del      += val; break;
        case MOD_DST_TILT:     mod_tilt     += val; break;
        case MOD_DST_DRIVE:    mod_drv      += val; break;
        case MOD_DST_BASS_CUT: mod_bass_cut += val; break;
        case MOD_DST_LEAD_CUT: mod_lead_cut += val; break;
        default: break;
        }
    }

    step_env(&m->env, has_gate, n_frames);
    mod_flow += ((int32_t)m->env.level_q15 * (int32_t)m->env.env_to_flow) >> 15;
    if (m->flow_surge) mod_flow += 512;
    mod_flow += arp_chaos_flow;

    e->mod_pitch   = (int16_t)mod_pitch;
    e->mod_cutoff  = (int16_t)mod_cut;
    e->mod_delay   = (int16_t)mod_del;
    e->mod_flow    = (int16_t)mod_flow;
    e->mod_amp_q15 = (uint16_t)m->env.level_q15;

    fx->mod_tilt   = (int16_t)mod_tilt;
    fx->mod_drive  = (int16_t)mod_drv;

    if (syn) {
        syn->mod_bass_cut = (int16_t)mod_bass_cut;
        syn->mod_lead_cut = (int16_t)mod_lead_cut;
    }
}
