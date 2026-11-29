/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* SAMPLER's Keys (PAD3 records: modules/kits/drum_kit.h, drum_real.c drk_key / drk_krun, kit_take.c rec_par) on a
 * simulated NOR flash: a Keys pad plays across the keyboard at its pitch (root, +- an octave), zones pick the pad (the
 * nearest root among the zones holding the key, else the nearest of all), the sustain loop runs while held, every
 * sample of it as the take decodes straight through (its seam eased), the ADSR shapes the level (attack, decay to
 * sustain, release to silence, velocity), the part's eight voices steal the released key before a held one, and a
 * PAD2 kit upgraded to PAD3 by the sound sheet (the host's rec_edit) plays its hits bit for bit as before. */
static unsigned char nor[0x100000];
#define REC_BASE ((const uint8_t *)nor)
#define RES_OK() 1
#define main hostsim_main
#include "hostsim.c"
#undef main
static void fm1_wdt_feed(void) {}
static uint8_t flash_ok = 1;
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, nor + off, n); return 0; }
static int st_erase(uint32_t off) { memset(nor + off, 0xFF, 4096); return 0; }
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) nor[off + i] &= ((const uint8_t *)src)[i];
    return 0;
}
#include "../firmware/src/storage.c"
#include "../firmware/src/rec_store.c"

static int fails;
static void check(const char *s, int ok) { printf("SAMPLER KEYS: %-84s %s\n", s, ok ? "ok" : "FAIL"); fails += !ok; }

static uint8_t rec[FS * 3u];
static int put(uint32_t s, const uint8_t *src, uint32_t len)
{
    st_stream_t w;
    int rc = rec_put_begin(&w, s, len);
    for (uint32_t off = 0; !rc && off < len; off += 256u)
        rc = rec_put_write(&w, src + off, len - off < 256u ? len - off : 256u);
    return rc ? rc : rec_put_commit(&w, s);
}
/* kit u's pad p: a steady sine of hz (period samples exact at 441), n samples, a Keys zone (root, lo..hi) with its
 * ADSR, looped from loop (0: none) to its end; 0 written */
