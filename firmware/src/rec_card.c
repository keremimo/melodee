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
 * seen). Each ring's RAM (RES_CARD_RING + k, RCD_SLICES slices) is taken as its claim is answered and given back
 * when the hit lets it go (none to be had: that hit fades at its head's end). Without the card nothing is filled: hits fade at their
 * heads' ends.
 *
 * Recording (Record kit on a track that plays a card kit, rec_store.c REC_CARD_SLOT): the take goes to the kit's
 * folder as TAKE.TMP as it is encoded (the bytes past the stage's first RCD_TH in order, through REC_CW bytes of the
 * stage, 4 KB at a time on the card's own 4 KB boundaries), its first RCD_TH bytes (the record's header, written
 * last) at the end, then renamed over the pad's file; the slot's heads are read again. */
#define RCK_DIR "MELODEE/KITS"
#define RCK_NAME 24u                             /* a card kit's name, its folder's (the 0 too); a longer one goes by
                                                  * its short name */
#ifndef RCK_HEAD
#define RCK_HEAD 1536u                           /* a pad's head in RAM, bytes: the record's header and 183 slices,
                                                  * >= 58 ms at the densest (44.1 kHz, 14 samples a slice): a 20 ms
                                                  * main-loop stall, the claim's answer and the card's first block */
#endif
#ifndef RCK_HEAD_MIN
#define RCK_HEAD_MIN 768u                        /* .. the head when the RAM is short: >= 27 ms */
#endif
#define RCD_SLICES 512u                          /* slices a ring holds: 4 KB, ~160 ms at the densest; one per hit
                                                  * streaming, taken as its claim is answered, given back at its end */
#define RCD_CHUNK 256u                           /* slices a ring is given at one read (2 KB: a card's ~3 ms to start a
                                                  * random read spread over more of them) */
#define RCD_SVC_US 1500u                         /* card time between two screen bands, at most */
#define RCD_BUDGET_MS 24u                        /* .. a main loop pass's */
#define RCD_SPARE_KB 1024u                       /* a take leaves this much of the card free */
#define REC_CW 8192u                             /* a take's bytes past RCD_TH staged before they go to the card */
#define RCD_TH 512u                              /* a take's first bytes kept in the stage (its header goes there last) */
#ifdef FM1_IRQ_TARGET
#define RCD_STAGE() melodee_dbg.stage          /* (the main loop's stage, main.c / ui_draw.c) */
#define RCD_LOAD() (song.cpu_q8 > 0xFFFFu ? 0xFFFFu : song.cpu_q8)
#else
#define RCD_STAGE() 0u
#define RCD_LOAD() 0u
#endif
#ifndef RCD_IDLE                                 /* (a host build: its clock stepped, its card's interrupt played) */
#define RCD_IDLE() ((void)0)
#endif
#ifdef FM1_IRQ_TARGET
#define RCD_IRQ_OFF() fm1_irq_off()
#define RCD_IRQ_ON() fm1_irq_on()
#else
#define RCD_IRQ_OFF() ((void)0)
#define RCD_IRQ_ON() ((void)0)
#endif
#ifndef RCD_US
#ifdef FM1_IRQ_TARGET
#define RCD_US() fm1_micros()
#else
#define RCD_US() (fm1_ms * 1000u)
#endif
#endif
_Static_assert(RCD_TH >= 128u && REC_CW >= 4096u, "a card take's stage");
static uint32_t rcd_stage_n(void) { return RCD_TH + REC_CW; }

/* a pad's file as runs of the card's sectors (rck_load, FatFs's fast seek map): read by the stream in SPI1's
 * interrupt (sd.c sd_app_*), no FatFs while a hit plays. nrun 0: the file in more pieces (read through FatFs) */
#if (defined(FM1_IRQ_TARGET) && SD_AHEAD_N) || defined(RCD_HOST_STREAM)
#define RCD_STREAM 1                             /* (RCD_HOST_STREAM: card_load_test.c's card) */
#else
#define RCD_STREAM 0                             /* (a host build: FatFs reads alone) */
#endif
#define RCK_RUNS 6u
typedef struct { uint32_t lba[RCK_RUNS], n[RCK_RUNS]; uint32_t nrun; } rck_run_t;
#define RCD_NLOG 6u
static struct {
    FIL f[MOD3_RING_N];                          /* each ring's file (open while req[k]) */
    FIL tf;                                      /* the take's (and rck_load's while none goes on) */
    uint32_t req[MOD3_RING_N], from[MOD3_RING_N], seen[MOD3_RING_N], at[MOD3_RING_N];   /* the claim each file
                                                  * serves, its first slice; rd as last seen, since when */
    uint32_t *buf[MOD3_RING_N];                  /* each ring's RAM (RES_CARD_RING + k) while it is claimed */
    uint16_t slices[MOD3_RING_N];                /* .. its slices (rcd_buf) */
    uint32_t tpos, tn, tslot;                    /* the take's file: written up to tpos, tn bytes waiting; its pad */
    uint8_t *stage;                              /* .. its stage (Record kit's: RCD_TH, then REC_CW) */
    uint32_t gap_st, tick_at; uint8_t st_at, cold;
    uint32_t svc_at, gap_max, svc_n, svc_us;     /* the last service (us; 0 none claimed), the longest wait between
                                                  * two while a ring was claimed; services that served, their time */
    uint32_t opens, fails, reclaims, kb, short_ram;   /* since power-on, for the console */
    uint32_t last_size, last_from, last_wr;     /* the last hit's file: its bytes, its first slice, slices given at its end */
    uint32_t shrunk;                            /* rings given less than 8 KB (synths held the RAM) */
    uint32_t open_max, read_max;                 /* the slowest open (a claim answered) and read, us */
    uint8_t take, hooked, claimed;
    const rck_run_t *run[MOD3_RING_N];           /* each ring's file as sector runs (0: through FatFs) */
    uint16_t capped;                             /* rings whose RAM is less than their file wanted (rcd_buf) */
    volatile uint8_t lock, owed, bad;            /* the main loop is at the stream: the interrupts keep off it (owed:
                                                  * one came by); a block or an end left to the main loop (2: no ring's) */
    uint8_t sk, qn;                              /* the ring the card's stream reads for, + 1 (0 none, RCD_PARKED: one
                                                  * let go, its run all taken: the stream left open for the next
                                                  * chained); the ring whose run is chained after it, + 1 */
    uint32_t snext;               /* the card's sector after each's planned run; blocks the stream's
                                                  * ring took since it began */
    volatile uint32_t streamed;                  /* blocks the stream gave (the interrupts count: rcd_pump) */
    uint32_t switches, busy;           /* blocks the stream gave; streams opened for another ring; takes
                                                  * that found no block in yet (the card still on its way) */
    uint8_t retry[MOD3_RING_N];                  /* each ring's damaged blocks in a row */
    uint32_t fed[MOD3_RING_N];                   /* when each ring was last given slices (us) */
    uint32_t log_under, log_fails, log_busy, nlog;   /* the dropout log: under as last seen, the counts then; entries */
    uint32_t log[RCD_NLOG][5];                   /* .. the last RCD_NLOG dropouts (rcd_watch) */
} rcd __attribute__((section(".pool")));
static uint8_t rcd_blk[512] __attribute__((aligned(4), section(".pool")));   /* a streamed block, on its way to a ring */

