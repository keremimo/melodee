/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* KIT 1..8 (values 9..16): SAMPLER's kits (Record kit, kit_take.c), sixteen pads each, every pad's take a pool record
 * of its own (drum_kit.h, kit_store.c) played from its flash sectors in place, as long as the take. A whole kit on the
 * drum track's one voice, as the lane kits are, but a channel is a hit, not a lane: toms overlap, a crash rings under
 * a ride, a pad struck again rings out for 15 ms under its next hit. A closed hat chokes the open one.
 * A stream is a 4-tap sign-LMS predictor after QOA with a bit depth per slice: two 32-bit words, [2 mode][4 scale]
 * then residuals, top bits first; drum_enc.c (and tools/drum_codec.c, its reference) encodes. A looped tail (a 1.x
 * cymbal recorded past its buffer) restarts its predictor from the record and dies on the hit's envelope, darkening.
 * TUNE every pad (Hermite at the output rate); TONE a one-pole cut below 64, a one-pole boost above, around each pad's
 * pivot; velocity darkens with level; DECY the envelope (a take recorded on the device holds to its end until DECY
 * goes below its middle); SNAP the front of the hit. An empty pad: no sound.
 * KIT 17..20 (mod_abi3.h host 7): the host's card kits, their pads' records in files on the memory card. A pad's
 * first slices are in the host's RAM (cpad: its head, drk_user_take checks it as kit_store.c checks a flash record),
 * the rest comes through a ring the host fills from the card in its main loop (drk_ring_more: the one place a stream's
 * slices come from past the head); the hit claims its ring as it starts, so the main loop has the head's length to
 * begin. A ring that runs short fades the hit (DRK_CHOKE) before it runs dry; one that runs dry all the same holds the
 * last sample and eases it out (never a step), and either counts an underrun (host rings under). */
#define DRK_NCH 8u
#define DRK_RING DR_MS(15)                       /* a drum struck again: the old hit's fade */
#define DRK_CHOKE 128                            /* a choked open hat, a recorded hit's end */
#define DRK_ATT 28672                            /* SNAP's envelope, per block (Q15): ~5 ms */
#define DRK_LPOFF 16384
#define DRK_LPMIN 3000                           /* a tail's darkening stops here: ~1.4 kHz */
#define DRK_RUN_MAX 64u                          /* a ring's slices read before rd tells the host (its room) */

typedef struct {
    const uint32_t *src, *end;                   /* the next slice; its sector's end */
    const uint8_t *list;                         /* the pad record's sectors (4 KB numbers: the host's list); 0: a card
                                                  * kit's pad, its head in RAM (s), the rest from its ring */
    const drk_pad_t *s;                          /* the take */
    uint32_t hi, lo;                             /* this slice's bits, top first */
    const int8_t *lv;                            /* its levels (Q2) */
    int32_t sc;                                  /* its scale */
    int32_t h[4], w[4];                          /* the predictor */
    int32_t z[4];                                /* the last four samples: the output is between z[1] and z[2] */
    uint32_t ph, inc;                            /* Q16 */
    uint32_t idx, n, t;                          /* samples decoded, in all; output samples since the hit */
    int32_t gain, a, tg;                         /* the hit's level (Q15); last block's amplitude, -1: none yet; the
                                                  * take's gain (Q10) */
    int32_t left, fade, flen;                    /* a recorded hit's samples to its end; samples of fade left, of all */
    int32_t last, ease;                          /* the channel's last sample; a stolen hit's step, easing out */
    int32_t snap, att;                           /* SNAP (Q15, +- 1); its envelope (Q15) */
    int32_t lp, lk, hs, hk, hv;                  /* TONE: cut (state, Q14), boost (state, Q14, amount Q6) */
    dre_t e;
    uint8_t bits, nleft, sound, lane, level, on;
    uint16_t sec;
    uint8_t nsec, ring, dry, tail;               /* the record's flash sectors (0: unbounded); its card ring + 1; the
                                                  * stream ran dry; its record goes on past its head (a card kit's) */
    uint16_t hn;                                 /* a card kit's pad: the slices of its head */
    uint32_t req, rpos;                          /* the ring's claim (mod_ring_v3.req); the slices taken from it */
} drk_ch_t;
#ifndef DRK_CODEC_ONLY
struct drk_part {                                /* (drk_part_t: eng_drum.c) */
    drk_ch_t ch[DRK_NCH];
    const drk_pad_t *H[DRK_NPAD];                /* each pad's take (flash); 0: none */
    const uint8_t *L[DRK_NPAD];                  /* its sectors (the host's list) */
    uint8_t NS[DRK_NPAD];                        /* their count (a card kit's: 0, L 0, H its head in RAM) */
    uint16_t HN[DRK_NPAD];                       /* a card kit's: the head's slices */
    uint16_t card;                               /* the pads whose take goes on past the head (a card kit's) */
    int32_t nst;
    uint32_t gen;                                /* drk_user_gen when the part took its pads */
    uint8_t ready, kit, any;
};
_Static_assert(((sizeof(drk_part_t) + 3u) & ~3u) != ((sizeof(dlk_part_t) + 3u) & ~3u) &&
               ((sizeof(drk_part_t) + 3u) & ~3u) != ((sizeof(drum909_part_t) + 3u) & ~3u) &&
               ((sizeof(drk_part_t) + 3u) & ~3u) != ((sizeof(dsk_part_t) + 3u) & ~3u) &&
               ((sizeof(drk_part_t) + 3u) & ~3u) != ((sizeof(drum_lane_t) * DV_NLANE + 3u) & ~3u),
               "the sampled kits' state: its own size in the DRUM pool (resource_get keys on it)");
