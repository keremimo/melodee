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
 * last sample and eases it out (never a step), and either counts an underrun (host rings under).
 * Keys (a kit with a PAD3 pad in DRK_MODE_KEYS, drum_kit.h): the kit is an instrument. Its Keys pads are key zones (a
 * key plays the nearest root among the zones it is in, else the nearest of all), pitched from the root by the same
 * Hermite resampler; each of the part's voices (as many as DRK_NCH) plays its own channel, so the host's allocation is
 * the polyphony and its stealing (the oldest released first, then the oldest held but the lowest) the channels'. A
 * key's channel has an ADSR (the pad's, velocity and ACC to level as a hit's), TONE as a hit's, and its sustain loop
 * while the key is held (the predictor restored at the loop's slice, the seam's step eased out over ~1.5 ms), then on
 * to the trim's end. A card kit's key holds two rings while it loops past its head: the one it reads, the next pass's
 * from the loop's start (claimed in amp, on the audio's own core); none free, the pass plays on through the loop's end. */
#define DRK_NCH 16u                              /* hits at once; Keys: its voices (drum_cap: DV_NLANE) */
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
    /* PAD3 (kx) and Keys (key): the take from its first slice (the record's header's), its loop and trim (copied at
     * the hit: the sheet's edits never move under a sounding hit), the seam's ease (Q8), the ADSR (env Q24; ea a
     * block's attack step, ed / er a block's decay / release factor Q16, es sustain Q24; est 0 A, 1 D, 2 S, 3 R) */
    uint8_t key, kx, lmode, est, seamp, inring, ring2, lhead;
    uint8_t wait;                                /* blocks waited for a ring that holds its first slice (a card trim
                                                  * past the head), 0 none: silent meanwhile, not an underrun */
    uint16_t first, rslot;                       /* the take's first slice; a card pad's record (its rings' slot) */
    uint32_t lat, lsl, lend, req2;               /* the loop's start, its slice, its end; ring2's claim */
    int32_t lst[8];
    int32_t seam, env, ea, ed, er, es;
} drk_ch_t;
#ifndef DRK_CODEC_ONLY
struct drk_part {                                /* (drk_part_t: eng_drum.c) */
    drk_ch_t ch[DRK_NCH];
    const drk_pad_t *H[DRK_NPAD];                /* each pad's take (flash); 0: none */
    const uint8_t *L[DRK_NPAD];                  /* its sectors (the host's list) */
    uint8_t NS[DRK_NPAD];                        /* their count (a card kit's: 0, L 0, H its head in RAM) */
    uint16_t HN[DRK_NPAD];                       /* a card kit's: the head's slices */
    uint32_t HS[DRK_NPAD];                       /* .. the samples they hold */
    uint16_t card;                               /* the pads whose take goes on past the head (a card kit's) */
    int32_t nst;
    uint32_t gen;                                /* drk_user_gen when the part took its pads */
    uint8_t ready, kit, any;
    uint8_t split;                               /* this block's channels went out as CPU jobs (drk_batch): their sum
                                                  * in y, the output stage in drk_post */
    int16_t drv;                                 /* .. DRV as the block's voice had it */
    uint32_t sn;                                 /* .. its samples */
    vmod_t sm;                                   /* .. its modulation */
    int32_t y[CTL];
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
static uint32_t drk_card_head(const mod_cpad_v3 *cp, uint32_t *more, uint32_t *hs)
{
    const drk_pad_t *H = (const drk_pad_t *)(const void *)cp->head;
    uint32_t n = cp->n, idx = 0;
    *more = 0;
    if (!H || n <= DRK_FIRST || n > 0xFFFFu || drk_pad_head(H) || (!drk_v3(H) && H->loop_at) || n <= drk_first(H))
        return 0;
    for (uint32_t k = drk_first(H); k < n && idx < H->n; k++)
        idx += DRK_NS[cp->head[2u * k] >> 30];
    *more = idx < H->n;
    *hs = idx;
    return n;
}
/* a kit's pads into the part, if the table stands still meanwhile; else (or none) the part stays silent */
static void drk_user_take(drk_part_t *K, uint32_t u, uint32_t g)
{
    const drk_pad_t *H[DRK_NPAD];
    const uint8_t *L[DRK_NPAD];
    uint8_t NS[DRK_NPAD];
    uint16_t HN[DRK_NPAD];
    uint32_t HS[DRK_NPAD];
    uint32_t any = 0, card = 0;
    if (u >= DK_NUSER + DK_NCARD || (g & 1u) || (u >= DK_NUSER && (!drk_cpad || !drk_rings)))
        return;
    for (uint32_t p = 0; p < DRK_NPAD; p++) {
        H[p] = 0; L[p] = 0; NS[p] = 0; HN[p] = 0; HS[p] = 0;
        if (u >= DK_NUSER) {                     /* a card kit's: its head in RAM */
            uint32_t more, n = drk_card_head(&drk_cpad[(u - DK_NUSER) * DRK_NPAD + p], &more, &HS[p]);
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
        K->HS[p] = HS[p];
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
    if (c->ring2 && R)
        R->r[c->ring2 - 1u].req = 0;
    c->ring = c->ring2 = 0;
}
/* a free ring claimed from slice from of pad record slot: its number + 1 (*req its claim), 0 none free */
static uint8_t drk_ring_get(uint32_t slot, uint32_t from, uint32_t *req)
{
    mod_rings_v3 *R = drk_rings;
    for (uint32_t k = 0; R && k < MOD3_RING_N; k++) {
        mod_ring_v3 *r = &R->r[k];
        if (r->req)
            continue;
        r->from = from;
        r->rd = 0;
        __asm__ volatile("" ::: "memory");
        *req = ((++drk_seq & 0xFFFFFFu) << 8) | (slot + 1u);
        r->req = *req;
        return (uint8_t)(k + 1u);
    }
    return 0;
}
/* a ring for the hit's tail, from slice from of pad record slot (none free: the head alone, then a fade) */
static void drk_ring_claim(drk_ch_t *c, uint32_t slot, uint32_t from)
{
    c->rpos = 0;
    c->ring = drk_ring_get(slot, from, &c->req);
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
        if (c->key)                              /* (a key's, sounding on from Keys) */
            continue;
        if (!b || (c->fade && !b->fade) || (!!c->fade == !!b->fade && c->t > b->t))
            b = c;
    }
    return b ? b : &K->ch[0];
}

/* ---- PAD3, Keys: a pad's header as the hit reads its fields (Record kit's sheet's copy of the pad it edits: kit_take.c
 * rec_par; the main loop writes it with gen odd, and the audio, which interrupts it, then reads the record's) ---- */
static struct {
    volatile uint32_t gen;
    uint16_t slot;                               /* kit * 16 + pad (kit: the KIT value - DK_USER0) */
    uint8_t on;
    drk_pad3_t h;
} drk_ed;
static const drk_pad_t *drk_ed_over(uint32_t u, uint32_t p, const drk_pad_t *h)
{
    return h && drk_ed.on && !(drk_ed.gen & 1u) && drk_ed.slot == u * DRK_NPAD + p ? &drk_ed.h.b : h;
}
static const drk_pad_t *drk_h(const drk_part_t *K, uint32_t p)
{
    return drk_ed_over(K->kit - (uint32_t)DK_USER0, p, K->H[p]);
}
/* kit u's pad p's record's header as stored (a card kit's head in RAM), 0 none (or not one the player trusts) */
static const drk_pad_t *drk_rec_head(uint32_t u, uint32_t p)
{
    const drk_pad_t *h = 0;
    uint32_t n = 0;
    if (u < DK_NUSER) {
        const mod_rec_v3 *r = &drk_user[u * DRK_NPAD + p];
        if (r->n && r->at + r->n <= MOD3_REC_LIST)
            return (const drk_pad_t *)(const void *)DRK_SEC(drk_list[r->at]);
    } else if (u < DK_NUSER + DK_NCARD && drk_cpad) {
        const mod_cpad_v3 *cp = &drk_cpad[(u - DK_NUSER) * DRK_NPAD + p];
        h = (const drk_pad_t *)(const void *)cp->head;
        n = cp->n;
    }
    return h && n > DRK_FIRST && !drk_pad_head(h) && n > drk_first(h) ? h : 0;
}
static int drk_iskey(const drk_pad_t *h) { return h && drk_v3(h) && drk_x(h)->mode == DRK_MODE_KEYS; }
/* KIT value kv plays Keys: a pad of it is a key zone */
static int drk_kit_keys(int32_t kv)
{
    uint32_t u = (uint32_t)(kv - DK_USER0);
    if (kv < DK_USER0 || u >= DK_NUSER + DK_NCARD || (drk_user_gen & 1u))
        return 0;
    for (uint32_t p = 0; p < DRK_NPAD; p++)
        if (drk_iskey(drk_ed_over(u, p, drk_rec_head(u, p))))
            return 1;
    return 0;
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
    c->first = (uint16_t)drk_first(s);
    if (c->list) {
        drk_seek(c, c->first);
    } else {                                     /* (a card kit's head: one run in RAM) */
        c->src = (const uint32_t *)(const void *)s + 2u * c->first;
        c->end = (const uint32_t *)(const void *)s + 2u * c->hn;
    }
    c->inring = 0;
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
    c->inring = 1;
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
/* channel c to pad sound's take (f: its fields, drk_h), from its first sample or its trim's; a card pad's ring claimed
 * for what comes past the head */
static void drk_start(drk_ch_t *c, const drk_part_t *K, uint32_t sound, const drk_pad_t *f)
{
    const drk_pad_t *s = K->H[sound];
    uint32_t from;
    c->list = K->L[sound];
    c->s = s;
    c->hn = K->HN[sound];
    drk_stream_start(c, s);
    c->nsec = K->NS[sound];
    c->tail = (uint8_t)(K->card >> sound & 1u);
    from = c->hn;
    c->kx = (uint8_t)drk_v3(f);
    c->lat = f->loop_at;
    c->lmode = c->seamp = c->ring2 = c->lhead = c->wait = 0;
    c->seam = 0;
    c->rslot = (uint16_t)(MOD3_NSMP + (K->kit - (uint32_t)DK_CARD0) * DRK_NPAD + sound);
    if (c->kx) {
        const drk_padx_t *x = drk_x(f);
        c->lmode = x->lmode;
        c->lsl = f->loop_slice;
        c->lend = x->lend;
        for (uint32_t k = 0; k < 8u; k++)
            c->lst[k] = f->loop[k];
        c->n = x->tend;
        c->lhead = !c->list && x->lend <= K->HS[sound];   /* (a card pad's loop all in its head: no ring for it) */
        if (x->tstart) {                         /* the trim's slice, the predictor as it stood there */
            uint32_t at = c->first + x->tslice;
            for (uint32_t k = 0; k < 4u; k++) {
                c->h[k] = x->th[k];
                c->w[k] = x->tw[k];
            }
            if (c->list) {
                if (at / DRK_SECSLICES < c->nsec)
                    drk_seek(c, at);
                else
                    c->dry = 1;
            } else if (at < c->hn) {
                c->src = (const uint32_t *)(const void *)s + 2u * at;
            } else {                             /* (past a card pad's head: from its ring alone, once it is filled) */
                c->src = c->end;
                from = at;
                c->wait = 1;
            }
            c->idx = x->tstart;
        }
    }
    if (c->tail)                   /* past its head from the card: the ring claimed now, filled meanwhile */
        drk_ring_claim(c, c->rslot, from);
}
/* a hit on note at velocity vel */
static void drk_hit(track_t *t, uint32_t note, uint32_t vel)
{
    drk_part_t *K = drk_of(t);
    int16_t q[8];
    if (!K || K->kit < DK_USER0 || K->kit > DK_KIT_MAX || !K->any)
        return;
    uint32_t sound = drum_user_pad(t, note), lane = drum_user_lane(t, note);   /* (C4 .. D#5: the sixteen) */
    const int8_t *pc = drum_offs(t)->c[sound];
    const drk_pad_t *s = drk_h(K, sound);        /* (its fields: Record kit's sheet's while it edits the pad) */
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
    c->key = 0;
    drk_start(c, K, sound, s);
    /* a harder hit is brighter as well as louder (a recording of one velocity: the player's own touch) */
    int32_t dark = vel < 80u ? (int32_t)(80u - vel) / 2 : 0, v = clamp(q[2] - 64 + s->tone - dark, -64, 63);
    c->lk = v < 0 ? dr_lp1(dr_exp(s->pivot, v, 18)) : DRK_LPOFF;
    c->hk = v > 0 ? dr_lp1(s->pivot) : 0;
    c->hv = v > 0 ? v : 0;
    c->lp = c->hs = 0;
    c->gain = (int32_t)(((int64_t)dr8_level(vel, q[5]) * s->out) >> 12);
    c->tg = s->gain;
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
        uint32_t ms = (uint32_t)(((uint64_t)c->n * 32768u / s->inc) / 44u);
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
        if (!K->ch[k].key && (K->ch[k].on || K->ch[k].ease))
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

/* ---- a block of the stream: decoded a run at a time, then resampled. drk_next a sample at a time kept the predictor,
 * the bits and the last four samples in the channel (some 28 loads and stores a sample, ~125 instructions with the
 * Hermite: ~100 us a channel of every 2.9 ms half, 2026-12-08); here a slice's run is decoded with its state in
 * registers into a block's buffer and the buffer is read at the pitch: the same samples, to the bit ---- */
#define DRK_ZN 32u                               /* samples decoded for one pass of the resampler */
/* the next slice in hand (drk_next's own step): 0, or 1 the stream is dry */
static inline __attribute__((always_inline)) int drk_slice(drk_ch_t *restrict c)
{
    if (c->dry || (c->src == c->end && drk_more(c))) {   /* (a card's ring empty: the last sample held) */
        c->dry = 1;
        return 1;
    }
    uint32_t hi = c->src[0], lo = c->src[1], b = (hi >> 30) + 1u;
    c->src += 2;
    c->bits = (uint8_t)b;
    c->nleft = DRK_NS[b - 1u];
    c->sc = DRK_SF[(hi >> 26) & 15u];
    c->lv = DRK_LV[b - 1u];
    c->hi = (hi << 6) | (lo >> 26);
    c->lo = lo << 6;
    return 0;
}
/* m samples of the slice in hand into o (0 < m <= nleft): drk_next's, step for step */
static inline __attribute__((always_inline)) void drk_dec(drk_ch_t *restrict c, int32_t *restrict o, uint32_t m)
{
    uint32_t hi = c->hi, lo = c->lo;
    const uint32_t b = c->bits, sh = 32u - b;
    const int8_t *lv = c->lv;
    const int32_t sc = c->sc;
    int32_t h0 = c->h[0], h1 = c->h[1], h2 = c->h[2], h3 = c->h[3];
    int32_t w0 = c->w[0], w1 = c->w[1], w2 = c->w[2], w3 = c->w[3];
    c->nleft = (uint8_t)(c->nleft - m);
    do {
        int32_t r = (lv[hi >> sh] * sc) >> 2;
        hi = (hi << b) | (lo >> sh);
        lo <<= b;
        uint32_t pr = (uint32_t)h0 * (uint32_t)w0 + (uint32_t)h1 * (uint32_t)w1 + (uint32_t)h2 * (uint32_t)w2 +
                      (uint32_t)h3 * (uint32_t)w3;
        int32_t s = ((int32_t)pr >> 13) + r, d = r >> 4;
        s = s < -32768 ? -32768 : s > 32767 ? 32767 : s;
        w0 += (d ^ (h0 >> 31)) - (h0 >> 31);
        w1 += (d ^ (h1 >> 31)) - (h1 >> 31);
        w2 += (d ^ (h2 >> 31)) - (h2 >> 31);
        w3 += (d ^ (h3 >> 31)) - (h3 >> 31);
        h0 = h1;
        h1 = h2;
        h2 = h3;
        h3 = s;
        *o++ = s;
    } while (--m);
    c->hi = hi;
    c->lo = lo;
    c->h[0] = h0, c->h[1] = h1, c->h[2] = h2, c->h[3] = h3;
    c->w[0] = w0, c->w[1] = w1, c->w[2] = w2, c->w[3] = w3;
}
/* the stream's next m samples into o (the take holds them: idx + m <= n; the caller counts idx) */
static inline __attribute__((always_inline)) void drk_take(drk_ch_t *restrict c, int32_t *restrict o, uint32_t m)
{
    while (m) {
        if (!c->nleft && drk_slice(c)) {
            int32_t v = c->h[3];
            do
                *o++ = v;
            while (--m);
            return;
        }
        uint32_t k = m < c->nleft ? m : c->nleft;
        drk_dec(c, o, k);
        o += k;
        m -= k;
    }
}
static int drk_loop(drk_ch_t *restrict c);
/* the channel's next k samples into o, o[-1] the one before them: a pad's take (its tail looped, silence past a
 * one-shot's end), or (key) a PAD3 take's (its sustain loop while held, the seam's step eased out) */
static inline __attribute__((always_inline)) void drk_fill(drk_ch_t *restrict c, int32_t *restrict o, uint32_t k,
                                                           int key, int held)
{
    const drk_pad_t *s = c->s;
    while (k) {
        uint32_t r = k;
        if (key) {
            if (c->lmode && held) {
                if (c->idx >= c->lend && !drk_loop(c))
                    c->lmode = 0;                /* (no way back to the loop: the take plays on) */
                if (c->lmode)
                    r = c->idx >= c->lend ? 1u : c->lend - c->idx < r ? c->lend - c->idx : r;
            }
        } else if (c->idx >= c->n && s->loop_at) {   /* the tail again: the predictor as it stood there */
            const int32_t *st = s->loop;
            for (uint32_t j = 0; j < 4u; j++) {
                c->h[j] = st[j];
                c->w[j] = st[4u + j];
            }
            drk_seek(c, DRK_FIRST + s->loop_slice);
            c->nleft = 0;
            c->idx = s->loop_at;
            if (c->idx >= c->n)
                r = 1;
        }
        if (c->idx >= c->n) {
            for (uint32_t j = 0; j < r; j++)
                o[j] = 0;
        } else {
            if (r > c->n - c->idx)
                r = c->n - c->idx;
            drk_take(c, o, r);
            if (key && (c->seamp || c->seam))    /* the seam's step, eased out */
                for (uint32_t j = 0; j < r; j++) {
                    int32_t v = o[j];
                    if (c->seamp) {
                        c->seamp = 0;
                        c->seam = (o[(int32_t)j - 1] - v) * 256;
                    }
                    if (c->seam) {
                        v += c->seam >> 8;
                        c->seam -= c->seam >> 6;
                        if (c->seam > -256 && c->seam < 256)
                            c->seam = 0;
                    }
                    o[j] = v;
                }
        }
        c->idx += r;
        o += r;
        k -= r;
    }
}
/* between z[1] and z[2] at f (Q11) */
static inline __attribute__((always_inline)) int32_t drk_herm(const int32_t *z, int32_t f)
{
    int32_t a = z[0], b = z[1], e = z[2], d = z[3];
    int32_t c1 = (e - a) >> 1, c2 = a - ((5 * b) >> 1) + 2 * e - (d >> 1), c3 = ((d - a) >> 1) + ((3 * (b - e)) >> 1);
    return ((((((c3 * f) >> 11) + c2) * f >> 11) + c1) * f >> 11) + b;
}
/* the channel's stream at its pitch, one block into x (key: a PAD3 take's, drk_fill) */
static __attribute__((noinline)) void drk_block(drk_ch_t *restrict c, int32_t *x, uint32_t n, int key, int held)
{
    int32_t z[4u + DRK_ZN];
    uint32_t ph = c->ph;
    const uint32_t inc = c->inc;
    z[0] = c->z[0], z[1] = c->z[1], z[2] = c->z[2], z[3] = c->z[3];
    while (n) {
        uint32_t m = n, need = (uint32_t)(((uint64_t)m * inc + ph) >> 16), k;
        if (need > DRK_ZN) {                     /* (pitched up: as many outputs as the buffer's samples make; over
                                                  * DRK_ZN samples an output: one, decoded through, the last four kept) */
            m = (DRK_ZN << 16) / inc;
            if (!m)
                m = 1;
            need = (uint32_t)(((uint64_t)m * inc + ph) >> 16);
        }
        for (;;) {
            k = need < DRK_ZN ? need : DRK_ZN;
            if (k)
                drk_fill(c, z + 4, k, key, held);
            if (need == k)
                break;
            for (uint32_t j = 0; j < 4u; j++)
                z[j] = z[k + j];
            need -= k;
        }
        if (!(inc & 0xFFFFu) && ph < 32u && inc <= DRK_ZN << 16) {   /* (whole samples a sample: the Hermite at 0 is z[1]) */
            const int32_t *q = z + 1;
            uint32_t st = inc >> 16;
            for (uint32_t i = 0; i < m; i++) {
                q += st;
                x[i] = *q;
            }
        } else if (inc > DRK_ZN << 16) {         /* (m 1: between the last four) */
            ph = (ph + inc) & 0xFFFFu;
            x[0] = drk_herm(z + k, (int32_t)(ph >> 5));
        } else {
            const int32_t *q = z;
            for (uint32_t i = 0; i < m; i++) {
                ph += inc;
                q += ph >> 16;
                ph &= 0xFFFFu;
                x[i] = drk_herm(q, (int32_t)(ph >> 5));
            }
        }
        for (uint32_t j = 0; j < 4u; j++)
            z[j] = z[k + j];
        x += m;
        n -= m;
    }
    c->z[0] = z[0], c->z[1] = z[1], c->z[2] = z[2], c->z[3] = z[3];
    c->ph = ph;
}
/* a pad's take at its pitch, one block into x; 0 once a one-shot has ended */
static inline int drk_run(drk_ch_t *restrict c, int32_t *x, uint32_t n)
{
    int live = c->idx < c->n + 4u;
    drk_block(c, x, n, 0, 0);
    return live || c->s->loop_at;
}

/* a PAD3 take's sustain loop again: the predictor as it stood at the loop's start, the stream there (a card pad's: in
 * its head, or the next pass's ring); 0 when it cannot (a card pad with no ring for it: the pass plays on) */
static int drk_loop(drk_ch_t *restrict c)
{
    uint32_t at = c->first + c->lsl;
    if (c->list) {
        if (at / DRK_SECSLICES >= c->nsec)
            return 0;
        drk_seek(c, at);
    } else if (!c->inring && at < c->hn) {       /* (in the head, the ring still where it began: no ring for it) */
        c->src = (const uint32_t *)(const void *)c->s + 2u * at;
        c->end = (const uint32_t *)(const void *)c->s + 2u * c->hn;
    } else {
#ifndef DRK_CODEC_ONLY
        mod_rings_v3 *R = drk_rings;
        if (!c->ring2 || !R)
            return 0;
        if (c->ring)
            R->r[c->ring - 1u].req = 0;
        c->ring = c->ring2;                      /* (the next pass's: from the loop's start, or from past the head) */
        c->req = c->req2;
        c->ring2 = 0;
        c->rpos = 0;
        c->inring = 0;
        if (at < c->hn) {
            c->src = (const uint32_t *)(const void *)c->s + 2u * at;
            c->end = (const uint32_t *)(const void *)c->s + 2u * c->hn;
        } else {
            c->src = c->end;
        }
#else
        return 0;
#endif
    }
    for (uint32_t k = 0; k < 4u; k++) {
        c->h[k] = c->lst[k];
        c->w[k] = c->lst[4u + k];
    }
    c->nleft = 0;
    c->dry = 0;
    c->idx = c->lat;
    c->seamp = c->key;                           /* (a Drums pad's tail loops as a PAD2 one does: no ease) */
    return 1;
}
/* a PAD3 take (its trim's end, its sustain loop while held) at its pitch, one block into x; 0 once it has ended */
static inline int drk_krun(drk_ch_t *restrict c, int32_t *x, uint32_t n, int held)
{
    int live = c->idx < c->n + 4u;
    drk_block(c, x, n, 1, held);
    return live || (c->lmode && held);
}

#ifndef DRK_CODEC_ONLY
static inline __attribute__((always_inline)) void drk_tone(drk_ch_t *restrict c, int32_t *x, uint32_t n)
{
    const drk_pad_t *s = c->s;
    if (s->dark && c->idx >= c->lat && c->lk > DRK_LPMIN)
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
    if (r && r->ack == c->req && r->wr >= r->end)   /* (the whole file in: nothing the card could be behind on, its
                                                  * end the take's own; the slices left were counted at the densest,
                                                  * so a sparse tail looked short: every hit faded ~5 ms early and
                                                  * counted, 2026-12-08) */
        return 0;
    ahead = (uint32_t)(c->end - c->src) / 2u;
    if (c->sec < c->nsec && c->src < DRK_SEC(c->list[c->sec]) + 2u * DRK_RUN0)
        ahead += DRK_SECSLICES - DRK_RUN0;       /* (the run past the guard to come) */
    if (r && r->ack == c->req)
        ahead += r->wr - (c->sec < c->nsec ? 0u : c->rpos);
    ahead = ahead * DRK_NS[3] + c->nleft;
    return ahead < need && ahead < c->n - c->idx;
}

/* an underrun's why, for the host's dropout log (mod_rings_v3.rsv; rec_card.c rcd_watch): the ring (+ 1, 0 none),
 * its slices past the ones taken (0xFFF: not answered), the file all in, mid-stream, answered, the hit's samples left
 * / 16 */
static void drk_why(const drk_ch_t *c)
{
    mod_rings_v3 *R = drk_rings;
    const mod_ring_v3 *r = c->ring && R ? &R->r[c->ring - 1u] : 0;
    uint32_t ans = r && r->ack == c->req, past = ans ? r->wr - c->rpos : 0xFFFu, left = (c->n - c->idx) >> 4;
    if (!R)
        return;
    R->rsv = ((uint32_t)c->ring & 15u) | (past > 0xFFFu ? 0xFFFu : past) << 4 | (uint32_t)(ans && r->wr >= r->end) << 16 |
             (uint32_t)c->inring << 17 | ans << 18 | (left > 0xFFFu ? 0xFFFu : left) << 20;
}
/* a channel whose first slice is still on its way (a card trim past the head): 1 silent this block. Once its ring is
 * answered it plays (an empty answer: it runs dry and ends); none in DRK_WAIT blocks (~145 ms): it ends, counted */
#define DRK_WAIT 200u
static int drk_wait(drk_ch_t *c)
{
    mod_rings_v3 *R = drk_rings;
    const mod_ring_v3 *r = c->ring && R ? &R->r[c->ring - 1u] : 0;
    if (r && r->ack == c->req && (r->wr || !r->end)) {
        c->wait = 0;
        return 0;
    }
    if (!r || ++c->wait > DRK_WAIT) {
        c->wait = 0;
        c->on = 0;
        if (R)
            R->under += 1u << 24;                    /* (diagnostics by nibble: card_stats.py) */
    }
    return 1;
}

/* s * f / flen (a fade's step: 0 <= f <= flen, flen DRK_RING or DRK_CHOKE), to the bit, by the CPU's 32-bit divider:
 * s = a * flen + b, so a * f + b * f / flen (b s's sign, b * f under flen * flen). The 64-bit quotient is a routine
 * here, a sample of every fading channel: sixteen pads struck again at once, 1.7 ms of a 2.9 ms half (2026-12-08) */
static inline __attribute__((always_inline)) int32_t drk_fade(int32_t s, int32_t f, int32_t flen)
{
    int32_t a = s / flen, b = s - a * flen;
    return a * f + b * f / flen;
}
/* channels k0..k1 of the kit, one block, each at its level, summed onto y (p: the lanes' levels alone are read) */
static __attribute__((noinline)) void drk_mix(drk_part_t *K, uint32_t k0, uint32_t k1, int32_t *y, uint32_t n, const int16_t *p)
{
    int32_t x[CTL];
    for (uint32_t k = k0; k < k1; k++) {
        drk_ch_t *c = &K->ch[k];
        int32_t s = 0, dried = 0;
        if (c->key)                              /* (a key's: its voice renders it, drk_key_render) */
            continue;
        if (!c->on && !c->ease) {
            if (c->ring)
                drk_unring(c);
            continue;
        }
        if (c->on && !(c->wait && drk_wait(c))) {
            if (c->tail && !c->fade && drk_low(c, n)) {   /* the card fell behind: faded before it runs dry */
                c->fade = c->flen = DRK_CHOKE;
                if (drk_rings) {
                    drk_why(c);
                    drk_rings->under += c->inring ? 1u : 1u << 16;   /* (mid-stream / in its head) */
                }
            }
            if (!(c->kx ? drk_krun(c, x, n, 1) : drk_run(c, x, n)))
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
            const int32_t tg = c->tg, da = a1 - a0, fade = c->fade, flen = c->flen;
            if (!fade) {
                for (uint32_t i = 0; i < n; i++) {
                    s = (int32_t)(((int64_t)x[i] * (a0 + ((da * (int32_t)i) >> CTL_LOG2)) * tg) >> 25);
                    y[i] += s;
                }
            } else {
                for (uint32_t i = 0; i < n; i++) {
                    s = (int32_t)(((int64_t)x[i] * (a0 + ((da * (int32_t)i) >> CTL_LOG2)) * tg) >> 25);
                    s = fade > (int32_t)i ? drk_fade(s, fade - (int32_t)i, flen) : 0;
                    y[i] += s;
                }
            }
            c->t += n;
            if (c->left > 0 && (c->left -= (int32_t)n) <= 0 && !c->fade)
                c->fade = c->flen = DRK_CHOKE;   /* a recorded hit's end */
            else if (c->fade && (c->fade -= (int32_t)n) <= 0)
                c->fade = 0, c->on = 0;
            if (c->e.e < DRE_LOW || ((c->kx ? c->lmode : c->s->loop_at != 0) && c->t >= DR_LIFE))   /* (a one-shot: as long as its take) */
                c->on = 0;
            if (c->dry && c->on) {               /* ran dry all the same: the held sample eases out */
                c->on = 0;
                dried = 1;
                if (!c->fade && drk_rings)
                    drk_rings->under += 1u << 8;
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
}
/* the kit, one block: each channel at its level, steps easing out, then the lane kits' output stage */
static __attribute__((noinline)) void drk_render(track_t *t, int32_t *out, uint32_t n, const vmod_t *m, const int16_t *p)
{
    drk_part_t *K = drk_part(trk_ix(t) % NPART);
    int32_t y[CTL] = {0};
    if (!drk_live(K, p))
        return;
    drk_mix(K, 0, DRK_NCH, y, n, p);
    dlk_out(y, out, n, m, p);
}

/* ---- the kit's channels over both CPUs (the mixer's queue, audio_batch.h). One job for all sixteen ran on one CPU:
 * 1.66 ms of a 2.9 ms half with every channel sounding, the other CPU idle (2026-12-08). Here the channels go out two
 * to a job, each job's sum merged into the part's y by the queue (whole-number sums: any order, the same bits), and
 * the output stage, which is not linear, runs once on the sum in drk_post, after the queue's flush: the block's bits
 * are those of drk_render. A channel is one job's alone; the kit's tables are only read. The rings' underrun counters
 * (diagnostics) are added to from both CPUs unguarded: a count may be lost, never a sample ---- */
#define DRK_JOB_CH 2u                            /* channels a job */
#define DRK_JOB_COST 800u                        /* a sounding channel's block in the queue's units (~26 us; FM6's voice
                                                  * 1250, ~40 us) */
typedef struct {
    drk_part_t *K;
    uint32_t k0, k1, n;
    int16_t ln[DV_NLANE];
} drk_job_t;
_Static_assert(sizeof(drk_job_t) <= AUDIO_BATCH_BYTES, "the channels' job descriptor");
static void drk_job_kernel(const void *data, int32_t *pcm)
{
    const drk_job_t *j = data;
    int16_t params[P_COUNT];
    for (uint32_t k = 0; k < DV_NLANE; k++)
        params[P_LN0 + k] = j->ln[k];
    drk_mix(j->K, j->k0, j->k1, pcm, j->n, params);
}
/* the pads' voice's block from the mixer's pass (audio_batch_active): 1 its channels are queued, 0 not (the caller
 * renders it whole) */
static int drk_batch(track_t *t, uint32_t n, const vmod_t *m)
{
    drk_part_t *K = drk_part(trk_ix(t) % NPART);
    const int16_t *p = t->p;
    drk_job_t job;
    if (!drk_live(K, p) || p[P_SPRD] > 0)        /* (SPREAD: the voice's block goes to a side's buffer, not the part's) */
        return 0;
    if (n > CTL)
        n = CTL;
    for (uint32_t i = 0; i < n; i++)
        K->y[i] = 0;
    K->sm = *m;
    K->drv = p[P_E7];
    K->sn = n;
    K->split = 1;
    job.K = K;
    job.n = n;
    for (uint32_t k = 0; k < DV_NLANE; k++)
        job.ln[k] = p[P_LN0 + k];
    for (uint32_t k0 = 0; k0 < DRK_NCH; k0 += DRK_JOB_CH) {
        uint32_t live = 0;
        for (uint32_t k = k0; k < k0 + DRK_JOB_CH; k++) {
            drk_ch_t *c = &K->ch[k];
            if (c->key)
                continue;
            if (c->on || c->ease)
                live++;
            else if (c->ring)
                drk_unring(c);
        }
        if (!live)
            continue;
        job.k0 = k0;
        job.k1 = k0 + DRK_JOB_CH;
        audio_batch_push_cost(drk_job_kernel, &job, sizeof job, K->y, n, AP_808, live * DRK_JOB_COST);
    }
    return 1;
}
/* the part's block after its voices and the queue's flush: the queued channels' sum through the output stage */
static void drk_post(track_t *t, int32_t *out, uint32_t n, uint32_t nr)
{
    drk_part_t *K = drk_part(trk_ix(t) % NPART);
    int16_t params[P_COUNT];
    (void)n; (void)nr;
    if (!K || !K->ready || !K->split)
        return;
    K->split = 0;
    params[P_E7] = K->drv;                       /* (all dlk_out reads) */
    dlk_out(K->y, out, K->sn, &K->sm, params);
}

/* ---- Keys: a key on its voice's channel ---- */
/* the zone for note: of the Keys pads whose keys hold it the nearest root, else the nearest root of all (a tie: the
 * lower pad); DRK_NPAD none */
static uint32_t drk_zone(const drk_part_t *K, uint32_t note)
{
    uint32_t best = DRK_NPAD, bd = 0xFFu, bin = 0;
    for (uint32_t p = 0; p < DRK_NPAD; p++) {
        const drk_pad_t *h = drk_h(K, p);
        if (!drk_iskey(h))
            continue;
        const drk_padx_t *x = drk_x(h);
        uint32_t in = note >= x->lo && note <= x->hi, d = note > x->root ? note - x->root : x->root - note;
        if (in > bin || (in == bin && d < bd)) {
            best = p;
            bd = d;
            bin = in;
        }
    }
    return best;
}
/* a block's attack step (Q24), a block's decay / release factor to -60 dB in ms (Q16) */
static int32_t drk_eatt(uint32_t ms)
{
    uint32_t b = ms * (FS / 1000u) / CTL;
    return b ? (int32_t)((1u << 24) / b) : 1 << 24;
}
static int32_t drk_efall(uint32_t ms)
{
    if (!ms)
        return 0;
    float f = dlk_exp2(-9.9658f * (float)CTL / ((float)ms * (float)FS / 1000.0f));
    return (int32_t)(f * 65535.0f);
}
/* voice v's key: its zone's take on the voice's channel */
static void drk_key(track_t *t, voice_t *v)
{
    drk_part_t *K = drk_of(t);
    int16_t q[8];
    uint32_t i = voice_ix(t, v), note = v->note, sound;
    if (!K || K->kit < DK_USER0 || K->kit > DK_KIT_MAX || !K->any || i >= DRK_NCH ||
        (sound = drk_zone(K, note)) >= DRK_NPAD)
        return;
    const drk_pad_t *s = drk_h(K, sound);
    const drk_padx_t *x = drk_x(s);
    const int8_t *pc = drum_offs(t)->c[sound];
    drk_ch_t *c = &K->ch[i];
    dlk_values(t->p, pc, sound, q);
    c->ease = c->on || c->ease ? c->last : 0;   /* (a stolen key's step eases out) */
    drk_unring(c);
    /* the key from the root, the pad's own semitones and TUNE, the part's TUNE (+- 12) */
    int32_t tune = clamp(((int32_t)note - (int32_t)x->root + s->st + pc[0]) * 16 + (q[1] - 64) * 3, -768, 384);
    c->inc = (uint32_t)((float)s->inc * 2.0f * dlk_exp2((float)tune / 192.0f));
    c->ph = 0;
    c->key = 1;
    drk_start(c, K, sound, s);
    int32_t dark = v->vel < 80u ? (int32_t)(80u - v->vel) / 2 : 0, tv = clamp(q[2] - 64 + s->tone - dark, -64, 63);
    c->lk = tv < 0 ? dr_lp1(dr_exp(s->pivot, tv, 18)) : DRK_LPOFF;
    c->hk = tv > 0 ? dr_lp1(s->pivot) : 0;
    c->hv = tv > 0 ? tv : 0;
    c->lp = c->hs = 0;
    c->gain = (int32_t)(((int64_t)dr8_level(v->vel, q[5]) * s->out) >> 12);
    c->tg = s->gain;
    c->level = (uint8_t)(127 - pc[3]);
    c->lane = (uint8_t)drum_user_lane(t, DRUM_USER_C4 + sound);
    c->snap = 0;
    c->att = 0;
    c->left = 0;
    c->ea = drk_eatt(x->att);
    c->ed = drk_efall(x->dec);
    c->er = drk_efall(x->rel);
    c->es = (int32_t)((((uint32_t)x->sus << 14) / 1000u) << 10);   /* (x 1000 would not fit 32 bits) */
    c->env = 0;
    c->est = 0;
    c->fade = c->flen = 0;
    c->a = -1;
    c->t = 0;
    c->sound = (uint8_t)sound;
    c->on = 1;
}
/* the ADSR one block on (held: the key down) */
static void drk_adsr(drk_ch_t *c, int held)
{
    if (!held && c->est < 3u)
        c->est = 3;
    if (c->est == 0u) {
        c->env += c->ea;
        if (c->env >= 1 << 24) {
            c->env = 1 << 24;
            c->est = 1;
        }
    } else if (c->est == 1u) {
        int32_t d = (int32_t)(((uint32_t)((c->env - c->es) >> 8) * (uint32_t)c->ed) >> 8);
        c->env = c->es + d;
        if (d < 256) {
            c->env = c->es;
            c->est = 2;
        }
    } else if (c->est == 3u) {
        c->env = (int32_t)(((uint32_t)(c->env >> 8) * (uint32_t)c->er) >> 8);
    }
}
/* voice v's channel, once a control tick on the audio's own core before the renders: 1 while it sounds. A card key
 * that loops past its head claims the next pass's ring here (never on CPU1: rings are claimed on one core) */
static int drk_key_amp(track_t *t, voice_t *v)
{
    drk_part_t *K = drk_part(trk_ix(t));
    uint32_t i = voice_ix(t, v);
    if (!drk_live(K, t->p) || i >= DRK_NCH || !K->ch[i].key)
        return 0;
    drk_ch_t *c = &K->ch[i];
    if (c->on && c->tail && c->lmode && !c->lhead) {
        uint32_t at = c->first + c->lsl;
        if (v->gate && !c->ring2 && c->idx >= c->lat)
            c->ring2 = drk_ring_get(c->rslot, at < c->hn ? c->hn : at, &c->req2);
        else if (!v->gate && c->ring2 && drk_rings) {
            drk_rings->r[c->ring2 - 1u].req = 0;
            c->ring2 = 0;
        }
    }
    return c->on || c->ease;
}
/* voice v's channel, one block: the take, TONE, the ADSR at its level, a stolen step easing out, the kit's output */
static __attribute__((noinline)) void drk_key_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m,
                                                     const int16_t *p)
{
    drk_part_t *K = drk_part(trk_ix(t) % NPART);
    uint32_t i = voice_ix(t, v);
    int32_t y[CTL] = {0}, x[CTL], s = 0, dried = 0;
    if (!drk_live(K, p) || i >= DRK_NCH)
        return;
    drk_ch_t *c = &K->ch[i];
    if (!c->key || (!c->on && !c->ease))
        return;
    if (c->on && !(c->wait && drk_wait(c))) {
        int held = v->gate != 0;
        if (c->tail && !c->fade && drk_low(c, n)) {   /* the card fell behind: faded before it runs dry */
            c->fade = c->flen = DRK_CHOKE;
            if (drk_rings) {
                drk_why(c);
                drk_rings->under += c->inring ? 1u << 4 : 1u << 20;   /* (a key's: mid-stream / head) */
            }
        }
        if (!drk_krun(c, x, n, held))
            c->on = 0;
        drk_tone(c, x, n);
        drk_adsr(c, held);
        int32_t a0, a1 = mulq15(mulq15(c->gain, dsk_level(p, c->lane, c->level)), c->env >> 9);
        a0 = c->a < 0 ? 0 : c->a;               /* (the attack from silence) */
        c->a = a1;
        for (uint32_t k = 0; k < n; k++) {
            s = (int32_t)(((int64_t)x[k] * (a0 + (((a1 - a0) * (int32_t)k) >> CTL_LOG2)) * c->tg) >> 25);
            if (c->fade)
                s = c->fade > (int32_t)k ? drk_fade(s, c->fade - (int32_t)k, c->flen) : 0;
            y[k] += s;
        }
        c->t += n;
        if (c->fade && (c->fade -= (int32_t)n) <= 0)
            c->fade = 0, c->on = 0;
        if (c->est == 3u && c->env < 1 << 10)   /* released to -84 dB */
            c->on = 0;
        if (c->dry && c->on) {                   /* ran dry all the same: the held sample eases out */
            c->on = 0;
            dried = 1;
            if (!c->fade && drk_rings)
                drk_rings->under += 1u << 8;
        }
    }
    for (uint32_t k = 0; c->ease && k < n; k++) {
        y[k] += c->ease;
        c->ease -= c->ease >> DLK_EASE;
        if (c->ease > -(1 << DLK_EASE) && c->ease < (1 << DLK_EASE))
            c->ease = 0;
    }
    if (dried)
        c->ease += s;
    if (!c->on && (c->ring || c->ring2))
        drk_unring(c);
    c->last = c->on ? s : 0;
    dlk_out(y, out, n, m, p);
}

#endif