/* the card kit slots */
static struct {
    char name[RCK_NAME];                         /* the kit (""): its folder's name */
    uint8_t on, missing;                         /* bound; its folder not on the card (silent) */
    uint32_t used, bytes;                        /* when last picked (rckl.tick); the heads' RAM */
    FIL *tpl;                                    /* its pads' files as opened at load (MOD3_RPAD, before the heads in
                                                  * the same RAM): a hit copies one, no folder walk */
    uint32_t tpl_ok;                             /* .. the pads whose copy is there (a bit each) */
    rck_run_t *runs;                             /* .. their sectors (MOD3_RPAD, after the copies) */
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
/* card data's RAM (heads, file records, rings): the cache's bank first, then the retained one, the banks a synth
 * module's code can use (RESOURCE_CODE_SKIP) last, so the card never cuts the room a synth needs. SPI1's DMA does not
 * reach the cache's RAM: sd.c reads through sd_blk there */
#define RCD_ALL (((1u << RESOURCE_BANKS) - 1u))
static void *rcd_alloc_data(uint32_t id, uint32_t bytes)
{
    void *p;
    UA_MEMORY_GUARD_OFF();
    if (!(p = resource_allocate_impl(id, bytes, 0, RCD_ALL & ~(1u << RESOURCE_CACHE_BANK))) &&
        !(p = resource_allocate_impl(id, bytes, 0, RCD_ALL & ~(1u << 1))))
        p = resource_allocate_impl(id, bytes, 0, 0);
    UA_MEMORY_GUARD_ON();
    return p;
}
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
    rck[c].tpl = 0;
    rck[c].tpl_ok = 0;
    rck[c].runs = 0;
}
/* f (open, at its start) as sector runs into *u: nrun 0 when it is in more than RCK_RUNS pieces */
static void rck_map(FIL *f, rck_run_t *u)
{
    u->nrun = 0;
#ifdef RCD_HOST_STREAM
    rck_host_map(f, u->lba, u->n, &u->nrun);
#elif RCD_STREAM
    DWORD tbl[2u + 2u * RCK_RUNS];
    FATFS *fs = f->obj.fs;
    tbl[0] = sizeof tbl / sizeof tbl[0];
    f->cltbl = tbl;
    if (f_lseek(f, CREATE_LINKMAP) == FR_OK)
        for (uint32_t i = 1; tbl[i] && u->nrun < RCK_RUNS; i += 2) {
            u->n[u->nrun] = tbl[i] * fs->csize;
            u->lba[u->nrun] = (uint32_t)(fs->database + (LBA_t)fs->csize * (tbl[i + 1] - 2u));
            u->nrun++;
        }
    f->cltbl = 0;
    (void)f_lseek(f, 0);
#else
    (void)f;
#endif
}
/* slot c's heads read from its folder (none there: missing, silent). 0, -1 no RAM for them */
static int rck_load(uint32_t c)
{
    char p[48];
    FIL *f = &rcd.tf;
    uint32_t len[MOD3_RPAD], sz[MOD3_RPAD], total = 0, off = 0, head = RCK_HEAD;
    uint8_t *mem = 0;
    rck_drop(c);
    rck[c].missing = 1;
    if (!card_ready() || rcd.take || rck_find(rck[c].name) < 0)
        return 0;
    for (uint32_t k = 0; k < MOD3_RPAD; k++) {
        sz[k] = 0;
        rck_path(p, rck[c].name, (int32_t)k);
        if (f_open(f, p, FA_READ) != FR_OK) continue;
        sz[k] = (uint32_t)f_size(f);
        (void)f_close(f);
    }
    rck[c].missing = 0;
    for (;;) {                                   /* (the long heads, the short ones when the RAM is short) */
        total = 0;
        for (uint32_t k = 0; k < MOD3_RPAD; k++) {
            len[k] = (sz[k] < head ? sz[k] : head) & ~7u;
            total += len[k];
        }
        if (!total) return 0;
        mem = rcd_alloc_data(RES_CARD_KIT0 + c, total + MOD3_RPAD * (sizeof(FIL) + sizeof(rck_run_t)));
        if (mem || head <= RCK_HEAD_MIN) break;
        head = RCK_HEAD_MIN;
    }
    if (!mem) { rcd.short_ram++; return -1; }
    if (head < RCK_HEAD) rcd.shrunk++;
    FIL *tpl = (FIL *)(void *)mem;
    memset(tpl, 0, MOD3_RPAD * (sizeof(FIL) + sizeof(rck_run_t)));
    mem += MOD3_RPAD * sizeof(FIL);
    rck_run_t *runs = (rck_run_t *)(void *)mem;
    mem += MOD3_RPAD * sizeof(rck_run_t);
    for (uint32_t k = 0; k < MOD3_RPAD; k++) {
        UINT got = 0;
        if (!len[k]) continue;
        rck_path(p, rck[c].name, (int32_t)k);
        if (f_open(f, p, FA_READ) != FR_OK || (rck_map(f, &runs[k]), 0) ||
            f_read(f, mem + off, len[k], &got) != FR_OK || got != len[k]) {
            (void)f_close(f);
            total -= len[k];
            len[k] = 0;
            continue;
        }
        memcpy(&tpl[k], f, sizeof(FIL));          /* (as opened: a hit seeks its copy) */
        rck[c].tpl_ok |= 1u << k;
        (void)f_close(f);
        fm1_wdt_feed();
        off += len[k];
    }
    rck[c].bytes = total;
    rck[c].tpl = tpl;
    rck[c].runs = runs;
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
#define RCD_PARKED 0xFFu
#define RCD_URGENT_US 6000u
#define RCD_Q 3u                                 /* rings' runs chained after the stream's (sd.c SDA_RUNS - 1) */
static struct { uint32_t next; uint8_t k; } rcd_q[RCD_Q] __attribute__((section(".pool")));   /* (the first rcd.qn: ring,
                                                  * the card's sector after its planned run) */
static int rcd_queued(uint32_t k)
{
    for (uint32_t i = 0; i < rcd.qn; i++)
        if (rcd_q[i].k == k) return 1;
    return 0;
}
/* the main loop at the stream's state (rcd.sk, the runs chained, sd.c's): the interrupts' rcd_pump keeps off it. The
 * barrier: what the interrupt changed is read again, not kept from before */
#define RCD_LOCK() do { rcd.lock = 1; __asm__ volatile("" ::: "memory"); } while (0)
static void rcd_unlock(void);
static void rcd_unstream(void)                   /* the card's stream let go (its blocks read ahead dropped) */
{
#if RCD_STREAM
    if (rcd.sk) { (void)sd_app_close(); rcd.sk = rcd.qn = 0; }
    rcd.bad = 0;
#endif
}
static void rcd_close(uint32_t k)
{
    if (rcd.req[k]) { rcd.last_wr = rec_rings->r[k].wr; (void)f_close(&rcd.f[k]); }
#if RCD_STREAM
    RCD_LOCK();                                /* (the interrupts' rcd_pump kept off the stream meanwhile) */
    if (rcd_queued(k) || (rcd.sk == k + 1u && (rcd.qn || sd_app_left())))
        rcd_unstream();                          /* (blocks of its file on their way) */
    else if (rcd.sk == k + 1u)
        rcd.sk = RCD_PARKED;                     /* (its run all taken: the card's read left open, the next ring's run
                                                  * chained after it, no start of the main loop's) */
    rcd_unlock();
#endif
    rcd.req[k] = 0;
    rcd.run[k] = 0;
}
/* the card gone (taken out, unmounted, the computer's): every file let go, every ring unanswered (the hits fade); the
 * heads in RAM stay (rck_mounted reads them again) */
static void rcd_lost(void)
{
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        rcd.req[k] = 0;                          /* (the volume is gone: nothing to close) */
        rcd.run[k] = 0;
        rec_rings->r[k].ack = 0;
    }
    rcd_unstream();
    if (rcd.take) { rcd.take = 0; rcd.tn = 0; }
    rckl.gen = 0;
}
static void rcd_unbuf(uint32_t k)                /* (its claim gone: nothing reads it) */
{
    if (!rcd.buf[k]) return;
    rec_rings->r[k].buf = 0;
    UA_MEMORY_GUARD_OFF();
    resource_release(RES_CARD_RING + k);
    UA_MEMORY_GUARD_ON();
    rcd.buf[k] = 0;
    rcd.capped &= (uint16_t)~(1u << k);
}
/* ring k's RAM for a file with need slices to come: a power of two that holds them all if it may (a short pad: read
 * once, the card never behind it) up to 8 KB, a longer file's 4 KB, and no more than leaves RCD_CHUNK (2 KB) for every
 * ring not streaming yet (sixteen hits beside the synths' RAM: 2026-12-08 8 KB each left the sixth
 * hit none of the 47 KB free), halved down to RCD_CHUNK when short; 0 none (the hit fades at its head's end) */