static drk_part_t *drk_part(uint32_t part);      /* engines.c: the part's runtime pool */
static uint32_t drk_bytes(void) { return sizeof(drk_part_t); }

/* a card kit's pad's head (cpad, RAM), checked as kit_store.c checks a flash record, its slices walked: 0 none (not
 * playable), else its slices; *more: the take goes on past them */
static uint32_t drk_card_head(const mod_cpad_v3 *cp, uint32_t *more)
{
    const drk_pad_t *H = (const drk_pad_t *)(const void *)cp->head;
    uint32_t n = cp->n, idx = 0;
    *more = 0;
    if (!H || n <= DRK_FIRST || n > 0xFFFFu || drk_pad_head(H) || H->loop_at)
        return 0;
    for (uint32_t k = DRK_FIRST; k < n && idx < H->n; k++)
        idx += DRK_NS[cp->head[2u * k] >> 30];
    *more = idx < H->n;
    return n;
}
/* a kit's pads into the part, if the table stands still meanwhile; else (or none) the part stays silent */
static void drk_user_take(drk_part_t *K, uint32_t u, uint32_t g)
{
    const drk_pad_t *H[DRK_NPAD];
    const uint8_t *L[DRK_NPAD];
    uint8_t NS[DRK_NPAD];
    uint16_t HN[DRK_NPAD];
    uint32_t any = 0, card = 0;
    if (u >= DK_NUSER + DK_NCARD || (g & 1u) || (u >= DK_NUSER && (!drk_cpad || !drk_rings)))
        return;
    for (uint32_t p = 0; p < DRK_NPAD; p++) {
        H[p] = 0; L[p] = 0; NS[p] = 0; HN[p] = 0;
        if (u >= DK_NUSER) {                     /* a card kit's: its head in RAM */
            uint32_t more, n = drk_card_head(&drk_cpad[(u - DK_NUSER) * DRK_NPAD + p], &more);
            if (!n)
                continue;
            H[p] = (const drk_pad_t *)(const void *)drk_cpad[(u - DK_NUSER) * DRK_NPAD + p].head;
            HN[p] = (uint16_t)n;
            card |= more << p;
            any = 1;
            continue;
        }
        const mod_rec_v3 *r = &drk_user[u * DRK_NPAD + p];
        uint32_t n = r->n, at = r->at;
        if (!n || at + n > MOD3_REC_LIST)
            continue;
        L[p] = &drk_list[at];
        H[p] = (const drk_pad_t *)(const void *)DRK_SEC(L[p][0]);
        NS[p] = (uint8_t)n;
        any = 1;
    }
    __asm__ volatile("" ::: "memory");
    if (!any || drk_user_gen != g)
        return;
    for (uint32_t p = 0; p < DRK_NPAD; p++) {
        K->H[p] = H[p];
        K->L[p] = L[p];
        K->NS[p] = NS[p];
        K->HN[p] = HN[p];
    }
    K->card = (uint16_t)card;
    K->any = 1;
}

