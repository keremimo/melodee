/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* A take into a kit's pad as it is recorded (the firmware's Record kit sheet drives it from USB audio: SAMPLER's
 * rec_stream): kit_take_core.c encodes it piece by piece and hands it to the host's take calls (mod_abi3.h host 6),
 * into a pad record of its own, so a take never copies the kit's other pads. */
#ifndef KT_ON
#define KT_ON MOD3_TAKE_ON                       /* (the host's take starts above it: tk_end's quiet take) */
#endif
#if MOD_SIDE                                     /* (the host's calls; a host build's built-in engine: its own) */
#define kt_h_card() (mod_host->version >= 7u && mod_host->size >= MOD3_HOST_SIZE(7u) && mod_host->take_card ? \
                     mod_host->take_card() : 0)
#define kt_h_write(off, p, n) mod_host->take_write(off, p, n)
#define kt_h_end(u, len) mod_host->take_end(u, len)
#define kt_h_abort() mod_host->take_abort()
#else
#define kt_h_card mod_h7_take_card
#define kt_h_write mod_h6_take_write
#define kt_h_end mod_h6_take_end
#define kt_h_abort mod_h6_take_abort
#endif
#include "drum_enc.c"
#include "kit_take_core.c"
_Static_assert(KM_NONE == MOD3_TK_NONE && KM_KEPT == MOD3_TK_KEPT && KM_QUIET == MOD3_TK_QUIET && KM_ROOM == MOD3_TK_ROOM &&
               KM_FLASH == MOD3_TK_FLASH, "a take's end as the host shows it");

/* SAMPLER's data records (mod_abi3.h host 6): a pad record it plays, a take into kit slot's pad as it comes, whether a
 * kit's pad has a take */
static int drum_rec_check(const uint8_t *secs, uint32_t nsec, uint32_t len) { return drk_pad_check(secs, nsec, len); }
static uint32_t drum_rec_stream(uint32_t u, uint32_t pad, const int16_t *x, uint32_t n, uint32_t op)
{
    uint32_t card = u >= DK_NUSER;               /* (a card kit's pad: its whole record on the card) */
    if (u >= DK_NUSER + DK_NCARD || pad >= DRK_NPAD || (card && !drk_rings))
        return KM_FLASH;
    switch (op) {
    case MOD3_TS_BEGIN:
        if (card && kt_h_card() <= 0)
            return KM_FLASH;
        tk_begin(u * DRK_NPAD + pad, pad, n, card);
        return KM_NONE;
    case MOD3_TS_FEED: return tk_feed(x, n);
    case MOD3_TS_END: return tk_end();
    default: tk_abort(); return KM_NONE;
    }
}
static int drum_rec_pad(uint32_t u, uint32_t pad)
{
    if (u >= DK_NUSER && u < DK_NUSER + DK_NCARD && pad < DRK_NPAD)
        return drk_cpad && !(drk_user_gen & 1u) && drk_cpad[(u - DK_NUSER) * DRK_NPAD + pad].head;
    return u < DK_NUSER && pad < DRK_NPAD && !(drk_user_gen & 1u) && drk_user[u * DRK_NPAD + pad].n;
}

/* ---- a pad record's sound settings on Record kit's sheet (mod_abi3.h host 8 rec_par): MODE (Drums, Keys), ROOT, LOOP
 * (its start and end), the Keys ADSR. The sheet's turns change a PAD3 copy of the pad's header (drk_ed: the hits read
 * it at once, drum_real.c drk_h); MOD3_RP_COMMIT writes it into the record (the host's rec_edit: the header, then the
 * record's slices as they were, a PAD2 record growing into a PAD3 one), MOD3_RP_DROP forgets it. A loop's start is a
 * slice's first sample (the predictor there found by decoding the take up to it), its end too */
#if MOD_SIDE
#define kt_h_read(s, o, d, n) (mod_host->version >= 8u && mod_host->size >= MOD3_HOST_SIZE(8u) && mod_host->rec_read ? \
                               mod_host->rec_read(s, o, d, n) : -1)
#define kt_h_edit(s, h, hn, k) (mod_host->version >= 8u && mod_host->size >= MOD3_HOST_SIZE(8u) && mod_host->rec_edit ? \
                                mod_host->rec_edit(s, h, hn, k) : -1)
