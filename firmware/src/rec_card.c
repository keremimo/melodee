/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Card kits (mod_abi3.h host 7): kits whose pads live on the m-card (MELODEE_SD, card.c), none of their bytes in the
 * flash. Main loop only, as every card call: the audio reads RAM alone.
 *
 * On the card, a card kit is a folder: MELODEE/KITS/<name>/ with PAD01.MPD .. PAD16.MPD, each a whole pad record (the
 * synth's bytes, slice k at byte 8 k, as a flash record's payload; the firmware never looks inside them). Any number
 * of them; KIT shows them by name after KIT 8, in the folder's order (read from the card as the knob goes: no list
 * kept in RAM; a name longer than RCK_NAME - 1 by its short name). MOD3_NCKIT of them play at
 * once (rck: the card kit slots, KIT values rec0 + MOD3_NREC + c); a slot keeps its kit's name and its pads' heads, the
 * first RCK_HEAD bytes of each file, in RAM it borrows from the audio arena (RES_CARD_KIT0 + c: only the pads there are,
 * as long as they are). A kit picked when every slot is taken goes into the one used longest ago that no track plays
 * (LRU); none: "4 CARD KITS IN USE". A kit whose folder is not there (no card, deleted) keeps its slot and its name,
 * silent, until a card that has it comes in (rck_mounted).
 *
 * Playing (rcd_serve): a hit plays its head from RAM and claims a ring for the rest; the main loop opens the pad's
 * file at the slice asked for and tops the ring up, RCD_CHUNK slices at a time. It is served between the screen's
 * transfers (lcd.c: every LCD_BAND bytes, lcd_svc) and every pass of the main loop (rcd_poll), so a claim waits for a
 * band, not a frame: the head only has to cover that wait (rcd.gap_max, the console's card command, is the longest
 * seen). The rings' RAM (RES_CARD_RING, MOD3_RING_N rings of RCD_RING_MAX slices, fewer when the arena is short) is
 * borrowed while any ring is claimed and RCD_KEEP_MS after. Without the card nothing is filled: hits fade at their
 * heads' ends.
 *
 * Recording (Record kit on a track that plays a card kit, rec_store.c REC_CARD_SLOT): the take goes to the kit's
 * folder as TAKE.TMP as it is encoded (the bytes past the stage's first RCD_TH in order, through REC_CW bytes of the
 * stage, 4 KB at a time on the card's own 4 KB boundaries), its first RCD_TH bytes (the record's header, written
 * last) at the end, then renamed over the pad's file; the slot's heads are read again. */
#define RCK_DIR "MELODEE/KITS"
#define RCK_NAME 24u                             /* a card kit's name, its folder's (the 0 too); a longer one goes by
                                                  * its short name */
#define RCK_HEAD 768u                            /* a pad's head in RAM, bytes: the record's header and 87 slices,
                                                  * >= 27 ms at the densest (44.1 kHz, 14 samples a slice) */
#define RCD_RING_MAX 512u                        /* slices a ring holds: 4 KB, ~160 ms at the densest */
#define RCD_RING_MIN 64u
#define RCD_CHUNK 128u                           /* slices a ring is given at a time (1 KB: ~0.8 ms at 12 MHz) */
#define RCD_SVC_US 1500u                         /* card time between two screen bands, at most */
#define RCD_BUDGET_MS 24u                        /* .. a main loop pass's */
#define RCD_KEEP_MS 10000u                       /* the rings' RAM kept after the last claim */
#define RCD_SPARE_KB 1024u                       /* a take leaves this much of the card free */
#define REC_CW 8192u                             /* a take's bytes past RCD_TH staged before they go to the card */
#define RCD_TH 512u                              /* a take's first bytes kept in the stage (its header goes there last) */
#ifdef FM1_IRQ_TARGET
#define RCD_US() fm1_micros()
#else
#define RCD_US() (fm1_ms * 1000u)
#endif
_Static_assert(RCD_TH >= 128u && REC_CW >= 4096u, "a card take's stage");
static uint32_t rcd_stage_n(void) { return RCD_TH + REC_CW; }