typedef struct { uint8_t root, lo, hi; uint16_t att, dec, sus, rel; } zone_t;
static int key_pad(uint32_t u, uint32_t p, float hz, uint32_t n, uint32_t loop, zone_t z)
{
    static int16_t x[FS * 3u];
    drk_pad3_t H;
    dke_out_t o;
    for (uint32_t i = 0; i < n; i++) x[i] = (int16_t)(20000.0f * sinf(6.2831853f * hz * (float)i / (float)FS));
    memset(&H, 0, sizeof H);
    memset(rec, 0, sizeof rec);
    uint32_t bytes = dke_encode(x, n, 30, loop, (uint32_t *)(void *)(rec + DRK_PAD3_BYTES), &o);
    H.b.magic = DRK_PAD3_MAGIC; H.b.bytes = (uint16_t)DRK_PAD3_BYTES; H.b.pad = (uint8_t)p; H.b.codec = DRK_CODEC_LMS;
    H.b.n = n; H.b.inc = 32768u; H.b.gain = 1024u; H.b.out = 4096u; H.b.pivot = 4000u;
    drk_x_init(&H.x, n);
    H.x.mode = DRK_MODE_KEYS; H.x.root = z.root; H.x.lo = z.lo; H.x.hi = z.hi;
    H.x.att = z.att; H.x.dec = z.dec; H.x.sus = z.sus; H.x.rel = z.rel;
    if (loop) {
        H.b.loop_at = o.loop_at; H.b.loop_slice = o.loop_slice; memcpy(H.b.loop, o.loop, sizeof H.b.loop);
        H.x.lmode = DRK_LOOP_FWD;
    }
    memcpy(rec, &H, sizeof H);
    return put(u * MOD3_RPAD + p, rec, DRK_PAD3_BYTES + bytes);
}
/* kit u's pad p as Record kit's PAD2 makes it: a decaying sine (or a looped noise crash on pad 9) */
static uint32_t lcg;
static int32_t noise(void) { lcg = lcg * 1664525u + 1013904223u; return (int32_t)(lcg >> 16) - 32768; }
static int drum_pad(uint32_t u, uint32_t p)
{
    static int16_t x[FS * 2u];
    drk_pad_t H;
    dke_out_t o;
    uint32_t n = p == 9u ? FS * 2u : FS / 6u, loop = p == 9u ? n * 7u / 10u : 0u;
    float ph = 0.0f;
    lcg = 99u + p;
    for (uint32_t i = 0; i < n; i++) {
        float t = (float)i / (float)FS, v = p != 9u ? sinf(ph += 6.2831853f * (60.0f + 40.0f * (float)p + 80.0f * dlk_exp2(-t * 30.0f)) / (float)FS)
                                                    : (float)noise() / 32768.0f;
        x[i] = (int16_t)(v * 26000.0f * dlk_exp2(-t * (p == 9u ? 0.7f : 9.0f)));
    }
    memset(&H, 0, sizeof H);
    memset(rec, 0, sizeof rec);
    uint32_t bytes = dke_encode(x, n, 24, loop, (uint32_t *)(void *)(rec + DRK_PAD_BYTES), &o);
    H.magic = DRK_PAD_MAGIC; H.bytes = (uint16_t)DRK_PAD_BYTES; H.pad = (uint8_t)p; H.codec = DRK_CODEC_LMS;
    H.n = n; H.inc = 32768u; H.gain = 1024u; H.out = 4096u; H.ms = (uint16_t)(p == 9u ? 2400u : 0u); H.pivot = 4000u;
    if (loop) { H.loop_at = o.loop_at; H.loop_slice = o.loop_slice; H.dark = 2; memcpy(H.loop, o.loop, sizeof H.loop); }
    memcpy(rec, &H, sizeof H);
    return put(u * MOD3_RPAD + p, rec, DRK_PAD_BYTES + bytes);
}
static void kit(uint32_t u)
{
    host_tracks_init();
    for (uint32_t p = 0; p < NPART; p++)
        memset(trk[p].v, 0, NVOICE * sizeof *trk[p].v);
    eng_state_reset();
    host_preset(&trk[0], ENGI_SAMPLER, 0);
    trk[0].p[P_E0] = (int16_t)(DK_USER0 + u);
}
static void run(int32_t *buf, uint32_t nb)
{
    int32_t o[CTL];
    for (uint32_t i = 0; i < nb; i++) {
        track_render(&trk[0], o, CTL);
        if (buf) memcpy(buf + i * CTL, o, sizeof o);
    }
}
#define NB(ms) ((uint32_t)((ms) * (FS / 1000u) / CTL))
/* the pitch of y[a..b) from its rising zero crossings (Hz) */
static float pitch(const int32_t *y, uint32_t a, uint32_t b)
{
    uint32_t first = 0, last = 0, k = 0;
    for (uint32_t i = a + 1u; i < b; i++)
        if (y[i - 1u] < 0 && y[i] >= 0) { if (!k++) first = i; last = i; }
    return k > 1u ? (float)(k - 1u) * (float)FS / (float)(last - first) : 0.0f;
}
static int near(float f, float want) { return f > want * 0.99f && f < want * 1.01f; }
static int32_t peak(const int32_t *y, uint32_t a, uint32_t b)
{
    int32_t m = 0;
    for (uint32_t i = a; i < b; i++) m = abs(y[i]) > m ? abs(y[i]) : m;
    return m;
}
static uint32_t ms(uint32_t m) { return m * (FS / 1000u); }
static int voice_of(uint32_t note, int gate)
{
    for (uint32_t i = 0; i < NVOICE; i++)
        if (trk[0].v[i].active && trk[0].v[i].note == note && (!gate || trk[0].v[i].gate)) return (int)i;
    return -1;
}
static void hold(uint32_t note, uint32_t vel) { trk_note_on(&trk[0], note, vel); }
static void lift(uint32_t note) { trk_note_off(&trk[0], note); }

