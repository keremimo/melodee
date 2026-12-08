/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Card kits (mod_abi3.h host 7; firmware/src/rec_card.c, rec_store.c REC_CARD_SLOT; SAMPLER's drum_real.c heads +
 * rings, kit_take_core.c card takes) on a simulated NOR flash and a simulated FAT card (the FatFs calls rec_card.c
 * makes, over RAM files and folders): a card kit is a folder MELODEE/KITS/<name>/ of PADnn.MPD files, no byte of it in
 * the flash; its pads' heads (the first RCK_HEAD bytes) are read into RAM borrowed from the arena when the kit is
 * picked. A take into a card kit's pad is written to the card as it is encoded (48 dB, a kick at 44.1 kHz). A hit
 * plays its head from RAM and the rest through a ring the main loop tops up: bit for bit the same record played whole
 * from the flash, with the main loop's passes up to the head's length apart. Later than that, the card out mid-hit, or
 * no ring free: the hit fades (no step), each counts an underrun; a claim nobody reads is taken back. Four slots: a kit
 * picked when they are full takes the one picked longest ago that no other track plays; none: refused. A kit not on
 * the card keeps its slot and its name, silent, until a card that has it comes in. A project names its card kits; the
 * KIT knob walks KIT 1..8, then the card's kits by name. */
static unsigned char nor[0x100000];
#define REC_BASE ((const uint8_t *)nor)
#define MELODEE_SD 1                             /* (the arena's card handles; pads.h: MELODEE_CARD_RINGS) */
#ifndef MELODEE_USB_AUDIO
#define MELODEE_USB_AUDIO 1
#endif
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

/* ---- a card: the FatFs calls rec_card.c makes, over RAM files and folders ---- */
typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef uint32_t FSIZE_t;
typedef enum { FR_OK, FR_DISK_ERR, FR_NO_FILE, FR_EXIST, FR_DENIED } FRESULT;
#define FA_READ 1u
#define FA_WRITE 2u
#define FA_CREATE_ALWAYS 8u
#define AM_HID 0x02u
#define AM_SYS 0x04u
#define AM_DIR 0x10u
#define NFILE 64
static struct { char name[64]; uint8_t *d; uint32_t size, cap; uint8_t used, dir; } fs[NFILE];
typedef struct { int k; uint32_t pos; uint8_t open; } FIL;
typedef struct { char fname[64], altname[13]; uint8_t fattrib; uint32_t fsize; } FILINFO;
typedef struct { char path[64]; int k; } DIR;
static int fs_fail_writes = -1;                  /* writes that succeed before the card fails (-1 never) */
static uint32_t fs_reads;
static int fs_find(const char *p)
{
    for (int k = 0; k < NFILE; k++) if (fs[k].used && !strcmp(fs[k].name, p)) return k;
    return -1;
}
static int fs_new(const char *p, uint8_t dir)
{
    int k;
    for (k = 0; k < NFILE && fs[k].used; k++) {}
    if (k == NFILE) return -1;
    fs[k].used = 1; fs[k].dir = dir; fs[k].size = 0;
    snprintf(fs[k].name, sizeof fs[k].name, "%s", p);
    return k;
}
static FRESULT f_mkdir(const char *p) { return fs_find(p) >= 0 ? FR_EXIST : fs_new(p, 1) < 0 ? FR_DISK_ERR : FR_OK; }
static FRESULT f_open(FIL *f, const char *p, BYTE mode)
{
    int k = fs_find(p);
    if (k >= 0 && fs[k].dir) return FR_DENIED;
    if (mode & FA_CREATE_ALWAYS) {
        if (k < 0) k = fs_new(p, 0);
        if (k < 0) return FR_DISK_ERR;
        fs[k].size = 0;
    } else if (k < 0) return FR_NO_FILE;
    f->k = k; f->pos = 0; f->open = 1;
    return FR_OK;
}
static void fs_grow(int k, uint32_t n)
{
    if (n > fs[k].cap) { fs[k].d = realloc(fs[k].d, n + 65536u); memset(fs[k].d + fs[k].cap, 0, n + 65536u - fs[k].cap); fs[k].cap = n + 65536u; }
    if (n > fs[k].size) fs[k].size = n;
}
static FRESULT f_lseek(FIL *f, FSIZE_t at) { if (!f->open) return FR_DISK_ERR; if (at > fs[f->k].size) fs_grow(f->k, at); f->pos = at; return FR_OK; }
#ifndef CARD_COST
#define CARD_COST(us) ((void)0)                  /* (card_load_test.c: the card's time, the audio played meanwhile) */
#define CARD_OPEN_US 0u
#define CARD_BLOCK_US 0u
#endif
static FRESULT f_read(FIL *f, void *dst, UINT n, UINT *got)
{
    CARD_COST(CARD_OPEN_US + (n + 511u) / 512u * CARD_BLOCK_US);
    uint32_t left = fs[f->k].size - f->pos;
    if (!f->open) return FR_DISK_ERR;
    *got = n < left ? n : left;
    memcpy(dst, fs[f->k].d + f->pos, *got);
    f->pos += *got; fs_reads++;
    return FR_OK;
}
static FRESULT f_write(FIL *f, const void *src, UINT n, UINT *w)
{
    if (!f->open || !fs_fail_writes) return FR_DISK_ERR;
    if (fs_fail_writes > 0) fs_fail_writes--;
    fs_grow(f->k, f->pos + n);
    memcpy(fs[f->k].d + f->pos, src, n);
    f->pos += n; *w = n;
    return FR_OK;
}
static FRESULT f_truncate(FIL *f) { fs[f->k].size = f->pos; return FR_OK; }
static FRESULT f_close(FIL *f) { f->open = 0; return FR_OK; }
static int fs_children(const char *p)
{
    int n = 0;
    size_t l = strlen(p);
    for (int k = 0; k < NFILE; k++) n += fs[k].used && !strncmp(fs[k].name, p, l) && fs[k].name[l] == '/';
    return n;
}
static FRESULT f_unlink(const char *p)
{
    int k = fs_find(p);
    if (k < 0) return FR_NO_FILE;
    if (fs[k].dir && fs_children(p)) return FR_DENIED;
    fs[k].used = 0;
    return FR_OK;
}
static FRESULT f_rename(const char *a, const char *b)
{
    int k = fs_find(a);
    if (k < 0) return FR_NO_FILE;
    if (fs_find(b) >= 0) return FR_EXIST;
    snprintf(fs[k].name, sizeof fs[k].name, "%s", b);
    return FR_OK;
}
static FRESULT f_opendir(DIR *d, const char *p)
{
    int k = fs_find(p);
    if (k < 0 || !fs[k].dir) return FR_NO_FILE;
    snprintf(d->path, sizeof d->path, "%s", p);
    d->k = 0;
    return FR_OK;
}
static FRESULT f_readdir(DIR *d, FILINFO *fi)
{
    size_t l = strlen(d->path);
    fi->fname[0] = 0;
    for (; d->k < NFILE; d->k++) {
        const char *nm = fs[d->k].name;
        if (!fs[d->k].used || strncmp(nm, d->path, l) || nm[l] != '/' || strchr(nm + l + 1u, '/')) continue;
        snprintf(fi->fname, sizeof fi->fname, "%s", nm + l + 1u);
        snprintf(fi->altname, sizeof fi->altname, "%.6s~1", nm + l + 1u);
        fi->fattrib = fs[d->k].dir ? AM_DIR : 0;
        fi->fsize = fs[d->k].size;
        d->k++;
        break;
    }
    return FR_OK;
}
static FRESULT f_closedir(DIR *d) { (void)d; return FR_OK; }
#define f_size(f) (fs[(f)->k].size)
static uint32_t fs_files(void) { uint32_t n = 0; for (int k = 0; k < NFILE; k++) n += fs[k].used && !fs[k].dir; return n; }
static int fs_put(const char *p, const uint8_t *b, uint32_t n)
{
    FIL f;
    UINT w;
    return f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) || f_write(&f, b, n, &w) || f_close(&f);
}
/* card.c's, as rec_card.c reads them */
enum { CK_CARD };
static const char *const CARD_SUB[1] = {"MELODEE"};
static struct { uint32_t free_kb, gen; } card = {32u * 1024u * 1024u, 1u};
static int card_in = 1;
static int card_ready(void) { return card_in; }
/* the UI's and the project's, as rec_card.c calls them */
static char said[2][32];
static void ui_say(const char *a, const char *b) { snprintf(said[0], 32, "%s", a); snprintf(said[1], 32, "%s", b); }
static void ui_message(const char *a) { ui_say(a, ""); }
static void lcd_sync(void) {}
#define PROJ_TRK NPART
#define BANK_CKN 0x314E4B43u
static const uint8_t *bank_blob[PROJ_TRK];
static uint16_t bank_blob_len[PROJ_TRK];
static int bank_is_ckn(const uint8_t *b, uint32_t len) { uint32_t m; if (!b || len < 5u) return 0; memcpy(&m, b, 4); return m == BANK_CKN; }
#ifndef UA_MEMORY_GUARD_OFF
#define UA_MEMORY_GUARD_OFF() ((void)0)
#define UA_MEMORY_GUARD_ON() ((void)0)
#endif
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
#ifdef RCD_HOST_STREAM
/* the card's stream (sd.c sd_app_*) over the RAM files: file k's sectors at lba (k + 1) << 16, in two runs (its second
 * half at | 0x8000: a fragmented file), each block CARD_BLOCK_US, a stream opened CARD_OPEN_US, now and then the card
 * busy inside itself (CARD_SPIKE_US every CARD_SPIKE_N blocks) */
