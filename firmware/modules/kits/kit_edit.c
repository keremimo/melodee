/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Edit pad (mod_abi3.h host 7 rec_edit, the firmware's Record kit sheet: rec_edit_ui.c): a kit's pad record edited on
 * the device, in the main loop, a step a call. The record is read where it is (the flash's sectors in place; a card
 * kit's head in the host's RAM, the rest through a ring the host fills, claimed from the main loop as a hit claims one
 * from the audio), decoded slice by slice exactly as drum_real.c plays it, and every 'cpk' slices the predictor is
 * kept (a checkpoint, in the host's RAM: mem), so that any sample is reached again by decoding at most cpk slices.
 * What the trim and the level are now (kd_head_get / kd_head_put: the one place that knows which header fields hold
 * them) is changed in the header alone (SAVE: the slices copied as they are); what changes the samples (REVERSE, FADE,
 * CROP, CHOP) decodes them, changes them and encodes them again (drum_enc.c, as a take: kit_take_core.c), into a new
 * record through the host's take calls: the old record plays until the new one is published (the store's copy on
 * write, the card's TAKE.TMP renamed over the pad's file). REVERSE reads the take backwards a segment at a time (each
 * from its checkpoint), so no step needs more RAM than mem. HEAR arms the player's audition (drum_real.c drk_pv). */
#if MOD_SIDE
#define kd_h_begin(s) mod_host->take_begin(s)
#define KD_MS() (*mod_host->ms)
#else
#define kd_h_begin mod_h6_take_begin
#define KD_MS() fm1_ms
#endif
#define KD_CPB 32u                                      /* a checkpoint's bytes */
#define KD_NCP 256u                                     /* checkpoints at most */
#define KD_CHUNK 256u                                   /* samples a pass of the step's loop */
#define KD_RAW 64u                                      /* a card audition's slices in RAM (drk_pv.raw) */
#define KD_ROOM (-(int32_t)MOD3_TK_ROOM)
#define KD_FAIL (-(int32_t)MOD3_TK_FLASH)
typedef struct {
    uint32_t k, idx;                                    /* the slice, its first sample */
    int16_t h[4];
    int32_t w[4];
} kd_cp_t;
_Static_assert(sizeof(kd_cp_t) == KD_CPB, "a checkpoint");
static struct {
    uint32_t u, pad, slot, card, op, phase, live;       /* the record: kit, pad, record slot, on the card; the job */
    drk_pad_t H;                                        /* its header as it was read */
    uint8_t secs[MOD3_REC_LIST];                        /* .. its sectors (the flash's), copied: the list moves */
    uint32_t nsec;
    /* the reader */
    uint32_t k, ring, req, rpos, seq, pb, phi, plo;     /* the next slice; the ring (+ 1), its claim, slices taken; a
                                                         * slice given back (pb: its words phi, plo) */
    /* the decoder */
    int32_t h[4], w[4];
    uint32_t idx, pos;                                  /* samples decoded; the next sample out */
    int16_t sl[58];
    uint32_t sn, sp;                                    /* the slice's samples, taken */
    uint32_t wait_p, waiting;                           /* a pull that waited (the card): its p, to go on from where it was */
    /* checkpoints, the segment buffer (the host's mem) */
    kd_cp_t *cp;
    int16_t *buf;
    uint32_t ncp, cpk, cps, bn;
    uint32_t scanned, peak;                             /* the take's largest sample (SCAN) */
    /* the job */
    int32_t start, end, gain, fa, fb;                   /* the trim, the level (0.1 dB), fades */
    uint32_t lo, hi, at, done, work, outs, nout, made;  /* the samples it makes, the cursor; progress; outputs */
    uint32_t cut[DRK_NPAD + 1u], to[DRK_NPAD];          /* CHOP: where each slice begins, its pad */
    uint32_t col, cpk_n, cmax, cend, base;              /* SCAN's column; the work done before this phase */
    uint32_t loop;                                      /* the loop the new record keeps (its sample), 0 none */
    uint32_t heard;                                     /* CHOP at its hits: a sound since the start (no slice of silence) */
    uint8_t peaks[MOD3_ED_PEAKS];
} kd;

/* ---- the trim and the level in the header: until the pad header carries a trim start (phase 3's layout), the
 * start lives in the edit alone (CROP makes it the take's), the end is the take's length (the slices after it stay,
 * unplayed, until a CROP frees them), the level is the take's gain */
#define KD_HEAD_START 0                                 /* the header keeps a trim start */
static void kd_head_get(const drk_pad_t *H, int32_t *start, int32_t *end, uint32_t *gain)
{
    *start = 0;
    *end = (int32_t)H->n;
    *gain = H->gain;
}
static void kd_head_put(drk_pad_t *H, int32_t start, int32_t end, uint32_t gain)
{
    (void)start;
    H->n = (uint32_t)end;
    H->gain = (uint16_t)gain;
}
/* the level as 0.1 dB (the take's peak to full scale: 0) and back */
static int32_t kd_db(uint32_t gain)
{
    if (!kd.peak || !gain) return 0;
    float r = (float)gain * (float)kd.peak * (1.0f / 32768000.0f), d = fm_log2f(r) * 60.206f;
    return (int32_t)(d < 0.0f ? d - 0.5f : d + 0.5f);
}
static uint32_t kd_gain(int32_t db)
{
    if (!kd.peak || kd_db(kd.H.gain) == db) return kd.H.gain;   /* (the level as it is: the gain as it is) */
    float g = 32768000.0f / (float)kd.peak * fm_exp2f((float)db * (1.0f / 60.206f));
    return g < 1.0f ? 1u : g > 65535.0f ? 65535u : (uint32_t)(g + 0.5f);
}

/* ---- reading the record ---- */
static const mod_cpad_v3 *kd_cpad(void) { return drk_cpad ? &drk_cpad[(kd.u - DK_NUSER) * DRK_NPAD + kd.pad] : 0; }
static void kd_unring(void)
{
    mod_rings_v3 *R = drk_rings;
    if (kd.ring && R && R->r[kd.ring - 1u].req == kd.req)
        R->r[kd.ring - 1u].req = 0;
    kd.ring = 0;
}
/* a ring from slice from (the last free one: the audio takes them from the first); 0 claimed */
static int kd_claim(uint32_t from)
{
    mod_rings_v3 *R = drk_rings;
    kd_unring();
    for (uint32_t k = MOD3_RING_N; R && k--;) {
        mod_ring_v3 *r = &R->r[k];
        if (r->req)
            continue;
        uint32_t q = ((0x800000u | ++kd.seq) << 8) | (kd.slot + 1u);
        r->req = q;                                     /* (first: the audio claims only a ring whose req is 0) */
        __asm__ volatile("" ::: "memory");
        if (r->req != q)
            continue;
        r->from = from;
        r->rd = 0;
        kd.ring = k + 1u;
        kd.req = q;
        kd.rpos = 0;
        return 0;
    }
    return 1;
}
/* the reader to slice k (a card's ring claimed again as it is needed) */
static void kd_read_at(uint32_t k)
{
    if (kd.card) kd_unring();
    kd.k = k;
    kd.pb = 0;
}
/* slice kd.k's words: 0, 1 wait (the card), -1 past the record */
static int kd_get(uint32_t *hi, uint32_t *lo)
{
    if (kd.pb) { kd.pb = 0; *hi = kd.phi; *lo = kd.plo; kd.k++; return 0; }
    if (!kd.card) {
        const uint32_t *w = drk_slice_at(kd.secs, kd.nsec, kd.k);
        if (!w) return -1;
        *hi = w[0]; *lo = w[1];
        kd.k++;
        return 0;
    }
    const mod_cpad_v3 *cp = kd_cpad();
    if (!cp || !cp->head) return -1;
    if (kd.k < cp->n) {
        *hi = cp->head[2u * kd.k]; *lo = cp->head[2u * kd.k + 1u];
        kd.k++;
        return 0;
    }
    mod_rings_v3 *R = drk_rings;
    if (!R) return -1;
    mod_ring_v3 *r = kd.ring ? &R->r[kd.ring - 1u] : 0;
    if (!r || r->req != kd.req) {                       /* (none yet, or taken back) */
        if (kd_claim(kd.k)) return 1;
        return 1;
    }
    if (r->ack != kd.req) return 1;
    uint32_t wr = r->wr;
    __asm__ volatile("" ::: "memory");
    if (kd.rpos < wr && r->buf) {
        uint32_t at = kd.rpos & r->mask;
        *hi = r->buf[2u * at]; *lo = r->buf[2u * at + 1u];
        kd.rpos++;
        if (!(kd.rpos & 15u)) r->rd = kd.rpos;
        kd.k++;
        return 0;
    }
    r->rd = kd.rpos;
    return wr >= r->end ? -1 : 1;
}
static void kd_unget(uint32_t hi, uint32_t lo) { kd.pb = 1; kd.phi = hi; kd.plo = lo; kd.k--; }

/* ---- decoding (drum_real.c drk_next, a slice at a time) ---- */
static void kd_state(const int32_t *h, const int32_t *w, uint32_t idx)
{
    for (uint32_t i = 0; i < 4u; i++) { kd.h[i] = h[i]; kd.w[i] = w[i]; }
    kd.idx = kd.pos = idx;
    kd.sn = kd.sp = 0;
    kd.waiting = 0;
}
static void kd_restart(void)
{
    static const int32_t h0[4] = {0, 0, 0, 0}, w0[4] = {0, 0, -(1 << 13), 1 << 14};
    kd_state(h0, w0, 0);
    kd_read_at(DRK_FIRST);
}
static void kd_slice(uint32_t hi, uint32_t lo)
{
    uint32_t m = hi >> 30, b = m + 1u, ns = DRK_NS[m];
    int32_t sc = DRK_SF[(hi >> 26) & 15u];
    const int8_t *lv = DRK_LV[m];
    hi = (hi << 6) | (lo >> 26);
    lo <<= 6;
    for (uint32_t i = 0; i < ns; i++) {
        int32_t r = (lv[hi >> (32u - b)] * sc) >> 2;
        hi = (hi << b) | (lo >> (32u - b));
        lo <<= b;
        int32_t h0 = kd.h[0], h1 = kd.h[1], h2 = kd.h[2], h3 = kd.h[3];
        uint32_t pr = (uint32_t)h0 * (uint32_t)kd.w[0] + (uint32_t)h1 * (uint32_t)kd.w[1] +
                      (uint32_t)h2 * (uint32_t)kd.w[2] + (uint32_t)h3 * (uint32_t)kd.w[3];
        int32_t s = ((int32_t)pr >> 13) + r, d = r >> 4;
        s = s < -32768 ? -32768 : s > 32767 ? 32767 : s;
        kd.w[0] += h0 < 0 ? -d : d;
        kd.w[1] += h1 < 0 ? -d : d;
        kd.w[2] += h2 < 0 ? -d : d;
        kd.w[3] += h3 < 0 ? -d : d;
        kd.h[0] = h1; kd.h[1] = h2; kd.h[2] = h3; kd.h[3] = s;
        kd.sl[i] = (int16_t)s;
    }
    kd.sn = ns;
    kd.sp = 0;
    kd.idx += ns;
}
/* the slice boundary's checkpoint, while SCAN makes them */
static void kd_mark(void)
{
    if (kd.scanned || kd.cps >= kd.ncp || (kd.k - DRK_FIRST) % kd.cpk || (kd.cps && kd.cp[kd.cps - 1u].k == kd.k)) return;
    kd_cp_t *c = &kd.cp[kd.cps++];
    c->k = kd.k; c->idx = kd.idx;
    for (uint32_t i = 0; i < 4u; i++) { c->h[i] = (int16_t)kd.h[i]; c->w[i] = kd.w[i]; }
}
/* the decoder to sample p: from the last checkpoint at or before it (or the take's start) */
static void kd_seek(uint32_t p)
{
    uint32_t j = kd.cps;
    while (j && kd.cp[j - 1u].idx > p) j--;
    if (!j || !kd.scanned) { kd_restart(); return; }
    const kd_cp_t *c = &kd.cp[j - 1u];
    int32_t h[4];
    for (uint32_t i = 0; i < 4u; i++) h[i] = c->h[i];
    kd_state(h, c->w, c->idx);
    kd_read_at(c->k);
}
/* n samples from kd.pos into out (0: dropped), the decoder first brought to p: 0, 1 wait, -1 the record ended */
static int kd_pull(uint32_t p, int16_t *out, uint32_t n)
{
    if (!(kd.waiting && p == kd.wait_p && kd.pos >= p) && (p < kd.pos || p > kd.idx + 0x100000u)) kd_seek(p);
    kd.waiting = 0;
    while (kd.pos < p + n) {
        if (kd.sp == kd.sn) {
            uint32_t hi, lo;
            int r;
            kd_mark();
            if ((r = kd_get(&hi, &lo)) != 0) {          /* (a wait: the same pull goes on from here, out kept) */
                kd.waiting = r > 0;
                kd.wait_p = p;
                return r;
            }
            kd_slice(hi, lo);
        }
        uint32_t take = kd.sn - kd.sp;
        if (kd.pos < p) {                               /* (before p: dropped) */
            if (take > p - kd.pos) take = p - kd.pos;
        } else {
            if (take > p + n - kd.pos) take = p + n - kd.pos;
            for (uint32_t i = 0; out && i < take; i++) out[kd.pos - p + i] = kd.sl[kd.sp + i];
        }
        kd.sp += take;
        kd.pos += take;
    }
    return 0;
}

/* ---- writing: a new record through the host's take calls (kit_take_core.c's tk: staged, encoded, paged) ---- */
static int kd_open(uint32_t pad, uint32_t loop)
{
    uint32_t slot = kd.u * DRK_NPAD + pad;
    int room = kd_h_begin(slot);
    if (room < 0) return room == -5 ? KD_ROOM : KD_FAIL;
    if (kd.card && kt_h_card() <= 0) { kt_h_abort(); return KD_FAIL; }
    tk_begin(slot, pad, (uint32_t)room, kd.card);
    tk.half = 0;                                        /* (the take's own rate kept) */
    dke_begin(&tk.e, kd.card ? TK_SNR_CARD : TK_SNR, loop);
    kd.loop = loop;
    return 0;
}
static int kd_feed(const int16_t *x, uint32_t n)
{
    return tk_feed(x, n) ? (tk.end == KM_ROOM ? KD_ROOM : KD_FAIL) : 0;
}
/* the new record ended: its header the old one's with its length, pad, level and loop (the slices after the last
 * sample: the encoder's), published. 0 */
static int kd_close(uint32_t gain)
{
    drk_pad_t H = kd.H;
    uint32_t n;
    tk.on = 0;
    if (!tk.end) tk_encode(1);
    n = tk.kept < tk.wpos ? tk.kept : tk.wpos;
    kd_unring();                                        /* (a card's pad file is renamed over: none open) */
    if (tk.end || !n) { kt_h_abort(); return tk.end == KM_ROOM ? KD_ROOM : KD_FAIL; }
    H.n = n;
    H.pad = (uint8_t)tk.pad;
    H.gain = (uint16_t)gain;
    H.loop_at = H.loop_slice = 0;
    for (uint32_t i = 0; i < 8u; i++) H.loop[i] = 0;
    if (kd.loop && tk.e.o.loop_at && tk.e.o.loop_at < n) {
        H.loop_at = tk.e.o.loop_at;
        H.loop_slice = tk.e.o.loop_slice;
        for (uint32_t i = 0; i < 8u; i++) H.loop[i] = tk.e.o.loop[i];
    }
    if (!H.loop_at) H.dark = 0;
    int rc = kt_h_write(0, &H, sizeof H);
    if (!rc) rc = kt_h_end(tk.slot, tk.off);
    if (rc) { if (rc != -2) kt_h_abort(); return rc == -5 ? KD_ROOM : KD_FAIL; }
    return 0;
}
static void kd_drop_take(void) { if (tk.on) { tk.on = 0; kt_h_abort(); } kd_unring(); }

/* ---- the record to edit: its header, where it is ---- */
static int kd_bind(const mod_edit_v3 *e)
{
    uint32_t u = e->slot, pad = e->pad;
    const drk_pad_t *H = 0;
    if (u >= DK_NUSER + DK_NCARD || pad >= DRK_NPAD || (drk_user_gen & 1u)) return -1;
    if (kd.live && (kd.u != u || kd.pad != pad)) kd.scanned = 0;
    kd.u = u; kd.pad = pad; kd.slot = (u >= DK_NUSER ? MOD3_NSMP + (u - DK_NUSER) * DRK_NPAD : u * DRK_NPAD) + pad;
    kd.card = u >= DK_NUSER;
    if (kd.card) {
        const mod_cpad_v3 *cp = drk_rings ? kd_cpad() : 0;
        uint32_t more;
        if (!cp || !drk_card_head(cp, &more)) return -1;
        H = (const drk_pad_t *)(const void *)cp->head;
        kd.nsec = 0;
    } else {
        const mod_rec_v3 *r = &drk_user[u * DRK_NPAD + pad];
        if (!r->n || r->at + r->n > MOD3_REC_LIST || r->n > sizeof kd.secs) return -1;
        for (uint32_t k = 0; k < r->n; k++) kd.secs[k] = drk_list[r->at + k];
        kd.nsec = r->n;
        H = (const drk_pad_t *)(const void *)DRK_SEC(kd.secs[0]);
    }
    if (drk_pad_head(H)) return -1;
    if (kd.scanned && (kd.H.n != H->n || kd.H.gain != H->gain || kd.H.loop_at != H->loop_at)) kd.scanned = 0;
    kd.H = *H;
    kd.live = 1;
    return 0;
}
/* the host's RAM: the checkpoints, then the segment buffer */
static int kd_mem(const mod_edit_v3 *e)
{
    uint32_t nsl, bytes = e->mem_n & ~3u;
    if (!e->mem || bytes < 4096u) return -1;
    kd.ncp = bytes / 2u / KD_CPB;
    if (kd.ncp > KD_NCP) kd.ncp = KD_NCP;
    kd.cp = (kd_cp_t *)e->mem;
    kd.buf = (int16_t *)(void *)((uint8_t *)e->mem + kd.ncp * KD_CPB);
    kd.bn = (bytes - kd.ncp * KD_CPB) / 2u;
    nsl = kd.H.n / 14u + 1u;                            /* (the most slices n samples take) */
    kd.cpk = nsl / kd.ncp + 1u;
    return 0;
}
static uint32_t kd_prog(void)
{
    uint32_t p = kd.work ? (uint32_t)((float)kd.done * 1000.0f / (float)kd.work) : 0u;
    return p > 999u ? 999u : p;
}

/* ---- the jobs, a step at a time ---- */
enum { KJ_SCAN, KJ_HITS, KJ_OPEN, KJ_RUN, KJ_CLOSE, KJ_PEEK, KJ_RAW, KJ_COPY, KJ_END };
/* the samples of output j: [lo, hi) of the take, its pad */
static void kd_out(uint32_t j)
{
    kd.outs = j;
    if (kd.op == MOD3_ED_CHOP) { kd.lo = kd.cut[j]; kd.hi = kd.cut[j + 1u]; }
    else if (kd.op == MOD3_ED_CROP) { kd.lo = (uint32_t)kd.start; kd.hi = (uint32_t)kd.end; }
    else { kd.lo = 0; kd.hi = kd.H.n; }
    kd.at = kd.op == MOD3_ED_REVERSE ? kd.hi : kd.lo;
}
/* the empty pads after pad (wrapping), n of them at most: their count */
static uint32_t kd_free_pads(uint32_t n)
{
    uint32_t got = 0;
    for (uint32_t i = 1; i < DRK_NPAD && got < n; i++) {
        uint32_t p = (kd.pad + i) % DRK_NPAD;
        if (!drum_rec_pad(kd.u, p)) kd.to[got++] = p;
    }
    return got;
}
/* a fade's gain at sample i of the take, Q15 */
static int32_t kd_fade(uint32_t i)
{
    int32_t g = 32768;
    if (kd.fa > 0 && i < (uint32_t)kd.start) return 0;
    if (kd.fa > 0 && i >= (uint32_t)kd.start && i < (uint32_t)(kd.start + kd.fa))
        g = (int32_t)((float)(i - (uint32_t)kd.start) * 32768.0f / (float)kd.fa);
    if (kd.fb > 0 && i < (uint32_t)kd.end && i + (uint32_t)kd.fb >= (uint32_t)kd.end) {
        int32_t o = (int32_t)((float)((uint32_t)kd.end - 1u - i) * 32768.0f / (float)kd.fb);
        if (o < g) g = o;
    }
    if (kd.fb > 0 && i >= (uint32_t)kd.end) g = 0;
    return g;
}
/* the job's first phase once the take has been read */
static void kd_phase0(void)
{
    uint32_t op = kd.op;
    kd.phase = op == MOD3_ED_SCAN ? KJ_END : op == MOD3_ED_HEAR ? KJ_PEEK : op == MOD3_ED_SAVE ? KJ_COPY :
               op == MOD3_ED_NORM ? KJ_RUN : op == MOD3_ED_CHOP && !kd.fa ? KJ_HITS : KJ_OPEN;
    kd.col = 0;
    kd.cmax = 0;
    kd.heard = 0;
    kd.base = kd.done;
    if (kd.phase == KJ_OPEN) kd_out(0);
    else kd.at = (uint32_t)kd.start;
}
/* the job's next piece: MOD3_ED_DONE (finished), MORE, WAIT or an error */
static int32_t kd_piece(void)
{
    int r;
    switch (kd.phase) {
    case KJ_SCAN: {                                     /* the whole take: its peaks, its peak, the checkpoints */
        int16_t *x = kd.buf;                            /* (the host's RAM: a module's stack is small) */
        uint32_t n = kd.H.n - kd.pos < KD_CHUNK ? kd.H.n - kd.pos : KD_CHUNK;
        if ((r = kd_pull(kd.pos, x, n)) != 0) return r > 0 ? MOD3_ED_WAIT : KD_FAIL;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t a = (uint32_t)(x[i] < 0 ? -x[i] : x[i]), at = kd.pos - n + i;
            while (at >= kd.cend && kd.col < MOD3_ED_PEAKS) {
                kd.peaks[kd.col] = (uint8_t)(kd.cmax >> 7);
                kd.cmax = 0;
                kd.col++;
                kd.cend = (kd.col + 1u) * kd.H.n / MOD3_ED_PEAKS;   /* (n < 2^25: no 64-bit divide) */
            }
            if (a > kd.cmax) kd.cmax = a;
            if (a > kd.peak) kd.peak = a;
        }
        kd.done = kd.pos;
        if (kd.pos < kd.H.n) return MOD3_ED_MORE;
        while (kd.col < MOD3_ED_PEAKS) { kd.peaks[kd.col++] = (uint8_t)(kd.cmax >> 7); kd.cmax = 0; }
        kd.scanned = 1;
        kd_unring();
        if (kd.op == MOD3_ED_SCAN) kd.gain = kd_db(kd.H.gain);   /* (the level it plays at) */
        kd_phase0();
        return MOD3_ED_MORE;
    }
    case KJ_END:
        return MOD3_ED_DONE;
    case KJ_HITS: {                                     /* CHOP at its hits: a block much louder than the last four */
        int16_t *x = kd.buf;
        uint32_t n = (uint32_t)kd.end - kd.at < KD_CHUNK ? (uint32_t)kd.end - kd.at : KD_CHUNK, e = 0;
        if (!n) {
            kd.cut[kd.nout] = (uint32_t)kd.end;
            kd.phase = KJ_OPEN;
            kd_out(0);
            return MOD3_ED_MORE;
        }
        if ((r = kd_pull(kd.at, x, n)) != 0) return r > 0 ? MOD3_ED_WAIT : KD_FAIL;
        for (uint32_t i = 0; i < n; i++) e += (uint32_t)(x[i] < 0 ? -x[i] : x[i]);
        e /= n;
        /* (col: blocks since the last cut, cmax: the last four's mean, Q2) */
        if (kd.heard && kd.col >= 8u && e * 4u > 2u * kd.cmax + 4u * (kd.peak >> 5) && kd.nout < kd.cpk_n) {
            kd.cut[kd.nout++] = kd.at;
            kd.col = 0;
        }
        if (!kd.heard && e > kd.peak >> 5) { kd.heard = 1; kd.col = 0; }   /* (the quiet before the first hit: the first slice's) */
        kd.col++;
        kd.cmax = (kd.cmax * 3u) / 4u + e;              /* (~ the last four's sum) */
        kd.at += n;
        kd.done = kd.base + kd.at - (uint32_t)kd.start;
        return MOD3_ED_MORE;
    }
    case KJ_OPEN:
        if ((r = kd_open(kd.op == MOD3_ED_CHOP ? kd.to[kd.outs] : kd.pad,
                         kd.op == MOD3_ED_FADE && kd.H.loop_at ? kd.H.loop_at :
                         kd.op == MOD3_ED_CROP && kd.H.loop_at > (uint32_t)kd.start && kd.H.loop_at < (uint32_t)kd.end ?
                         kd.H.loop_at - (uint32_t)kd.start : 0u)) != 0)
            return r;
        kd.phase = KJ_RUN;
        return MOD3_ED_MORE;
    case KJ_RUN: {
        int16_t *x = kd.buf;
        uint32_t n, from;
        if (kd.op == MOD3_ED_NORM) {                    /* the trim's peak (nothing written) */
            int16_t *y = kd.buf;
            n = (uint32_t)kd.end - kd.at < KD_CHUNK ? (uint32_t)kd.end - kd.at : KD_CHUNK;
            if (!n) {
                int32_t db = kd_db(kd_gain(0));
                if (kd.cmax) {                          /* the gain that brings the trim's peak to full scale */
                    float d = fm_log2f((float)kd.peak / (float)kd.cmax) * 60.206f;
                    db = (int32_t)(d + 0.5f);
                }
                kd.gain = db;
                kd_unring();
                return MOD3_ED_DONE;
            }
            if ((r = kd_pull(kd.at, y, n)) != 0) return r > 0 ? MOD3_ED_WAIT : KD_FAIL;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t a = (uint32_t)(y[i] < 0 ? -y[i] : y[i]);
                if (a > kd.cmax) kd.cmax = a;
            }
            kd.at += n;
            kd.done = kd.base + kd.at - (uint32_t)kd.start;
            return MOD3_ED_MORE;
        }
        if (kd.op == MOD3_ED_REVERSE) {                 /* a segment back from the cursor, its samples turned round */
            n = kd.at - kd.lo < kd.bn ? kd.at - kd.lo : kd.bn;
            from = kd.at - n;
        } else {
            n = kd.hi - kd.at < kd.bn ? kd.hi - kd.at : kd.bn;
            from = kd.at;
        }
        if (n) {
            if ((r = kd_pull(from, x, n)) != 0) return r > 0 ? MOD3_ED_WAIT : KD_FAIL;
            if (kd.op == MOD3_ED_REVERSE)
                for (uint32_t i = 0; i < n / 2u; i++) { int16_t t = x[i]; x[i] = x[n - 1u - i]; x[n - 1u - i] = t; }
            if (kd.op == MOD3_ED_FADE)
                for (uint32_t i = 0; i < n; i++) x[i] = (int16_t)(((int32_t)x[i] * kd_fade(from + i)) >> 15);
            for (uint32_t at = 0; at < n; at += KD_CHUNK)
                if ((r = kd_feed(x + at, n - at < KD_CHUNK ? n - at : KD_CHUNK)) != 0) return r;
            kd.at = kd.op == MOD3_ED_REVERSE ? from : from + n;
            kd.done += n;
            return MOD3_ED_MORE;
        }
        kd.phase = KJ_CLOSE;
        return MOD3_ED_MORE;
    }
    case KJ_CLOSE:
        if ((r = kd_close(kd_gain(kd.gain))) != 0) return r;
        if (kd.op == MOD3_ED_CHOP) {
            kd.made |= 1u << kd.to[kd.outs];
            if (kd.outs + 1u < kd.nout) { kd_out(kd.outs + 1u); kd.phase = KJ_OPEN; return MOD3_ED_MORE; }
        }
        if (kd.op == MOD3_ED_REVERSE) {                 /* (the trim turned round with it) */
            int32_t s = kd.start;
            kd.start = (int32_t)kd.H.n - kd.end;
            kd.end = (int32_t)kd.H.n - s;
        } else if (kd.op == MOD3_ED_CROP) {
            kd.end -= kd.start;
            kd.start = 0;
        }
        kd.scanned = 0;                                 /* (another record now: read again, heard again) */
        drk_pv.on = 0;
        return MOD3_ED_DONE;
    case KJ_COPY: {                                     /* SAVE: the slices as they are, a new header */
        uint32_t *pg = (uint32_t *)(void *)kd.buf, np = 0;
        int32_t s, e;
        uint32_t g;
        if (kd.at == (uint32_t)kd.start && !tk.on) {    /* (first: the take begun, the reader at the take's start) */
            kd_head_get(&kd.H, &s, &e, &g);
            if (s == kd.start && e == kd.end && g == kd_gain(kd.gain)) return MOD3_ED_DONE;   /* (nothing changed) */
            if ((r = kd_open(kd.pad, 0)) != 0) return r;
            kd_restart();
            kd.at = 0;
            kd.cut[0] = 0;                              /* (cut[0]: the samples the slices copied hold) */
            kd.cut[1] = KD_HEAD_START ? kd.H.n : (uint32_t)kd.end;   /* (the samples to keep) */
        }
        while (np < 64u && kd.cut[0] < kd.cut[1]) {
            uint32_t hi, lo;
            if ((r = kd_get(&hi, &lo)) != 0) {
                if (np) break;
                return r > 0 ? MOD3_ED_WAIT : KD_FAIL;
            }
            pg[np++] = hi; pg[np++] = lo;
            kd.cut[0] += DRK_NS[hi >> 30];
        }
        if (np) {
            if (tk.off + np * 4u > tk.room) { kd_drop_take(); return KD_ROOM; }
            if (kt_h_write(tk.off, pg, np * 4u)) { kd_drop_take(); return KD_FAIL; }
            tk.off += np * 4u;
            kd.done = kd.base + kd.cut[0];
            if (kd.cut[0] < kd.cut[1]) return MOD3_ED_MORE;
        }
        drk_pad_t H = kd.H;
        tk.on = 0;
        kd_unring();
        kd_head_put(&H, kd.start, kd.end, kd_gain(kd.gain));
        if (H.loop_at >= H.n) { H.loop_at = H.loop_slice = 0; H.dark = 0; for (uint32_t i = 0; i < 8u; i++) H.loop[i] = 0; }
        if ((r = kt_h_write(0, &H, sizeof H)) == 0) r = kt_h_end(tk.slot, tk.off);
        if (r) { if (r != -2) kt_h_abort(); return r == -5 ? KD_ROOM : KD_FAIL; }
        kd.scanned = 0;
        drk_pv.on = 0;
        return MOD3_ED_DONE;
    }
    case KJ_PEEK: {                                     /* HEAR: the slice the trim starts in, the predictor there */
        uint32_t hi, lo;
        if (kd.at == (uint32_t)kd.start) { kd_seek((uint32_t)kd.start); kd.at = (uint32_t)kd.start + 1u; }
        while (kd.idx <= (uint32_t)kd.start) {
            if ((r = kd_get(&hi, &lo)) != 0) {
                if (r < 0) break;
                return MOD3_ED_WAIT;
            }
            if (kd.idx + DRK_NS[hi >> 30] > (uint32_t)kd.start) { kd_unget(hi, lo); break; }
            kd_slice(hi, lo);
        }
        drk_pv.on = 0;
        __asm__ volatile("" ::: "memory");
        for (uint32_t i = 0; i < 4u; i++) { drk_pv.st[i] = kd.h[i]; drk_pv.st[4u + i] = kd.w[i]; }
        drk_pv.k = kd.k; drk_pv.idx = kd.idx;
        drk_pv.end = (uint32_t)kd.end;
        drk_pv.gain = (int32_t)kd_gain(kd.gain);
        drk_pv.kit = (uint8_t)(DK_USER0 + kd.u);
        drk_pv.pad = (uint8_t)kd.pad;
        drk_pv.card = (uint8_t)kd.card;
        drk_pv.nraw = 0;
        drk_pv.more = 0;
        if (!kd.card) {
            __asm__ volatile("" ::: "memory");
            drk_pv.on = 1;
            return MOD3_ED_DONE;
        }
        kd.phase = KJ_RAW;
        return MOD3_ED_MORE;
    }
    case KJ_RAW: {                                      /* .. a card's: its first slices into RAM, the rest a ring's */
        uint32_t hi, lo;
        while (drk_pv.nraw < KD_RAW) {
            if ((r = kd_get(&hi, &lo)) != 0) {
                if (r > 0) return MOD3_ED_WAIT;
                break;
            }
            drk_pv.raw[2u * drk_pv.nraw] = hi;
            drk_pv.raw[2u * drk_pv.nraw + 1u] = lo;
            drk_pv.nraw++;
        }
        drk_pv.more = (uint8_t)(drk_pv.nraw == KD_RAW);
        kd_unring();
        __asm__ volatile("" ::: "memory");
        drk_pv.on = 1;
        return MOD3_ED_DONE;
    }
    }
    return KD_FAIL;
}
static int32_t kd_step(mod_edit_v3 *e)
{
    uint32_t t0 = KD_MS();
    int32_t r;
    do r = kd_piece(); while (r == MOD3_ED_MORE && KD_MS() - t0 < MOD3_ED_STEP_MS);
    e->prog = r == MOD3_ED_DONE ? 1000u : kd_prog();
    if (r < 0 || r == MOD3_ED_DONE) {
        kd_drop_take();
        e->start = kd.start; e->end = kd.end; e->gain = kd.gain; e->made = kd.made;
        if (kd.op == MOD3_ED_SCAN || kd.op == MOD3_ED_NORM)
            for (uint32_t i = 0; i < MOD3_ED_PEAKS; i++) e->peaks[i] = kd.peaks[i];
        kd.op = MOD3_ED_INFO;
    }
    return r;
}
/* a job begun: SCAN first when the take has not been read since it changed */
static int32_t kd_begin(mod_edit_v3 *e, uint32_t op)
{
    if (kd_bind(e) || kd_mem(e)) return KD_FAIL;
    kd.op = op;
    kd.start = e->start < 0 ? 0 : e->start;
    kd.end = e->end <= kd.start || (uint32_t)e->end > kd.H.n ? (int32_t)kd.H.n : e->end;
    kd.gain = e->gain;
    kd.fa = e->a; kd.fb = e->b;
    kd.done = 0;
    kd.made = 0;
    kd.cmax = 0;
    kd.col = 0;
    kd.nout = 1;
    kd_out(0);
    if (op == MOD3_ED_CHOP) {                           /* the slices: a equal ones, or (0) one a hit, on empty pads */
        uint32_t want = e->a > 0 ? (uint32_t)e->a : DRK_NPAD - 1u, got = kd_free_pads(want), len = (uint32_t)(kd.end - kd.start);
        if (!got || (e->a > 0 && got < want)) return KD_ROOM;
        kd.cpk_n = got;
        kd.cut[0] = (uint32_t)kd.start;
        if (e->a > 0) {
            for (uint32_t i = 1; i < got; i++) kd.cut[i] = (uint32_t)kd.start + len * i / got;
            kd.cut[got] = (uint32_t)kd.end;
            kd.nout = got;
        }
        kd_out(0);
    }
    kd.work = op == MOD3_ED_SAVE ? kd.H.n : (uint32_t)(kd.end - kd.start);
    if (op == MOD3_ED_REVERSE || op == MOD3_ED_FADE) kd.work = kd.H.n;
    if (op == MOD3_ED_CHOP && !kd.fa) kd.work *= 2u;
    if (!kd.scanned) {
        kd.work += kd.H.n;
        kd.cps = 0;
        kd.peak = 0;
        kd.cend = kd.H.n / MOD3_ED_PEAKS;
        kd_restart();
        kd.phase = KJ_SCAN;
    } else {
        if (op == MOD3_ED_SCAN) kd.gain = kd_db(kd.H.gain);
        kd_phase0();
    }
    return kd_step(e);
}