int main(void)
{
    static int32_t y[FS * 4u], a[FS * 6u], b[FS * 6u];
    const zone_t all = {60, 0, 127, 2, 0, 1000, 30};
    memset(nor, 0xFF, sizeof nor);
    rec_scan();                                  /* (the host's record calls: rec_hook) */

    {   /* pitch: a 441 Hz take at its root, an octave up and down, a fifth */
        int rc = key_pad(0, 0, 441.0f, FS, 0, all);
        static const struct { uint8_t note; float hz; } P[] = {{60, 441.0f}, {72, 882.0f}, {48, 220.5f}, {67, 660.75f}};
        uint32_t ok = 0;
        for (uint32_t k = 0; k < 4u; k++) {
            kit(0); hold(P[k].note, 110); run(y, NB(400u));
            float f = pitch(y, ms(50u), ms(350u));
            printf("SAMPLER KEYS:   key %u: %.2f Hz (want %.2f)\n", P[k].note, f, P[k].hz);
            ok += near(f, P[k].hz);
        }
        check("a Keys pad sounds at its root, +12, -12 and +7 at those pitches (zero crossings, 1 %)", !rc && ok == 4u);
        kit(0); hold(72, 110); run(y, NB(800u));
        uint32_t last = 0;
        for (uint32_t i = 0; i < ms(800u); i++) if (abs(y[i]) > 64) last = i;
        check("... an octave up the one-second take ends at half a second, held or not (no loop)",
              last > ms(480u) && last < ms(530u));
    }

    {   /* zones: 0..59 root 48, 60..127 root 72; then 0..50 / 70..127, the keys between to the nearest root */
        zone_t lo = {48, 0, 59, 2, 0, 1000, 30}, hi = {72, 60, 127, 2, 0, 1000, 30};
        int rc = key_pad(1, 0, 441.0f, FS, 0, lo) | key_pad(1, 1, 300.0f, FS, 0, hi);
        lo.hi = 50; hi.lo = 70;
        rc |= key_pad(2, 0, 441.0f, FS, 0, lo) | key_pad(2, 1, 300.0f, FS, 0, hi);
        static const struct { uint8_t u, note; float hz; } Z[] = {
            {1, 59, 832.62f}, {1, 60, 150.0f}, {1, 48, 441.0f}, {1, 84, 600.0f}, {2, 55, 660.75f}, {2, 62, 168.36f}};
        uint32_t ok = 0;
        for (uint32_t k = 0; k < 6u; k++) {
            kit(Z[k].u); hold(Z[k].note, 110); run(y, NB(300u));
            float f = pitch(y, ms(30u), ms(280u));
            printf("SAMPLER KEYS:   kit %u key %u: %.2f Hz (want %.2f)\n", Z[k].u + 1u, Z[k].note, f, Z[k].hz);
            ok += near(f, Z[k].hz);
        }
        check("zones: a key plays the zone holding it, from its root; between zones the nearest root", !rc && ok == 6u);
    }

    {   /* the sustain loop: a 0.3 s take looped from about its middle to its end, at the root, sample for sample */
        zone_t z = all;
        uint32_t n = ms(300u) + 37u;
        int rc = key_pad(3, 0, 441.0f, n, n / 2u, z);
        kit(3); run(0, 1u);
        drk_part_t *K = drk_of(&trk[0]);
        const drk_pad_t *H = K ? K->H[0] : 0;
        static int16_t full[FS];
        static int32_t out[FS * 2u];
        uint32_t lat = H ? H->loop_at : 0, lend = H ? drk_x(H)->lend : 0, differ = 0, seams = 0, worst_out = 0, step = 0;
        if (H) {
            drk_ch_t r, c;
            memset(&r, 0, sizeof r);
            r.list = K->L[0];
            drk_stream_start(&r, H);
            for (uint32_t i = 0; i < n; i++, r.idx++) full[i] = (int16_t)drk_next(&r);
            memset(&c, 0, sizeof c);
            c.inc = 65536u;                      /* (at its root: a sample a sample; Hermite at f 0 is z[1]) */
            c.key = 1;
            drk_start(&c, K, 0, H);
            for (uint32_t i = 0; i < FS * 2u; i += CTL) drk_krun(&c, out + i, CTL, 1);
            /* the take straight through to lend, then lat..lend over and over; out lags it two samples */
            uint32_t at = 0, since = 0xFFFFFu;
            int32_t maxd0 = 0;
            for (uint32_t i = 1; i < ms(100u); i++) maxd0 = abs(full[i] - full[i - 1u]) > maxd0 ? abs(full[i] - full[i - 1u]) : maxd0;
            for (uint32_t i = 2; i < FS * 2u; i++) {
                if (at >= lend) { step = (uint32_t)abs(full[lat] - full[lend - 1u]); at = lat; since = 0; seams++; }
                int32_t want = full[at++];
                if (since++ > 1000u) differ += out[i] != want;
                uint32_t d = (uint32_t)abs(out[i] - out[i - 1u]);
                worst_out = d > worst_out ? d : worst_out;
            }
            printf("SAMPLER KEYS:   loop %u..%u (%u passes): step at the seam %u, steepest output step %u (the sine's own %d)\n",
                   lat, lend, seams, step, worst_out, maxd0);
            check("the loop's passes: every sample past each seam's ease == the take decoded straight through",
                  !rc && seams > 10u && !differ && lat > 0u && lat < lend && lend == n);
            check("... its seam eased: no step steeper than the sine's own (+25 %) though the loop's is", step > (uint32_t)maxd0 * 2u &&
                  worst_out < (uint32_t)maxd0 * 5u / 4u);
        } else check("(the kit's loaded)", 0);
        kit(3); hold(60, 110); run(y, NB(1500u));
        check("held, a 0.3 s take sounds on through its loop for 1.5 s", peak(y, ms(1400u), ms(1500u)) > peak(y, ms(50u), ms(150u)) * 9 / 10);
        lift(60); run(y, NB(500u));
        check("... let go: its release, then silent", peak(y, ms(400u), ms(490u)) == 0);
    }

    {   /* the ADSR on a looped steady sine (seams at 300, 500, 700 .. ms): attack 100 ms, decay 100 ms to 50 %, release
         * 100 ms (to -60 dB); let go the loop stops and the take plays on to its end (at about 1100 ms) */
        zone_t z = {60, 0, 127, 100, 100, 500, 100};
        int rc = key_pad(4, 0, 441.0f, ms(300u), ms(100u), z);
        kit(4); hold(60, 127); run(a, NB(1000u)); lift(60); run(a + ms(1000u), NB(1000u));
        int32_t at50 = peak(a, ms(45u), ms(55u)), top = peak(a, ms(90u), ms(130u)), sus = peak(a, ms(600u), ms(680u)),
                rel50 = peak(a, ms(1045u), ms(1055u)), quiet = peak(a, ms(1150u), ms(1990u));
        printf("SAMPLER KEYS:   ADSR: 50 ms %d, top %d, sustain %d (%.2f), 50 ms released %.1f dB\n", at50, top, sus,
               (double)sus / top, 20.0 * log10((double)(rel50 > 0 ? rel50 : 1) / sus));
        check("attack linear (half way at 50 ms), decay to the sustain (50 % +- 5)", !rc && top > 4000 &&
              at50 > top * 4 / 10 && at50 < top * 6 / 10 && sus > top * 45 / 100 && sus < top * 55 / 100);
        check("release: -30 dB +- 4 half way through its 100 ms; past the take's end silent, the voice free",
              rel50 < sus / 20 && rel50 > sus / 50 &&
              quiet == 0 && voice_of(60, 0) < 0);
        kit(4); hold(60, 50); run(b, NB(800u));
        int32_t soft = peak(b, ms(600u), ms(800u));
        check("velocity to level: softer (50) sustains lower than 127", soft > 0 && soft < sus * 3 / 4);
    }

    {   /* eight voices: a released key's voice is the next one taken, before any held key's; the ninth held steals */
        zone_t z = {60, 0, 127, 2, 0, 1000, 600};
        int rc = key_pad(5, 0, 441.0f, ms(300u), ms(100u), z);
        kit(5);
        for (uint32_t k = 0; k < 8u; k++) { hold(60u + k, 100); run(y, 2u); }
        int all8 = 1;
        for (uint32_t k = 0; k < 8u; k++) all8 &= voice_of(60u + k, 1) >= 0;
        int v62 = voice_of(62, 1);
        lift(62); run(y, 4u);
        int ringing = voice_of(62, 0) == v62;
        hold(70, 100); run(y, 4u);
        int kept = voice_of(70, 1) == v62;
        for (uint32_t k = 0; k < 8u; k++) if (k != 2u) kept &= voice_of(60u + k, 1) >= 0;
        check("eight keys held on eight voices; one let go rings on, the next key takes its voice, the held all kept",
              !rc && all8 && v62 >= 0 && ringing && kept);
        hold(71, 100); run(y, NB(200u));
        uint32_t held = 0;
        for (uint32_t i = 0; i < NVOICE; i++) held += trk[0].v[i].active && trk[0].v[i].gate;
        int32_t d = 0, top = peak(y, 0, ms(200u));
        for (uint32_t i = 1; i < ms(200u); i++) d = abs(y[i] - y[i - 1u]) > d ? abs(y[i] - y[i - 1u]) : d;
        check("a ninth held key steals a held voice (the lowest kept), eight sound on, no click", held == 8u &&
              voice_of(71, 1) >= 0 && voice_of(60, 1) >= 0 && d < top / 4);
    }

    {   /* a PAD2 kit (Record kit's records) upgraded to PAD3 by the sound sheet: its hits bit for bit as before */
        static const uint8_t notes[] = {36, 49, 37, 38, 36, 49};
        int rc = drum_pad(6, 0) | drum_pad(6, 1) | drum_pad(6, 2) | drum_pad(6, 9);
        kit(6);
        for (uint32_t i = 0; i < sizeof notes; i++) { hold(notes[i], (uint8_t)(80u + i * 9u)); run(a + i * NB(300u) * CTL, NB(300u)); }
        run(a + sizeof notes * NB(300u) * CTL, NB(3000u));
        char lb[MOD3_RP_TEXT], v[MOD3_RP_TEXT];
        int32_t rows = drum_rec_par(6, 9, 0, 0, lb, v);
        int two = rows == 4 && !strcmp(lb, "Mode") && !strcmp(v, "Drums");   /* (its loop_at: Loop On, start, end) */
        drum_rec_par(6, 9, 0, 1, 0, v);
        int keys = !strcmp(v, "Keys") && drum_rec_par(6, 9, 0, 0, 0, 0) == 9;
        drum_rec_par(6, 9, 0, -1, 0, v);
        drum_rec_par(6, 0, 1, 1, 0, v);          /* (another pad: pad 9's header written first; pad 0's Loop On) */
        drum_rec_par(6, 0, 1, -1, 0, v);
        int crc = drum_rec_par(0, 0, MOD3_RP_COMMIT, 0, 0, 0);
        const drk_pad_t *h9 = drk_rec_head(6, 9), *h0 = drk_rec_head(6, 0), *h1 = drk_rec_head(6, 1);
        check("the sound sheet: PAD2 crash = Drums, loop on (4 rows); Keys 9 (Root, ADSR); back to Drums",
              !rc && two && keys && !strcmp(v, "Off"));
        check("committed: pads 9 and 0 now PAD3 records (checked), pad 1 untouched PAD2, the sheet's copy forgotten",
              !crc && h9 && drk_v3(h9) && drk_x(h9)->lmode == DRK_LOOP_FWD && h0 && drk_v3(h0) && !drk_x(h0)->lmode &&
              h1 && !drk_v3(h1) && !drk_ed.on);
        kit(6);
        for (uint32_t i = 0; i < sizeof notes; i++) { hold(notes[i], (uint8_t)(80u + i * 9u)); run(b + i * NB(300u) * CTL, NB(300u)); }
        run(b + sizeof notes * NB(300u) * CTL, NB(3000u));
        uint32_t n = (uint32_t)(sizeof notes * NB(300u) + NB(3000u)) * CTL, differ = 0;
        for (uint32_t i = 0; i < n; i++) differ += a[i] != b[i];
        check("... the kit's hits bit for bit as before (the crash's looped tail too)", differ == 0u && peak(a, 0, n) > 1000);
    }
    if (fails) { printf("SAMPLER KEYS: %d FAILED\n", fails); return 1; }
    printf("SAMPLER KEYS: all checks ok\n");
    return 0;
}