enum { SD_E_CRC = -5, SD_E_READ = -6, SD_E_RANGE = -8, SD_E_BUSY = -11 };
static uint32_t hs_n0[NFILE], hs_open, hs_blocks, hs_lent, hs_reopens, hs_have, hs_fetch, hs_next_us;
static uint32_t hs_counts[5];
static uint32_t hs_now(void);
static void rck_host_map(FIL *f, uint32_t *lba, uint32_t *n, uint32_t *nrun)
{
    uint32_t sec = (fs[f->k].size + 511u) / 512u, h = sec / 2u;
    hs_n0[f->k] = h;
    *nrun = 0;
    if (h) { lba[*nrun] = (uint32_t)(f->k + 1) << 16; n[(*nrun)++] = h; }
    lba[*nrun] = ((uint32_t)(f->k + 1) << 16) | 0x8000u; n[(*nrun)++] = sec - h;
}
/* the main loop beside heavy synths: the audio's interrupt takes the processor for most of each block, so every step
 * the loop itself makes for the card (a stream ended, one opened, a block found in) comes up to CARD_STEAL_US late */
#ifndef STEAL_ONCE
#define STEAL_ONCE 0
#endif
#ifdef CARD_STEAL_US
static uint32_t hs_lcg = 99u;
static void hs_steal(void)
{
    if (!CARD_STEAL_US) return;
    hs_lcg = hs_lcg * 1664525u + 1013904223u;
    CARD_COST((hs_lcg >> 8) % CARD_STEAL_US);
}
#else
#define hs_steal() ((void)0)
#endif
/* the read-ahead (sd_ahead.h): while the stream is open on the bus, a block lands every CARD_BLOCK_US (the card's own
 * stalls added) into SD_AHEAD_N slots, each tagged with its run; the first CARD_OPEN_US * 3/4 after CMD18. A run
 * chained after the one read (sd_app_chain) starts by itself at the first's end, in the card's own time: no step of
 * the main loop's, so nothing of hs_steal's */
#define HS_RUNS 4u                               /* (sd.c SDA_RUNS: the run taken and three chained) */
static struct { uint32_t lba, left, tag, toread, rl; } hs_r[HS_RUNS];   /* a run: its next sector to take, blocks to take,
                                                  * its tag, blocks the card has still to read, the next it reads */
