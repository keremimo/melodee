/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* The m-card's microSD card as Melodee's library (MELODEE_SD; the card layer sd.c, its FAT sd_fs.c). Main loop only.
 *
 * Found by asking (no card-detect line): card_poll looks every CARD_POLL_MS for a card while none is mounted (a CMD0,
 * ~0.5 ms of the LCD's bus: sd_answers) and mounts the one that answers; while GLO > CARD is shown it asks the mounted
 * one whether it is still there. The CARD page appears in GLO once a card has answered since power-on (card.seen): a
 * unit without the board never shows it.
 *
 * On the card, everything in one folder:
 *   MELODEE/PROJECTS/ .MPJ   a saved project      } a CARD_HEAD head (magic, kind, the length and CRC of what
 *   MELODEE/SOUNDS/ .MPB     a user sound bank    } follows), then the object exactly as the editor's backup moves it
 *   MELODEE/KITS/ .MKT       a recorded kit       } (editor_backup.c: ed_bk_open / ed_bk_read, ed_bk_begin .. _end):
 *                                                   loading checks it as a restore does
 *   MELODEE/SYNTHS/ .MMOD    a synth module file, as mod_build.py writes it: installed into a slot (module_store.c),
 *                            or played from the card (below)
 *   MELODEE/SAMPLES/ .WAV    PCM WAV: a pad's take from it (Record kit, rec_ui.c)
 * GLO > CARD lists them (card_rows: up to CARD_ROWS, kind by kind), GLO > STORAGE's sheets save to it. */
#ifndef MELODEE_MSC
#define MELODEE_MSC 0                                   /* the card as a USB drive (sd_msc.c) */
#endif
#define CARD_POLL_MS 2000u
#define CARD_ROWS 64u
#define CARD_MAGIC 0x4F444C4Du                         /* "MLDO" */
#define CARD_HEAD 32u
enum { CK_CARD, CK_SYNTH, CK_PROJECT, CK_SOUNDS, CK_KIT, CK_SAMPLE, CK_N };
enum { CARD_NONE, CARD_READY, CARD_NOFS, CARD_BAD, CARD_DRIVE };   /* card.state (CARD_DRIVE: the computer's: msc.c) */
static const char *const CARD_SUB[CK_N] = {"MELODEE", "MELODEE/SYNTHS", "MELODEE/PROJECTS", "MELODEE/SOUNDS",
                                           "MELODEE/KITS", "MELODEE/SAMPLES"};
static const char *const CARD_EXT[CK_N] = {"", "MMOD", "MPJ", "MPB", "MKT", "WAV"};
typedef struct {
    uint8_t kind;                                       /* CK_* */
    char sfn[13];                                       /* its 8.3 name (FatFs opens by it: no long name kept) */
    char name[24];                                      /* its name as shown: the long one, without the extension */
    uint32_t size;
} card_row_t;
static struct {
    uint8_t state, seen, n, more, look;                 /* look: a look asked for (Look again) */
    int8_t err;                                         /* the last start's SD_E_* */
    uint32_t t, gen, free_kb, total_kb;
    card_row_t row[CARD_ROWS];
} card __attribute__((section(".pool")));
static uint8_t card_buf[512] __attribute__((section(".pool"), aligned(4)));   /* a block between the card and the stores */
static FIL card_f __attribute__((section(".pool")));