/* ---- a card kit's pad past its head (host 7): the ring the host fills ---- */
static uint32_t drk_seq;
static void drk_unring(drk_ch_t *c)
{
    mod_rings_v3 *R = drk_rings;
    if (c->ring && R)
        R->r[c->ring - 1u].req = 0;
    c->ring = 0;
}
/* a ring for the hit's tail, from slice from of pad record slot (none free: the head alone, then a fade) */
static void drk_ring_claim(drk_ch_t *c, uint32_t slot, uint32_t from)
{
    mod_rings_v3 *R = drk_rings;
    c->rpos = 0;
    for (uint32_t k = 0; R && k < MOD3_RING_N; k++) {
        mod_ring_v3 *r = &R->r[k];
        if (r->req)
            continue;
        r->from = from;
        r->rd = 0;
        __asm__ volatile("" ::: "memory");
        c->req = ((++drk_seq & 0xFFFFFFu) << 8) | (slot + 1u);
        r->req = c->req;
        c->ring = (uint8_t)(k + 1u);
        return;
    }
}
static void drk_unring_all(drk_part_t *K)
{
    for (uint32_t k = 0; k < DRK_NCH; k++)
        drk_unring(&K->ch[k]);
}

static drk_part_t *drk_of(const track_t *t)
{
    drk_part_t *K = drk_part(trk_ix(t));
    uint32_t g = drk_user_gen;
    if (K && (!K->ready || K->kit != t->p[P_E0] || K->gen != g)) {
        __typeof__(&memset) volatile clear = memset;
        if (K->ready)
            drk_unring_all(K);
        clear(K, 0, sizeof *K);
        K->nst = 0x2F6E2B1;
        K->kit = (uint8_t)t->p[P_E0];
        K->gen = g;
        K->ready = 1;
        drk_user_take(K, K->kit - (uint32_t)DK_USER0, g);
    }
    return K;
}

/* a channel for the hit: a free one, a fading one, the oldest (its step eases out) */
static drk_ch_t *drk_channel(drk_part_t *K)
{
    drk_ch_t *b = 0;
    for (uint32_t k = 0; k < DRK_NCH; k++) {
        drk_ch_t *c = &K->ch[k];
        if (!c->on && !c->ease)
            return c;
        if (!b || (c->fade && !b->fade) || (!!c->fade == !!b->fade && c->t > b->t))
            b = c;
    }
    return b;
}
#endif

/* the stream from slice, sector by sector */
static void drk_seek(drk_ch_t *c, uint32_t slice)
{
    uint32_t k = slice / DRK_SECSLICES, j = slice % DRK_SECSLICES;
    const uint32_t *b = DRK_SEC(c->list[k]);
    c->sec = (uint16_t)k;
    c->src = b + DRK_SLOT(j);
    c->end = b + 2u * (j < DRK_RUN0 ? DRK_RUN0 : DRK_SLOTS);
}

static void drk_stream_start(drk_ch_t *c, const drk_pad_t *s)
{
    for (uint32_t k = 0; k < 4u; k++)
        c->h[k] = c->z[k] = 0;
    c->w[0] = c->w[1] = 0;
    c->w[2] = -(1 << 13);
    c->w[3] = 1 << 14;
    if (c->list) {
        drk_seek(c, DRK_FIRST);
    } else {                                     /* (a card kit's head: one run in RAM) */
        c->src = (const uint32_t *)(const void *)s + 2u * DRK_FIRST;
        c->end = (const uint32_t *)(const void *)s + 2u * c->hn;
    }
    c->nleft = 0;
    c->dry = 0;
    c->idx = 0;
    c->n = s->n;
}

/* the ring's next run of slices into src..end: 0, or 1 none in (or no ring: the stream runs dry). The one place a
 * stream's slices come from past the flash: a later source (a loop's tail on the card, an edit) goes here */