static struct {
    FIL f[MOD3_RING_N];                          /* each ring's file (open while req[k]) */
    FIL tf;                                      /* the take's (and rck_load's while none goes on) */
    uint32_t req[MOD3_RING_N], from[MOD3_RING_N], seen[MOD3_RING_N], at[MOD3_RING_N];   /* the claim each file
                                                  * serves, its first slice; rd as last seen, since when */
    uint32_t *mem, slices, idle;                 /* the rings' RAM, slices each, the last time one was claimed */
    uint32_t tpos, tn, tslot;                    /* the take's file: written up to tpos, tn bytes waiting; its pad */
    uint8_t *stage;                              /* .. its stage (Record kit's: RCD_TH, then REC_CW) */
    uint32_t tried;                              /* (rcd_poll: the rings last asked for, ms) */
    uint32_t svc_at, gap_max, svc_n, svc_us;     /* the last service (us; 0 none claimed), the longest wait between
                                                  * two while a ring was claimed; services that served, their time */
    uint32_t opens, fails, reclaims, kb, short_ram;   /* since power-on, for the console */
    uint8_t take, hooked, claimed;
} rcd __attribute__((section(".pool")));

/* the card kit slots */
static struct {
    char name[RCK_NAME];                         /* the kit (""): its folder's name */
    uint8_t on, missing;                         /* bound; its folder not on the card (silent) */
    uint32_t used, bytes;                        /* when last picked (rckl.tick); the heads' RAM */
} rck[MOD3_NCKIT] __attribute__((section(".pool")));
static struct {
    char name[RCK_NAME];                         /* rck_listed's answer */
    uint32_t n, gen, tick;                       /* the card's kits, counted at the card's gen (0: not yet); the LRU
                                                  * clock */
} rckl __attribute__((section(".pool")));

static int rck_eq(const char *a, const char *b)  /* the same name, any case */
{
    for (;; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
/* "MELODEE/KITS/<name>[/PADnn.MPD]" (pad 0..15; MOD3_RPAD: the take's TAKE.TMP; -1: the folder) */
static void rck_path(char *p, const char *nm, int32_t pad)
{
    uint32_t n;
    str_cpy(p, RCK_DIR "/", 40);
    n = str_len(p);
    str_cpy(p + n, nm, RCK_NAME);
    n = str_len(p);
    if (pad < 0) return;
    if (pad >= (int32_t)MOD3_RPAD) { str_cpy(p + n, "/TAKE.TMP", 10); return; }
    str_cpy(p + n, "/PAD00.MPD", 11);
    p[n + 4u] = (char)('0' + (pad + 1) / 10);
    p[n + 5u] = (char)('0' + (pad + 1) % 10);
}

/* ---- the card's kits: MELODEE/KITS's folders, in the folder's order ---- */
/* the i-th kit's name into rckl.name (i past the last: counts them, rckl.n); 1 found */
static int rck_walk(uint32_t i)
{
    DIR d;
    FILINFO fi;
    uint32_t k = 0;
    rckl.name[0] = 0;
    if (!card_ready() || f_opendir(&d, RCK_DIR) != FR_OK)
        return 0;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        const char *nm = str_len(fi.fname) < RCK_NAME ? fi.fname : fi.altname;
        if (!(fi.fattrib & AM_DIR) || (fi.fattrib & (AM_HID | AM_SYS)) || fi.fname[0] == '.' || !nm[0])
            continue;
        if (k++ == i) { str_cpy(rckl.name, nm, RCK_NAME); break; }
    }
    f_closedir(&d);
    if (!rckl.name[0]) { rckl.n = k; rckl.gen = card.gen; }
    return rckl.name[0] != 0;
}
static void rck_scan(void) { (void)rck_walk(0xFFFFFFFFu); }
static uint32_t rck_n(void) { if (rckl.gen != card.gen || !rckl.gen) rck_scan(); return rckl.n; }
static const char *rck_listed(uint32_t i) { return rck_walk(i) ? rckl.name : ""; }
static int32_t rck_find(const char *name)        /* its place in the folder, -1 not on the card */
{
    DIR d;
    FILINFO fi;
    int32_t k = 0, at = -1;
    if (!card_ready() || !name[0] || f_opendir(&d, RCK_DIR) != FR_OK)
        return -1;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        const char *nm = str_len(fi.fname) < RCK_NAME ? fi.fname : fi.altname;
        if (!(fi.fattrib & AM_DIR) || (fi.fattrib & (AM_HID | AM_SYS)) || fi.fname[0] == '.' || !nm[0])
            continue;
        if (rck_eq(nm, name)) { at = k; break; }
        k++;
    }
    f_closedir(&d);
    return at;
}