static int card_ready(void) { return card.state == CARD_READY; }
#if MELODEE_MODULES
static int card_save_mod(uint32_t k);                   /* (below: synths) */
static int card_install_mod(uint32_t r);
static void card_mods_bind(void);
static void card_mods_unbind(void);
static char card_mods[NMOD][13] __attribute__((section(".pool")));   /* slot k's file on the card (8.3 name), "" none */
#else
#define card_mods_bind() ((void)0)
#define card_mods_unbind() ((void)0)
#endif
#ifdef REC_STORE
static void rcd_poll(uint32_t now);                     /* (rec_card.c: card kits' rings and takes) */
static void rcd_lost(void);
static void rck_mounted(void);
static int rck_live(void);
#else
#define rcd_poll(now) ((void)0)
#define rcd_lost() ((void)0)
#define rck_mounted() ((void)0)
#define rck_live() 0
static void lcd_svc(void) {}
#endif
static void card_lost(void)
{
    rcd_lost();
    card_mods_unbind();
    sd_unmount();
    card.state = CARD_NONE;
    card.n = 0;
    card.gen++;
    ui.force = 1;
}
static int card_ext_is(const char *nm, const char *ext)   /* nm ends in "." ext (any case) */
{
    uint32_t n = str_len(nm), e = str_len(ext);
    if (n <= e || nm[n - e - 1u] != '.')
        return 0;
    for (uint32_t i = 0; i < e; i++) {
        char c = nm[n - e + i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        if (c != ext[i])
            return 0;
    }
    return 1;
}
/* the card's lists again: each kind's folder, its files with the kind's extension */
static void card_scan(void)
{
    DIR d;
    FILINFO fi;
    card.n = card.more = 0;
    card.gen++;
    if (!card_ready())
        return;
    for (uint32_t k = CK_SYNTH; k < CK_N; k++) {
        if (f_opendir(&d, CARD_SUB[k]) != FR_OK)
            continue;
        while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
            if (fi.fattrib & (AM_DIR | AM_HID | AM_SYS) || !card_ext_is(fi.fname, CARD_EXT[k]))
                continue;
            if (card.n >= CARD_ROWS) {
                card.more = 1;
                continue;
            }
            card_row_t *r = &card.row[card.n++];
            r->kind = (uint8_t)k;
            r->size = fi.fsize;
            str_cpy(r->sfn, fi.altname[0] ? fi.altname : fi.fname, sizeof r->sfn);
            str_cpy(r->name, fi.fname, sizeof r->name);
            uint32_t n = str_len(fi.fname) - str_len(CARD_EXT[k]) - 1u;   /* (the extension off: card_ext_is) */
            if (n < sizeof r->name)
                r->name[n] = 0;
        }
        f_closedir(&d);
    }
    {
        FATFS *fs;
        DWORD fc;
        if (f_getfree("", &fc, &fs) == FR_OK) {
            card.free_kb = fc * fs->csize / 2u;
            card.total_kb = (fs->n_fatent - 2u) * fs->csize / 2u;
        }
    }
    ui.force = 1;
}
static void card_start(void)
{
    int rc = sd_mount();
    card.seen = 1;
    card.err = (int8_t)rc;
    card.state = !rc ? CARD_READY : rc == SD_E_NOFS ? CARD_NOFS : CARD_BAD;
    card.free_kb = card.total_kb = 0;
    card_scan();
    card_mods_bind();
    if (card.state == CARD_READY)
        rck_mounted();                                  /* (the card kits playing: their heads from this card) */
    if (card.state == CARD_READY)
        ui_message("CARD READY");
    else if (card.state == CARD_NOFS)
        ui_say("CARD NOT FAT32", "FORMAT IT ON A COMPUTER");
}
static int card_on_page(void);                          /* (below: GLO > CARD shown) */
/* the main loop: a card looked for while none is mounted, the mounted one asked after while its page is shown */
#if MELODEE_MSC
static void card_drive_off(void);
#endif
static void card_poll(uint32_t now)
{
#if MELODEE_MSC
    if (card.state == CARD_DRIVE) {                     /* the computer's: its commands, until it ejects the drive */
        if (sdk_poll() == MSC_EJECTED) card_drive_off();
        return;
    }
#endif
    if (card.state == CARD_READY)
        rcd_poll(now);                                  /* (every pass: a card kit's rings topped up) */
    if (!card.look && now - card.t < CARD_POLL_MS)
        return;
    card.t = now;
    if (card.state == CARD_READY || card.state == CARD_NOFS) {
        if ((card.look || card_on_page()) && !sd_card_check())
            card_lost();
        else if (card.look) {
            card_scan();
            card_mods_bind();                           /* (Look again: the card's synths bound afresh) */
        }
        card.look = 0;
        return;
    }
    card.look = 0;
    if (sd_answers())
        card_start();
    else if (card.state != CARD_NONE) {
        card.state = CARD_NONE;
        card.gen++;
    }
}
static void card_look(void) { card.look = 1; card.t = 0; }
#if MELODEE_MSC
/* GLO > CARD's USB drive: the card the computer's, as a card reader's (msc.c, sd_disk.c), the USB functions (MIDI,
 * audio) off the bus meanwhile; the synths it held unbound, nothing of FatFs open. It ends when the computer ejects
 * it or from the sheet (card_drive_off); the card is then mounted and read afresh. Its blocks move through 32 KB of
 * the audio arena (16 KB at least), the host's bytes through 1 KB more (usb_msc.c msc_in) */
#define CARD_DRIVE_BLOCKS 32u
static void card_drive_on(void)
{
    uint8_t *p = 0;
    uint32_t n = CARD_DRIVE_BLOCKS;
    if (card.state == CARD_DRIVE) return;
    UA_MEMORY_GUARD_OFF();                              /* (not the cache's RAM: SPI1's DMA does not reach it) */
    while (n >= 16u && !(p = resource_allocate_impl(RES_CARD_DRIVE, n * 1024u + MSI_N, 0, 1u << RESOURCE_CACHE_BANK))) n /= 2u;
    UA_MEMORY_GUARD_ON();
    if (!p || ((uintptr_t)p & 3u)) { resource_release(RES_CARD_DRIVE); ui_message("NO MEMORY"); return; }
    rcd_lost();
    card_mods_unbind();
    sd_unmount();
    if (sdk_begin(p, p + n * 512u, n)) {
        resource_release(RES_CARD_DRIVE);
        card.state = CARD_NONE;
        card_look();
        ui_message("NO CARD");
        return;
    }
    card.state = CARD_DRIVE;
    card.n = 0;
    card.gen++;
    msc_in = p + n * 1024u;
    msc_begin();
    ui_say("USB DRIVE", "EJECT IT TO END");
    ui.force = 1;
}
static void card_drive_off(void)
{
    if (card.state != CARD_DRIVE) return;
    if (msc_end()) ui_message("NOT ALL WRITTEN");
    resource_release(RES_CARD_DRIVE);
    card.state = CARD_NONE;
    card.gen++;
    card_look();                                        /* (mounted, read, its synths bound again) */
    ui.force = 1;
}
#endif