static uint32_t *rcd_buf(uint32_t k, uint32_t need)
{
    uint32_t idle = 0, cap = need <= 2u * RCD_SLICES ? 2u * RCD_SLICES : RCD_SLICES, n = 64u, room = 0;
    while (n < need && n < cap) n <<= 1;
    /* the hit before's RAM kept when it is as large as this file wants, or was all the arena gave: sized afresh for
     * every hit, the arena's gaps were walked four times over (part of it with the interrupts off), ~3 ms an answer
     * beside heavy synths, and the fourth of four pads struck together waited 48 ms for its (2026-12-08) */
    if (rcd.buf[k] && (rcd.slices[k] >= n || (rcd.capped >> k & 1u)))
        return rcd.buf[k];
    rcd_unbuf(k);
    rcd.capped &= (uint16_t)~(1u << k);
    const uint32_t full = n;
    n = 64u;
    for (uint32_t bank = 0; bank < RESOURCE_BANKS; bank++) {   /* (rings the arena's gaps hold, RCD_CHUNK each: its
                                                  * free bytes in all say more than fit, 2026-12-08 3.7 KB free, no ring) */
        if (bank == RESOURCE_CACHE_BANK && !RESOURCE_CACHE_AVAILABLE) continue;
        for (uint32_t j = 0; j <= RES_COUNT; j++) {
            uintptr_t at;
            room += resource_gap(bank, j, RES_COUNT, &at) / (RCD_CHUNK * 8u);
        }
    }
    for (uint32_t j = 0; j < MOD3_RING_N; j++) idle += j != k && !rcd.buf[j];
    while (cap > RCD_CHUNK && cap / RCD_CHUNK + idle > room) cap >>= 1;
    while (n < need && n < cap) n <<= 1;
    if (!rcd.buf[k]) {
        uint32_t want = n;
        void *p = rcd_alloc_data(RES_CARD_RING + k, n * 8u);
        while (!p && n > RCD_CHUNK) p = rcd_alloc_data(RES_CARD_RING + k, (n /= 2u) * 8u);   /* (synths took the RAM:
                                                  * a smaller ring, kept topped up, rather than no hit) */
        if (!p) rcd.short_ram++;
        else if (n < want) rcd.shrunk++;
        if (p && n < full) rcd.capped |= (uint16_t)(1u << k);
        rcd.buf[k] = (uint32_t *)p;
        rcd.slices[k] = (uint16_t)(p ? n : 0u);
    }
    return rcd.buf[k];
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
    if (REC_CARD_SLOT(s) && rck[c].on && !rck[c].missing) {
        uint32_t t0 = RCD_US(), pad = s % MOD3_RPAD;
        FRESULT fr = FR_NO_FILE;
        if (rck[c].tpl && (rck[c].tpl_ok >> pad & 1u)) {  /* (as rck_load opened it: no folder walk) */
            memcpy(&rcd.f[k], &rck[c].tpl[pad], sizeof(FIL));
            fr = f_lseek(&rcd.f[k], 0) == FR_OK ? FR_OK : FR_NO_FILE;
        }
        if (fr != FR_OK) {
            rck_path(p, rck[c].name, (int32_t)pad);
            fr = f_open(&rcd.f[k], p, FA_READ);
        }
        if (RCD_US() - t0 > rcd.open_max) rcd.open_max = RCD_US() - t0;
        if (fr == FR_OK) {
            uint32_t size = (uint32_t)f_size(&rcd.f[k]) / 8u;
            rcd.last_size = (uint32_t)f_size(&rcd.f[k]); rcd.last_from = from;
            /* (a file with its sectors mapped streams by them: no seek, which walked the FAT on the card, 3 ms and
             * the stream's end for every hit: the fourth of four pads struck together was answered 48 ms late and
             * its head ran out, 2026-12-08. Through FatFs it is sought where the ring stands, rcd_ring) */
            const uint32_t mapped = RCD_STREAM && rck[c].runs && rck[c].runs[pad].nrun;
            if (size > from && (mapped || f_lseek(&rcd.f[k], (FSIZE_t)from * 8u) == FR_OK)) {
                end = size - from;
                r->buf = rcd_buf(k, end);        /* (sized by what the file still holds) */
                r->mask = (r->buf ? rcd.slices[k] : RCD_SLICES) - 1u;
            }
            if (end && r->buf) {
                rcd.req[k] = q;
                rcd.run[k] = mapped ? &rck[c].runs[pad] : 0;
                rcd.from[k] = from;
                rcd.opens++;
            } else {
                end = 0;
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
#if RCD_STREAM
#define RCD_RETRIES 4u                           /* a ring's damaged blocks in a row read again from the stream */
#define RCD_WAIT_US 1500u                        /* the stream's next block waited for this long at most */
#define RCD_OPEN_US 12000u                       /* .. a start's first block, where the pass has the time */
/* ring k's next block from the card's stream (one open at a time, read ahead in SPI1's interrupt): 1 slices given,
 * 0 no room for a block's, 2 the block not in yet (the card still on its way: the pass ends, the stream reads on),
 * -1 the stream failed (the ring goes on through FatFs) */
/* ring k's next run on the card: the whole blocks its room takes from where it stands (to its file's end, its file's
 * piece's end), the first's sector in *lba. 0: no room for a block, or nothing left */
static uint32_t rcd_plan(uint32_t k, uint32_t *lba)
{
    const mod_ring_v3 *r = &rec_rings->r[k];
    const rck_run_t *u = rcd.run[k];
    uint32_t wr = r->wr, left = r->end - wr, room = r->mask + 1u - (wr - r->rd);
    uint32_t pos = (rcd.from[k] + wr) * 8u, sec = pos / 512u, n1 = (512u - pos % 512u) / 8u, n, i = 0;
    if (!left)
        return 0;
    if (n1 >= left) {
        n1 = left;
        n = 1;
    } else
        n = 1u + (left - n1 + 63u) / 64u;
    if (room < n1)
        return 0;
    if (n > 1u + (room - n1) / 64u) n = 1u + (room - n1) / 64u;
    while (i < u->nrun && sec >= u->n[i]) sec -= u->n[i++];
    if (i == u->nrun)
        return 0;
    if (n > u->n[i] - sec) n = u->n[i] - sec;
    *lba = u->lba[i] + sec;
    return n;
}
/* the block in rcd_blk, ring k's next: its slices given */
static void rcd_put(uint32_t k)
{
    mod_ring_v3 *r = &rec_rings->r[k];
    uint32_t wr = r->wr, m = r->mask, left = r->end - wr, skip = (rcd.from[k] + wr) * 8u % 512u, n = (512u - skip) / 8u;
    const uint32_t *b = (const uint32_t *)(const void *)(rcd_blk + skip);
    if (n > left)
        n = left;
    for (uint32_t j = 0; j < n; j++) {
        uint32_t at = (wr + j) & m;
        r->buf[2u * at] = b[2u * j];
        r->buf[2u * at + 1u] = b[2u * j + 1u];
    }
    __asm__ volatile("" ::: "memory");
    r->wr = wr + n;
    rcd.fed[k] = RCD_US();
    rcd.kb += n * 8u;
}
/* the run after the stream's chained ahead: the emptiest other ring under a quarter, so the card's
 * interrupt goes to it by itself when the stream's planned run ends (sd.c sd_app_chain) */
/* a ring worth a run of the card's: room for two blocks, or for all its file has left. A start costs the card ~1 ms
 * and a hop of the stream: topped up a block at a time (tried again 2026-12-08, the simulator's 40 ms stalls liked it)
 * four pads alone lost 15 hits of 232 on the device to the card's starts, none with two */
static int rcd_worth(const mod_ring_v3 *r)
{
    uint32_t room = r->mask + 1u - (r->wr - r->rd), left = r->end - r->wr;
    return left && (room >= 128u || room >= left);
}
static void rcd_ahead(void)
{
    while (rcd.sk && rcd.qn < RCD_Q) {
        uint32_t best = MOD3_RING_N, bf = ~0u, lba = 0, n;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) {
            const mod_ring_v3 *r = &rec_rings->r[k];
            uint32_t q = r->req, fill = r->wr - r->rd;
            if (!q || q != r->ack || rcd.req[k] != q || !rcd.run[k] || k + 1u == rcd.sk || r->wr >= r->end ||
                rcd_queued(k))
                continue;
            if (!rcd_worth(r) || fill >= bf)
                continue;
            bf = fill, best = k;
        }
        if (best == MOD3_RING_N || !(n = rcd_plan(best, &lba)) || sd_app_chain(lba, n, best))
            return;
        rcd_q[rcd.qn].k = (uint8_t)best;
        rcd_q[rcd.qn++].next = lba + n;
        rcd.switches++;
    }
}
/* ring k's next block from the card's stream (one read open at a time, read ahead in SPI1's interrupt, the next
 * ring's run chained after it): 1 slices given (k's, or the stream's ring's on the way to k's), 0 no room for a
 * block's or two rings ahead of it, 2 the block not in yet (the card on its way: the pass ends, the stream reads on),
 * -1 the stream failed (the ring goes on through FatFs) */
/* the blocks read ahead given to their rings, the next rings' runs chained, the stream's own run let on while its
 * ring has room: in SPI1's interrupt as each block lands and from TIMER5's (rcd_kick), so the rings fill while the
 * main loop is held up. Beside heavy synths it got no time for 20-60 ms at a stretch, the card idle with its blocks
 * untaken and no run planned, and the rings ran dry (2026-12-08). The main loop: only holding rcd.lock */
static void rcd_pump(void)
{
    uint32_t tag = 0, lba = 0, n;
    while (rcd.sk && !rcd.bad) {
        int rc = sd_app_take(rcd_blk, &tag);
        if (rc == SD_E_BUSY || rc == SD_E_RANGE)
            break;
        if (rc) { rcd.bad = 1; return; }         /* (damaged, the card silent: the main loop's, rcd_stream) */
        if (rcd.qn && tag == rcd_q[0].k && tag + 1u != rcd.sk) {   /* (the chained run's first block: the stream's
                                                  * ring now) */
            rcd.sk = (uint8_t)(tag + 1u);
            rcd.snext = rcd_q[0].next;
            for (uint32_t i = 1; i < rcd.qn; i++) rcd_q[i - 1u] = rcd_q[i];
            rcd.qn--;
        }
        if (tag + 1u != rcd.sk) { rcd.bad = 2; return; }   /* (a block of no ring's: never) */
        rcd.retry[tag] = 0;
        rcd_put(tag);
        rcd.streamed++;
    }
    if (!rcd.sk || rcd.bad)
        return;
    rcd_ahead();
    if (!rcd.qn && rcd.sk != RCD_PARKED && !sd_app_left() && rcd_worth(&rec_rings->r[rcd.sk - 1u]) &&
        (n = rcd_plan(rcd.sk - 1u, &lba)) != 0 && lba == rcd.snext && !sd_app_more(n))
        rcd.snext = lba + n;                     /* (nothing chained: the read goes on where the card stands) */
}
static void rcd_pump_irq(void)                   /* (the interrupts') */
{
    if (rcd.lock) { rcd.owed = 1; return; }
    rcd_pump();
}
static __attribute__((noinline)) void rcd_kick(void) { if (rcd.sk) rcd_pump_irq(); }   /* TIMER5's, every few ticks: a card at its runs' end
                                                  * with rings drained since is given runs again */
static void rcd_unlock(void)
{
    __asm__ volatile("" ::: "memory");
    rcd.lock = 0;
    if (rcd.owed) {
        RCD_IRQ_OFF();
        rcd.owed = 0;
        rcd_pump();
        RCD_IRQ_ON();
    }
}
/* ring k's stream seen to by the main loop: its run chained or the card's read opened (again, after the screen's
 * turn; a start's first block waited for, or the screen's next band ends the start before it comes), a damaged block
 * or a silent card dealt with. The blocks themselves go to the rings in the interrupts (rcd_pump). 1 it started or
 * changed, 0 nothing to do, 2 a start's block not in yet, -1 the stream failed (the ring goes on through FatFs) */
static int rcd_stream(uint32_t k, uint32_t rem)
{
    uint32_t lba = 0, n, tag = 0, fresh = 0, s0;
    int rc = 0, g = 0;
    (void)rem;
    RCD_LOCK();
    if (rcd.bad == 2u) { rcd_unstream(); rcd.fails++; rcd.bad = 0; }
    if (rcd.bad) {                               /* (the interrupt left it a block or an end it can't take) */
        rcd.bad = 0;
        rc = sd_app_next(rcd_blk, 0, &tag);
        if (rc == SD_E_BUSY) { rcd.busy++; g = 2; }
        else if (rc == SD_E_CRC || rc == SD_E_READ) {   /* (a damaged block: sd.c ended the stream to read it again;
                                                  * this ring's next turn opens it there, FatFs only after RCD_RETRIES) */
            rcd_unstream();
            rcd.fails++;
            g = ++rcd.retry[k] <= RCD_RETRIES ? 2 : -1;
        } else if (rc) { rcd_unstream(); if (rc != SD_E_RANGE) { rcd.fails++; g = -1; } }
        else if (tag + 1u == rcd.sk) { rcd_put(tag); rcd.streamed++; g = 1; }
        else { rcd_unstream(); rcd.fails++; g = 2; }
        rcd_unlock();
        return g;
    }
    rcd_pump();
    s0 = rcd.streamed;
    if (rcd.sk && (rc = sd_app_resume()) != 0) {  /* (off the card for the screen's turn) */
        if (rc < 0) { rcd_unstream(); rcd.fails++; }
        else fresh = 1;
    }
    if (rcd_queued(k))
        ;                                        /* (chained: its blocks after the stream's ring's) */
    else if (rcd.sk == k + 1u) {
        if (!sd_app_left() && !rcd.qn && (n = rcd_plan(k, &lba)) != 0) {
            if (lba != rcd.snext || sd_app_more(n)) {
                rcd_unstream();                  /* (its file's next piece: a new start) */
                g = sd_app_open_run(lba, n, k) ? -1 : 1;
                if (g > 0) { rcd.sk = (uint8_t)(k + 1u); fresh = 1; }
            }
            if (g >= 0) rcd.snext = lba + n;
        }
    } else if (rcd.qn < RCD_Q && (n = rcd_plan(k, &lba)) != 0) {
        if (rcd.sk && !sd_app_chain(lba, n, k)) {
            rcd_q[rcd.qn].k = (uint8_t)k;
            rcd_q[rcd.qn++].next = lba + n;
            rcd.switches++;
            g = 1;
        } else if (!rcd.qn) {
            if (rcd.sk && rcd.sk != RCD_PARKED) rcd.switches++;
            rcd_unstream();
            g = sd_app_open_run(lba, n, k) ? -1 : 1;
            if (g > 0) { rcd.sk = (uint8_t)(k + 1u); rcd.snext = lba + n; fresh = 1; }
        }
    }
    rcd_unlock();
    if (fresh) {                                 /* (the start's first block: RCD_OPEN_US at most) */
        uint32_t t0 = RCD_US();
        while (rcd.streamed == s0 && !rcd.bad && RCD_US() - t0 < RCD_OPEN_US)
            RCD_IDLE();
        if (RCD_US() - t0 > rcd.read_max) rcd.read_max = RCD_US() - t0;
        if (rcd.streamed == s0) {
            rcd.busy++;
            if (++rcd.cold >= 3u) {              /* (three waits and no block: the start given up, opened again at
                                                  * its ring's next turn) */
                rcd.cold = 0;
                RCD_LOCK();
                rcd_unstream();
                rcd_unlock();
            } else if (!rcd.bad)
                rcd.bad = 1;                     /* (.. a card stuck or silent is found by a take of the main loop's) */
            return 2;
        }
        rcd.cold = 0;
    }
    return g;
}
#endif
/* ring k topped up by one chunk: 1 it took slices (or changed), 0 nothing to do, 2 the stream's block not in yet */
static int rcd_ring(uint32_t k, uint32_t now, uint32_t rem)
{
    mod_ring_v3 *r = &rec_rings->r[k];
    uint32_t q = r->req;
    if (!q) { rcd_close(k); rcd_unbuf(k); return 0; }
    if (q != r->ack) { rcd_answer(k, q, now); return 1; }
    if (r->rd != rcd.seen[k]) { rcd.seen[k] = r->rd; rcd.at[k] = now; }
    else if (now - rcd.at[k] > MOD3_RING_IDLE_MS) {   /* a claim nobody reads any more (a part gone): taken back */
        fm1_irq_off();
        if (r->req == q) r->req = 0;
        fm1_irq_on();
        rcd.reclaims++;
        rcd_close(k);
        rcd_unbuf(k);
        return 0;
    }
    if (rcd.req[k] != q)
        return 0;                                /* (its file did not open) */
#if RCD_STREAM
    if (rcd.run[k]) {
        int g = rcd_stream(k, rem);
        if (g >= 0)
            return g;
        rcd.run[k] = 0;                          /* (through FatFs from here, where the ring stands) */
        if (f_lseek(&rcd.f[k], (FSIZE_t)(rcd.from[k] + r->wr) * 8u) != FR_OK) { rcd_close(k); return 0; }
    }
#endif
    uint32_t wr = r->wr, rd = r->rd, m = r->mask, n = m + 1u - (wr - rd), at = wr & m, left = r->end - wr;
    if (n > left) n = left;
    if (n > m + 1u - at) n = m + 1u - at;
    if (n > RCD_CHUNK) n = RCD_CHUNK;
    if (!n || (n < RCD_CHUNK / 2u && n < left && n < m + 1u - at))   /* (short reads waste the card's start: 1 KB at
                                                  * least, but a short run up to the wrap or the end) */
        return 0;
    uint32_t mis = (rcd.from[k] + wr + n) & 63u;   /* (ends on the card's sectors: whole ones go by DMA; never below
                                                  * the 1 KB, or a short run to the wrap waits forever) */
    if (n >= mis + RCD_CHUNK / 2u) n -= mis;
    UINT got;
    uint32_t t0 = RCD_US();
    FRESULT fr = f_read(&rcd.f[k], r->buf + 2u * at, n * 8u, &got);
    if (RCD_US() - t0 > rcd.read_max) rcd.read_max = RCD_US() - t0;
    if (fr != FR_OK || got != n * 8u) {
        rcd.fails++;
        rcd_close(k);                            /* (the card gone or damaged: the hit fades) */
        return 0;
    }
    __asm__ volatile("" ::: "memory");
    r->wr = wr + n;
    rcd.fed[k] = RCD_US();
    rcd.kb += n * 8u;
    return 1;
}
/* a ring wants the card: a claim to answer, or 1 KB of room with more in its file, so rings stay near full through a
 * main-loop stall (rcd.claimed: any claim) */
static int rcd_wants(void)
{
    int want = 0;
    rcd.claimed = 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        const mod_ring_v3 *r = &rec_rings->r[k];
        uint32_t q = r->req;
        if (!q) continue;
        rcd.claimed = 1;
        if (q != r->ack) want = 1;
        else if (rcd.req[k] == q && r->wr < r->end && r->mask + 1u - (r->wr - r->rd) >= RCD_CHUNK / 2u) want = 1;
    }
    return want;
}
/* claims answered, rings filled, for us microseconds at most (now: the main loop's clock, ms) */
static void rcd_serve(uint32_t us, uint32_t now)
{
    uint32_t t0 = RCD_US();
    if (!card_ready())
        return;
    uint32_t done = 0;               /* (rings with nothing to do this service; the stream's ring had no
                                                  * block in yet) */
    for (;;) {                                   /* one step at a time: the emptiest ring (a claim to answer first),
                                                  * but the stream's ring kept on to 3/4 full or while nothing else is
                                                  * needy (a switch costs the card a restart and the blocks read ahead),
                                                  * unless another runs under a quarter while it holds more (all short:
                                                  * kept, a switch a block helps none) */
        uint32_t best = MOD3_RING_N, bf = ~0u;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) {
            const mod_ring_v3 *r = &rec_rings->r[k];
            if ((done >> k & 1u) || !r->req) continue;
            uint32_t fill = r->req != r->ack ? 0u : r->wr - r->rd;
#if RCD_STREAM
            if (RCD_STREAM && rcd.run[k] && r->req == r->ack && k + 1u != rcd.sk && !rcd_queued(k) && !rcd_worth(r))
                continue;                        /* (another ring's stream for less than a quarter: not worth the
                                                  * card's restart yet; filled up in one go once it is) */
#endif
            if (fill < bf) bf = fill, best = k;
        }
        if (best == MOD3_RING_N) break;
        const mod_ring_v3 *b = &rec_rings->r[best];
        {                                        /* the pass's time, RCD_URGENT_US while a ring is under a quarter: a
                                                  * redraw's bands gave the card 1.5 ms each, a stream's start, and
                                                  * the screen's next band ended it (one bus): the rings ran dry
                                                  * through a long redraw beside heavy synths, 2026-12-08 */
            uint32_t el0 = RCD_US() - t0;
            if (el0 > us && !(el0 <= RCD_URGENT_US && (b->req != b->ack || bf < (b->mask + 1u) / 4u)))
                break;
        }
        uint32_t el = RCD_US() - t0;
        int g = rcd_ring(best, now, el < us ? us - el : 0u);
        if (g == 2)
            break;                               /* (a start's block not in within its wait, a card slow to start:
                                                  * the pass ends, the interrupt reads on and gives it to its ring) */
        if (!g) done |= 1u << best;
        fm1_wdt_feed();
    }
#if RCD_STREAM
    /* a ring low and the card reading: the bus left the card's a little longer, the interrupts filling the rings
     * meanwhile. Between a redraw's bands (under a quarter, RCD_URGENT_US from the pass's start) each service gave
     * the card its start and one block before the screen's next band ended the read; the main loop's own pass
     * (any ring with a run's room, its budget) leaves the rings full for a stall with the bus the screen's */
    for (;;) {
        uint32_t low = 0;
        for (uint32_t k = 0; k < MOD3_RING_N && !low; k++) {
            const mod_ring_v3 *r = &rec_rings->r[k];
            low = r->req && r->req == r->ack && rcd.run[k] && r->wr < r->end &&
                  (us > RCD_URGENT_US ? (uint32_t)rcd_worth(r) : r->wr - r->rd < (r->mask + 1u) / 4u);
        }
        if (!low || !rcd.sk || rcd.bad || RCD_US() - t0 >= (us > RCD_URGENT_US ? us : RCD_URGENT_US))
            break;
        RCD_IDLE();
        __asm__ volatile("" ::: "memory");
    }
#endif
    rcd.svc_n++;
    rcd.svc_us += RCD_US() - t0;
    if (rcd.svc_at) rcd.svc_at = RCD_US() | 1u;   /* (the wait counted from the service's end) */
}
/* a service: the wait since the last one counted while a ring is claimed, the card's turn if a ring wants it */
/* a dropout (the synth counted an underrun since the last look): what the card's side looked like then, logged for
 * card_stats.py log: when, which counts moved, the wait since the last service and the loop's stage, the rings claimed,
 * the emptiest ring and the stream's, the card's failures and busy takes since the entry before */
static void rcd_watch(uint32_t now)
{
    uint32_t u = rec_rings->under;
    if (u == rcd.log_under)
        return;
    uint32_t n = 0, mk = 15u, mf = 0xFFFFu;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) {
        const mod_ring_v3 *r = &rec_rings->r[k];
        if (!r->req) continue;
        n++;
        uint32_t f = r->req != r->ack ? 0u : r->wr - r->rd;
        if (f < mf) mf = f, mk = k;
    }
    uint32_t *e = rcd.log[rcd.nlog++ % RCD_NLOG], gap = rcd.svc_at ? (now - (rcd.svc_at & ~1u)) / 1000u : 0u;
    e[0] = now / 1000u;
    e[1] = u ^ rcd.log_under;
    e[2] = (gap > 0xFFFFu ? 0xFFFFu : gap) | (uint32_t)RCD_STAGE() << 16 | n << 24;
    uint32_t why = rec_rings->rsv, wk = (why & 15u) - 1u, age = wk < MOD3_RING_N ? (now - rcd.fed[wk]) / 1000u : 0xFFu;
    (void)mf; (void)mk;
    e[3] = why;                                  /* (the synth's: drum_real.c drk_why) */
    e[4] = ((rcd.fails - rcd.log_fails) & 0xFFu) | ((rcd.busy - rcd.log_busy) & 0xFFu) << 8 |
           (age > 0xFFu ? 0xFFu : age) << 16 | ((uint32_t)rcd.sk & 15u) << 24 | (wk < MOD3_RING_N && rcd.run[wk] ? 1u : 0u) << 28;
    rcd.log_under = u;
    rcd.log_fails = rcd.fails;
    rcd.log_busy = rcd.busy;
}
static uint32_t rcd_log_out(uint32_t *v)         /* the log, oldest first: RCD_NLOG x 5 values (editor 95, 2) */
{
    uint32_t m = rcd.nlog < RCD_NLOG ? rcd.nlog : RCD_NLOG;
    for (uint32_t i = 0; i < m; i++)
        for (uint32_t j = 0; j < 5u; j++) v[i * 5u + j] = rcd.log[(rcd.nlog - m + i) % RCD_NLOG][j];
    return m * 5u;
}
static void rcd_tick(void)
{
    uint32_t now = RCD_US(), want = (uint32_t)rcd_wants();
    rcd_watch(now);
    if (rcd.claimed && rcd.svc_at && now - (rcd.svc_at & ~1u) > rcd.gap_max &&
        now - (rcd.svc_at & ~1u) < 0x08000000u) {   /* (fm1_micros wraps at 179 s, not 2^32: that one wait not counted) */
        rcd.gap_max = now - (rcd.svc_at & ~1u);
        rcd.gap_st = (uint32_t)rcd.st_at << 8 | RCD_STAGE() | RCD_LOAD() << 16;   /* (the main loop's stage at its
                                                  * ends, the audio's share of the processor then, 1/256) */
    }
    rcd.st_at = (uint8_t)RCD_STAGE();
    rcd.svc_at = rcd.claimed ? (now | 1u) : 0u;
    if (want && card_ready()) {
        lcd_sync();                              /* (the panel's band out: the bus the card's) */
        rcd_serve(RCD_SVC_US, fm1_ms);
    }
    rcd.tick_at = RCD_US();
}
/* gfx.c, inside a canvas's drawing (its rectangles, its letters): the rings' turn once RCD_DUE_US has gone by with no
 * blit. A panel drawn beside heavy synths took 72 ms from one blit to the next (the audio's interrupts three quarters
 * of the processor), longer than a head: seven rings dry at once, 2026-12-08 */
