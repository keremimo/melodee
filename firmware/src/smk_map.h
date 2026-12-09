/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * SMK-37 port: Copyright (C) 2026 M. Geisler (genkigenki/makkuro), Glenn Thomas Davis (glennonymous) */
/* SMK-37 mapping arithmetic (smk_play.c, smk_panel.c): no state, no hardware, host-tested (tests/smk_map_test.c) */
#pragma once
#include <stdint.h>

/* KEY VELOCITY (the menu): 0 = the default, so untagged settings play as before */
enum { KV_DYNAMIC, KV_SOFT, KV_HARD, KV_F64, KV_F100, KV_F127, KV_N };
/* BEND RANGE (the menu): index 0 = the default, +-2; SMK_BEND_ORDER: the indices in order of size */
#define SMK_BEND_N 7u
static const uint8_t SMK_BEND_SEMIS[SMK_BEND_N] = {2, 1, 3, 4, 5, 7, 12};
static const uint8_t SMK_BEND_ORDER[SMK_BEND_N] = {1, 0, 2, 3, 4, 5, 6};

/* KEY VELOCITY on a played velocity v (1..127; 0: none measured, as the FM-1's 100) -> 1..127 */
static uint32_t smk_vel(uint32_t v, uint32_t mode)
{
    if (!v || v > 127u)
        v = 100u;
    switch (mode) {
    case KV_SOFT: v = 127u - (127u - v) * (127u - v) / 127u; break;   /* up the curve: lighter playing is louder */
    case KV_HARD: v = v * v / 127u; break;                            /* down the curve */
    case KV_F64: return 64u;
    case KV_F100: return 100u;
    case KV_F127: return 127u;
    default: break;
    }
    return v ? v : 1u;
}

/* the wheel's bend (-8192..8191) in Q8 semitones over +-semis: the ends are exactly +-semis */
static int32_t smk_bend_q8(int32_t b, uint32_t semis)
{
    return b * (int32_t)semis * 256 / (b < 0 ? 8192 : 8191);
}

/* the vibrato (5.5 Hz, up to +-1/2 semitone): the phase step per n samples at fs Hz (32-bit phase), and the
 * offset at phase ph for mod wheel mw 0..127, Q8 semitones (a triangle, +-128 at mw 127) */
static uint32_t smk_vib_step(uint32_t n, uint32_t fs) { return (uint32_t)((uint64_t)n * 5500u * 65536u / fs / 1000u) << 16; }
static int32_t smk_vib_q8(uint32_t ph, uint32_t mw)
{
    int32_t tri = (int32_t)(ph >> 16) - 32768;          /* -32768..32767 */
    tri = tri < 0 ? -tri : tri;                        /* 0..32768 */
    tri = tri * 2 - 32768;                             /* -32768..32768 */
    return tri * (int32_t)mw / 127 * 128 / 32768;
}

/* the keybed's outer keys as keys 27..36 (C3..E3: 27..31, G#5..C6: 32..36); 0xFF: one of the FM-1's 27 */
static uint32_t smk_outer_of_key(uint32_t key, uint32_t f3, uint32_t nkey)
{
    return key < f3 ? 27u + key : key >= f3 + 27u && key < nkey ? 32u + key - (f3 + 27u) : 0xFFu;
}
/* outer key 27..36 -> its place in the keys' map (kb_map: F3 = 0): -5..-1 (C3..E3), 27..31 (G#5..C6) */
static uint32_t smk_outer_place(uint32_t k) { return k < 32u ? (uint32_t)((int32_t)k - 32) : k - 5u; }

/* a fader's soft takeover: picked up once it reaches (crosses, or comes within 2 of) at, the parameter's value as a
 * fader position, moving from was to f */
static int smk_pickup(int32_t was, int32_t f, int32_t at)
{
    return (was <= at && f >= at) || (was >= at && f <= at) || (f - at) * (f - at) <= 4;
}
/* the fader's value for parameter range lo..hi at position f 0..127 (the ends exact), and back */
static int32_t smk_fader_value(int32_t f, int32_t lo, int32_t hi) { return lo + (f * (hi - lo) + 63) / 127; }
static int32_t smk_fader_at(int32_t v, int32_t lo, int32_t hi) { return hi > lo ? (v - lo) * 127 / (hi - lo) : 0; }

/* FADER BANK B: an engine parameter that is its tone (by its label) */
static int smk_tone_label(const char *l)
{
    static const char *const TONE[] = {"CUT", "FREQ", "BRIT", "DCW", "TONE", "MLVL", "TOP", "SHIFT"};
    for (uint32_t i = 0; l && i < sizeof TONE / sizeof TONE[0]; i++) {
        const char *a = l, *b = TONE[i];
        while (*a && *a == *b) { a++; b++; }
        if (*a == *b)
            return 1;
    }
    return 0;
}