/* ---- the slots ---- */
/* the card kit slot track t plays (its synth's selector at rec0 + MOD3_NREC + c), -1 none */
static int32_t rck_of(const track_t *t)
{
    const pads_c_t *c = pads_of(t);
    int32_t v = c && c->nrec && c->sel < P_COUNT ? t->p[c->sel] - c->rec0 - (int32_t)MOD3_NREC : -1;
    return v >= 0 && v < (int32_t)MOD3_NCKIT ? v : -1;
}
static uint8_t rck_upto = NTRK;                  /* the tracks rck_played counts (a project's load: those done) */
static int rck_played(uint32_t c, const track_t *self)   /* a track plays slot c (self: not counted) */
{
    for (uint32_t k = 0; k < rck_upto && k < NTRK; k++)
        if (&trk[k] != self && rck_of(&trk[k]) == (int32_t)c) return 1;
    return 0;
}
static const char *rck_name(uint32_t c) { return c < MOD3_NCKIT && rck[c].on ? rck[c].name : ""; }
static int rck_ready(uint32_t c) { return c < MOD3_NCKIT && rck[c].on && !rck[c].missing && card_ready(); }
static int rck_live(void)                        /* a card kit can play: the screen goes out in bands (main.c, lcd.c) */
{
    for (uint32_t c = 0; c < MOD3_NCKIT; c++) if (rck_ready(c)) return 1;
    return 0;
}
/* slot c's heads: their RAM given back, the table emptied (the audio has left them when this returns) */
static void rck_drop(uint32_t c)
{
    rec_gen++;
    __asm__ volatile("" ::: "memory");
    for (uint32_t p = 0; p < MOD3_RPAD; p++) { rec_cpad_tab[c * MOD3_RPAD + p].head = 0; rec_cpad_tab[c * MOD3_RPAD + p].n = 0; }
    __asm__ volatile("" ::: "memory");
    rec_gen++;
    rec_settle();                                /* (two blocks: no part reads the old heads any more) */
    UA_MEMORY_GUARD_OFF();
    resource_release(RES_CARD_KIT0 + c);
    UA_MEMORY_GUARD_ON();
    rck[c].bytes = 0;
}
/* slot c's heads read from its folder (none there: missing, silent). 0, -1 no RAM for them */
static int rck_load(uint32_t c)
{
    char p[48];
    FIL *f = &rcd.tf;
    uint32_t len[MOD3_RPAD], total = 0, off = 0;
    uint8_t *mem = 0;
    rck_drop(c);
    rck[c].missing = 1;
    if (!card_ready() || rcd.take || rck_find(rck[c].name) < 0)
        return 0;
    for (uint32_t k = 0; k < MOD3_RPAD; k++) {
        len[k] = 0;
        rck_path(p, rck[c].name, (int32_t)k);
        if (f_open(f, p, FA_READ) != FR_OK) continue;
        uint32_t sz = (uint32_t)f_size(f);
        (void)f_close(f);
        len[k] = (sz < RCK_HEAD ? sz : RCK_HEAD) & ~7u;
        total += len[k];
    }
    rck[c].missing = 0;
    if (!total) return 0;
    UA_MEMORY_GUARD_OFF();                       /* (not the cache's RAM: SPI1's DMA does not reach it) */
    mem = resource_allocate_impl(RES_CARD_KIT0 + c, total, 0, 1u << RESOURCE_CACHE_BANK);
    UA_MEMORY_GUARD_ON();
    if (!mem) { rcd.short_ram++; return -1; }
    for (uint32_t k = 0; k < MOD3_RPAD; k++) {
        UINT got = 0;
        if (!len[k]) continue;
        rck_path(p, rck[c].name, (int32_t)k);
        if (f_open(f, p, FA_READ) != FR_OK || f_read(f, mem + off, len[k], &got) != FR_OK || got != len[k]) {
            (void)f_close(f);
            total -= len[k];
            len[k] = 0;
            continue;
        }
        (void)f_close(f);
        fm1_wdt_feed();
        off += len[k];
    }
    rck[c].bytes = total;
    rec_gen++;
    __asm__ volatile("" ::: "memory");
    for (uint32_t k = 0, at = 0; k < MOD3_RPAD; at += len[k], k++) {
        rec_cpad_tab[c * MOD3_RPAD + k].head = len[k] ? (const uint32_t *)(const void *)(mem + at) : 0;
        rec_cpad_tab[c * MOD3_RPAD + k].n = len[k] / 8u;
    }
    __asm__ volatile("" ::: "memory");
    rec_gen++;
    return 0;
}
/* the slot that plays kit `name` (bound now if it was not: its heads read; a folder not there: missing), -1 every slot
 * taken by a playing track's kit (self, the track it is for, does not count: its own slot may be taken). quiet: no
 * toast */