static struct { uint32_t lba, tag; } hs_slot[4];
static uint32_t hs_nrun, hs_cur, hs_s0;
static uint32_t hs_start_us(void)
{
    uint32_t us = CARD_OPEN_US * 3u / 4u;
#ifdef CARD_SLOW_N
    static uint32_t starts;
    if (CARD_SLOW_N && ++starts % CARD_SLOW_N == 0u) us += CARD_SLOW_US;   /* (a start the card takes long over) */
#endif
    return us;
}
static void hs_advance(void)
{
    while (hs_fetch && hs_next_us <= hs_now()) {
        if (hs_have >= 4u) { hs_next_us = hs_now(); break; }   /* (slots full: the interrupt waits) */
        if (hs_r[hs_cur].toread) {
            hs_slot[(hs_s0 + hs_have) % 4u].lba = hs_r[hs_cur].rl++;
            hs_slot[(hs_s0 + hs_have) % 4u].tag = hs_r[hs_cur].tag;
            hs_r[hs_cur].toread--;
            hs_have++;
            hs_next_us += CARD_BLOCK_US + (CARD_SPIKE_N && ++hs_blocks % CARD_SPIKE_N == 0u ? CARD_SPIKE_US : 0u);
        } else if (hs_cur + 1u < hs_nrun) {
            hs_cur++;                            /* (the chained run: stopped, started, in the interrupt) */
            hs_next_us += CARD_OPEN_US / 4u + hs_start_us();
            hs_counts[2]++;
        } else
            break;                               /* (the planned run read: the card waits for a plan) */
    }
}
static void hs_cmd18(void)
{
    CARD_COST(CARD_OPEN_US / 4u);                /* (CMD18 sent; its first block comes later) */
    hs_fetch = 1;
    for (hs_cur = 0; hs_cur + 1u < hs_nrun && !hs_r[hs_cur].toread; hs_cur++)
        ;
    hs_next_us = hs_now() + hs_start_us();
}
static int sd_app_close(void)
{
    if (hs_open) hs_steal();
    hs_open = hs_fetch = hs_have = hs_nrun = hs_cur = 0;
    return 0;
}
static int sd_app_open_run(uint32_t lba, uint32_t n, uint32_t tag)
{
    sd_app_close();
    hs_r[0].lba = hs_r[0].rl = lba; hs_r[0].left = hs_r[0].toread = n; hs_r[0].tag = tag;
    hs_nrun = 1; hs_open = 1; hs_lent = 0; hs_s0 = 0;
    hs_steal();
    hs_cmd18();
    return 0;
}
static uint32_t sd_app_left(void) { return hs_open ? hs_r[0].left : 0u; }
static int sd_app_chained(void) { return hs_open && hs_nrun > 1u; }
static int sd_app_chain(uint32_t lba, uint32_t n, uint32_t tag)
{
    if (!hs_open) return -1;
    if (hs_nrun >= HS_RUNS) return SD_E_BUSY;
    if (!n) return SD_E_RANGE;
    for (uint32_t i = 0; i < hs_nrun; i++)
        if (hs_r[i].tag == tag) return SD_E_RANGE;
    hs_advance();
    hs_r[hs_nrun].lba = hs_r[hs_nrun].rl = lba; hs_r[hs_nrun].left = hs_r[hs_nrun].toread = n; hs_r[hs_nrun].tag = tag;
    hs_nrun++;
    if (hs_fetch && hs_cur + 2u == hs_nrun && !hs_r[hs_cur].toread && hs_next_us < hs_now())
        hs_next_us = hs_now();                   /* (the card waited: now) */
    return 0;
}
static int sd_app_more(uint32_t n)
{
    if (!hs_open || hs_nrun != 1u) return -1;
    hs_advance();
    if (hs_fetch && !hs_r[0].toread && hs_next_us < hs_now() + CARD_BLOCK_US) hs_next_us = hs_now() + CARD_BLOCK_US;
    hs_r[0].left += n; hs_r[0].toread += n;
    return 0;
}
static void hs_lend(void)                        /* (lcd.c sd_bus_lend: the card's side ended, the slots kept) */
{
    if (!hs_open || !hs_fetch) return;
    hs_advance();
    hs_fetch = 0;
    hs_lent = 1;
}
static int sd_app_cold(void) { return hs_open && hs_lent && !hs_have; }
static uint32_t hs_crc_n;
static void hs_shift(void)
{
    for (uint32_t i = 1; i < hs_nrun; i++) hs_r[i - 1u] = hs_r[i];
    hs_nrun--;
    if (hs_cur) hs_cur--;
}
static int hs_owed(void)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < hs_nrun; i++) n += hs_r[i].toread;
    return n != 0;
}
static int sd_app_resume(void)                   /* (opened again after the screen's turn, past the kept) */
{
    if (!hs_open || !hs_lent || !hs_owed()) return 0;
    hs_lent = 0; hs_reopens++; hs_steal(); hs_cmd18();
    return 1;
}
static int hs_give(void *buf, uint32_t *tag);
static int sd_app_take(uint8_t *buf, uint32_t *tag)   /* (the interrupt's: no waiting, no opening) */
{
    if (!hs_open) return -1;
    if (!hs_r[0].left && hs_nrun > 1u) hs_shift();
    if (!hs_r[0].left) return SD_E_RANGE;
    hs_advance();
    if (!hs_have) return SD_E_BUSY;
#ifdef CARD_CRC_N
    if (CARD_CRC_N && (hs_crc_n + 1u) % CARD_CRC_N == 0u) return SD_E_CRC;   /* (left in its slot: sd_app_next's) */
    hs_crc_n++;
#endif
    return hs_give(buf, tag);
}
static int sd_app_next(void *buf, uint32_t wait_us, uint32_t *tag)
{
    if (!hs_open) return -1;
    if (!hs_r[0].left && hs_nrun > 1u) hs_shift();
    if (!hs_r[0].left) return SD_E_RANGE;
    *tag = hs_r[0].tag;
    uint32_t hs_owed = 0;
    for (uint32_t i = 0; i < hs_nrun; i++) hs_owed += hs_r[i].toread;
    if (hs_lent && hs_owed) {   /* (opened again past the kept) */
        hs_lent = 0; hs_reopens++; hs_steal(); hs_cmd18();
    }
    hs_advance();
    if (!hs_have) {
        uint32_t t = hs_now(), until = hs_next_us < t + wait_us ? hs_next_us : t + wait_us;
        if (until > t) { CARD_COST(until - t); if (!STEAL_ONCE) hs_steal(); }
        hs_advance();
        if (!hs_have) { hs_counts[3]++; return SD_E_BUSY; }
    }
#ifdef CARD_CRC_N
    if (CARD_CRC_N && ++hs_crc_n % CARD_CRC_N == 0u) { hs_fetch = hs_have = 0; return SD_E_CRC; }   /* (a damaged block:
                                                  * sd.c ends the stream, the slots dropped; the app closes it) */
#endif
    return hs_give(buf, tag);
}
static int hs_give(void *buf, uint32_t *tag)
{
    uint32_t lba = hs_slot[hs_s0].lba;
    *tag = hs_slot[hs_s0].tag;
    if (*tag != hs_r[0].tag && hs_nrun > 1u) hs_shift();
    hs_s0 = (hs_s0 + 1u) % 4u;
    uint32_t k = (lba >> 16) - 1u, o = lba & 0xFFFFu, sec = o & 0x8000u ? hs_n0[k] + (o & 0x7FFFu) : o, at = sec * 512u;
    memset(buf, 0, 512);
    if (at < fs[k].size) memcpy(buf, fs[k].d + at, fs[k].size - at < 512u ? fs[k].size - at : 512u);
    hs_have--; hs_r[0].lba++; hs_r[0].left--;
    hs_counts[1]++;
    return 0;
}
static void sd_ahead_counts(uint32_t *c) { memcpy(c, hs_counts, sizeof hs_counts); }
#endif
#include "../firmware/src/rec_card.c"
#ifdef RCD_HOST_STREAM
static void hs_irq(void) { if (rcd.sk) rcd_pump_irq(); }   /* (SPI1's and TIMER5's interrupts: card_load_test.c sim_cost) */
#endif