#else
#define kt_h_read mod_h8_rec_read
#define kt_h_edit mod_h8_rec_edit
#endif
enum { KP_MODE, KP_ROOT, KP_LOOP, KP_LSTART, KP_LEND, KP_ATT, KP_DEC, KP_SUS, KP_REL, KP_N };
static struct {
    uint8_t dirty, u, pad;
    uint16_t sbytes;                             /* the stored record's header's bytes (what rec_edit skips) */
    uint32_t bat, bn;                            /* a card record's slices read into buf: the first's number, how many */
    uint32_t buf[128];
} kp;
/* slice k (from the record's first byte) of the record being edited, its two words into w; 0, -1 past it */
static TK_SIZE int kp_slice(uint32_t k, uint32_t *w)
{
    const drk_pad_t *h = drk_rec_head(kp.u, kp.pad);
    if (!h) return -1;
    if (kp.u < DK_NUSER) {
        const mod_rec_v3 *r = &drk_user[kp.u * DRK_NPAD + kp.pad];
        const uint32_t *s = drk_slice_at(&drk_list[r->at], r->n, k);
        if (!s) return -1;
        w[0] = s[0]; w[1] = s[1];
        return 0;
    }
    const mod_cpad_v3 *cp = &drk_cpad[(kp.u - DK_NUSER) * DRK_NPAD + kp.pad];
    if (k < cp->n) { w[0] = cp->head[2u * k]; w[1] = cp->head[2u * k + 1u]; return 0; }
    if (k < kp.bat || k >= kp.bat + kp.bn) {     /* (past the head: the card's file, 64 slices at a time) */
        kp.bn = 0;
        if (kt_h_read(kp.u * DRK_NPAD + kp.pad, k * 8u, kp.buf, sizeof kp.buf)) return -1;
        kp.bat = k; kp.bn = sizeof kp.buf / 8u;
    }
    w[0] = kp.buf[2u * (k - kp.bat)]; w[1] = kp.buf[2u * (k - kp.bat) + 1u];
    return 0;
}
/* the slice (from the take's first) whose first sample is the last at or before sample at (of n), *at that sample, st
 * the predictor there (h, w); 0, -1 the take unreadable */
static TK_SIZE int kp_find(uint32_t *at, uint32_t n, uint32_t *slice, int32_t *st)
{
    const drk_pad_t *h = drk_rec_head(kp.u, kp.pad);
    drk_ch_t c;
    uint32_t w[2], k = 0, idx = 0, first = h ? drk_first(h) : 0u;
    memset(&c, 0, sizeof c);
    c.w[2] = -(1 << 13); c.w[3] = 1 << 14;
    c.dry = 0;
    for (;;) {
        if (kp_slice(first + k, w)) return -1;
        uint32_t ns = DRK_NS[w[0] >> 30];
        if (idx + ns > *at || idx + ns >= n) break;
        c.src = w; c.end = w + 2; c.nleft = 0;
        for (uint32_t i = 0; i < ns; i++) (void)drk_next(&c);
        idx += ns;
        k++;
        if (!(k & 1023u)) DKE_WDT();
    }
    *at = idx; *slice = k;
    for (uint32_t i = 0; i < 4u; i++) { st[i] = c.h[i]; st[4u + i] = c.w[i]; }
    return 0;
}
static TK_SIZE void kp_put(const drk_pad3_t *h)  /* the sheet's copy, the hits read it at once */
{
    drk_ed.gen++;
    __asm__ volatile("" ::: "memory");
    drk_ed.h = *h;
    drk_ed.slot = (uint16_t)(kp.u * DRK_NPAD + kp.pad);
    drk_ed.on = 1;
    __asm__ volatile("" ::: "memory");
    drk_ed.gen++;
}
static TK_SIZE void kp_drop(void)
{
    drk_ed.gen++;
    __asm__ volatile("" ::: "memory");
    drk_ed.on = 0;
    __asm__ volatile("" ::: "memory");
    drk_ed.gen++;
    kp.dirty = 0;
}
/* the sheet's copy of kit u's pad (a PAD2 header made a PAD3 one: Drums, no trim, its looped tail a loop to the end);
 * 0, -1 no take */