static int32_t rck_bind(const char *name, int quiet, const track_t *self)
{
    int32_t c = -1;
    if (!name[0]) return -1;
    for (uint32_t k = 0; k < MOD3_NCKIT; k++)
        if (rck[k].on && rck_eq(rck[k].name, name)) { c = (int32_t)k; break; }
    if (c < 0) {
        for (uint32_t k = 0; c < 0 && k < MOD3_NCKIT; k++)   /* a free slot, else the one used longest ago no track plays */
            if (!rck[k].on) c = (int32_t)k;
        for (uint32_t k = 0; !(c >= 0 && !rck[c].on) && k < MOD3_NCKIT; k++)
            if (!rck_played(k, self) && (c < 0 || rck[k].used < rck[c].used)) c = (int32_t)k;
        if (c < 0) { if (!quiet) ui_say("4 CARD KITS IN USE", ""); return -1; }
        rck[c].on = 1;
        str_cpy(rck[c].name, name, RCK_NAME);
        if (rck_load((uint32_t)c) && !quiet) ui_message("NO MEMORY");
    }
    rck[c].used = ++rckl.tick;
    if (rck[c].missing && !quiet) ui_say("CARD KIT MISSING", rck[c].name);
    return c;
}
/* a project loaded (project.c, its end block's card kit names: pattern_store.c bank_blob, "CKN1"): each part's card
 * kit into a slot, its KIT that slot's value; the tracks not yet done do not hold a slot. The first missing kit's name
 * (or the trouble), 0 none */