/* ---- a file's name: the thing's own name, letters, digits, space - _ kept, the rest '_'; "SONG 2" when taken */
static void card_path(char *p, uint32_t kind, const char *name, uint32_t nth)
{
    uint32_t n;
    str_cpy(p, CARD_SUB[kind], 40);
    n = str_len(p);
    p[n++] = '/';
    for (uint32_t i = 0; name[i] && i < 20u; i++) {
        char c = name[i];
        p[n++] = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' ||
                 c == '_' ? c : '_';
    }
    if (nth > 1u) {
        p[n++] = ' ';
        fmt_int(p + n, (int32_t)nth);
        n = str_len(p);
    }
    p[n++] = '.';
    str_cpy(p + n, CARD_EXT[kind], 6);
}
/* a new file for kind named after name (its folders made first): open for writing in card_f, its path in p. 0 ok */
static int card_create(char *p, uint32_t kind, const char *name)
{
    FILINFO fi;
    (void)f_mkdir(CARD_SUB[CK_CARD]);
    (void)f_mkdir(CARD_SUB[kind]);
    for (uint32_t nth = 1; nth < 100u; nth++) {
        card_path(p, kind, name[0] ? name : "Untitled", nth);
        if (f_stat(p, &fi) == FR_NO_FILE)
            return f_open(&card_f, p, FA_WRITE | FA_CREATE_NEW) != FR_OK;
    }
    return 1;
}
static void card_put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }
static uint32_t card_get32(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static const char *card_said;                           /* the last card call's trouble, for its toast */
static int card_fail(const char *why)
{
    card_said = why;
    if (sd_state() != 1) {                              /* (the card gone in the middle: looked for again) */
        card_said = "CARD GONE";
        card_lost();
    }
    return -1;
}

/* ---- the stores' objects (the editor's backup objects: projects 2..5 / 64..91, banks, kits 92..99) */
static const uint8_t CARD_OKIND[CK_N] = {0, 0, 1, 2, 3, 0};   /* (a head's kind: 1 project, 2 sounds, 3 kit) */
/* object id to kind's file named name: 0, or -1 (card_said) */
static int card_save_obj(uint32_t kind, uint32_t id, const char *name)
{
    char p[64];
    uint32_t len = 0, crc = 0xFFFFFFFFu;
    UINT w;
    if (!card_ready())
        return card_fail("NO CARD");
    if (ed_bk_open(id, &len) || !len)
        return card_fail("NOTHING TO SAVE");
    if (card_create(p, kind, name))
        return card_fail("CARD WRITE FAILED");
    memset(card_buf, 0, CARD_HEAD);                     /* (the head last: a cut file has none) */
    if (f_write(&card_f, card_buf, CARD_HEAD, &w) != FR_OK || w != CARD_HEAD)
        goto bad;
    for (uint32_t at = 0, m; at < len; at += m) {
        m = len - at < sizeof card_buf ? len - at : (uint32_t)sizeof card_buf;
        if (ed_bk_read(id, at, card_buf, m))
            goto bad;
        crc = st_crc32_update(crc, card_buf, m);
        if (f_write(&card_f, card_buf, m, &w) != FR_OK || w != m)
            goto bad;
        fm1_wdt_feed();
    }
    memset(card_buf, 0, CARD_HEAD);
    card_put32(card_buf, CARD_MAGIC);
    card_buf[4] = CARD_OKIND[kind];
    card_buf[5] = 1u;                                   /* (its version) */
    card_buf[6] = (uint8_t)id;                          /* (where it came from) */
    card_put32(card_buf + 8, len);
    card_put32(card_buf + 12, ~crc);
    str_cpy((char *)card_buf + 16, name, 16);
    if (f_lseek(&card_f, 0) != FR_OK || f_write(&card_f, card_buf, CARD_HEAD, &w) != FR_OK || w != CARD_HEAD)
        goto bad;
    if (f_close(&card_f) != FR_OK)
        return card_fail("CARD WRITE FAILED");
    card_scan();
    return 0;
bad:
    f_close(&card_f);
    f_unlink(p);
    return card_fail("CARD WRITE FAILED");
}
/* row r's file into object id (the head checked first: its kind; its bytes checked as a restore checks them). 0, -1 */
static int card_load_obj(uint32_t r, uint32_t id)
{
    char p[64];
    UINT got;
    uint32_t len, crc, rc;
    const card_row_t *e = &card.row[r];
    str_cpy(p, CARD_SUB[e->kind], 40);
    str_cpy(p + str_len(p), "/", 2);
    str_cpy(p + str_len(p), e->sfn, 14);
    if (f_open(&card_f, p, FA_READ) != FR_OK)
        return card_fail("CARD READ FAILED");
    if (f_read(&card_f, card_buf, CARD_HEAD, &got) != FR_OK || got != CARD_HEAD || card_get32(card_buf) != CARD_MAGIC ||
        card_buf[4] != CARD_OKIND[e->kind] || card_buf[5] != 1u || (len = card_get32(card_buf + 8)) + CARD_HEAD != e->size) {
        f_close(&card_f);
        return card_fail("NOT A MELODEE FILE");
    }
    crc = card_get32(card_buf + 12);
    if ((rc = ed_bk_begin(id, len, crc)) != 0) {
        f_close(&card_f);
        return card_fail(rc == 4u ? "STORAGE FULL" : rc == 3u ? "BUSY" : "WON'T FIT HERE");
    }
    for (uint32_t at = 0, m; at < len && !rc; at += m) {
        m = len - at < sizeof card_buf ? len - at : (uint32_t)sizeof card_buf;
        if (f_read(&card_f, card_buf, m, &got) != FR_OK || got != m) {
            f_close(&card_f);
            ed_bk_put = 0;
            return card_fail("CARD READ FAILED");
        }
        rc = ed_bk_chunk(card_buf, m);
        fm1_wdt_feed();
    }
    f_close(&card_f);
    if (!rc)
        rc = ed_bk_end();
    ed_bk_put = 0;
    if (rc)
        return card_fail(rc == 4u ? "STORAGE FULL" : rc == 2u ? "DAMAGED FILE" : "NOT LOADED");
    return 0;
}
static uint32_t card_bank_id(uint32_t b)                /* user sound bank b's backup object */
{
    for (uint32_t id = 6; id <= 28u; id++)
        if (ed_bk_preset_bank(id) == b)
            return id;
    return 0;
}
static uint32_t card_proj_id(uint32_t s) { return s < 4u ? s + 2u : s + 60u; }

/* ---- GLO > STORAGE's Save to card: row it (storage_items.c: kind << 8 | index) */
static void card_save_item(uint32_t it)
{
    char tag[6], nm[24];
    uint32_t i = it & 0xFFu;
    int rc = -1;
    if (transport_busy()) { ui_message("STOP FIRST"); return; }
    card_said = 0;
    sti_label(it, tag, nm);
    switch (it >> 8) {
    case STI_PROJECT: rc = card_save_obj(CK_PROJECT, card_proj_id(i), nm); break;
    case STI_SOUNDS: {                                  /* "USER U019" */
        char b[24];
        str_cpy(b, "User ", 24);
        str_cpy(b + 5, tag, 8);
        rc = card_save_obj(CK_SOUNDS, card_bank_id(i), b);
        break;
    }
#ifdef REC_STORE
    case STI_KIT: rc = card_save_obj(CK_KIT, ED_BK_KIT0 + i, nm); break;
#endif
#if MELODEE_MODULES
    case STI_SYNTH: rc = card_save_mod(i); break;
#endif
    default: card_said = "NOT SAVED"; break;
    }
    if (rc) ui_message(card_said ? card_said : "NOT SAVED");
    else ui_say("SAVED TO CARD", nm);
}
static int card_item_savable(uint32_t it)
{
    uint32_t k = it >> 8;
    return card_ready() && (k == STI_PROJECT || k == STI_SOUNDS || k == STI_KIT || k == STI_SYNTH);
}

/* ---- WAV files: Record kit's From card (a file into the Pad: card_wav_open / _pull / _close, 16-bit mono at FS). PCM
 * 8, 16, 24 or 32 bits, or 32-bit float, any rate, any channels (the first two, mixed) */
#if MELODEE_RECORDS
static struct {
    uint32_t left, step, frac;                          /* frames still in the file; Q16 source frames per output sample */
    int32_t s0, s1;                                     /* the two frames the output sample is between */
    uint16_t bi, bn, bpf;                               /* card_buf: the next frame's place, its bytes; a frame's */
    uint8_t bytes, fl, end;                             /* a sample's bytes; float; no frame left */
} cw __attribute__((section(".pool")));
static uint32_t card_wav_n(void)                        /* the card's WAV files */
{
    uint32_t n = 0;
    for (uint32_t r = 0; card_ready() && r < card.n; r++) n += card.row[r].kind == CK_SAMPLE;
    return n;
}
static int card_wav_row(uint32_t i)                     /* the i-th one's row, -1 none */
{
    for (uint32_t r = 0; card_ready() && r < card.n; r++)
        if (card.row[r].kind == CK_SAMPLE && !i--) return (int)r;
    return -1;
}
static void card_wav_name(uint32_t i, char *b, uint32_t cap)
{
    int r = card_wav_row(i);
    str_cpy(b, r < 0 ? "" : card.row[r].name, cap);
}
static int32_t card_wav_smp(const uint8_t *p)
{
    switch (cw.bytes) {
    case 1: return ((int32_t)p[0] - 128) << 8;
    case 2: return (int16_t)(p[0] | p[1] << 8);
    case 3: return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 16;
    default:
        if (cw.fl) {
            float f;
            uint32_t v = card_get32(p);
            memcpy(&f, &v, 4);
            f *= 32767.0f;
            return f > 32767.0f ? 32767 : f < -32768.0f ? -32768 : (int32_t)f;
        }
        return (int32_t)card_get32(p) >> 16;
    }
}
static int card_wav_frame(int32_t *v)                   /* the next frame, mono: 1, 0 none left, -1 the card failed */
{
    if (!cw.left) return 0;
    if ((uint32_t)(cw.bn - cw.bi) < cw.bpf) {           /* (the rest to the front, the block filled behind it) */
        uint32_t k = cw.bn - cw.bi;
        UINT got;
        for (uint32_t i = 0; i < k; i++) card_buf[i] = card_buf[cw.bi + i];
        if (f_read(&card_f, card_buf + k, sizeof card_buf - k, &got) != FR_OK) return -1;
        cw.bi = 0;
        cw.bn = (uint16_t)(k + got);
        if (cw.bn < cw.bpf) { cw.left = 0; return 0; }
    }
    const uint8_t *p = card_buf + cw.bi;
    int32_t a = card_wav_smp(p), b = cw.bpf > cw.bytes ? card_wav_smp(p + cw.bytes) : a;
    cw.bi = (uint16_t)(cw.bi + cw.bpf);
    cw.left--;
    *v = (a + b) >> 1;
    return 1;
}
static void card_wav_close(void) { if (cw.bpf) (void)f_close(&card_f); cw.bpf = 0; }
/* the i-th WAV file opened, its data next: 0, or -1 (card_said) */
static int card_wav_open(uint32_t i)
{
    char p[64];
    uint8_t h[40];
    UINT got;
    uint32_t rate = 0, ch = 0, bits = 0, fmt = 0, len;
    int r = card_wav_row(i);
    cw.bpf = 0;
    if (r < 0) return card_fail("NO WAV");
    str_cpy(p, CARD_SUB[CK_SAMPLE], 40);                /* (the folder, the file's own 8.3 name) */
    str_cpy(p + str_len(p), "/", 2);
    str_cpy(p + str_len(p), card.row[r].sfn, 14);
    if (f_open(&card_f, p, FA_READ) != FR_OK) return card_fail("NOT READ");
    if (f_read(&card_f, h, 12, &got) != FR_OK || got != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        goto bad;
    for (;;) {
        if (f_read(&card_f, h, 8, &got) != FR_OK || got != 8) goto bad;
        len = card_get32(h + 4);
        if (!memcmp(h, "fmt ", 4)) {
            uint32_t m = len < sizeof h ? len : (uint32_t)sizeof h;
            if (len < 16u || f_read(&card_f, h, m, &got) != FR_OK || got != m) goto bad;
            fmt = h[0] | h[1] << 8;
            if (fmt == 0xFFFEu && m >= 26u) fmt = h[24] | h[25] << 8;   /* (WAVE_FORMAT_EXTENSIBLE: its sub-format) */
            ch = h[2] | h[3] << 8;
            rate = card_get32(h + 4);
            bits = h[14] | h[15] << 8;
            if (f_lseek(&card_f, f_tell(&card_f) + ((len + 1u) & ~1u) - m) != FR_OK) goto bad;
        } else if (!memcmp(h, "data", 4)) {
            break;
        } else if (f_lseek(&card_f, f_tell(&card_f) + ((len + 1u) & ~1u)) != FR_OK) {
            goto bad;
        }
    }
    if (!(fmt == 1u && (bits == 8u || bits == 16u || bits == 24u || bits == 32u)) && !(fmt == 3u && bits == 32u))
        { card_said = "NOT PCM"; goto out; }
    if (!ch || ch > 8u || rate < 4000u || rate > 192000u) goto bad;
    cw.bytes = (uint8_t)(bits / 8u);
    cw.fl = fmt == 3u;
    cw.bpf = (uint16_t)(ch * cw.bytes);
    cw.left = len / cw.bpf;
    cw.bi = cw.bn = 0;
    cw.step = (rate / FS << 16) + ((rate % FS) << 16) / FS;   /* (no 64-bit division here) */
    cw.end = 0;
    if (card_wav_frame(&cw.s1) != 1) { card_said = "EMPTY WAV"; goto out; }
    cw.s0 = cw.s1;
    cw.frac = 65536u;
    return 0;
bad:
    card_said = "NOT A WAV";
out:
    (void)f_close(&card_f);
    cw.bpf = 0;
    return card_fail(card_said);
}
/* up to max samples at FS: how many (0: the file's end), -1 the card failed */
static int32_t card_wav_pull(int16_t *out, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && !cw.end) {
        while (cw.frac >= 65536u) {
            int r;
            cw.s0 = cw.s1;
            if ((r = card_wav_frame(&cw.s1)) < 0) return card_fail("CARD GONE");
            if (!r) { cw.end = 1; break; }
            cw.frac -= 65536u;
        }
        if (cw.end) break;
        out[n++] = (int16_t)(cw.s0 + (((cw.s1 - cw.s0) * (int32_t)(cw.frac >> 1)) >> 15));
        cw.frac += cw.step;
    }
    return (int32_t)n;
}
#endif

/* ---- GLO > CARD's Load: row r into the stores (a project into the first empty slot, then opened; sounds into their
 * own bank when it is empty, else the first empty one; a kit into the first empty kit; a synth installed) */
static void card_load_row(uint32_t r)
{
    if (r >= card.n) return;
    if (transport_busy()) { ui_message("STOP FIRST"); return; }
    const card_row_t *e = &card.row[r];
    card_said = 0;
    int rc = -1;
    uint32_t i;
    switch (e->kind) {
    case CK_PROJECT:
        for (i = 0; i < PROJ_SLOTS && (project_used(i) || project_old(i)); i++) {}
        if (i == PROJ_SLOTS) { ui_message("NO EMPTY PROJECT SLOT"); return; }
        if (!(rc = card_load_obj(r, card_proj_id(i)))) {
            project_load(i);
            song.g[G_SLOT] = (int16_t)(i + 1u);
        }
        break;
    case CK_SOUNDS:
        for (i = 0; i < UP_BANKS && st_exists(up_obj(i)); i++) {}
        if (i == UP_BANKS) { ui_message("NO EMPTY SOUND BANK"); return; }
        rc = card_load_obj(r, card_bank_id(i));
        break;
#ifdef REC_STORE
    case CK_KIT:
        for (i = 0; i < ST_NREC && rec_used(i); i++) {}
        if (i == ST_NREC) { ui_message("8 KITS IN USE"); return; }
        rc = card_load_obj(r, ED_BK_KIT0 + i);
        break;
#endif
#if MELODEE_MODULES
    case CK_SYNTH:
        rc = card_install_mod(r);
        break;
#endif
    default:
        ui_message("LOAD IT IN RECORD KIT");
        return;
    }
    if (rc) ui_message(card_said ? card_said : "NOT LOADED");
    else ui_say("LOADED", e->name);
    ui.force = 1;
}
static void card_delete_row(uint32_t ur)                /* (GLO > CARD's row: the file card.row[ur - 1]) */
{
    char p[64];
    uint32_t r = ur - 1u;
    if (!ur || r >= card.n || !card_ready()) return;
#if MELODEE_MODULES
    for (uint32_t k = 0; k < NMOD; k++)                 /* (a synth played from it: let go of first) */
        if (card_mod_on(k) && !memcmp(card_mods[k], card.row[r].sfn, sizeof card_mods[k]))
            (void)mod_delete(k);
#endif
    str_cpy(p, CARD_SUB[card.row[r].kind], 40);
    str_cpy(p + str_len(p), "/", 2);
    str_cpy(p + str_len(p), card.row[r].sfn, 14);
    if (f_unlink(p) != FR_OK) { card_fail("NOT DELETED"); ui_message(card_said); }
    card_scan();
}

/* ---- synths: installed from the card, saved to it, played from it ----
 * A .MMOD on the card that no slot holds already (by its ID) is bound to an empty slot (card_mods[k]): the slot reads
 * it through card_mod_read (module_store.c mod_rd, mod_open), so it is catalogued, listed, loaded into SRAM when a
 * track wants it and let go when none does, as a flash one is; its ID and signature are checked when it is bound (as an
 * upload's when it is committed). The card's file stays the only copy: with the card gone the slot is let go (its
 * tracks keep its ID and play again once it is back). One file is kept open for the reads (the last slot read) */
#if MELODEE_MODULES
static FIL card_mf __attribute__((section(".pool")));
static uint8_t card_mf_slot = 0xFFu;
static uint32_t card_mod_size[NMOD];
static int card_mod_on(uint32_t k) { return k < NMOD && card_mods[k][0]; }
static uint32_t card_mod_len(uint32_t k) { return card_mod_on(k) ? card_mod_size[k] : 0u; }
static void card_mod_drop(uint32_t k)
{
    if (card_mf_slot == k) {
        f_close(&card_mf);
        card_mf_slot = 0xFFu;
    }
    if (k < NMOD)
        card_mods[k][0] = 0;
}
static int card_mod_read(uint32_t k, uint32_t off, void *dst, uint32_t n)
{
    UINT got;
    if (!card_mod_on(k) || !card_ready() || off > card_mod_size[k] || n > card_mod_size[k] - off)
        return 1;
    if (card_mf_slot != k) {
        char p[40];
        if (card_mf_slot != 0xFFu)
            f_close(&card_mf);
        card_mf_slot = 0xFFu;
        str_cpy(p, CARD_SUB[CK_SYNTH], 24);
        str_cpy(p + str_len(p), "/", 2);
        str_cpy(p + str_len(p), card_mods[k], 14);
        if (f_open(&card_mf, p, FA_READ) != FR_OK)
            return 1;
        card_mf_slot = (uint8_t)k;
    }
    fm1_wdt_feed();
    return f_lseek(&card_mf, off) != FR_OK || f_read(&card_mf, dst, n, &got) != FR_OK || got != n;
}
/* every slot bound to the card let go (the card gone, or read again) */
static void card_mods_unbind(void)
{
    for (uint32_t k = 0; k < NMOD; k++)
        if (card_mod_on(k))
            (void)mod_delete(k);                        /* (a card's file: unbound, nothing deleted) */
}
/* the card's synths that no slot holds bound to the empty slots, each checked (its whole CRC, its ID, its signature) */
static int card_rd_at(void *dst, uint32_t k, uint32_t off, uint32_t n) { return card_mod_read(k, off, dst, n); }
static void card_mods_bind(void)
{
    mod_file3_t f;
    card_mods_unbind();
    card_rd = card_rd_at;                           /* (mod_rd's way here: module_store.c) */
    if (!card_ready())
        return;
    for (uint32_t r = 0; r < card.n; r++) {
        const card_row_t *e = &card.row[r];
        uint32_t k, j;
        if (e->kind != CK_SYNTH)
            continue;
        for (k = 0; k < NMOD && (mods[k].len || card_mod_on(k) || st_exists(mod_obj(k, 0)) || mod_blamed == k + 1u); k++) {}
        if (k == NMOD)
            return;                                     /* (no slot left: the rest stay on the card) */
        str_cpy(card_mods[k], e->sfn, sizeof card_mods[k]);
        card_mod_size[k] = e->size;
        if (card_mod_read(k, 0, &f, sizeof f) || !mod_head_ok(&f, e->size) || !mod_head_mine(&f)) {
            card_mod_drop(k);
            continue;
        }
        for (j = 0; j < NMOD; j++)                      /* (installed already: the flash's plays) */
            if (j != k && mods[j].len && mods[j].state != MS_BAD && (uint32_t)mods[j].uid == f.uid)
                break;
        int sig = 0;
        mods[k].len = e->size;
        if (j < NMOD || !mod_open(k) || !mod_crc_ok(k) || (sig = mod_sig_check(k)) <= 0) {
            memset(&mods[k], 0, sizeof mods[k]);
            card_mod_drop(k);
            continue;
        }
        if (mod_catalog(k) != MS_STORED && mods[k].state != MS_SKIPPED) {
            (void)mod_delete(k);
            continue;
        }
        mods[k].sig = (uint8_t)sig;
    }
}
/* slot k's file to the card's SYNTHS folder: 0, -1 */
static int card_save_mod(uint32_t k)
{
    char p[64];
    UINT w;
    uint32_t len;
    if (!card_ready())
        return card_fail("NO CARD");
    if (k >= NMOD || card_mod_on(k) || !(len = mod_open(k)))
        return card_fail(card_mod_on(k) ? "ON THE CARD ALREADY" : "NOTHING TO SAVE");
    if (card_create(p, CK_SYNTH, mods[k].name))
        return card_fail("CARD WRITE FAILED");
    for (uint32_t at = 0, m; at < len; at += m) {
        m = len - at < sizeof card_buf ? len - at : (uint32_t)sizeof card_buf;
        if (mod_rd(k, at, card_buf, m) || f_write(&card_f, card_buf, m, &w) != FR_OK || w != m) {
            f_close(&card_f);
            f_unlink(p);
            return card_fail("CARD WRITE FAILED");
        }
        fm1_wdt_feed();
    }
    if (f_close(&card_f) != FR_OK)
        return card_fail("CARD WRITE FAILED");
    card_scan();
    return 0;
}
/* row r's synth into the flash: the slot playing it from the card, else an empty one. 0, -1 */
static int card_install_mod(uint32_t r)
{
    char p[64];
    UINT got;
    const card_row_t *e = &card.row[r];
    uint32_t k, len = e->size;
    int rc;
    for (k = 0; k < NMOD && !(card_mod_on(k) && !memcmp(card_mods[k], e->sfn, sizeof card_mods[k])); k++) {}
    if (k == NMOD)
        for (k = 0; k < NMOD && (mods[k].len || st_exists(mod_obj(k, 0))); k++) {}
    if (k == NMOD)
        return card_fail("16 SYNTHS INSTALLED");
    if (!card_mod_on(k) && mods[k].len)
        return card_fail("INSTALLED ALREADY");
    str_cpy(p, CARD_SUB[CK_SYNTH], 40);
    str_cpy(p + str_len(p), "/", 2);
    str_cpy(p + str_len(p), e->sfn, 14);
    if (f_open(&card_f, p, FA_READ) != FR_OK)           /* (card_mf too: mod_put_begin lets the slot's go) */
        return card_fail("CARD READ FAILED");
    if ((rc = mod_put_begin(k, len)) != 0) {
        f_close(&card_f);
        return card_fail(rc == -5 ? "STORAGE FULL" : "NOT INSTALLED");
    }
    for (uint32_t at = 0, m; at < len; at += m) {
        m = len - at < sizeof card_buf ? len - at : (uint32_t)sizeof card_buf;
        if (f_read(&card_f, card_buf, m, &got) != FR_OK || got != m) {
            f_close(&card_f);
            (void)mod_delete(k);
            return card_fail("CARD READ FAILED");
        }
        if ((rc = mod_put_write(k, at, card_buf, m)) != 0) {
            f_close(&card_f);
            (void)mod_delete(k);
            return card_fail(rc == -5 ? "STORAGE FULL" : "NOT INSTALLED");
        }
        fm1_wdt_feed();
    }
    f_close(&card_f);
    rc = mod_put_commit(k);
    if (rc < 0)
        return card_fail(rc == -2 ? "NOT FOR THIS MELODEE" : rc == -3 ? "INSTALLED ALREADY" : rc == -4 ? "NOT ITS OWN" : "NOT INSTALLED");
    return 0;
}
#endif

/* ---- GLO > CARD (ui_slots.c SK_CARD): row 0 the card, then its files (card.row[r - 1]) */
static uint8_t card_seen(void) { return card.seen; }
static int card_on_page(void) { return !ui.home && !ui.menu && !ui.layer && cur_page()->graph == GR_CARD; }
static uint32_t card_rows(void) { return 1u + card.n; }
static void card_gb(char *b, uint32_t kb)               /* "29.7 GB", "512 MB", "40 KB" */
{
    if (kb >= 1024u * 1024u) { fmt_fix(b, (int32_t)(kb / (1024u * 1024u / 10u)), 1); str_cpy(b + str_len(b), " GB", 4); }
    else if (kb >= 1024u) { fmt_int(b, (int32_t)(kb / 1024u)); str_cpy(b + str_len(b), " MB", 4); }
    else { fmt_int(b, (int32_t)kb); str_cpy(b + str_len(b), " KB", 4); }
}
static void card_row_label(uint32_t r, char *tag, char *nm)
{
    static const char *const TAG[CK_N] = {"CARD", "SYN", "PRJ", "SND", "KIT", "WAV"};
    if (!r) {
        str_cpy(tag, "CARD", 6);
        if (card.state == CARD_READY) { card_gb(nm, card.free_kb); str_cpy(nm + str_len(nm), " free", 6); }
        else str_cpy(nm, card.state == CARD_DRIVE ? "USB drive" : card.state == CARD_NOFS ? "Not FAT32" :
                         card.state == CARD_BAD ? "Card trouble" : "No card", 24);
        return;
    }
    const card_row_t *e = &card.row[r - 1u];
    str_cpy(tag, TAG[e->kind], 6);
    str_cpy(nm, e->name, 24);
}
static void card_row_name(uint32_t r, char *b) { char t[6]; card_row_label(r, t, b); }
static void card_row_line(uint32_t r, char *b)
{
    if (!r) {
        if (card.state == CARD_READY) {                 /* "Of 29.7 GB, 12 files" */
            str_cpy(b, "Of ", 24);
            card_gb(b + 3, card.total_kb);
            if (card.more) str_cpy(b + str_len(b), ", 64 shown", 12);
        } else if (card.state == CARD_DRIVE) str_cpy(b, "The computer has it", 24);
        else if (card.state == CARD_NOFS) str_cpy(b, "Format it on a computer", 24);
        else if (card.state == CARD_BAD) str_cpy(b, "Take it out, put it back", 24);
        else str_cpy(b, "Put a card in", 24);
        return;
    }
    const card_row_t *e = &card.row[r - 1u];
    switch (e->kind) {
#if MELODEE_MODULES
    case CK_SYNTH: {                                    /* "Plays from card", "Installed" */
        uint32_t k;
        for (k = 0; k < NMOD && !(card_mod_on(k) && !memcmp(card_mods[k], e->sfn, sizeof card_mods[k])); k++) {}
        str_cpy(b, k < NMOD ? "Plays from card" : "Synth file", 24);
        return;
    }
#endif
    case CK_PROJECT: str_cpy(b, "Project", 24); return;
    case CK_SOUNDS: str_cpy(b, "User sounds", 24); return;
    case CK_KIT: str_cpy(b, "Recorded kit", 24); return;
    default: str_cpy(b, "Sample: Record kit", 24); return;
    }
}
static void card_row_right(uint32_t r, char *b) { sl_kb(b, card.row[r - 1u].size); }
static uint16_t card_row_c(uint32_t r)
{
    static const uint8_t TC[CK_N] = {0, 2, 0, 3, 1, 1};   /* (STORAGE's kinds' colours: synths, projects, sounds, kits) */
    return T_TRK(TC[card.row[r - 1u].kind]);
}
static void cd_look(void) { card_look(); ui_message("LOOKING"); }
static void cd_load(void) { card_load_row(slot_cur(SK_CARD) - 1u); }
static void cd_del(void) { confirm_open(CF_DEL_CARD, slot_cur(SK_CARD)); }
#if MELODEE_MSC
static void cd_drive(void) { if (card.state == CARD_DRIVE) card_drive_off(); else card_drive_on(); }
static void cd_drive_v(char *b) { str_cpy(b, card.state == CARD_DRIVE ? "On" : "Off", 4); }
static const sheet_row_t SHEET_CARD0[] = {{"Look again", 0, 0, cd_look, 0}, {"USB drive", cd_drive_v, 0, cd_drive, 0}};
#else
static const sheet_row_t SHEET_CARD0[] = {{"Look again", 0, 0, cd_look, 0}};
#endif
static const sheet_row_t SHEET_CARD_FILE[] = {{"Load", 0, 0, cd_load, 0}, {"Delete from card", 0, 0, cd_del, CF_DEL_CARD}};
static const sheet_row_t SHEET_CARD_SYN[] = {{"Install", 0, 0, cd_load, 0}, {"Delete from card", 0, 0, cd_del, CF_DEL_CARD}};
static const sheet_row_t SHEET_CARD_WAV[] = {{"Delete from card", 0, 0, cd_del, CF_DEL_CARD}};
static void card_enter(uint32_t r)
{
    char tag[6], nm[24], t[24];
    card_row_label(r, tag, nm);
    str_cpy(t, tag, sizeof t);
    str_cpy(t + str_len(t), " \xB7 ", 4);
    str_cpy(t + str_len(t), nm, sizeof t - str_len(t));
    card_row_line(r, nm);
    if (!r) { sheet_open(t, nm, SHEET_CARD0, NELEM(SHEET_CARD0)); return; }
    if (card.state != CARD_READY) return;
    switch (card.row[r - 1u].kind) {
    case CK_SYNTH: sheet_open(t, nm, SHEET_CARD_SYN, NELEM(SHEET_CARD_SYN)); return;
    case CK_SAMPLE: sheet_open(t, nm, SHEET_CARD_WAV, NELEM(SHEET_CARD_WAV)); return;
    default: sheet_open(t, nm, SHEET_CARD_FILE, NELEM(SHEET_CARD_FILE)); return;
    }
}