static int fails;
static void check(const char *s, int ok) { printf("CARD RING: %-90s %s\n", s, ok ? "ok" : "FAIL"); fails += !ok; }
static uint32_t lcg = 777u;
static int32_t noise(void) { lcg = lcg * 1664525u + 1013904223u; return (int32_t)(lcg >> 16) - 32768; }
#define LONG (FS * 12u)
static int16_t src[LONG + 64u], dec[LONG];
static uint8_t file_copy[LONG * 2u];
/* a steady chord with an attack: never quiet, so the take runs to the samples fed */
static uint32_t steady(int16_t *x, uint32_t n, float level)
{
    for (uint32_t i = 0; i < n; i++) {
        float t = (float)i / (float)FS, a = t < 0.01f ? t / 0.01f : 1.0f;
        float v = 0.3f * sinf(6.2831853f * 110.0f * t) + 0.2f * sinf(6.2831853f * 164.8f * t) +
                  0.15f * sinf(6.2831853f * 659.3f * t) + 0.05f * (float)noise() / 32768.0f;
        x[i] = (int16_t)(v * a * level * 32000.0f);
    }
    for (uint32_t i = n; i < n + 64u; i++) x[i] = 0;
    return n;
}
static uint32_t stream(uint32_t u, uint32_t pad, const int16_t *x, uint32_t n, uint32_t op)
{
    return ENGINES[ENGI_SAMPLER]->rec_stream(u, pad, x, n, op);
}
/* a take as Record kit makes one: MOD3_TK_*; the take's room in *room */
static uint32_t take(uint32_t u, uint32_t pad, const int16_t *x, uint32_t n, int *room)
{
    uint32_t at = 0, st = MOD3_TK_NONE;
    *room = rec_take_begin(u * MOD3_RPAD + pad);
    if (*room < 0) return MOD3_TK_ROOM;
    stream(u, pad, 0, (uint32_t)*room, MOD3_TS_BEGIN);
    while (at < n && st == MOD3_TK_NONE) {
        uint32_t k = 1u + (uint32_t)(noise() & 0x7FFF) % 4096u;
        if (k > n - at) k = n - at;
        st = stream(u, pad, x + at, k, MOD3_TS_FEED);
        at += k;
    }
    return stream(u, pad, 0, at, MOD3_TS_END);
}
static int pad_file(uint32_t c, uint32_t pad)   /* card kit slot c's pad file, -1 none */
{
    char p[64];
    rck_path(p, rck[c].name, (int32_t)pad);
    return fs_find(p);
}
/* a record's bytes decoded as the player's channel decodes contiguous slices */
static uint32_t decode_bytes(const uint8_t *b, int16_t *out)
{
    const drk_pad_t *H = (const drk_pad_t *)(const void *)b;
    drk_ch_t c;
    memset(&c, 0, sizeof c);
    c.w[2] = -(1 << 13); c.w[3] = 1 << 14;
    c.src = (const uint32_t *)(const void *)(b + DRK_PAD_BYTES);
    c.end = c.src + 2u * 0x7FFFFFF;
    c.n = H->n;
    for (uint32_t i = 0; i < H->n; i++) out[i] = (int16_t)drk_next(&c);
    return H->n;
}
static double snr_db(const int16_t *a, const int16_t *b, uint32_t n)
{
    double s = 0, e = 0;
    for (uint32_t i = 0; i < n; i++) { s += (double)a[i] * a[i]; e += (double)(a[i] - b[i]) * (a[i] - b[i]); }
    return e ? 10.0 * log10(s / e) : 99.0;
}
static int32_t kitv(uint32_t u) { return (int32_t)(DK_USER0 + u); }   /* KIT value: 0..7 KIT 1..8, 8 + c card slot c */
static void kit_on(uint32_t u)
{
    host_tracks_init();
    for (uint32_t p = 0; p < NPART; p++) memset(trk[p].v, 0, NVOICE * sizeof *trk[p].v);
    eng_state_reset();
    for (uint32_t k = 0; k < NTRK; k++) { host_preset(&trk[k], ENGI_SAMPLER, 0); trk[k].p[P_E0] = (int16_t)kitv(0); }
    trk[0].p[P_E0] = (int16_t)kitv(u);
}
static uint32_t now_ms;
/* nb blocks of the track into buf (0: none); the main loop's pass every `every` blocks (0: never), fm1_ms counting */
static void run(int32_t *buf, uint32_t nb, uint32_t every)
{
    int32_t o[CTL];
    static uint64_t smp;
    for (uint32_t i = 0; i < nb; i++) {
        track_render(&trk[0], o, CTL);
        if (buf) memcpy(buf + i * CTL, o, sizeof o);
        smp += CTL;
        now_ms = (uint32_t)(smp * 1000u / FS);
        fm1_ms = now_ms;
        if (every && (i % every) == every - 1u) rcd_poll(now_ms);
    }
}
static uint32_t rings_held(void)
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) n += rec_rings->r[k].req != 0;
    return n;
}
/* the largest level in the 8 samples before the sound's end, against the take's peak: a hit cut short is a click (a
 * fade is DRK_CHOKE's 128 samples, a choked hat's) */