static const char *rck_project(void)
{
    const char *miss = 0;
    for (uint32_t k = 0; k < PROJ_TRK && k < NTRK; k++) {
        char nm[RCK_NAME];
        uint32_t n = 0;
        const pads_c_t *c = pads_of(&trk[k]);
        if (!bank_is_ckn(bank_blob[k], bank_blob_len[k]) || !c || !c->nrec || c->sel >= P_COUNT) continue;
        for (; n + 4u < bank_blob_len[k] && n + 1u < RCK_NAME; n++) nm[n] = (char)bank_blob[k][4u + n];
        nm[n] = 0;
        rck_upto = (uint8_t)k;
        int32_t ck = rck_bind(nm, 1, &trk[k]);
        rck_upto = NTRK;
        if (ck < 0) { miss = "4 CARD KITS IN USE"; continue; }
        trk[k].p[c->sel] = (int16_t)(c->rec0 + (int32_t)MOD3_NREC + ck);
        if (rck[ck].missing && !miss) miss = rck[ck].name;
    }
    return miss;
}
/* a card came in: every bound kit's heads read again (the card may be another), a missing one found */
static void rck_mounted(void)
{
    rck_scan();
    for (uint32_t c = 0; c < MOD3_NCKIT; c++)
        if (rck[c].on) (void)rck_load(c);
}
/* a new card kit: its folder ("KIT 001" ..), bound; its slot, -1 none */
static int32_t rck_new(void)
{
    char nm[RCK_NAME], p[48];
    if (!card_ready()) { ui_message("NO CARD"); return -1; }
    (void)f_mkdir(CARD_SUB[CK_CARD]);
    (void)f_mkdir(RCK_DIR);
    for (uint32_t i = 1; i < 1000u; i++) {
        str_cpy(nm, "KIT 000", RCK_NAME);
        nm[4] = (char)('0' + i / 100u); nm[5] = (char)('0' + i / 10u % 10u); nm[6] = (char)('0' + i % 10u);
        if (rck_find(nm) >= 0) continue;
        rck_path(p, nm, -1);
        if (f_mkdir(p) != FR_OK) break;
        card.gen++;
        rck_scan();
        return rck_bind(nm, 0, TSEL);
    }
    ui_message("NOT SAVED");
    return -1;
}
/* card kit c's folder emptied: its pads' files, then the folder (anything else in it keeps it); the slot let go */
static int rck_delete(uint32_t c)
{
    char p[48];
    if (c >= MOD3_NCKIT || !rck[c].on || !card_ready() || rck[c].missing)
        return -1;
    for (int32_t k = 0; k < (int32_t)MOD3_RPAD; k++) { rck_path(p, rck[c].name, k); (void)f_unlink(p); }
    rck_path(p, rck[c].name, -1);
    (void)f_unlink(p);
    rck_drop(c);
    rck[c].on = 0;
    rck[c].name[0] = 0;
    card.gen++;
    return 0;
}

/* ---- playing: the rings ---- */
static void rcd_close(uint32_t k)
{
    if (rcd.req[k]) (void)f_close(&rcd.f[k]);
    rcd.req[k] = 0;
}
/* the card gone (taken out, unmounted, the computer's): every file let go, every ring unanswered (the hits fade); the
 * heads in RAM stay (rck_mounted reads them again) */
