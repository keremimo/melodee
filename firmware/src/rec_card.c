/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Card records (mod_abi3.h host 7): a pad's take that goes on past its flash, on the m-card (MELODEE_SD, card.c). Main
 * loop only, as every card call: the audio reads RAM alone.
 *
 * On the card, MELODEE/PADS/ holds one file per card record, named after its flash head's CRC (its pool record's crc:
 * the host's own key, so the synth's bytes stay the synth's): "1A2B3C4D.MPD", the whole record, the same bytes as a
 * flash record's payload (slice k at byte 8 k), its first MOD3_CARD_HEAD bytes the flash's head. A take is written to
 * MELODEE/PADS/TAKE.TMP as it is encoded (rec_store.c rec_card: the bytes past the head in order through REC_CW bytes of
 * the take's stage, 4 KB at a time on the card's own 4 KB boundaries), the head into its place once it has ended, then
 * renamed. A record deleted (Clear pad, Delete kit, a new take over it) takes its file along when the card is in.
 *
 * Playing (rcd_poll, every pass of the main loop, between two LCD transfers as every card call is): a ring the audio
 * claimed (req != ack) gets its record's file opened at the slice it asked for; then every ring is topped up, up to
 * RCD_CHUNK slices at a time, in turns, RCD_BUDGET_MS a pass at most. The rings' RAM (RES_CARD_RING, MOD3_RING_N
 * rings of RCD_RING_MAX slices, fewer when the arena is short) is borrowed from the audio arena while any ring is
 * claimed and RCD_KEEP_MS after. Without the card (taken out, given to the computer) nothing is filled: the hits fade
 * at their heads' ends. */
#define RCD_DIR "MELODEE/PADS"
#define RCD_TMP RCD_DIR "/TAKE.TMP"
#define RCD_RING_MAX 512u                        /* slices a ring holds: 4 KB, ~160 ms at the densest (14 a slice) */
#define RCD_RING_MIN 64u
#define RCD_CHUNK 256u                           /* slices a ring is given at a time */
#define RCD_BUDGET_MS 24u                        /* a pass's card time, at most: 8 rings at the densest need ~20 KB a 100 ms pass, ~18 ms at 12 MHz */
#define RCD_KEEP_MS 10000u                       /* the rings' RAM kept after the last claim */
#define RCD_SPARE_KB 1024u                       /* a take leaves this much of the card free */
static struct {
    FIL f[MOD3_RING_N];                          /* each ring's file (open while req[k]) */
    FIL tf;                                      /* the take's */
    uint32_t req[MOD3_RING_N], from[MOD3_RING_N], seen[MOD3_RING_N], at[MOD3_RING_N];   /* the claim each file
                                                  * serves, its first slice; rd as last seen, since when */
    uint32_t *mem, slices, idle;                 /* the rings' RAM, slices each, the last time one was claimed */
    uint32_t tpos, tn;                           /* the take's file: written up to tpos, tn bytes waiting */
    uint32_t opens, fails, reclaims, kb, short_ram;   /* since power-on, for the console */
    uint8_t take, hooked;
} rcd __attribute__((section(".pool")));

static void rcd_name(char *p, uint32_t key)      /* "MELODEE/PADS/1A2B3C4D.MPD" */
{
    static const char HEX[] = "0123456789ABCDEF";
    uint32_t n;
    str_cpy(p, RCD_DIR "/", 24);
    n = str_len(p);
    for (uint32_t i = 0; i < 8u; i++) p[n + i] = HEX[(key >> (28u - 4u * i)) & 15u];
    str_cpy(p + n + 8u, ".MPD", 5);
}