static int fades(const int32_t *y, const int32_t *ref, uint32_t end)
{
    int32_t pk = 0, tail = 0;
    for (uint32_t i = 0; i < FS * 2u; i++) if (abs(ref[i]) > pk) pk = abs(ref[i]);
    for (uint32_t i = end > 8u ? end - 8u : 0u; i <= end; i++) if (abs(y[i]) > tail) tail = abs(y[i]);
    return tail * 8 < pk;
}
static uint32_t last_loud(const int32_t *y, uint32_t n, int32_t lim)
{
    uint32_t at = 0;
    for (uint32_t i = 0; i < n; i++) if (abs(y[i]) > lim) at = i;
    return at;
}
static uint32_t nor_used(void) { uint32_t n = 0; for (uint32_t i = 0; i < sizeof nor; i++) n += nor[i] != 0xFF; return n; }
static uint32_t head_ms(uint32_t c, uint32_t pad)   /* slot c's pad's head in RAM, ms of sound */
{
    const mod_cpad_v3 *q = &rec_cpad[c * MOD3_RPAD + pad];
    const drk_pad_t *H = (const drk_pad_t *)(const void *)q->head;
    uint32_t n = 0;
    if (!H) return 0;
    for (uint32_t k = DRK_FIRST; k < q->n && n < H->n; k++) n += DRK_NS[q->head[2u * k] >> 30];
    return n * 1000u / (H->inc == 32768u ? FS : FS / 2u);
}