static void rcd_lost(void)
{
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        rcd.req[k] = 0;                          /* (the volume is gone: nothing to close) */
        rec_rings->r[k].ack = 0;
    }
    if (rcd.take) { rcd.take = 0; rcd.tn = 0; }
    rckl.gen = 0;
}
static int rcd_alloc(void)
{
    uint32_t *p = 0, n;
    UA_MEMORY_GUARD_OFF();                       /* (the cache's RAM last: SPI1's DMA does not reach it, sd.c reads
                                                  * through sd_blk there, a block at a time) */
    for (n = RCD_RING_MAX; n >= RCD_RING_MIN && !p; n /= 2u) {
        p = resource_allocate_impl(RES_CARD_RING, n * 8u * MOD3_RING_N, 0, 1u << RESOURCE_CACHE_BANK);
        if (!p) p = resource_allocate_impl(RES_CARD_RING, n * 8u * MOD3_RING_N, 0, 0);
    }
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
/* the rings' RAM back when none is claimed (a take wants it): 1 given back (rcd_poll takes it again later) */
static int rcd_idle_free(void)
{
    if (!rcd.mem) return 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++)
        if (rec_rings->r[k].req) return 0;
    rcd_free();
    rcd.tried = fm1_ms;
    return 1;
}
/* ring k's claim answered: its pad's file at the slice asked for (none: answered empty, the hit fades) */
static void rcd_answer(uint32_t k, uint32_t q, uint32_t now)
{
    mod_ring_v3 *r = &rec_rings->r[k];
    char p[48];
    uint32_t end = 0, from, s = (q & 0xFFu) - 1u, c = (s - ST_NSMP) / MOD3_RPAD;
    r->ack = 0;
    __asm__ volatile("" ::: "memory");
    from = r->from;
    __asm__ volatile("" ::: "memory");
    if (r->req != q)
        return;                                  /* (claimed again meanwhile: the next pass) */
    rcd_close(k);
    r->wr = 0;
    r->mask = rcd.slices - 1u;
    r->buf = rcd.mem + 2u * rcd.slices * k;
    if (REC_CARD_SLOT(s) && rck[c].on && !rck[c].missing) {
        rck_path(p, rck[c].name, (int32_t)(s % MOD3_RPAD));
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
    if (!n || (n < 32u && n < left && n < m + 1u - at))   /* (a short run up to the wrap: read too) */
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
/* a ring wants the card: a claim to answer, or one half empty with more in its file (rcd.claimed: any claim) */
static int rcd_wants(void)
{
    int want = 0;
    rcd.claimed = 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        const mod_ring_v3 *r = &rec_rings->r[k];
        uint32_t q = r->req;
        if (!q) continue;
        rcd.claimed = 1;
        if (q != r->ack || !rcd.mem) want = 1;
        else if (rcd.req[k] == q && r->wr < r->end && r->wr - r->rd <= (r->mask + 1u) / 2u) want = 1;
    }
    return want;
}
/* claims answered, rings filled, for us microseconds at most (now: the main loop's clock, ms) */
static void rcd_serve(uint32_t us, uint32_t now)
{
    uint32_t t0 = RCD_US();
    if (!card_ready() || (!rcd.mem && !rcd_alloc()))
        return;
    rcd.idle = now;
    for (int more = 1; more && RCD_US() - t0 <= us;) {
        more = 0;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) more |= rcd_ring(k, now);
        fm1_wdt_feed();
    }
    rcd.svc_n++;
    rcd.svc_us += RCD_US() - t0;
}
/* a service: the wait since the last one counted while a ring is claimed, the card's turn if a ring wants it */
static void rcd_tick(void)
{
    uint32_t now = RCD_US(), want = (uint32_t)rcd_wants();
    if (rcd.claimed && rcd.svc_at && now - (rcd.svc_at & ~1u) > rcd.gap_max) rcd.gap_max = now - (rcd.svc_at & ~1u);
    rcd.svc_at = rcd.claimed ? (now | 1u) : 0u;
    if (want && card_ready()) {
        lcd_sync();                              /* (the panel's band out: the bus the card's) */
        rcd_serve(RCD_SVC_US, fm1_ms);
    }
}
/* lcd.c: between two bands of a transfer while the main loop draws */
static void lcd_svc(void) { rcd_tick(); }
static void rcd_hooks(void);
/* the main loop: claims answered, rings filled; their RAM given back once nothing has been claimed a while */
static void rcd_poll(uint32_t now)
{
    if (!rcd.hooked) rcd_hooks();
    rcd_tick();
    if (!rcd.claimed) {
        uint32_t kits = 0;
        for (uint32_t c = 0; c < MOD3_NCKIT; c++) kits |= rck[c].on && !rck[c].missing;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) rcd_close(k);
        if (kits && !rcd.mem && card_ready() && now - rcd.tried > 1000u) {   /* a card kit loaded: its rings taken
                                                  * now, not at its first hit (the arena may be gone by then) */
            rcd.tried = now;
            if (rcd_alloc()) rcd.idle = now;
        }
        if (rcd.mem && !kits && now - rcd.idle > RCD_KEEP_MS) rcd_free();   /* (kept while a card kit is loaded) */
        return;
    }
    rcd_serve(RCD_BUDGET_MS * 1000u, now);
}

