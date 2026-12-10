/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Melodee SMK-37 port: Copyright (C) 2026 Glenn Thomas Davis (glennonymous) */
/* Host test of the SMK-37 mapping arithmetic (firmware/src/smk_map.h): KEY VELOCITY, BEND RANGE, the vibrato, the
 * outer keys' places, the faders' soft takeover and values, FADER BANK B's tone labels.
 *   cc tests/smk_map_test.c */
#include <stdio.h>
#include <stdlib.h>
#include "../firmware/src/smk_map.h"

static int check(const char *what, int ok) { printf("smk map: %-84s %s\n", what, ok ? "ok" : "FAIL"); return !ok; }

int main(void)
{
    int bad = 0;
    uint32_t v, m, ok;

    ok = 1;                                                  /* KEY VELOCITY */
    for (v = 1; v <= 127u; v++) ok &= smk_vel(v, KV_DYNAMIC) == v;
    bad += check("DYNAMIC (the default, 0): as played; nothing measured plays 100 as the FM-1",
                 ok && KV_DYNAMIC == 0 && smk_vel(0, KV_DYNAMIC) == 100u);
    ok = 1;
    for (m = KV_SOFT; m <= KV_HARD; m++)
        for (v = 1; v <= 127u; v++) {
            uint32_t a = smk_vel(v, m), b = v < 127u ? smk_vel(v + 1u, m) : 127u;
            ok &= a >= 1u && a <= 127u && a <= b && (m == KV_SOFT ? a >= v : a <= v);
        }
    bad += check("SOFT above, HARD below the played velocity; both rising, 1..127, 127 stays 127",
                 ok && smk_vel(127, KV_SOFT) == 127u && smk_vel(127, KV_HARD) == 127u && smk_vel(1, KV_HARD) == 1u);
    bad += check("FIXED 64 / 100 / 127 whatever is played", smk_vel(1, KV_F64) == 64u && smk_vel(127, KV_F100) == 100u &&
                 smk_vel(30, KV_F127) == 127u && KV_N == 6);

    ok = 1;                                                  /* BEND RANGE */
    for (uint32_t i = 0; i < SMK_BEND_N; i++) {
        int32_t s = SMK_BEND_SEMIS[i], last = -0x7FFFFFFF;
        ok &= smk_bend_q8(8191, (uint32_t)s) == s * 256 && smk_bend_q8(-8192, (uint32_t)s) == -s * 256 &&
              smk_bend_q8(0, (uint32_t)s) == 0;
        for (int32_t b = -8192; b <= 8191; b += 7) { int32_t q = smk_bend_q8(b, (uint32_t)s); ok &= q >= last; last = q; }
    }
    bad += check("bend: the wheel's ends are exactly +-range, centre 0, rising, for every range", ok);
    ok = SMK_BEND_SEMIS[0] == 2u;
    for (uint32_t r = 0, seen = 0; r < SMK_BEND_N; r++) {
        ok &= SMK_BEND_ORDER[r] < SMK_BEND_N && !((seen >> SMK_BEND_ORDER[r]) & 1u);
        seen |= 1u << SMK_BEND_ORDER[r];
        if (r) ok &= SMK_BEND_SEMIS[SMK_BEND_ORDER[r]] > SMK_BEND_SEMIS[SMK_BEND_ORDER[r - 1u]];
    }
    bad += check("BEND RANGE: +-2 the default (0); the menu steps 1 2 3 4 5 7 12 in order", ok &&
                 SMK_BEND_SEMIS[SMK_BEND_ORDER[0]] == 1u && SMK_BEND_SEMIS[SMK_BEND_ORDER[SMK_BEND_N - 1u]] == 12u);

    {                                                        /* the vibrato */
        int32_t lo = 0, hi = 0, zero = 1;
        uint32_t ph = 0, step = smk_vib_step(32, 44100), n;
        for (n = 0; n < 4096u; n++) {
            int32_t q = smk_vib_q8(ph, 127);
            lo = q < lo ? q : lo;
            hi = q > hi ? q : hi;
            zero &= smk_vib_q8(ph, 0) == 0;
            ph += step;
        }
        double hz = (double)step / 4294967296.0 * 44100.0 / 32.0;
        printf("  vibrato %.2f Hz, %d..%d Q8 at the mod wheel's top\n", hz, lo, hi);
        bad += check("vibrato: 5.5 Hz, +-1/2 semitone (128 Q8) at the top, none at the bottom",
                     hz > 5.4 && hz < 5.6 && lo >= -128 && lo <= -126 && hi >= 126 && hi <= 128 && zero);
    }

    ok = 1;                                                  /* the outer keys (keybed 0..36, F3 = key 5) */
    for (uint32_t key = 0; key < 37u; key++) {
        uint32_t k = smk_outer_of_key(key, 5, 37);
        if (key >= 5u && key < 32u) { ok &= k == 0xFFu; continue; }
        ok &= k >= 27u && k < 37u && (int32_t)smk_outer_place(k) == (int32_t)key - 5;
    }
    bad += check("outer keys: C3..E3 and G#5..C6 are keys 27..36, each at its own place past F3..G5", ok &&
                 smk_outer_of_key(0, 5, 37) == 27u && smk_outer_of_key(36, 5, 37) == 36u &&
                 smk_outer_of_key(37, 5, 37) == 0xFFu);

    /* faders */
    bad += check("soft takeover: a fader away from the value changes nothing", !smk_pickup(10, 20, 100) &&
                 !smk_pickup(120, 110, 30));
    bad += check("soft takeover: picked up crossing the value, either way, or within 2 of it",
                 smk_pickup(90, 105, 100) && smk_pickup(110, 95, 100) && smk_pickup(97, 98, 100) &&
                 smk_pickup(103, 102, 100) && !smk_pickup(96, 97, 100));
    {
        static const int32_t R[][2] = {{0, 127}, {-64, 63}, {-63, 63}, {-36, 36}, {0, 100}, {0, 1}};
        ok = 1;
        for (uint32_t i = 0; i < sizeof R / sizeof R[0]; i++) {
            int32_t lo = R[i][0], hi = R[i][1], last = lo - 1;
            ok &= smk_fader_value(0, lo, hi) == lo && smk_fader_value(127, lo, hi) == hi;
            for (int32_t f = 0; f <= 127; f++) {
                int32_t val = smk_fader_value(f, lo, hi);
                ok &= val >= last && val >= lo && val <= hi;
                last = val;
            }
            for (int32_t val = lo; val <= hi; val++) {   /* the value's position: picked up at or right next to it */
                int32_t at = smk_fader_at(val, lo, hi), back = smk_fader_value(at, lo, hi);
                ok &= at >= 0 && at <= 127 && abs(back - val) <= (hi - lo + 126) / 127;
            }
        }
        bad += check("fader values: the ends exact, rising, and each value's position maps back to it", ok);
    }
    bad += check("FADER BANK B: the tone labels (CUT FREQ BRIT DCW TONE MLVL TOP SHIFT), nothing else",
                 smk_tone_label("CUT") && smk_tone_label("MLVL") && smk_tone_label("TONE") && smk_tone_label("SHIFT") &&
                 !smk_tone_label("RES") && !smk_tone_label("CUTX") && !smk_tone_label("CU") && !smk_tone_label(0));
    printf("%s\n", bad ? "SMK MAP TEST FAILED" : "smk map test passed");
    return bad != 0;
}