/* ---- playing: the rings ---- */
static void rcd_close(uint32_t k)
{
    if (rcd.req[k]) (void)f_close(&rcd.f[k]);
    rcd.req[k] = 0;
}
/* the card gone (taken out, unmounted, the computer's): every file let go, every ring unanswered (the hits fade) */
static void rcd_lost(void)
{
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        rcd.req[k] = 0;                          /* (the volume is gone: nothing to close) */
        rec_rings->r[k].ack = 0;
    }
    if (rcd.take) { rcd.take = 0; rcd.tn = 0; }
}
static int rcd_alloc(void)
{
    uint32_t *p = 0, n;
    UA_MEMORY_GUARD_OFF();                       /* (not the cache's RAM: SPI1's DMA does not reach it) */
    for (n = RCD_RING_MAX; n >= RCD_RING_MIN && !p; n /= 2u)
        p = resource_allocate_impl(RES_CARD_RING, n * 8u * MOD3_RING_N, 0, 1u << RESOURCE_CACHE_BANK);
    UA_MEMORY_GUARD_ON();
    if (!p) { rcd.short_ram++; return 0; }
    rcd.slices = n * 2u;                         /* (the loop halved it once more) */
    rcd.mem = p;
    return 1;
}
static void rcd_free(void)
{
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        rcd_close(k);
        rec_rings->r[k].ack = 0;
        rec_rings->r[k].buf = 0;
    }
    UA_MEMORY_GUARD_OFF();
    resource_release(RES_CARD_RING);
    UA_MEMORY_GUARD_ON();
    rcd.mem = 0;
}
/* ring k's claim answered: its record's file at the slice asked for (none: answered empty, the hit fades) */
static void rcd_answer(uint32_t k, uint32_t q, uint32_t now)
{
    mod_ring_v3 *r = &rec_rings->r[k];
    char p[32];
    uint32_t end = 0, from, key;
    r->ack = 0;
    __asm__ volatile("" ::: "memory");
    from = r->from;
    __asm__ volatile("" ::: "memory");
    if (r->req != q)
        return;                                  /* (claimed again meanwhile: the next pass) */
    rcd_close(k);
    key = rec_card_key((q & 0xFFu) - 1u);
    r->wr = 0;
    r->mask = rcd.slices - 1u;
    r->buf = rcd.mem + 2u * rcd.slices * k;
    if (key) {
        rcd_name(p, key);
        if (f_open(&rcd.f[k], p, FA_READ) == FR_OK) {
            uint32_t size = (uint32_t)f_size(&rcd.f[k]) / 8u;
            if (size > from && f_lseek(&rcd.f[k], (FSIZE_t)from * 8u) == FR_OK) {
                end = size - from;
                rcd.req[k] = q;
                rcd.from[k] = from;
                rcd.opens++;
            } else {
                (void)f_close(&rcd.f[k]);
            }
        }
    }
    if (!end) rcd.fails++;
    r->end = end;
    rcd.seen[k] = 0;
    rcd.at[k] = now;
    __asm__ volatile("" ::: "memory");
    r->ack = q;
}
/* ring k topped up by one chunk: 1 it took slices (or changed), 0 nothing to do */
static int rcd_ring(uint32_t k, uint32_t now)
{
    mod_ring_v3 *r = &rec_rings->r[k];
    uint32_t q = r->req;
    if (!q) { rcd_close(k); return 0; }
    if (q != r->ack) { rcd_answer(k, q, now); return 1; }
    if (r->rd != rcd.seen[k]) { rcd.seen[k] = r->rd; rcd.at[k] = now; }
    else if (now - rcd.at[k] > MOD3_RING_IDLE_MS) {   /* a claim nobody reads any more (a part gone): taken back */
        fm1_irq_off();
        if (r->req == q) r->req = 0;
        fm1_irq_on();
        rcd.reclaims++;
        rcd_close(k);
        return 0;
    }
    if (rcd.req[k] != q)
        return 0;                                /* (its file did not open) */
    uint32_t wr = r->wr, rd = r->rd, m = r->mask, n = m + 1u - (wr - rd), at = wr & m, left = r->end - wr;
    if (n > left) n = left;
    if (n > m + 1u - at) n = m + 1u - at;
    if (n > RCD_CHUNK) n = RCD_CHUNK;
    uint32_t mis = (rcd.from[k] + wr + n) & 63u;   /* (ends on the card's sectors: whole ones go by DMA) */
    if (n > mis + 32u) n -= mis;
    if (!n || (n < 32u && n < left))
        return 0;
    UINT got;
    if (f_read(&rcd.f[k], r->buf + 2u * at, n * 8u, &got) != FR_OK || got != n * 8u) {
        rcd.fails++;
        rcd_close(k);                            /* (the card gone or damaged: the hit fades) */
        return 0;
    }
    __asm__ volatile("" ::: "memory");
    r->wr = wr + n;
    rcd.kb += n * 8u;
    return 1;
}
static void rcd_hooks(void);
/* the main loop: claims answered, rings filled */
static void rcd_poll(uint32_t now)
{
    uint32_t any = 0, t0 = fm1_ms;
    if (!rcd.hooked) rcd_hooks();
    for (uint32_t k = 0; k < MOD3_RING_N; k++) any |= rec_rings->r[k].req;
    if (!any) {
        for (uint32_t k = 0; k < MOD3_RING_N; k++) rcd_close(k);
        if (rcd.mem && now - rcd.idle > RCD_KEEP_MS) rcd_free();
        return;
    }
    rcd.idle = now;
    if (!card_ready() || (!rcd.mem && !rcd_alloc()))
        return;
    for (int more = 1; more && fm1_ms - t0 < RCD_BUDGET_MS;) {
        more = 0;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) more |= rcd_ring(k, now);
        fm1_wdt_feed();
    }
}