#define RCD_DUE_US 4000u
static void lcd_due(void) { if (RCD_US() - rcd.tick_at > RCD_DUE_US) rcd_tick(); }
/* lcd.c: between two bands of a transfer while the main loop draws */
static void lcd_svc(void) { rcd_tick(); }
static void rcd_hooks(void);
/* the main loop: claims answered, rings filled; their RAM given back once nothing has been claimed a while */
static void rcd_poll(uint32_t now)
{
    if (!rcd.hooked) rcd_hooks();
    rcd_tick();
    if (!rcd.claimed) {
        for (uint32_t k = 0; k < MOD3_RING_N; k++) { rcd_close(k); rcd_unbuf(k); }
        return;
    }
    rcd_serve(RCD_BUDGET_MS * 1000u, now);
}

/* editor command 95 (tools/card_stats.py): the rings' counters into v (29 of them); reset: the longest wait, after */
static uint32_t rcd_stats(uint32_t *v, int reset)
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) n += rec_rings->r[k].req != 0;
    v[0] = rcd.gap_max; v[1] = rcd.svc_n; v[2] = rcd.svc_us; v[3] = rec_rings->under; v[4] = rcd.opens;
    v[5] = rcd.fails; v[6] = rcd.reclaims; v[7] = rcd.kb; v[8] = rcd.short_ram; v[9] = n;
    v[10] = rcd.open_max; v[11] = rcd.read_max;