static __attribute__((noinline)) int drk_ring_more(drk_ch_t *c)
{
#ifndef DRK_CODEC_ONLY
    mod_rings_v3 *R = drk_rings;
    if (!c->ring || !R)
        return 1;
    mod_ring_v3 *r = &R->r[c->ring - 1u];
    if (r->ack != c->req)
        return 1;
    uint32_t rd = c->rpos, wr = r->wr, m = r->mask;
    uint32_t *b = r->buf;
    __asm__ volatile("" ::: "memory");
    r->rd = rd;                                  /* (the run before: taken, its room the host's) */
    if (wr == rd || !b)
        return 1;
    uint32_t at = rd & m, run = wr - rd;
    if (run > m + 1u - at)
        run = m + 1u - at;
    if (run > DRK_RUN_MAX)
        run = DRK_RUN_MAX;
    c->src = b + 2u * at;
    c->end = c->src + 2u * run;
    c->rpos = rd + run;
    return 0;
#else
    (void)c;
    return 1;
#endif
}
/* the stream's next run: the sector's second run past the guard, the next sector, then the card's ring. 1: none */
static __attribute__((noinline)) int drk_more(drk_ch_t *c)
{
    if (!c->list || (c->nsec && c->sec >= c->nsec))
        return drk_ring_more(c);
    const uint32_t *b = DRK_SEC(c->list[c->sec]);
    if (c->end == b + 2u * DRK_RUN0) {
        c->src = b + 2u * (DRK_RUN0 + 1u);
        c->end = b + 2u * DRK_SLOTS;
        return 0;
    }
    if (!c->nsec || ++c->sec < c->nsec) {
        if (!c->nsec)
            c->sec++;
        c->src = DRK_SEC(c->list[c->sec]);
        c->end = c->src + 2u * DRK_RUN0;
        return 0;
    }
    return drk_ring_more(c);
}

#ifndef DRK_CODEC_ONLY
/* Edit pad's audition (kit_edit.c, main loop: on 0 while it changes the rest): one pad of one kit plays from slice k
 * (its predictor as it stands there, idx its sample), to end, at gain, as the trim being edited would. A card kit's
 * pad: its first nraw slices from raw (RAM), the rest from a ring (more) */
