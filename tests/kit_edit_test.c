/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Edit pad (mod_abi3.h host 8 rec_job: SAMPLER's kit_edit.c, the firmware's take calls rec_store.c / rec_card.c) on
 * card_ring_test.c's simulated NOR flash and FAT card: the edit's decoder is the player's sample for sample, from the
 * take's start and from any checkpoint (any sample reached again); SCAN's peaks and level; HEAR and SAVE: the trim and
 * level in the PAD3 header (the pad's sheet copy, then the host's rec_edit: the slices byte for byte), NORM finds the
 * trim's peak; REVERSE, FADE, CROP, CHOP decode, change and encode again within the encoder's error (a flash pad at
 * 30 dB, a card pad at 48 dB; a PAD3 record stays one), a pad reversed twice comes back; CHOP's slices land on the empty pads after it (equal ones, or one a hit, at the hits);
 * CROP frees the rest's flash; HEAR plays the trim; a job that runs out of room or fails to write leaves the old
 * record as it was (the store's copy on write, the card's TAKE.TMP). The time each job takes a second of audio. */
#define CARD_RING_LIB 1
#include "card_ring_test.c"
#include <time.h>

static int efails;
static void echeck(const char *s, int ok) { printf("PAD EDIT: %-92s %s\n", s, ok ? "ok" : "FAIL"); efails += !ok; }
static uint8_t emem[16384];                      /* (Record kit's take ring: the edit's RAM) */
static int16_t a0[LONG + 64u], a1[LONG + 64u], a2[LONG + 64u];
static mod_edit_v3 E;
static uint32_t waits;
static int32_t g_take;                           /* the take's level as SCAN read it (the encoder's overshoot: a few 0.1 dB) */
/* a job (or a call) on kit u's pad, run to its end as the main loop would: MOD3_ED_DONE or the error */
static int32_t ed(uint32_t u, uint32_t pad, uint32_t op, int32_t start, int32_t end, int32_t gain, int32_t a, int32_t b)
{
    E.slot = u; E.pad = pad; E.start = start; E.end = end; E.gain = gain; E.a = a; E.b = b;
    E.mem = emem; E.mem_n = sizeof emem;
    int32_t r = ENGINES[ENGI_SAMPLER]->rec_job(&E, op);
    for (uint32_t guard = 0; (r == MOD3_ED_MORE || r == MOD3_ED_WAIT) && guard < 10000000u; guard++) {
        if (r == MOD3_ED_WAIT) { waits++; run(0, 1u, 1u); }   /* (a block's time, the main loop's pass) */
        r = ENGINES[ENGI_SAMPLER]->rec_job(&E, MOD3_ED_STEP);
    }
    return r;
}
static const drk_pad_t *fhead(uint32_t s) { return rec_tab[s].n ? (const drk_pad_t *)(const void *)DRK_SEC(rec_list[rec_tab[s].at]) : 0; }
/* flash pad record s decoded through the player's channel */
static uint32_t fdecode(uint32_t s, int16_t *out)
{
    const drk_pad_t *H = fhead(s);
    drk_ch_t c;
    if (!H) return 0;
    memset(&c, 0, sizeof c);
    c.list = &rec_list[rec_tab[s].at];
    drk_stream_start(&c, H);
    for (uint32_t i = 0; i < H->n; i++) out[i] = (int16_t)drk_next(&c);
    return H->n;
}
/* card slot c's pad decoded from its file */
static uint32_t cdecode(uint32_t c, uint32_t pad, int16_t *out)
{
    int f = pad_file(c, pad);
    return f >= 0 ? decode_bytes(fs[f].d, out) : 0;
}
static double snr(const int16_t *a, const int16_t *b, uint32_t n) { return snr_db(a, b, n); }
static uint32_t pfree(void) { int f = st_project_free(); return f < 0 ? 0u : (uint32_t)f; }
/* hits: four bursts 0.3 s apart, a quiet tail between */
static uint32_t hits(int16_t *x, uint32_t at0)
{
    uint32_t n = FS * 3u / 2u;
    for (uint32_t i = 0; i < n + 64u; i++) x[i] = 0;
    for (uint32_t h = 0; h < 4u; h++)
        for (uint32_t i = 0; i < FS / 8u; i++) {
            float t = (float)i / (float)FS, v = ((float)noise() / 32768.0f * 0.6f + 0.4f * sinf(6.2831853f * 180.0f * t)) *
                      expf(-t * 30.0f);
            x[at0 + h * (FS * 3u / 10u) + i] = (int16_t)(v * 26000.0f);
        }
    return n;
}
static double secs(clock_t t0) { return (double)(clock() - t0) / CLOCKS_PER_SEC; }