#ifdef SD_LSB_KHZ
    v[12] = SD_LSB_KHZ / (SD_BAUDS[sd.step] + 1u); v[13] = sd.dma; v[14] = sd.crc_errors; v[15] = sd.retries;
    v[16] = sd.step;
#else
    v[12] = v[13] = v[14] = v[15] = v[16] = 0;                /* (a host build: no card driver) */
#endif
    v[17] = rcd.last_size; v[18] = rcd.last_from; v[19] = rcd.last_wr; v[20] = rcd.shrunk;
    v[21] = rcd.streamed; v[22] = rcd.switches; v[23] = rcd.busy;
#if RCD_STREAM
    sd_ahead_counts(v + 24);                     /* (interrupts, blocks, runs, runs ended badly, stale interrupts) */
#else
    v[24] = v[25] = v[26] = v[27] = v[28] = 0;
#endif
    v[29] = rcd.gap_st;
    if (reset) rcd.gap_max = rcd.gap_st = rcd.open_max = rcd.read_max = 0;
    return 30u;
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
static void rcd_hooks(void)
{
    rcd.hooked = 1;
#if RCD_STREAM && defined(FM1_IRQ_TARGET) && defined(SD_AHEAD_N)
    sdx_pump = rcd_pump_irq;
#endif
}