#ifndef CARD_RING_LIB                             /* (kit_edit_test.c: this file's card and helpers, its own main) */
int main(void)
{
    static uint8_t stage[FS * 4u];
    static int32_t ref[FS * 8u], got[FS * 8u];
    const uint32_t NB = FS * 7u / CTL;           /* blocks rendered: past the 6 s take's end */
    int room;
    memset(nor, 0xFF, sizeof nor);
    rec_scan();
    rec_take_stage(stage, sizeof stage);
    rcd_poll(0);                                 /* (the card's hooks, as the main loop sets them) */
    check("host 7: the card's rings and card kits' heads in the host table, SAMPLER takes them",
          MOD_HOST3.rings == rec_rings && MOD_HOST3.cpad == rec_cpad && MOD_HOST3.take_card == mod_h7_take_card &&
          MOD3_HOST_SIZE(8u) == sizeof(mod_host_v3) && MOD3_HOST_SIZE(7u) == __builtin_offsetof(mod_host_v3, rec_read) &&
          MOD3_HOST_SIZE(6u) == __builtin_offsetof(mod_host_v3, rings) &&
          MOD3_NCKIT == 4u && DK_KIT_MAX == DK_USER0 + 11u && !strcmp(N_DRUM_KIT[DK_USER0 + 8u], "CARD 1"));

    {   /* a new card kit: its folder, bound to slot 0 */
        card_in = 0;
        int32_t c0 = rck_new();
        card_in = 1;
        check("no card: no card kit (NO CARD)", c0 < 0 && !strcmp(said[0], "NO CARD"));
        kit_on(0);
        int32_t c = rck_new();
        check("a new card kit: MELODEE/KITS/KIT 001/, slot 0, listed after KIT 8", c == 0 && fs_find("MELODEE/KITS/KIT 001") >= 0 &&
              rck_n() == 1u && !strcmp(rck_listed(0), "KIT 001") && !strcmp(rck_name(0), "KIT 001") && rck_ready(0));
    }

    {   /* a take into the card kit's kick: on the card as it comes, no flash used */
        uint32_t n = steady(src, FS * 6u, 0.8f), used = nor_used();
        kit_on(8);
        uint32_t r = take(8, 0, src, n, &room);
        int f = pad_file(0, 0);
        const drk_pad_t *H = f >= 0 ? (const drk_pad_t *)(const void *)fs[f].d : 0;
        printf("CARD RING:   a 6 s kick on a card kit: room %d B, PAD01.MPD %u B, head %u B in RAM (%u ms), flash bytes +%u\n",
               room, f >= 0 ? fs[f].size : 0u, rck[0].bytes, head_ms(0, 0), nor_used() - used);
        check("kept; its room the card's, not the stage's or the flash's; not a byte in the flash", r == MOD3_TK_KEPT &&
              room > (int)sizeof stage && room > (int)(ST_LN * 4096u) && nor_used() == used);
        check("PAD01.MPD the whole record, no TAKE.TMP left; a kick at 44.1 kHz (a flash take's is 22.05)",
              H && H->n > FS * 5u && H->inc == 32768u && fs_find("MELODEE/KITS/KIT 001/TAKE.TMP") < 0);
        check("its head in RAM: the file's first RCK_HEAD bytes, >= 25 ms of sound", f >= 0 && rec_cpad[0].head &&
              rec_cpad[0].n == RCK_HEAD / 8u && !memcmp(rec_cpad[0].head, fs[f].d, RCK_HEAD) && rck[0].bytes == RCK_HEAD &&
              head_ms(0, 0) >= 25u);
        if (f >= 0) memcpy(file_copy, fs[f].d, fs[f].size);
        uint32_t m = f >= 0 ? decode_bytes(fs[f].d, dec) : 0;
        double q = m ? snr_db(src, dec, m) : 0, bits = f >= 0 ? (fs[f].size - DRK_PAD_BYTES) * 8.0 / m : 0.0;
        /* the same sound as a flash take: 30 dB, at the flash's rate */
        uint32_t r2 = take(0, 1, src, n, &room);
        uint32_t m2 = r2 == MOD3_TK_KEPT ? decode_bytes(stage, dec + LONG / 2u) : 0;   /* (the stage keeps its bytes) */
        double q2 = m2 ? snr_db(src, dec + LONG / 2u, m2 < LONG / 2u ? m2 : LONG / 2u) : 0;
        rec_delete_pad(1u);
        printf("CARD RING:   the card take decodes at %.1f dB SNR, %.2f bits a sample, %.0f kB/s streamed (a flash take: %.1f dB)\n",
               q, bits, bits * FS / 8.0 / 1000.0, q2);
        check("the card take keeps more than a flash take (48 dB asked, the codec's deepest slices at most)",
              m >= n - 512u && (q > 42.0 || bits > 4.5) && q > q2 + 4.0);
    }

    const uint32_t R = 1u * MOD3_RPAD + 0u;      /* KIT 2's kick: the same record whole in the flash */
    {   /* played: the head from RAM, the rest through a ring the main loop tops up */
        int f = pad_file(0, 0), rc;
        uint32_t len = f >= 0 ? fs[f].size : 0u;
        rc = rec_h_begin(R, len);
        if (!rc) rc = rec_h_write(file_copy, len);
        if (!rc) rc = rec_h_commit(R);
        check("(the same record whole in KIT 2's flash)", !rc && rec_tab[R].n > 2u);
        kit_on(1);
        trk_note_on(&trk[0], 60, 110);
        run(ref, NB, 0);
        for (uint32_t gap = 1; gap <= 3; gap++) {
            uint32_t every = gap == 1 ? 1u : gap == 2 ? FS / 100u / CTL : FS * 20u / 1000u / CTL;
            kit_on(8);
            rec_rings->under = 0;
            rcd.gap_max = 0;
            uint32_t reads0 = fs_reads, kb0 = rcd.kb;
            trk_note_on(&trk[0], 60, 110);
            check(gap == 1 ? "the hit claims a ring at once" : "(claimed)", rings_held() == 1u);
            run(got, NB, every);
            printf("CARD RING:   main loop every %u blocks: %u card reads, %u KB streamed, gap %u us, under %u\n", every,
                   fs_reads - reads0, (rcd.kb - kb0) / 1024u, rcd.gap_max, rec_rings->under);
            check(gap == 1 ? "a card hit, served every block: bit for bit the record played whole from the flash" :
                  gap == 2 ? "... served every 10 ms: the same" : "... served every 20 ms (the head is longer): the same",
                  !memcmp(ref, got, sizeof ref) && last_loud(ref, FS * 7u, 1000) > FS * 5u);
            check("... no underrun; its ring let go when it ended", rec_rings->under == 0u && rings_held() == 0u);
        }
    }

    {   /* behind: service later than the head, the card taken out, no ring free */
        static int32_t y[FS * 8u];
        kit_on(8);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, NB, 0);                           /* (no service at all: the head alone) */
        uint32_t end = last_loud(y, FS * 7u, 64);
        printf("CARD RING:   never served: sound to %.1f ms, under %u, fades %d\n", end * 1000.0 / FS, rec_rings->under, fades(y, ref, end));
        check("never served: the head alone, then a fade (no step), an underrun counted", rec_rings->under >= 1u &&
              end < FS * (head_ms(0, 0) + 10u) / 1000u && end > FS / 50u && fades(y, ref, end));
        rcd_poll(now_ms);
        rcd_poll(now_ms + MOD3_RING_IDLE_MS + 1u);
        check("... its claim let go as it faded", rings_held() == 0u);
        kit_on(8);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, FS / 2u / CTL, 4u);
        rcd_lost();                              /* (the card taken out) */
        card_in = 0;
        run(y + FS / 2u / CTL * CTL, NB - FS / 2u / CTL, 4u);
        end = last_loud(y, FS * 7u, 64);
        check("the card taken out mid-hit: it fades, no step, an underrun counted", rec_rings->under >= 1u &&
              end < FS * 2u && end > FS / 4u && fades(y, ref, end) && rings_held() == 0u);
        card_in = 1;
        rck_mounted();
        check("the card back: the kit's heads read again", rck_ready(0) && rec_cpad[0].head && rck[0].bytes == RCK_HEAD);
        for (uint32_t k = 0; k < MOD3_RING_N; k++)   /* (eight claims nobody reads) */
            rec_rings->r[k].req = 0x100u | (MOD3_NSMP + 1u);
        rcd_poll(now_ms);
        kit_on(8);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, NB, 0);
        end = last_loud(y, FS * 7u, 64);
        check("no ring free: the head alone, then a fade, an underrun counted", rec_rings->under >= 1u && end < FS * (head_ms(0, 0) + 10u) / 1000u &&
              fades(y, ref, end));
        rcd_poll(now_ms + MOD3_RING_IDLE_MS + 1u);
        rcd_poll(now_ms + 2u * MOD3_RING_IDLE_MS + 2u);
        check("... claims nobody reads taken back after MOD3_RING_IDLE_MS", rings_held() == 0u && rcd.reclaims >= MOD3_RING_N);
    }
    rec_delete_pad(R);

    {   /* a new take over the pad, Clear pad, a failing card, a short take */
        uint32_t n = steady(src, FS * 3u, 0.7f), files = fs_files();
        kit_on(8);
        uint32_t r = take(8, 0, src, n, &room);
        int f = pad_file(0, 0);
        check("a new take over a card pad: its file replaced, the heads read again", r == MOD3_TK_KEPT && f >= 0 &&
              fs_files() == files && ((const drk_pad_t *)(const void *)fs[f].d)->n < FS * 4u &&
              !memcmp(rec_cpad[0].head, fs[f].d, RCK_HEAD));
        check("Clear pad: the file gone, the head too", !rec_delete_pad(MOD3_NSMP + 0u) && pad_file(0, 0) < 0 &&
              !rec_cpad[0].head && fs_files() == files - 1u);
        n = steady(src, FS * 4u, 0.7f);
        fs_fail_writes = 3;
        r = take(8, 3, src, n, &room);
        fs_fail_writes = -1;
        check("the card failing mid-take: nothing kept, no file left", r != MOD3_TK_KEPT && pad_file(0, 3) < 0 &&
              !rec_cpad[3].head && fs_files() == files - 1u);
        n = steady(src, FS / 50u, 0.7f);
        r = take(8, 2, src, n, &room);
        f = pad_file(0, 2);
        printf("CARD RING:   a 20 ms take: %u, file %u B, head n %u\n", r, f >= 0 ? fs[f].size : 0u, rec_cpad[2].n);
        check("a take shorter than a head: whole in the file and in RAM", r == MOD3_TK_KEPT && f >= 0 && fs[f].size < RCK_HEAD &&
              rec_cpad[2].n == fs[f].size / 8u);
        n = steady(src, FS * 2u, 0.7f);
        r = take(8, 0, src, n, &room);
        check("(the kick again)", r == MOD3_TK_KEPT && pad_file(0, 0) >= 0);
    }

    {   /* four slots: LRU, never a kit another track plays */
        int32_t s[5];
        for (uint32_t i = 2; i <= 5; i++) {
            char p[64];
            snprintf(p, sizeof p, "MELODEE/KITS/KIT 00%u", i);
            f_mkdir(p);
            snprintf(p, sizeof p, "MELODEE/KITS/KIT 00%u/PAD01.MPD", i);
            fs_put(p, file_copy, 4096u);
        }
        card.gen++;
        kit_on(0);
        check("five kits on the card", rck_n() == 5u);
        for (uint32_t i = 0; i < 4; i++) s[i] = rck_bind(rck_listed(i), 0, &trk[0]);
        check("KIT 001..004 in slots 0..3 (KIT 001 already bound)", s[0] == 0 && s[1] == 1 && s[2] == 2 && s[3] == 3 &&
              rck_ready(1) && rck[1].bytes == RCK_HEAD);
        trk[1].p[P_E0] = (int16_t)kitv(8);       /* track 2 plays KIT 001 (slot 0, picked longest ago) */
        s[4] = rck_bind("KIT 005", 0, &trk[0]);
        check("a fifth kit: the slot picked longest ago that no other track plays (KIT 002's)", s[4] == 1 &&
              !strcmp(rck_name(1), "KIT 005") && !strcmp(rck_name(0), "KIT 001"));
        trk[0].p[P_E0] = (int16_t)kitv(8 + 2);
        trk[2].p[P_E0] = (int16_t)kitv(8 + 1);
        trk[3].p[P_E0] = (int16_t)kitv(8 + 3);
        int32_t a = rck_bind("KIT 002", 0, &trk[0]);
        check("every slot played: the track's own slot is the one it may give up", a == 2 && !strcmp(rck_name(2), "KIT 002"));
        trk[0].p[P_E0] = (int16_t)kitv(8 + 2);
        said[0][0] = 0;
        a = rck_bind("KIT 003", 0, 0);
        check("every slot played by a track: refused (4 CARD KITS IN USE), nothing let go", a < 0 &&
              !strcmp(said[0], "4 CARD KITS IN USE") && !strcmp(rck_name(2), "KIT 002") && rck_ready(0) && rck_ready(3));
        uint32_t heads = 0;
        for (uint32_t c = 0; c < MOD3_NCKIT; c++) heads += rck[c].bytes;
        printf("CARD RING:   four card kits bound: %u B of heads in RAM\n", heads);
    }

    {   /* a kit not on the card: silent, named; found when a card that has it comes in */
        static int32_t y[FS];
        kit_on(0);
        said[0][0] = 0;
        int32_t c = rck_bind("GONE", 0, &trk[0]);
        check("a kit not on the card: a slot, its name kept, CARD KIT MISSING", c >= 0 && !strcmp(rck_name((uint32_t)c), "GONE") &&
              !rck_ready((uint32_t)c) && !strcmp(said[0], "CARD KIT MISSING") && !strcmp(said[1], "GONE"));
        trk[0].p[P_E0] = (int16_t)kitv(8 + (uint32_t)c);
        trk_note_on(&trk[0], 60, 110);
        run(y, FS / CTL, 1u);
        check("... its pads silent, no ring claimed", last_loud(y, FS, 0) == 0 && rings_held() == 0u);
        f_mkdir("MELODEE/KITS/GONE");
        fs_put("MELODEE/KITS/GONE/PAD01.MPD", file_copy, 65536u);
        card.gen++;
        rck_mounted();
        kit_on(8 + (uint32_t)c);
        trk_note_on(&trk[0], 60, 110);
        run(y, FS / CTL, 1u);
        check("a card that has it comes in: its heads read, it plays", rck_ready((uint32_t)c) && last_loud(y, FS, 1000) > 0);
    }

    {   /* a project names its card kits */
        static uint8_t b1[16], b2[16];
        kit_on(0);
        memcpy(b1, "CKN1KIT 004", 11); memcpy(b2, "CKN1NOWHERE", 11);
        for (uint32_t k = 0; k < PROJ_TRK; k++) bank_blob[k] = 0;
        bank_blob[1] = b1; bank_blob_len[1] = 11;
        bank_blob[2] = b2; bank_blob_len[2] = 11;
        const char *miss = rck_project();
        int32_t c1 = rck_of(&trk[1]), c2 = rck_of(&trk[2]);
        check("a project: each part's card kit bound, its KIT that slot; the missing one named", c1 >= 0 && c2 >= 0 &&
              !strcmp(rck_name((uint32_t)c1), "KIT 004") && !strcmp(rck_name((uint32_t)c2), "NOWHERE") && miss &&
              !strcmp(miss, "NOWHERE") && rck_ready((uint32_t)c1) && rck_of(&trk[0]) < 0);
        for (uint32_t k = 0; k < PROJ_TRK; k++) bank_blob[k] = 0;
    }

    {   /* the KIT knob: KIT 1..8, then the card's kits by name */
        const param_desc_t *d = &ENG_SAMPLER.edit[0];
        kit_on(7);
        int32_t v = pads_kit_turn(&trk[0], d, kitv(7), kitv(8));
        check("KIT 8, one more: the card's first kit (KIT 001), in a slot", v >= kitv(8) &&
              !strcmp(rck_name((uint32_t)(v - kitv(8))), "KIT 001"));
        trk[0].p[P_E0] = (int16_t)v;
        int32_t w = pads_kit_turn(&trk[0], d, v, v + 1);
        check("... one more: KIT 002", w >= kitv(8) && !strcmp(rck_name((uint32_t)(w - kitv(8))), "KIT 002"));
        trk[0].p[P_E0] = (int16_t)w;
        int32_t x = pads_kit_turn(&trk[0], d, w, w - 2);
        check("... two back: KIT 8", x == kitv(7));
        card_in = 0;
        x = pads_kit_turn(&trk[0], d, kitv(7), kitv(8));
        check("no card: KIT 8 is the last", x == kitv(7));
        card_in = 1;
    }
    {   /* Keys off a card pad: the sound sheet turns a new 6 s take (a steady chord) on KIT 001's pad 5 into a Keys pad (the host's
         * rec_edit on the card: TAKE.TMP, renamed over it); then eight keys on that one pad, each voice its own ring */
        static int32_t y[FS * 4u];
        char v[MOD3_RP_TEXT];
        int room;
        kit_on(8);
        rcd_poll(now_ms + MOD3_RING_IDLE_MS + 1u);   /* (the claims the sections before left: taken back) */
        rcd_poll(now_ms + 2u * MOD3_RING_IDLE_MS + 2u);
        uint32_t tk = take(8, 4, src, steady(src, FS * 6u, 0.8f), &room);
        run(0, 1u, 1u);
        int f0 = pad_file(0, 4);
        uint32_t len0 = f0 >= 0 ? fs[f0].size : 0u;
        drum_rec_par(DK_NUSER + 0u, 4, 0, 1, 0, v);
        int rc = drum_rec_par(0, 0, MOD3_RP_COMMIT, 0, 0, 0), f = pad_file(0, 4);
        const drk_pad_t *H = f >= 0 ? (const drk_pad_t *)(const void *)fs[f].d : 0;
        check("the sheet's Keys written on the card: PAD01.MPD a PAD3 record 56 B longer, no TAKE.TMP, its head read again",
              tk == MOD3_TK_KEPT && len0 > FS * 3u && !rc && !strcmp(v, "Keys") && H && drk_v3(H) && drk_x(H)->mode == DRK_MODE_KEYS && fs[f].size == len0 + 56u &&
              fs_find("MELODEE/KITS/KIT 001/TAKE.TMP") < 0 && rec_cpad[4].head && !memcmp(rec_cpad[4].head, fs[f].d, RCK_HEAD));
        for (uint32_t lo = 0; lo < 2u; lo++)                      /* keys 72..79 (+12..+19), then 65..72 (+5..+12) */
            for (uint32_t gap = 1; gap <= 3; gap++) {
                uint32_t every = gap == 1 ? 1u : gap == 2 ? FS / 200u / CTL : FS / 100u / CTL, base = lo ? 65u : 72u;
                kit_on(8);
                rec_rings->under = 0;
                uint32_t kb0 = rcd.kb, held = 0;
                for (uint32_t k = 0; k < 8u; k++) trk_note_on(&trk[0], base + k, 100);
                held = rings_held();
                run(y, FS * 4u / CTL, every);
                uint32_t end = last_loud(y, FS * 4u, 1000);
                printf("CARD RING:   8 keys %u..%u, served every %u blocks: %u rings, %u KB in %.2f s (%.0f kB/s), under %u, sound to %.2f s\n",
                       base, base + 7u, every, held, (rcd.kb - kb0) / 1024u, end / (double)FS, (rcd.kb - kb0) / 1024.0 * FS / end,
                       rec_rings->under, end / (double)FS);
                if (gap < 3u || lo)
                    check(lo ? "eight keys +5..+12 on one card pad, served every block / 5 / 10 ms: eight rings, no underrun, to its end" :
                               "eight keys +12..+19 on one card pad, served every block / 5 ms: eight rings, no underrun, to its end",
                          held == 8u && rec_rings->under == 0u && end > FS * 6u / (lo ? 2u : 3u) - FS / 10u);
                for (uint32_t k = 0; k < 8u; k++) trk_note_off(&trk[0], base + k);
                run(0, FS / 2u / CTL, every);
            }
        check("... all rings let go", rings_held() == 0u);
        /* its trim from 1 s (past the head: its first slice from the ring alone): silent until the ring is answered,
         * then the take from there, no underrun, no fade */
        drum_rec_par(DK_NUSER + 0u, 4, 0, 0, 0, 0);
        drk_pad3_t T = drk_ed.h;
        uint32_t at = FS, sl = 0;
        int32_t st[8];
        int found = !kp_find(&at, T.x.tend, &sl, st);
        T.x.tstart = at; T.x.tslice = sl;
        for (uint32_t k = 0; k < 4u; k++) { T.x.th[k] = (int16_t)st[k]; T.x.tw[k] = st[4u + k]; }
        kp_put(&T); kp.dirty = 1;
        rc = drum_rec_par(0, 0, MOD3_RP_COMMIT, 0, 0, 0);
        H = (const drk_pad_t *)(const void *)fs[pad_file(0, 4)].d;
        check("a trim from 1 s written (its slice and predictor, the first slice past the head)", found && !rc &&
              drk_x(H)->tstart == at && at > FS - 64u && drk_first(H) + sl > rec_cpad[4].n);
        for (uint32_t gap = 1; gap <= 2; gap++) {
            uint32_t every = gap == 1 ? 1u : FS / 200u / CTL, first = 0;
            kit_on(8);
            rec_rings->under = 0;
            trk_note_on(&trk[0], 60, 100);
            run(y, FS * 4u / CTL, every);
            while (first < FS && abs(y[first]) < 64) first++;
            uint32_t end = last_loud(y, FS * 4u, 1000);
            printf("CARD RING:   trimmed key, served every %u blocks: silent %.1f ms, sound to %.2f s, under %u\n", every,
                   first * 1000.0 / FS, end / (double)FS, rec_rings->under);
            check(gap == 1 ? "the trimmed key, served every block: a moment's wait, then the take from 1 s, no underrun" :
                             "... served every 5 ms: the same", rec_rings->under == 0u && first < FS / 50u && end > FS * 4u - FS / 10u);
            trk_note_off(&trk[0], 60);
            run(0, FS / 2u / CTL, every);
        }
        check("... its ring let go", rings_held() == 0u);
    }
    if (fails) { printf("CARD RING: %d FAILED\n", fails); return 1; }
    printf("CARD RING: all checks ok\n");
    return 0;
}
#endif