static struct {
    volatile uint8_t on;
    uint8_t kit, pad, more, card, nraw;
    uint32_t k, idx, end;
    int32_t gain, st[8];
    uint32_t raw[2u * 64u];
} drk_pv;
/* the hit's stream where the audition starts: the slice a card kit's ring goes on from */
static __attribute__((noinline)) uint32_t drk_pv_at(drk_ch_t *c)
{
    for (uint32_t k = 0; k < 4u; k++) {
        c->h[k] = drk_pv.st[k];
        c->w[k] = drk_pv.st[4u + k];
    }
    c->idx = drk_pv.idx;
    c->n = drk_pv.end;
    c->nleft = 0;
    if (!drk_pv.card) {
        drk_seek(c, drk_pv.k);
        return 0;
    }
    c->src = drk_pv.raw;
    c->end = drk_pv.raw + 2u * drk_pv.nraw;
    c->tail = drk_pv.more;
    return drk_pv.k + drk_pv.nraw;
}
#endif
#ifndef DRK_CODEC_ONLY
/* a hit on note at velocity vel */
static void drk_hit(track_t *t, uint32_t note, uint32_t vel)
{
    drk_part_t *K = drk_of(t);
    int16_t q[8];
    if (!K || K->kit < DK_USER0 || K->kit > DK_KIT_MAX || !K->any)
        return;
    uint32_t sound = drum_user_pad(t, note), lane = drum_user_lane(t, note);   /* (C4 .. D#5: the sixteen) */
    const int8_t *pc = drum_offs(t)->c[sound];
    const drk_pad_t *s = K->H[sound];
    if (!s)                                      /* a pad with nothing recorded */
        return;
    dlk_values(t->p, pc, sound, q);
    for (uint32_t k = 0; k < DRK_NCH; k++) {
        drk_ch_t *o = &K->ch[k];
        if (!o->on || o->fade)
            continue;
        if (o->sound == sound)                   /* the drum struck again: it rings out under the new hit */
            o->fade = o->flen = (int32_t)DRK_RING;
        else if (sound == D9_CH && o->sound == D9_OH)
            o->fade = o->flen = DRK_CHOKE;
    }
    drk_ch_t *c = drk_channel(K);
    c->ease = c->on || c->ease ? c->last : 0;
    drk_unring(c);
    int32_t tune = clamp((s->st + pc[0] + drum_event_pitch) * 16 + (q[1] - 64) * 3, -576, 576);
    c->inc = (uint32_t)((float)s->inc * 2.0f * dlk_exp2((float)tune / 192.0f));
    c->ph = 0;
    c->list = K->L[sound];
    c->s = s;
    c->hn = K->HN[sound];
    drk_stream_start(c, s);
    c->nsec = K->NS[sound];
    c->tail = (uint8_t)(K->card >> sound & 1u);
    uint32_t from = c->hn, pv = drk_pv.on && drk_pv.kit == K->kit && drk_pv.pad == sound;
    if (pv)                        /* (Edit pad's audition: the trim being edited) */
        from = drk_pv_at(c);
    if (c->tail)                   /* past its head from the card: the ring claimed now, filled meanwhile */
        drk_ring_claim(c, MOD3_NSMP + (K->kit - (uint32_t)DK_CARD0) * DRK_NPAD + sound, from);
    /* a harder hit is brighter as well as louder (a recording of one velocity: the player's own touch) */
    int32_t dark = vel < 80u ? (int32_t)(80u - vel) / 2 : 0, v = clamp(q[2] - 64 + s->tone - dark, -64, 63);
    c->lk = v < 0 ? dr_lp1(dr_exp(s->pivot, v, 18)) : DRK_LPOFF;
    c->hk = v > 0 ? dr_lp1(s->pivot) : 0;
    c->hv = v > 0 ? v : 0;
    c->lp = c->hs = 0;
    c->gain = (int32_t)(((int64_t)dr8_level(vel, q[5]) * s->out) >> 12);
    c->tg = pv ? drk_pv.gain : s->gain;
    c->level = (uint8_t)(127 - pc[3]);
    c->lane = (uint8_t)lane;
    c->left = (int32_t)drum_event_length;
    c->snap = (q[4] - 64) * 512;
    c->att = 32767;
    int32_t dec = pc[1] + q[3] - 64;
    if (s->ms)
        dlk_set(&c->e, s->ms, dec);
    else if (dec >= 0) {                         /* held to the take's end */
        c->e.e = 1 << 24;
        c->e.k = 65536;
    } else {                                     /* -40 dB at the take's end, sooner as DECY goes lower */
        uint32_t ms = (uint32_t)(((uint64_t)s->n * 32768u / s->inc) / 44u);
        dlk_set(&c->e, ms < 20u ? 20u : ms > 30000u ? 30000u : ms, dec);
    }
    c->fade = c->flen = 0;
    c->a = -1;
    c->t = 0;
    c->sound = (uint8_t)sound;
    c->on = 1;
}

/* the part may sound: its kit taken under the table's current number */
static int drk_live(const drk_part_t *K, const int16_t *p)
{
    return K && K->ready && K->kit == p[P_E0] && K->any && K->gen == drk_user_gen;
}

static int drk_tick(track_t *t)
{
    drk_part_t *K = drk_part(trk_ix(t));
    if (!drk_live(K, t->p))
        return 0;
    for (uint32_t k = 0; k < DRK_NCH; k++)
        if (K->ch[k].on || K->ch[k].ease)
            return 1;
    return 0;
}
#endif