/* ---- recording: a take into a card kit's pad (rec_store.c) ---- */
static uint8_t *rcd_cw(void) { return rcd.stage + RCD_TH; }
/* its room (bytes), -1 no card / no folder, -5 no room */
static int rcd_take_begin(uint32_t s, uint8_t *stage, uint32_t n)
{
    char p[48];
    uint32_t c = (s - ST_NSMP) / MOD3_RPAD, kb;
    rcd.take = 0;
    if (!card_ready() || !rck[c].on || rck[c].missing || n < RCD_TH + REC_CW)
        return -1;
    if (card.free_kb < 2u * RCD_SPARE_KB)
        return -5;
    rck_path(p, rck[c].name, (int32_t)MOD3_RPAD);
    if (f_open(&rcd.tf, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return -1;
    if (f_lseek(&rcd.tf, RCD_TH) != FR_OK) {     /* (the first bytes' place: written last) */
        (void)f_close(&rcd.tf);
        (void)f_unlink(p);
        return -1;
    }
    for (uint32_t i = 0; i < RCD_TH; i++) stage[i] = 0;
    rcd.stage = stage;
    rcd.tpos = RCD_TH;
    rcd.tn = 0;
    rcd.tslot = s;
    rcd.take = 1;
    kb = card.free_kb - RCD_SPARE_KB;
    return kb >= 0x1FFC00u ? 0x7FF00000 : (int)(kb * 1024u);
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
/* the take's bytes: its first RCD_TH into the stage (any order), the rest to the card in order */
static int rcd_take_write(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *q = (const uint8_t *)src;
    if (!rcd.take) return -1;
    if (off < RCD_TH) {
        uint32_t h = RCD_TH - off < n ? RCD_TH - off : n;
        memcpy(rcd.stage + off, q, h);
        off += h; q += h; n -= h;
    }
    if (n && off != rcd.tpos + rcd.tn) return -1;
    while (n) {
        uint32_t k = REC_CW - rcd.tn < n ? REC_CW - rcd.tn : n;
        memcpy(rcd_cw() + rcd.tn, q, k);
        rcd.tn += k; q += k; n -= k;
        if (rcd_take_flush(0)) return -1;
    }
    return 0;
}
static void rcd_take_abort(void)
{
    char p[48];
    uint32_t c = (rcd.tslot - ST_NSMP) / MOD3_RPAD;
    if (!rcd.take) return;
    rcd.take = 0;
    (void)f_close(&rcd.tf);
    rck_path(p, rck[c].name, (int32_t)MOD3_RPAD);
    (void)f_unlink(p);
}
/* the take's len bytes whole on the card, over the pad's file; the kit's heads read again. 0, -1 */
static int rcd_take_end(uint32_t s, uint32_t len)
{
    char p[48], t[48];
    UINT w;
    uint32_t c = (s - ST_NSMP) / MOD3_RPAD, h = len < RCD_TH ? len : RCD_TH;
    if (!rcd.take || s != rcd.tslot) { rcd_take_abort(); return -1; }
    if (len <= RCD_TH ? rcd.tn != 0 : rcd_take_flush(1) || rcd.tpos != len) { rcd_take_abort(); return -1; }
    if (f_lseek(&rcd.tf, 0) != FR_OK || f_write(&rcd.tf, rcd.stage, h, &w) != FR_OK || w != h ||
        (len < RCD_TH && f_truncate(&rcd.tf) != FR_OK)) {
        rcd_take_abort();
        return -1;
    }
    rcd.take = 0;
    rck_path(t, rck[c].name, (int32_t)MOD3_RPAD);
    if (f_close(&rcd.tf) != FR_OK) { (void)f_unlink(t); return -1; }
    rck_path(p, rck[c].name, (int32_t)(s % MOD3_RPAD));
    for (uint32_t k = 0; k < MOD3_RING_N; k++)   /* (a ring reading the pad's old file: its hit fades) */
        if (rcd.req[k] && (rcd.req[k] & 0xFFu) == s + 1u) rcd_close(k);
    (void)f_unlink(p);
    if (f_rename(t, p) != FR_OK) { (void)f_unlink(t); return -1; }
    (void)rck_load(c);
    return 0;
}
/* a card kit's pad emptied: its file, the kit's heads read again */
static int rcd_pad_delete(uint32_t s)
{
    char p[48];
    uint32_t c = (s - ST_NSMP) / MOD3_RPAD;
    if (!card_ready() || !rck[c].on || rck[c].missing) return -1;
    for (uint32_t k = 0; k < MOD3_RING_N; k++)
        if (rcd.req[k] && (rcd.req[k] & 0xFFu) == s + 1u) rcd_close(k);
    rck_path(p, rck[c].name, (int32_t)(s % MOD3_RPAD));
    if (f_unlink(p) != FR_OK) return -1;
    return rck_load(c);
}
/* ---- a card kit's pad record read, written again with a new head (mod_abi3.h host 8, rec_store.c rec_read/rec_edit) */
static int rcd_read(uint32_t s, uint32_t off, void *dst, uint32_t n)
{
    char p[48];
    FIL f;
    UINT got = 0;
    uint32_t c = (s - ST_NSMP) / MOD3_RPAD;
    if (!card_ready() || !rck[c].on || rck[c].missing) return -1;
    rck_path(p, rck[c].name, (int32_t)(s % MOD3_RPAD));
    if (f_open(&f, p, FA_READ) != FR_OK) return -1;
    int bad = f_lseek(&f, off) != FR_OK || f_read(&f, dst, n, &got) != FR_OK || got != n;
    (void)f_close(&f);
    return bad ? -1 : 0;
}
/* the head, then the old file from skip on, as TAKE.TMP, renamed over the pad's file as a take is; the heads read again */
static int rcd_edit(uint32_t s, const void *head, uint32_t hn, uint32_t skip)
{
    char p[48], t[48];
    FIL in;
    uint8_t b[512];
    UINT got, w;
    uint32_t c = (s - ST_NSMP) / MOD3_RPAD;
    int bad;
    if (!card_ready() || rcd.take || !rck[c].on || rck[c].missing) return -1;
    rck_path(p, rck[c].name, (int32_t)(s % MOD3_RPAD));
    rck_path(t, rck[c].name, (int32_t)MOD3_RPAD);
    if (f_open(&in, p, FA_READ) != FR_OK) return -1;
    if (f_lseek(&in, skip) != FR_OK || f_open(&rcd.tf, t, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        (void)f_close(&in);
        return -1;
    }
    bad = f_write(&rcd.tf, head, hn, &w) != FR_OK || w != hn;
    while (!bad) {
        if (f_read(&in, b, sizeof b, &got) != FR_OK) { bad = 1; break; }
        if (!got) break;
        bad = f_write(&rcd.tf, b, got, &w) != FR_OK || w != got;
        fm1_wdt_feed();
    }
    (void)f_close(&in);
    if (f_close(&rcd.tf) != FR_OK || bad) { (void)f_unlink(t); return -1; }
    for (uint32_t k = 0; k < MOD3_RING_N; k++)   /* (a ring reading the pad's old file: its hit fades) */
        if (rcd.req[k] && (rcd.req[k] & 0xFFu) == s + 1u) rcd_close(k);
    (void)f_unlink(p);
    if (f_rename(t, p) != FR_OK) { (void)f_unlink(t); return -1; }
    return rck_load(c);
}
static void rcd_hooks(void) { rcd.hooked = 1; }