int main(void)
{
    static uint8_t stage[FS * 4u];
    int room;
    memset(nor, 0xFF, sizeof nor);
    rec_scan();
    rec_take_stage(stage, sizeof stage);
    rcd_poll(0);
    echeck("SAMPLER edits its records (host 8 rec_job); a module without one leaves it 0",
           ENGINES[ENGI_SAMPLER]->rec_job != 0 && !ENGINES[ENGI_808]->rec_job);

    /* ---- a flash pad: KIT 1 pad 2 (44.1 kHz: a snare's place), 3 s of a steady chord ---- */
    const uint32_t P = 1u, S = P, N0 = FS * 3u;
    steady(src, N0, 0.7f);
    uint32_t r = take(0, P, src, N0, &room);
    uint32_t n = fdecode(S, a0);
    echeck("(a 3 s take on KIT 1's pad 2, 44.1 kHz)", r == MOD3_TK_KEPT && n > N0 - 512u && fhead(S)->inc == 32768u);

    {   /* the decoder: the player's, from the start and from any checkpoint */
        clock_t t0 = clock();
        int32_t rc = ed(0, P, MOD3_ED_SCAN, 0, 0, 0, 0, 0);
        double ts = secs(t0);
        uint32_t pk = 0, cpk = 0, ok = 1;
        for (uint32_t i = 0; i < n; i++) pk = (uint32_t)abs(a0[i]) > pk ? (uint32_t)abs(a0[i]) : pk;
        for (uint32_t c = 0; c < MOD3_ED_PEAKS; c++) {
            uint32_t m = 0;
            for (uint32_t i = c * n / MOD3_ED_PEAKS; i < (c + 1u) * n / MOD3_ED_PEAKS; i++) m = (uint32_t)abs(a0[i]) > m ? (uint32_t)abs(a0[i]) : m;
            ok &= E.peaks[c] == (uint8_t)(m >> 7);
            cpk = m > cpk ? m : cpk;
        }
        printf("PAD EDIT:   SCAN of %.1f s: %u checkpoints %u slices apart, %.2f ms a second of audio (host)\n",
               n / (double)FS, kd.cps, kd.cpk, ts * 1000.0 / (n / (double)FS));
        g_take = E.gain;
        echeck("SCAN: the take's level in 118 columns, its peak, the level it plays at (0 dB: the peak at full scale)",
               rc == MOD3_ED_DONE && ok && kd.peak == pk && cpk == pk && abs(E.gain) <= 3 && kd.scanned);
        uint32_t exact = 1;
        for (uint32_t t = 0; t < 200u; t++) {    /* (samples anywhere, out of order: through the checkpoints) */
            uint32_t p = (uint32_t)(noise() & 0x7FFFFFFF) % (n - 600u), m = 1u + (uint32_t)(noise() & 0x7FFF) % 500u;
            exact &= kd_pull(p, a1, m) == 0 && !memcmp(a1, a0 + p, m * 2u);
        }
        echeck("any sample reached again from its checkpoint: the player's, bit for bit (200 reads out of order)", exact);
        int32_t rh = ed(0, P, MOD3_ED_INFO, 0, 0, 0, 0, 0);
        echeck("INFO: the take's length, rate, trim (all of it), level", rh == MOD3_ED_DONE && E.n == n && E.rate == 44100u &&
               E.start == 0 && E.end == (int32_t)n && E.gain == g_take && !E.card);
    }

    {   /* HEAR: the pad struck plays from the trim's start, to its end, at its level */
        const int32_t st = FS / 2u + 123u, en = FS * 2u;
        int32_t rc = ed(0, P, MOD3_ED_HEAR, st, en, -60, 0, 0);
        uint32_t snap = 1;
        {   /* (the predictor kept at the slice: decoding on from there is the take from that sample) */
            drk_ch_t c;
            memset(&c, 0, sizeof c);
            c.list = &rec_list[rec_tab[S].at];
            const drk_padx_t *x = &drk_ed.h.x;
            drk_stream_start(&c, fhead(S));
            for (uint32_t k = 0; k < 4u; k++) { c.h[k] = x->th[k]; c.w[k] = x->tw[k]; }
            drk_seek(&c, drk_first(fhead(S)) + x->tslice);
            c.nleft = 0;
            for (uint32_t i = x->tstart; i < x->tstart + 2000u; i++) snap &= drk_next(&c) == a0[i];
        }
        const drk_padx_t *x = &drk_ed.h.x;
        echeck("HEAR: the pad's sheet copy (PAD3): the trim from its slice, the predictor there (decodes on exactly), end, level",
               rc == MOD3_ED_DONE && drk_ed.on && drk_v3(&drk_ed.h.b) && x->tstart <= (uint32_t)st && x->tstart + 58u > (uint32_t)st &&
               x->tend == (uint32_t)en && drk_ed.h.b.gain < fhead(S)->gain && !drk_v3(fhead(S)) && snap);
        static int32_t y[FS * 3u];
        kit_on(0);
        trk_note_on(&trk[0], pads_note(&trk[0], P), 110);
        run(y, FS * 3u / CTL, 0);
        uint32_t end = last_loud(y, FS * 3u, 64);
        echeck("... the pad struck sounds for the trim's length, then stops", end > (uint32_t)(en - st) - 600u &&
               end < (uint32_t)(en - st) + 600u);
        ed(0, P, MOD3_ED_DROP, 0, 0, 0, 0, 0);
        kit_on(0);
        trk_note_on(&trk[0], pads_note(&trk[0], P), 110);
        run(y, FS * 3u / CTL, 0);
        echeck("DROP: the audition gone, the pad whole again", !drk_ed.on && last_loud(y, FS * 3u, 64) > n - 1200u);
    }

    {   /* SAVE: the header alone (the host's rec_edit), a PAD2 take made a PAD3 one */
        const drk_pad_t *H = fhead(S);
        uint32_t g0 = H->gain, len0;
        static uint8_t old[FS * 4u], now[FS * 4u];
        st_hdr_t h;
        int copy = st_current(rec_pad_obj(S), &h);
        len0 = h.len;
        st_read_range(rec_pad_obj(S), (uint32_t)copy, 0, old, h.len);
        const int32_t st = FS / 4u + 77u, en = FS * 2u;
        clock_t t0 = clock();
        int32_t rc = ed(0, P, MOD3_ED_SAVE, st, en, 30, 0, 0);
        double ts = secs(t0);
        H = fhead(S);
        const drk_padx_t *x = drk_x(H);
        copy = st_current(rec_pad_obj(S), &h);
        st_read_range(rec_pad_obj(S), (uint32_t)copy, 0, now, h.len);
        uint32_t m = fdecode(S, a1);
        printf("PAD EDIT:   SAVE: %u -> %u bytes, %.2f ms a second of audio (host)\n", len0, h.len, ts * 1000.0 / (n / (double)FS));
        echeck("SAVE: PAD3, the trim (start at its slice, the predictor there), end and level in the header, slices byte for byte",
               rc == MOD3_ED_DONE && drk_v3(H) && H->bytes == DRK_PAD3_BYTES && H->n == n && x->tend == (uint32_t)en &&
               x->tstart <= (uint32_t)st && x->tstart + 58u > (uint32_t)st && x->tslice && fabs(H->gain / (double)g0 - pow(10.0, (30 - g_take) / 200.0)) < 0.01 &&
               h.len == len0 + 56u && !memcmp(now + DRK_PAD3_BYTES, old + DRK_PAD_BYTES, len0 - DRK_PAD_BYTES) && m == n &&
               !memcmp(a1, a0, (size_t)n * 2u) && !drk_ed.on);
        static int32_t y[FS * 3u];
        kit_on(0);
        trk_note_on(&trk[0], pads_note(&trk[0], P), 110);
        run(y, FS * 3u / CTL, 0);
        uint32_t end = last_loud(y, FS * 3u, 64);
        echeck("... struck: the trim plays (from its start to its end)", end + x->tstart > (uint32_t)en - 600u &&
               end + x->tstart < (uint32_t)en + 600u);
        int32_t ri = ed(0, P, MOD3_ED_SCAN, 0, 0, 0, 0, 0);
        int32_t g = E.gain;
        ed(0, P, MOD3_ED_INFO, 0, 0, 0, 0, 0);
        echeck("... read again: +3.0 dB, the trim", ri == MOD3_ED_DONE && g == 30 && E.start == (int32_t)x->tstart && E.end == en);
        rc = ed(0, P, MOD3_ED_SAVE, E.start, en, 30, 0, 0);
        echeck("SAVE with nothing changed writes nothing", rc == MOD3_ED_DONE && st_current(rec_pad_obj(S), &h) == copy);
    }

    {   /* NORM: the trim's own peak to full scale */
        uint32_t pk = 0;
        for (uint32_t i = FS / 4u; i < FS / 2u; i++) pk = (uint32_t)abs(a0[i]) > pk ? (uint32_t)abs(a0[i]) : pk;
        int32_t rc = ed(0, P, MOD3_ED_NORM, FS / 4u, FS / 2u, 30, 0, 0);
        double want = 200.0 * log10((double)kd.peak / pk);
        echeck("NORM: the gain that brings the trim's peak to full scale (nothing written)", rc == MOD3_ED_DONE &&
               fabs(E.gain - want) < 1.0 && fhead(S)->gain == kd_gain(30));
    }

    {   /* REVERSE: backwards, within the encoder's error; twice: back again */
        uint32_t f0 = pfree();
        clock_t t0 = clock();
        int32_t rc = ed(0, P, MOD3_ED_REVERSE, 1000, (int32_t)n - 2000, 30, 0, 0);
        double tr = secs(t0);
        uint32_t m = fdecode(S, a1);
        for (uint32_t i = 0; i < n; i++) a2[i] = a0[n - 1u - i];
        double q = snr(a2, a1, n);
        printf("PAD EDIT:   REVERSE of %.1f s (flash, 30 dB): %.1f dB against the reversed take, %.1f ms a second of audio (host), %u sectors -> %u free\n",
               n / (double)FS, q, tr * 1000.0 / (n / (double)FS), f0, pfree());
        echeck("REVERSE: the take backwards (decoded a segment at a time from its checkpoints), near the encoder's 30 dB",
               rc == MOD3_ED_DONE && m == n && q > 24.0 && fhead(S)->gain == kd_gain(30));
        echeck("... a PAD3 record still (its own fields kept), the trim the whole new take", drk_v3(fhead(S)) &&
               drk_x(fhead(S))->root == 60u && drk_x(fhead(S))->hi == 127u && !drk_x(fhead(S))->tstart &&
               drk_x(fhead(S))->tend == n && !drk_pad_head(fhead(S)));
        echeck("... the trim turned round with it", E.start == 2000 && E.end == (int32_t)n - 1000);
        rc = ed(0, P, MOD3_ED_REVERSE, 0, (int32_t)n, 30, 0, 0);
        m = fdecode(S, a2);
        double q2 = snr(a0, a2, n);
        printf("PAD EDIT:   reversed twice: %.1f dB against the take\n", q2);
        echeck("... reversed again: the take back (two generations of the encoder)", rc == MOD3_ED_DONE && m == n && q2 > 22.0);
        memcpy(a0, a2, n * 2u);                  /* (the take now) */
    }

    {   /* FADE: in at the trim's start, out at its end */
        const int32_t st = 4410, en = (int32_t)n - 4410, fa = 441 * 10, fb = 441 * 50;
        clock_t t0 = clock();
        int32_t rc = ed(0, P, MOD3_ED_FADE, st, en, 30, fa, fb);
        double tf = secs(t0);
        uint32_t m = fdecode(S, a1), ok = m == n;
        for (uint32_t i = 0; i < n; i++) {
            double g = i < (uint32_t)st ? 0.0 : i < (uint32_t)(st + fa) ? (double)(i - st) / fa : 1.0;
            if (i >= (uint32_t)en) g = 0.0;
            else if (i + fb >= (uint32_t)en) g = fmin(g, (double)(en - 1 - (int32_t)i) / fb);
            a2[i] = (int16_t)lrint(a0[i] * g);
        }
        double q = snr(a2, a1, n);
        int32_t edge = 0;
        for (uint32_t i = 0; i < (uint32_t)st; i++) edge = abs(a1[i]) > edge ? abs(a1[i]) : edge;
        for (uint32_t i = (uint32_t)en; i < n; i++) edge = abs(a1[i]) > edge ? abs(a1[i]) : edge;
        printf("PAD EDIT:   FADE in 10 ms, out 50 ms: %.1f dB against the faded take, outside %d, %.1f ms a second of audio (host)\n",
               q, edge, tf * 1000.0 / (n / (double)FS));
        echeck("FADE: a ramp up from the trim's start, down to its end, near silent outside", rc == MOD3_ED_DONE && ok &&
               q > 24.0 && edge < 200);
        memcpy(a0, a1, n * 2u);
    }

    {   /* CROP: the trim alone, the rest's flash freed */
        const int32_t st = FS / 2u, en = FS;
        uint32_t s0 = rec_tab[S].n;
        clock_t t0 = clock();
        int32_t rc = ed(0, P, MOD3_ED_CROP, st, en, 30, 0, 0);
        double tc = secs(t0);
        uint32_t m = fdecode(S, a1);
        double q = snr(a0 + st, a1, (uint32_t)(en - st));
        printf("PAD EDIT:   CROP 0.5 s of %.1f s: %.1f dB, %u -> %u sectors, %.1f ms a second of audio (host)\n", n / (double)FS, q, s0,
               rec_tab[S].n, tc * 1000.0 / ((en - st) / (double)FS));
        echeck("CROP: the trim's samples alone, near 30 dB; the trim the whole take now; its sectors fewer", rc == MOD3_ED_DONE &&
               m == (uint32_t)(en - st) && q > 24.0 && E.start == 0 && E.end == en - st && rec_tab[S].n < s0);
    }

    {   /* CHOP: four equal slices onto the empty pads after it; then at its hits */
        hits(src, 2000u);
        uint32_t nh = FS * 3u / 2u;
        r = take(0, 8, src, nh, &room);
        uint32_t m = fdecode(8, a0), ok = 1, at = 0;
        take(0, 10u, src, FS / 4u, &room);
        clock_t t0 = clock();
        int32_t rc = ed(0, 8, MOD3_ED_CHOP, 0, (int32_t)m, 0, 4, 0);
        double tc = secs(t0);
        static const uint32_t to[4] = {9, 11, 12, 13};
        for (uint32_t k = 0; k < 4u; k++) {
            uint32_t l = fdecode(to[k], a1), want = (uint32_t)(((k + 1u) * m) / 4u) - (uint32_t)((k * m) / 4u);
            ok &= l == want && fhead(to[k])->pad == to[k] && snr(a0 + at, a1, l) > 22.0;
            at += l;
        }
        printf("PAD EDIT:   CHOP 4 of %.2f s: %.1f ms a second of audio (host)\n", m / (double)FS, tc * 1000.0 / (m / (double)FS));
        echeck("CHOP 4: four equal slices on the empty pads after it (10, 12, 13, 14: 11 has a take), the source as it was",
               r == MOD3_TK_KEPT && rc == MOD3_ED_DONE && ok && at == m && E.made == (1u << 9 | 1u << 11 | 1u << 12 | 1u << 13) &&
               fdecode(8, a1) == m && !memcmp(a1, a0, m * 2u));
        for (uint32_t k = 0; k < 4u; k++) rec_delete_pad(to[k]);
        rc = ed(0, 8, MOD3_ED_CHOP, 0, (int32_t)m, 0, 0, 0);
        uint32_t near = 1, nmade = 0;
        for (uint32_t p = 0; p < 16u; p++) if (E.made >> p & 1u) nmade++;
        at = 0;
        for (uint32_t k = 0, p = 9; p < 16u && k < nmade; p++) {
            if (!(E.made >> p & 1u)) continue;
            uint32_t l = fdecode(p, a1);
            if (k) near &= at <= 2000u + k * (FS * 3u / 10u) && at + 300u >= 2000u + k * (FS * 3u / 10u);
            at += l; k++;
        }
        printf("PAD EDIT:   CHOP at hits: %u slices\n", nmade);
        echeck("CHOP at hits: a slice a hit (four), each cut within 7 ms before its hit", rc == MOD3_ED_DONE && nmade == 4u && near);
        for (uint32_t p = 9; p < 16u; p++) if (E.made >> p & 1u) rec_delete_pad(p);
        uint32_t fill = 0;
        for (uint32_t p = 0; p < 16u; p++)
            if (p != 8u && !rec_tab[p].n) { take(0, p, src, FS / 4u, &room); fill++; }
        rc = ed(0, 8, MOD3_ED_CHOP, 0, (int32_t)m, 0, 4, 0);
        echeck("CHOP with no empty pads: No room, nothing written", rc == -(int32_t)MOD3_TK_ROOM && fill > 0u);
        for (uint32_t p = 0; p < 16u; p++) if (p != 8u && p != P) rec_delete_pad(p);
    }

    {   /* a job that fails leaves the old record: a stage too small for it */
        uint32_t m = fdecode(S, a0), f0 = pfree();
        rec_take_stage(stage, 1024u);
        int32_t rc = ed(0, P, MOD3_ED_REVERSE, 0, (int32_t)m, 30, 0, 0);
        rec_take_stage(stage, sizeof stage);
        echeck("REVERSE with no room for it: No room, the old record plays as it was, the store as it was",
               rc == -(int32_t)MOD3_TK_ROOM && fdecode(S, a1) == m && !memcmp(a0, a1, m * 2u) && pfree() == f0);
    }

    /* ---- a card pad: card kit KIT 001's pad 1, 6 s ---- */
    {
        kit_on(0);
        int32_t c = rck_new();
        uint32_t nc = steady(src, FS * 6u, 0.8f);
        kit_on(8);
        r = take(8, 0, src, nc, &room);
        uint32_t m = cdecode((uint32_t)c, 0, a0);
        echeck("(a 6 s take on a card kit's pad 1)", c == 0 && r == MOD3_TK_KEPT && m > nc - 600u);
        waits = 0;
        int32_t rc = ed(8, 0, MOD3_ED_SCAN, 0, 0, 0, 0, 0);
        uint32_t exact = 1, held = rings_held();
        for (uint32_t t = 0; t < 100u && rc == MOD3_ED_DONE; t++) {
            uint32_t p = (uint32_t)(noise() & 0x7FFFFFFF) % (m - 600u), k = 1u + (uint32_t)(noise() & 0x7FFF) % 500u;
            int32_t q;
            while ((q = kd_pull(p, a1, k)) == 1) run(0, 1u, 1u);
            exact &= q == 0 && !memcmp(a1, a0 + p, k * 2u);
        }
        echeck("SCAN on the card: its head from RAM, the rest through a ring the main loop fills (it waited), bit for bit",
               rc == MOD3_ED_DONE && waits > 0u && kd.card && exact && E.gain == 0);
        echeck("... the ring let go when the job ended", held == 0u);
        kd_unring();
        clock_t t0 = clock();
        rc = ed(8, 0, MOD3_ED_REVERSE, 0, (int32_t)m, 0, 0, 0);
        double tr = secs(t0);
        uint32_t l = cdecode(0, 0, a1);
        for (uint32_t i = 0; i < m; i++) a2[i] = a0[m - 1u - i];
        double q = snr(a2, a1, m);
        printf("PAD EDIT:   REVERSE of %.1f s on the card (48 dB): %.1f dB, %.1f ms a second of audio (host)\n", m / (double)FS, q,
               tr * 1000.0 / (m / (double)FS));
        echeck("REVERSE on the card: PAD01.MPD replaced (no TAKE.TMP left), within 3 dB of the take's own (48 dB asked), its head read again",
               rc == MOD3_ED_DONE && l == m && q > snr(src, a0, m) - 3.0 && fs_find("MELODEE/KITS/KIT 001/TAKE.TMP") < 0 &&
               rec_cpad[0].head && !memcmp(rec_cpad[0].head, fs[pad_file(0, 0)].d, RCK_HEAD) && rings_held() == 0u);
        rc = ed(8, 0, MOD3_ED_HEAR, FS, FS * 2u, 0, 0, 0);
        echeck("HEAR on the card: the sheet copy's trim, its slice past the head (a ring from there)", rc == MOD3_ED_DONE &&
               drk_ed.on && drk_ed.h.x.tstart <= FS && drk_ed.h.x.tstart + 58u > FS && drk_ed.h.x.tend == FS * 2u);
        static int32_t y[FS * 2u];
        for (uint32_t pass = 0; pass < 2u; pass++) {   /* past the head (1 s: waits silent for its ring), in it (10 ms) */
            const int32_t st = pass ? 441 : (int32_t)FS, en = FS * 3u / 2u;
            rc = ed(8, 0, MOD3_ED_HEAR, st, en, 0, 0, 0);
            uint32_t u0 = rec_rings->under;
            kit_on(8);
            trk_note_on(&trk[0], pads_note(&trk[0], 0), 110);
            run(y, FS * 2u / CTL, 1u);
            uint32_t end = last_loud(y, FS * 2u, 64), first = 0, s0 = drk_ed.h.x.tstart, len = (uint32_t)en - s0;
            while (first < FS * 2u && abs(y[first]) <= 64) first++;
            printf("PAD EDIT:   card audition from %.3f s: sound %u .. %u (%u samples, the trim %u)\n", s0 / (double)FS,
                   first, end, end - first, len);
            echeck(pass ? "... struck (a trim in the head): from its start to its end, the head then the ring, no underrun"
                        : "... struck (a trim 1 s in, past the head): a moment's silence, then the trim to its end, no underrun",
                   rc == MOD3_ED_DONE && s0 && s0 <= (uint32_t)st && first < 400u && end - first + 600u > len &&
                   end - first < len + 600u && rec_rings->under == u0);
        }
        ed(8, 0, MOD3_ED_DROP, 0, 0, 0, 0, 0);
        memcpy(a0, a1, m * 2u);
        fs_fail_writes = 3;
        rc = ed(8, 0, MOD3_ED_FADE, 0, (int32_t)m, 0, 4410, 4410);
        fs_fail_writes = -1;
        l = cdecode(0, 0, a1);
        echeck("a card write that fails: Not saved, PAD01.MPD as it was", rc == -(int32_t)MOD3_TK_FLASH && l == m &&
               !memcmp(a0, a1, m * 2u) && fs_find("MELODEE/KITS/KIT 001/TAKE.TMP") < 0);
        t0 = clock();
        rc = ed(8, 0, MOD3_ED_CHOP, FS, FS * 5u, 0, 8, 0);
        double tc = secs(t0);
        uint32_t ok = rc == MOD3_ED_DONE && E.made == 0x1FEu, at = FS;
        for (uint32_t p = 1; ok && p < 9u; p++) {
            uint32_t k = cdecode(0, p, a2);
            ok &= k == FS / 2u && snr(a0 + at, a2, k) > 34.0;
            at += k;
        }
        printf("PAD EDIT:   CHOP 8 of 4 s on the card: %.1f ms a second of audio (host)\n", tc * 1000.0 / 4.0);
        echeck("CHOP 8 on the card: eight half seconds onto pads 2..9, each a file of its own", ok);
    }

    if (efails) { printf("PAD EDIT: %d FAILED\n", efails); return 1; }
    printf("PAD EDIT: all checks ok\n");
    return 0;
}