/* SAMPLER's rec_edit (mod_abi3.h host 7) */
static int32_t drum_rec_edit(mod_edit_v3 *e, uint32_t op)
{
    switch (op) {
    case MOD3_ED_INFO: {
        int32_t s, en;
        uint32_t g;
        if (kd_bind(e)) return KD_FAIL;
        kd_head_get(&kd.H, &s, &en, &g);
        e->n = kd.H.n;
        e->rate = kd.H.inc == 32768u ? 44100u : (uint32_t)(((uint64_t)kd.H.inc * 44100u) >> 15);
        e->start = s; e->end = en; e->gain = kd.scanned ? kd_db(g) : 0;
        e->card = (uint8_t)kd.card;
        return MOD3_ED_DONE;
    }
    case MOD3_ED_DROP:
        drk_pv.on = 0;
        kd_drop_take();
        kd.scanned = 0;
        kd.live = 0;
        kd.op = MOD3_ED_INFO;
        return MOD3_ED_DONE;
    case MOD3_ED_ABORT:
        kd_drop_take();
        kd.op = MOD3_ED_INFO;
        return MOD3_ED_DONE;
    case MOD3_ED_STEP:
        return kd.op == MOD3_ED_INFO ? KD_FAIL : kd_step(e);
    case MOD3_ED_SCAN: case MOD3_ED_HEAR: case MOD3_ED_SAVE: case MOD3_ED_NORM: case MOD3_ED_REVERSE:
    case MOD3_ED_FADE: case MOD3_ED_CROP: case MOD3_ED_CHOP:
        if (kd.op != MOD3_ED_INFO) kd_drop_take();
        if (op == MOD3_ED_HEAR) drk_pv.on = 0;
        return kd_begin(e, op);
    }
    return KD_FAIL;
}