/* the stream's next sample (tools/drum_codec.c's slice(), step for step) */
static inline __attribute__((always_inline)) int32_t drk_next(drk_ch_t *restrict c)
{
    uint32_t hi = c->hi, lo = c->lo, b = c->bits;
    if (!c->nleft) {
        if (c->dry || (c->src == c->end && drk_more(c))) {   /* (a card's ring empty: the last sample held) */
            c->dry = 1;
            return c->h[3];
        }
        hi = c->src[0];
        lo = c->src[1];
        c->src += 2;
        b = (hi >> 30) + 1u;
        c->bits = (uint8_t)b;
        c->nleft = DRK_NS[b - 1u];
        c->sc = DRK_SF[(hi >> 26) & 15u];
        c->lv = DRK_LV[b - 1u];
        hi = (hi << 6) | (lo >> 26);
        lo <<= 6;
    }
    int32_t r = (c->lv[hi >> (32u - b)] * c->sc) >> 2;
    c->hi = (hi << b) | (lo >> (32u - b));
    c->lo = lo << b;
    c->nleft--;
    int32_t h0 = c->h[0], h1 = c->h[1], h2 = c->h[2], h3 = c->h[3];
    uint32_t pr = (uint32_t)h0 * (uint32_t)c->w[0] + (uint32_t)h1 * (uint32_t)c->w[1] +
                  (uint32_t)h2 * (uint32_t)c->w[2] + (uint32_t)h3 * (uint32_t)c->w[3];
    int32_t s = ((int32_t)pr >> 13) + r, d = r >> 4;
    s = s < -32768 ? -32768 : s > 32767 ? 32767 : s;
    c->w[0] += (d ^ (h0 >> 31)) - (h0 >> 31);
    c->w[1] += (d ^ (h1 >> 31)) - (h1 >> 31);
    c->w[2] += (d ^ (h2 >> 31)) - (h2 >> 31);
    c->w[3] += (d ^ (h3 >> 31)) - (h3 >> 31);
    c->h[0] = h1;
    c->h[1] = h2;
    c->h[2] = h3;
    c->h[3] = s;
    return s;
}

/* the channel's stream at its pitch, one block into x; 0 once a one-shot has ended */
static __attribute__((noinline)) int drk_run(drk_ch_t *restrict c, int32_t *x, uint32_t n)
{
    const drk_pad_t *s = c->s;
    uint32_t ph = c->ph, inc = c->inc;
    int live = c->idx < c->n + 4u;
    for (uint32_t i = 0; i < n; i++) {
        ph += inc;
        while (ph >= 65536u) {
            int32_t v = 0;
            ph -= 65536u;
            if (c->idx >= c->n && s->loop_at) {       /* the tail again: the predictor as it stood there */
                const int32_t *st = s->loop;
                for (uint32_t k = 0; k < 4u; k++) {
                    c->h[k] = st[k];
                    c->w[k] = st[4u + k];
                }
                drk_seek(c, DRK_FIRST + s->loop_slice);
                c->nleft = 0;
                c->idx = s->loop_at;
            }
            if (c->idx < c->n)
                v = drk_next(c);
            c->idx++;
            c->z[0] = c->z[1];
            c->z[1] = c->z[2];
            c->z[2] = c->z[3];
            c->z[3] = v;
        }
        int32_t f = (int32_t)(ph >> 5), a = c->z[0], b = c->z[1], e = c->z[2], d = c->z[3];
        int32_t c1 = (e - a) >> 1, c2 = a - ((5 * b) >> 1) + 2 * e - (d >> 1), c3 = ((d - a) >> 1) + ((3 * (b - e)) >> 1);
        x[i] = ((((((c3 * f) >> 11) + c2) * f >> 11) + c1) * f >> 11) + b;
    }
    c->ph = ph;
    return live || s->loop_at;
}

#ifndef DRK_CODEC_ONLY
static inline __attribute__((always_inline)) void drk_tone(drk_ch_t *restrict c, int32_t *x, uint32_t n)
{
    const drk_pad_t *s = c->s;
    if (s->dark && c->idx >= s->loop_at && c->lk > DRK_LPMIN)
        c->lk -= (c->lk * s->dark) >> 12;
    if (c->lk < DRK_LPOFF) {
        int32_t y = c->lp, k = c->lk;
        for (uint32_t i = 0; i < n; i++) {
            y += ((x[i] - y) * k) >> 14;
            x[i] = y;
        }
        c->lp = y;
    }
    if (c->hv) {
        int32_t y = c->hs, k = c->hk, a = c->hv;
        for (uint32_t i = 0; i < n; i++) {
            y += ((x[i] - y) * k) >> 14;
            x[i] += ((x[i] - y) * a) >> 6;
        }
        c->hs = y;
    }
}

/* a card hit about to run short: fewer slices ahead (at the fewest samples a slice holds) than the next block and a
 * fade take at its pitch, the take not ending first */