/* ---- recording: the take's file (rec_store.c rec_card) ---- */
static uint8_t *rcd_cw(void) { return rec_stage + MOD3_CARD_HEAD; }
static int rcd_take_open(uint32_t *room)
{
    uint32_t kb;
    if (!card_ready() || card.free_kb < 2u * RCD_SPARE_KB)
        return -1;
    (void)f_mkdir(CARD_SUB[CK_CARD]);
    (void)f_mkdir(RCD_DIR);
    if (f_open(&rcd.tf, RCD_TMP, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return -1;
    if (f_lseek(&rcd.tf, MOD3_CARD_HEAD) != FR_OK) {   /* (the head's place: written last) */
        (void)f_close(&rcd.tf);
        (void)f_unlink(RCD_TMP);
        return -1;
    }
    rcd.tpos = MOD3_CARD_HEAD;
    rcd.tn = 0;
    rcd.take = 1;
    kb = card.free_kb - RCD_SPARE_KB;
    *room = kb >= 0x1FFC00u ? 0x7FF00000u : kb * 1024u;
    return 0;
}
/* the bytes waiting out to the card, 4 KB of the file at a time (all: the rest too) */
static int rcd_take_flush(int all)
{
    uint8_t *b = rcd_cw();
    while (rcd.tn) {
        UINT w;
        uint32_t k = 4096u - (rcd.tpos & 4095u);
        if (k > rcd.tn) {
            if (!all) break;
            k = rcd.tn;
        }
        if (f_write(&rcd.tf, b, k, &w) != FR_OK || w != k)
            return -1;
        for (uint32_t i = k; i < rcd.tn; i++) b[i - k] = b[i];   /* (the rest to the front: no memmove here) */
        rcd.tpos += k;
        rcd.tn -= k;
        fm1_wdt_feed();
    }
    return 0;
}
static int rcd_take_put(uint32_t off, const uint8_t *p, uint32_t n)
{
    uint8_t *b = rcd_cw();
    if (!rcd.take || off != rcd.tpos + rcd.tn)
        return -1;
    while (n) {
        uint32_t k = REC_CW - rcd.tn < n ? REC_CW - rcd.tn : n;
        memcpy(b + rcd.tn, p, k);
        rcd.tn += k; p += k; n -= k;
        if (rcd_take_flush(0))
            return -1;
    }
    return 0;
}
static void rcd_take_drop(void)
{
    if (!rcd.take) return;
    rcd.take = 0;
    (void)f_close(&rcd.tf);
    (void)f_unlink(RCD_TMP);
}
/* the take's len bytes whole on the card: the rest out, the head into its place, the file named after key */
static int rcd_take_close(const uint8_t *head, uint32_t len, uint32_t key)
{
    char p[32];
    UINT w;
    FILINFO fi;
    if (!rcd.take || rcd_take_flush(1) || rcd.tpos != len || f_lseek(&rcd.tf, 0) != FR_OK ||
        f_write(&rcd.tf, head, MOD3_CARD_HEAD, &w) != FR_OK || w != MOD3_CARD_HEAD) {
        rcd_take_drop();
        return -1;
    }
    rcd.take = 0;
    if (f_close(&rcd.tf) != FR_OK) { (void)f_unlink(RCD_TMP); return -1; }
    rcd_name(p, key);
    if (f_stat(p, &fi) == FR_OK || f_rename(RCD_TMP, p) != FR_OK) {   /* (a file of that key: another record's) */
        (void)f_unlink(RCD_TMP);
        return -1;
    }
    return 0;
}
static void rcd_gone(uint32_t key)
{
    char p[32];
    if (!card_ready()) return;
    rcd_name(p, key);
    (void)f_unlink(p);
}
static void rcd_hooks(void)
{
    rec_card.open = rcd_take_open;
    rec_card.put = rcd_take_put;
    rec_card.close = rcd_take_close;
    rec_card.drop = rcd_take_drop;
    rec_card.gone = rcd_gone;
    rcd.hooked = 1;
}