static TK_SIZE int kp_open(uint32_t u, uint32_t pad)
{
    const drk_pad_t *h = drk_rec_head(u, pad);
    drk_pad3_t H;
    if (drk_ed.on && kp.u == u && kp.pad == pad) return 0;
    kp_drop();
    if (!h) return -1;
    kp.u = (uint8_t)u; kp.pad = (uint8_t)pad; kp.sbytes = h->bytes; kp.bn = 0;
    if (drk_v3(h)) {
        memcpy(&H, h, sizeof H);
    } else {
        memcpy(&H.b, h, sizeof H.b);
        drk_x_init(&H.x, h->n);
        H.b.magic = DRK_PAD3_MAGIC; H.b.bytes = (uint16_t)DRK_PAD3_BYTES;
        H.x.lmode = h->loop_at ? DRK_LOOP_FWD : DRK_LOOP_OFF;
    }
    kp_put(&H);
    return 0;
}
static TK_SIZE void kp_num(char *b, uint32_t v, const char *unit)
{
    char t[12];
    uint32_t k = 0, m = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u);
    while (k) b[m++] = t[--k];
    while (*unit && m < MOD3_RP_TEXT - 1u) b[m++] = *unit++;
    b[m] = 0;
}
static TK_SIZE void kp_ms(char *b, uint32_t ms)
{
    if (ms < 10000u) { kp_num(b, ms, " ms"); return; }
    kp_num(b, ms / 1000u, "");
    uint32_t m = 0;
    while (b[m]) m++;
    b[m++] = '.'; b[m++] = (char)('0' + ms / 100u % 10u);
    b[m++] = ' '; b[m++] = 's'; b[m] = 0;
}
static TK_SIZE void kp_str(char *b, const char *s) { uint32_t m = 0; while (s[m] && m < MOD3_RP_TEXT - 1u) { b[m] = s[m]; m++; } b[m] = 0; }
/* a time (ms) knob: finer near 0 */
static TK_SIZE uint32_t kp_ms_turn(uint32_t v, int32_t s, uint32_t max)
{
    int32_t step = v < 100u ? 1 : v < 1000u ? 10 : v < 10000u ? 100 : 1000, n = (int32_t)v + s * step;
    return n < 0 ? 0u : (uint32_t)n > max ? max : (uint32_t)n;
}
static TK_SIZE uint32_t kp_rows(const drk_pad3_t *H, uint8_t *id)
{
    uint32_t n = 0, keys = H->x.mode == DRK_MODE_KEYS;
    id[n++] = KP_MODE;
    if (keys) id[n++] = KP_ROOT;
    id[n++] = KP_LOOP;
    if (H->x.lmode) { id[n++] = KP_LSTART; id[n++] = KP_LEND; }
    if (keys) { id[n++] = KP_ATT; id[n++] = KP_DEC; id[n++] = KP_SUS; id[n++] = KP_REL; }
    return n;
}
/* a loop point turned s steps (a 256th of the take each, a slice at least): the slice there, its predictor */
static TK_SIZE void kp_loop_turn(drk_pad3_t *H, uint32_t which, int32_t s)
{
    uint32_t n = H->x.tend, step = n / 256u ? n / 256u : 1u, at, slice;
    int32_t st[8], t = (int32_t)(which == KP_LSTART ? H->b.loop_at : H->x.lend) + s * (int32_t)step;
    at = t < (int32_t)H->x.tstart ? H->x.tstart : (uint32_t)t;
    if (which == KP_LEND) {                      /* (the end: a slice's first sample too, or the take's end) */
        if (at >= n) { H->x.lend = n; }
        else if (!kp_find(&at, n, &slice, st)) H->x.lend = at;
        if (H->x.lend <= H->b.loop_at) H->x.lend = H->b.loop_at + 1u < n ? H->b.loop_at + 1u : n;
        return;
    }
    if (at >= H->x.lend) at = H->x.lend - 1u;
    if (kp_find(&at, n, &slice, st)) return;
    H->b.loop_at = at; H->b.loop_slice = slice;
    for (uint32_t i = 0; i < 8u; i++) H->b.loop[i] = st[i];
}
static TK_SIZE void kp_note(char *b, uint32_t note)
{
    static const char N[] = "C C#D D#E F F#G G#A A#B ";
    uint32_t m = 0, k = note % 12u * 2u, o = note / 12u;
    b[m++] = N[k]; if (N[k + 1u] != ' ') b[m++] = N[k + 1u];
    if (o == 0u) b[m++] = '-', b[m++] = '1'; else b[m++] = (char)('0' + o - 1u);
    b[m] = 0;
}
/* the sheet's copy written into the pad's record (when it changed), then forgotten */
static TK_SIZE int kp_commit(void)
{
    int rc = 0;
    if (drk_ed.on && kp.dirty) {
        drk_pad3_t H = drk_ed.h;
        rc = kt_h_edit(kp.u * DRK_NPAD + kp.pad, &H, DRK_PAD3_BYTES, kp.sbytes);
    }
    kp_drop();
    return rc;
}
static int32_t drum_rec_par(uint32_t u, uint32_t pad, uint32_t row, int32_t turn, char *label, char *value)
{
    uint8_t id[KP_N];
    drk_pad3_t H;
    if (row == MOD3_RP_DROP) { kp_drop(); return 0; }
    if (row == MOD3_RP_COMMIT) return kp_commit();
    if (u >= DK_NUSER + DK_NCARD || pad >= DRK_NPAD || (drk_user_gen & 1u)) return 0;
    if (drk_ed.on && kp.dirty && (kp.u != u || kp.pad != pad))   /* (another pad: this one's edits written first) */
        (void)kp_commit();
    if (kp_open(u, pad)) return 0;
    H = drk_ed.h;
    uint32_t n = kp_rows(&H, id);
    if (row >= n) return (int32_t)n;
    if (turn) {
        drk_padx_t *x = &H.x;
        switch (id[row]) {
        case KP_MODE: x->mode = turn > 0 ? DRK_MODE_KEYS : DRK_MODE_DRUMS; break;
        case KP_ROOT: x->root = (uint8_t)clamp((int32_t)x->root + turn, 0, 127); break;
        case KP_LOOP:
            if (turn > 0 && !x->lmode && !H.b.loop_slice && !H.b.loop_at) {   /* (a new loop: the take's second half) */
                x->lmode = DRK_LOOP_FWD;
                x->lend = x->tend;
                kp_loop_turn(&H, KP_LSTART, 128);
            }
            x->lmode = turn > 0 ? DRK_LOOP_FWD : DRK_LOOP_OFF;
            break;
        case KP_LSTART: case KP_LEND: kp_loop_turn(&H, id[row], turn); break;
        case KP_ATT: x->att = (uint16_t)kp_ms_turn(x->att, turn, DRK_ATT_MAX); break;
        case KP_DEC: x->dec = (uint16_t)kp_ms_turn(x->dec, turn, DRK_ENV_MAX); break;
        case KP_SUS: x->sus = (uint16_t)clamp((int32_t)x->sus + turn * 10, 0, 1000); break;
        default: x->rel = (uint16_t)kp_ms_turn(x->rel, turn, DRK_ENV_MAX); break;
        }
        if (!drk_pad_head(&H.b) && memcmp(&H, &drk_ed.h, sizeof H)) { kp_put(&H); kp.dirty = 1; }
        H = drk_ed.h;
        n = kp_rows(&H, id);
        if (row >= n) return (int32_t)n;
    }
    static const char *const LB[KP_N] = {"Mode", "Root", "Loop", "Loop start", "Loop end", "Attack", "Decay", "Sustain", "Release"};
    uint32_t rate = 44100u * H.b.inc / 32768u;
    if (label) kp_str(label, LB[id[row]]);
    if (value) switch (id[row]) {
        case KP_MODE: kp_str(value, H.x.mode == DRK_MODE_KEYS ? "Keys" : "Drums"); break;
        case KP_ROOT: kp_note(value, H.x.root); break;
        case KP_LOOP: kp_str(value, H.x.lmode ? "On" : "Off"); break;
        case KP_LSTART: kp_ms(value, H.b.loop_at / rate * 1000u + H.b.loop_at % rate * 1000u / rate); break;
        case KP_LEND: kp_ms(value, H.x.lend / rate * 1000u + H.x.lend % rate * 1000u / rate); break;
        case KP_ATT: kp_ms(value, H.x.att); break;
        case KP_DEC: kp_ms(value, H.x.dec); break;
        case KP_SUS: kp_num(value, H.x.sus / 10u, "%"); break;
        default: kp_ms(value, H.x.rel); break;
        }
    return (int32_t)n;
}