static int drk_low(const drk_ch_t *c, uint32_t n)
{
    mod_rings_v3 *R = drk_rings;
    const mod_ring_v3 *r = c->ring && R ? &R->r[c->ring - 1u] : 0;
    uint32_t ahead, need = (((n + DRK_CHOKE) * (c->inc >> 4)) >> 12) + 4u;
    if (c->sec + 1u < c->nsec || c->idx >= c->n)
        return 0;
    ahead = (uint32_t)(c->end - c->src) / 2u;
    if (c->sec < c->nsec && c->src < DRK_SEC(c->list[c->sec]) + 2u * DRK_RUN0)
        ahead += DRK_SECSLICES - DRK_RUN0;       /* (the run past the guard to come) */
    if (r && r->ack == c->req)
        ahead += r->wr - (c->sec < c->nsec ? 0u : c->rpos);
    ahead = ahead * DRK_NS[3] + c->nleft;
    return ahead < need && ahead < c->n - c->idx;
}

/* the kit, one block: each channel at its level, steps easing out, then the lane kits' output stage */
static __attribute__((noinline)) void drk_render(track_t *t, int32_t *out, uint32_t n, const vmod_t *m, const int16_t *p)
{
    drk_part_t *K = drk_part(trk_ix(t) % NPART);
    int32_t y[CTL] = {0}, x[CTL];
    if (!drk_live(K, p))
        return;
    for (uint32_t k = 0; k < DRK_NCH; k++) {
        drk_ch_t *c = &K->ch[k];
        int32_t s = 0, dried = 0;
        if (!c->on && !c->ease) {
            if (c->ring)
                drk_unring(c);
            continue;
        }
        if (c->on) {
            if (c->tail && !c->fade && drk_low(c, n)) {   /* the card fell behind: faded before it runs dry */
                c->fade = c->flen = DRK_CHOKE;
                if (drk_rings)
                    drk_rings->under++;
            }
            if (!drk_run(c, x, n))
                c->on = 0;
            drk_tone(c, x, n);
            int32_t e0, a0, a1;
            dre_next(&c->e, &e0);
            a1 = mulq15(mulq15(c->gain, dsk_level(p, c->lane, c->level)), c->e.e >> 9);
            if (c->snap) {
                a1 = (int32_t)(((int64_t)a1 * (32768 + ((c->snap * c->att) >> 15))) >> 15);
                c->att = (c->att * DRK_ATT) >> 15;
            }
            a0 = c->a < 0 ? a1 : c->a;
            c->a = a1;
            for (uint32_t i = 0; i < n; i++) {
                s = (int32_t)(((int64_t)x[i] * (a0 + (((a1 - a0) * (int32_t)i) >> CTL_LOG2)) * c->tg) >> 25);
                if (c->fade)
                    s = c->fade > (int32_t)i ? (int32_t)(((int64_t)s * (c->fade - (int32_t)i)) / c->flen) : 0;
                y[i] += s;
            }
            c->t += n;
            if (c->left > 0 && (c->left -= (int32_t)n) <= 0 && !c->fade)
                c->fade = c->flen = DRK_CHOKE;   /* a recorded hit's end */
            else if (c->fade && (c->fade -= (int32_t)n) <= 0)
                c->fade = 0, c->on = 0;
            if (c->e.e < DRE_LOW || (c->s->loop_at && c->t >= DR_LIFE))   /* (a one-shot: as long as its take) */
                c->on = 0;
            if (c->dry && c->on) {               /* ran dry all the same: the held sample eases out */
                c->on = 0;
                dried = 1;
                if (!c->fade && drk_rings)
                    drk_rings->under++;
            }
        }
        for (uint32_t i = 0; c->ease && i < n; i++) {
            y[i] += c->ease;
            c->ease -= c->ease >> DLK_EASE;
            if (c->ease > -(1 << DLK_EASE) && c->ease < (1 << DLK_EASE))
                c->ease = 0;
        }
        if (dried)
            c->ease += s;
        if (!c->on && c->ring)
            drk_unring(c);
        c->last = c->on ? s : 0;
    }
    dlk_out(y, out, n, m, p);
}

#endif
