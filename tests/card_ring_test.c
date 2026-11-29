/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Card records (mod_abi3.h host 7; firmware/src/rec_card.c, rec_store.c rec_card; SAMPLER's drum_real.c rings,
 * kit_take_core.c card takes) on a simulated NOR flash and a simulated FAT card (the few FatFs calls rec_card.c makes,
 * over RAM files): a take with the card in is written to the card as it is encoded (nothing waits for its end in RAM
 * past the head), its head kept as the pad's flash record, the file named after that record's CRC and holding the
 * whole record (the head's bytes the same); card takes keep 48 dB and 44.1 kHz (a kick too); one as short as a head is
 * a whole flash record. Played through the rings with the main loop topping them up between frames, a card hit is bit
 * for bit the same record played whole from the flash; every ring is let go when its hit ends. A main loop that falls
 * behind, the card taken out mid-hit, or no ring free: the hit fades (no step), each counts an underrun, and a claim
 * nobody reads is taken back. A new take over a card pad, Clear pad: the old file goes. A card that fails mid-take
 * keeps nothing; no card: the take is a flash take as before. */
static unsigned char nor[0x100000];
#define REC_BASE ((const uint8_t *)nor)
#define MELODEE_CARD_RINGS 1                     /* (the host build's SAMPLER reads rec_rings) */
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

/* ---- a card: FatFs's calls rec_card.c makes, over RAM files ---- */
typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef uint32_t FSIZE_t;
typedef enum { FR_OK, FR_DISK_ERR, FR_NO_FILE, FR_EXIST } FRESULT;
#define FA_READ 1u
#define FA_WRITE 2u
#define FA_CREATE_ALWAYS 8u
#define NFILE 24
static struct { char name[40]; uint8_t *d; uint32_t size, cap; uint8_t used; } fs[NFILE];
typedef struct { int k; uint32_t pos; uint8_t open; } FIL;
typedef struct { uint32_t fsize; } FILINFO;
static int fs_fail_writes = -1;                  /* writes that succeed before the card fails (-1 never) */
static uint32_t fs_reads, fs_read_bytes;
static int fs_find(const char *p)
{
    for (int k = 0; k < NFILE; k++) if (fs[k].used && !strcmp(fs[k].name, p)) return k;
    return -1;
}
static FRESULT f_mkdir(const char *p) { (void)p; return FR_OK; }
static FRESULT f_open(FIL *f, const char *p, BYTE mode)
{
    int k = fs_find(p);
    if (mode & FA_CREATE_ALWAYS) {
        if (k < 0) for (k = 0; k < NFILE && fs[k].used; k++) {}
        if (k == NFILE) return FR_DISK_ERR;
        fs[k].used = 1; fs[k].size = 0;
        snprintf(fs[k].name, sizeof fs[k].name, "%s", p);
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
static FRESULT f_read(FIL *f, void *dst, UINT n, UINT *got)
{
    uint32_t left = fs[f->k].size - f->pos;
    if (!f->open) return FR_DISK_ERR;
    *got = n < left ? n : left;
    memcpy(dst, fs[f->k].d + f->pos, *got);
    f->pos += *got; fs_reads++; fs_read_bytes += *got;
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
static FRESULT f_close(FIL *f) { f->open = 0; return FR_OK; }
static FRESULT f_unlink(const char *p) { int k = fs_find(p); if (k < 0) return FR_NO_FILE; fs[k].used = 0; return FR_OK; }
static FRESULT f_stat(const char *p, FILINFO *fi) { int k = fs_find(p); if (k < 0) return FR_NO_FILE; fi->fsize = fs[k].size; return FR_OK; }
static FRESULT f_rename(const char *a, const char *b)
{
    int k = fs_find(a);
    if (k < 0) return FR_NO_FILE;
    if (fs_find(b) >= 0) return FR_EXIST;
    snprintf(fs[k].name, sizeof fs[k].name, "%s", b);
    return FR_OK;
}
#define f_size(f) (fs[(f)->k].size)
static uint32_t fs_files(void) { uint32_t n = 0; for (int k = 0; k < NFILE; k++) n += fs[k].used; return n; }
/* card.c's, as rec_card.c reads them */
enum { CK_CARD };
static const char *const CARD_SUB[1] = {"MELODEE"};
static struct { uint32_t free_kb; } card = {32u * 1024u * 1024u};
static int card_in = 1;
static int card_ready(void) { return card_in; }
#define RES_CARD_RING RES_PUNCH                  /* (the host build's arena has no card: a handle no other part uses here) */
#ifndef UA_MEMORY_GUARD_OFF
#define UA_MEMORY_GUARD_OFF() ((void)0)
#define UA_MEMORY_GUARD_ON() ((void)0)
#endif
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
#include "../firmware/src/rec_card.c"

static int fails;
static void check(const char *s, int ok) { printf("CARD RING: %-86s %s\n", s, ok ? "ok" : "FAIL"); fails += !ok; }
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
static const drk_pad_t *pad_head(uint32_t s)
{
    return rec_tab[s].n ? (const drk_pad_t *)(const void *)DRK_SEC(rec_list[rec_tab[s].at]) : 0;
}
static int card_file(uint32_t s)                 /* pad record s's card file, -1 none */
{
    char p[32];
    uint32_t key = rec_card_key(s);
    if (!key) return -1;
    rcd_name(p, key);
    return fs_find(p);
}
/* a file's whole record decoded as the player's channel decodes contiguous slices */
static uint32_t decode_bytes(const uint8_t *b, int16_t *out)
{
    static uint8_t flat[0x40000];
    const drk_pad_t *H = (const drk_pad_t *)(const void *)b;
    drk_ch_t c;
    (void)flat;
    memset(&c, 0, sizeof c);
    for (uint32_t k = 0; k < 4u; k++) c.h[k] = 0;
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
static void kit_on(uint32_t u)
{
    host_tracks_init();
    for (uint32_t p = 0; p < NPART; p++) memset(trk[p].v, 0, NVOICE * sizeof *trk[p].v);
    eng_state_reset();
    host_preset(&trk[0], ENGI_SAMPLER, 0);
    trk[0].p[P_E0] = (int16_t)(DK_USER0 + u);
}
static uint32_t now_ms;
/* nb blocks of the track into buf (0: none); the main loop's pass every `every` blocks (0: never), fm1_ms counting */
static void run(int32_t *buf, uint32_t nb, uint32_t every)
{
    int32_t o[CTL];
    for (uint32_t i = 0; i < nb; i++) {
        track_render(&trk[0], o, CTL);
        if (buf) memcpy(buf + i * CTL, o, sizeof o);
        static uint64_t smp;
        smp += CTL;
        now_ms = (uint32_t)(smp * 1000u / FS);
        if (every && (i % every) == every - 1u) rcd_poll(now_ms);
    }
}
static uint32_t rings_held(void)
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < MOD3_RING_N; k++) n += rec_rings->r[k].req != 0;
    return n;
}
static int32_t max_step(const int32_t *y, uint32_t a, uint32_t b)
{
    int32_t m = 0;
    for (uint32_t i = a + 1u; i < b; i++) { int32_t d = abs(y[i] - y[i - 1u]); if (d > m) m = d; }
    return m;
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

int main(void)
{
    static uint8_t stage[FS * 4u];
    static int32_t ref[FS * 8u], got[FS * 8u];
    const uint32_t S = 0u * MOD3_RPAD + 0u;      /* KIT 1's kick: a card take */
    const uint32_t NB = FS * 7u / CTL;           /* blocks rendered: past the 6 s take's end */
    int room;
    memset(nor, 0xFF, sizeof nor);
    rec_scan();
    rec_take_stage(stage, sizeof stage);
    rcd_poll(0);                                 /* (the card's hooks, as the main loop sets them) */
    check("host 7: the card's rings in the host table, SAMPLER takes them", MOD_HOST3.rings == rec_rings &&
          MOD_HOST3.take_card == mod_h7_take_card && MOD3_HOST_SIZE(7u) == sizeof(mod_host_v3) &&
          MOD3_HOST_SIZE(6u) == __builtin_offsetof(mod_host_v3, rings) && MOD3_CARD_HEAD == 8112u);

    {   /* a card take: written as it comes, its head in the flash, the whole record on the card */
        uint32_t n = steady(src, FS * 6u, 0.8f), files = fs_files();
        uint32_t r = take(0, 0, src, n, &room);
        const drk_pad_t *H = pad_head(S);
        int f = card_file(S);
        st_hdr_t h;
        int copy = st_current(rec_pad_obj(S), &h);
        printf("CARD RING:   a 6 s kick: room %d B, flash head %u B in %u sectors, card file %u B\n", room,
               copy >= 0 ? h.len : 0u, rec_tab[S].n, f >= 0 ? fs[f].size : 0u);
        check("kept; its room the card's, not the stage's or the flash's", r == MOD3_TK_KEPT && room > (int)sizeof stage &&
              room > (int)(ST_LN * 4096u));
        check("its flash record is the head: two sectors, MOD3_CARD_HEAD bytes, marked DRK_F_CARD",
              H && rec_tab[S].n == 2u && copy >= 0 && h.len == MOD3_CARD_HEAD && (H->flags & DRK_F_CARD) && H->n > FS * 5u);
        check("a kick at 44.1 kHz on the card (a flash take's is 22.05)", H && H->inc == 32768u);
        check("the card file: MELODEE/PADS/<head CRC>.MPD, the whole record, no TAKE.TMP left", f >= 0 &&
              fs[f].size > MOD3_CARD_HEAD * 4u && fs_find(RCD_TMP) < 0 && fs_files() == files + 1u &&
              !strncmp(fs[f].name, "MELODEE/PADS/", 13));
        uint8_t head[MOD3_CARD_HEAD];
        check("... its first MOD3_CARD_HEAD bytes are the flash head's", f >= 0 && copy >= 0 &&
              !st_read_range(rec_pad_obj(S), (uint32_t)copy, 0, head, MOD3_CARD_HEAD) && !memcmp(head, fs[f].d, MOD3_CARD_HEAD));
        if (f >= 0) memcpy(file_copy, fs[f].d, fs[f].size);
        uint32_t m = f >= 0 ? decode_bytes(fs[f].d, dec) : 0;
        double q = m ? snr_db(src, dec, m) : 0;
        double bits = f >= 0 ? (fs[f].size - DRK_PAD_BYTES) * 8.0 / m : 0.0;
        /* the same sound as a flash take (no card): 30 dB, at the flash's rate */
        card_in = 0;
        uint32_t r2 = take(0, 1, src, n, &room);
        uint32_t m2 = r2 == MOD3_TK_KEPT ? decode_bytes(stage, dec + LONG / 2u) : 0;   /* (the stage keeps its bytes) */
        double q2 = m2 ? snr_db(src, dec + LONG / 2u, m2 < LONG / 2u ? m2 : LONG / 2u) : 0;
        card_in = 1;
        rec_delete_pad(1u);
        printf("CARD RING:   the card take decodes at %.1f dB SNR, %.2f bits a sample (the same as a flash take: %.1f dB)\n",
               q, bits, q2);
        check("the card take keeps more than a flash take (48 dB asked, the codec's deepest slices at most)",
              m >= n - 512u && (q > 42.0 || bits > 4.5) && q > q2 + 4.0);
    }

    {   /* played: the head from the flash, the tail through a ring the main loop tops up */
        const uint32_t R = 1u * MOD3_RPAD + 0u;  /* KIT 2's kick: the same record whole in the flash */
        int f = card_file(S), rc;
        uint32_t len = f >= 0 ? fs[f].size : 0u;
        ((drk_pad_t *)(void *)file_copy)->flags = 0;
        rc = rec_h_begin(R, len);
        if (!rc) rc = rec_h_write(file_copy, len);
        if (!rc) rc = rec_h_commit(R);
        check("(the same record, unmarked, whole in KIT 2's flash)", !rc && rec_tab[R].n > 2u);
        kit_on(1);
        trk_note_on(&trk[0], 60, 110);
        run(ref, NB, 0);
        kit_on(0);
        rec_rings->under = 0;
        uint32_t reads0 = fs_reads;
        trk_note_on(&trk[0], 60, 110);
        check("the hit claims a ring at once", rings_held() == 1u);
        run(got, NB, FS / 10u / CTL);            /* (the main loop: a pass every ~100 ms, an LCD frame's) */
        printf("CARD RING:   %u card reads, %u KB streamed, %u opens, under %u\n", fs_reads - reads0, rcd.kb / 1024u,
               rcd.opens, rec_rings->under);
        check("a card hit, the main loop passing every 100 ms: bit for bit the record played whole from the flash",
              !memcmp(ref, got, sizeof ref) && last_loud(ref, FS * 7u, 1000) > FS * 5u);
        check("... no underrun; its ring let go when it ended", rec_rings->under == 0u && rings_held() == 0u);
        rec_delete_pad(R);
    }

    {   /* behind: the main loop stops after its first pass, the card taken out, no ring free */
        static int32_t y[FS * 8u];
        kit_on(0);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, FS / 10u / CTL, 1u);              /* (a pass a block for 100 ms: the ring full, then no more) */
        run(y + FS / 10u / CTL * CTL, NB - FS / 10u / CTL, 0);
        uint32_t end = last_loud(y, FS * 7u, 64);
        printf("CARD RING:   the main loop gone after 100 ms: sound to %.3f s, under %u, fades %d, held %u\n", end / (double)FS,
               rec_rings->under, fades(y, ref, end), rings_held());
        check("a main loop that falls behind: the hit fades out early, no step, an underrun counted",
              rec_rings->under >= 1u && end < FS * 2u && end > FS / 4u && fades(y, ref, end) && rings_held() == 0u);
        kit_on(0);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, FS / 2u / CTL, 4u);
        rcd_lost();                              /* (the card taken out) */
        card_in = 0;
        run(y + FS / 2u / CTL * CTL, NB - FS / 2u / CTL, 4u);
        end = last_loud(y, FS * 7u, 64);
        check("the card taken out mid-hit: it fades, no step, an underrun counted", rec_rings->under >= 1u &&
              end < FS * 2u && fades(y, ref, end) && rings_held() == 0u);
        card_in = 1;
        for (uint32_t k = 0; k < MOD3_RING_N; k++) rec_rings->r[k].req = 0x100u | (S + 1u);   /* (eight claims nobody reads) */
        rcd_poll(now_ms);
        kit_on(0);
        rec_rings->under = 0;
        trk_note_on(&trk[0], 60, 110);
        run(y, NB, 0);
        end = last_loud(y, FS * 7u, 64);
        printf("CARD RING:   no ring free: sound to %.3f s, under %u, fades %d\n", end / (double)FS, rec_rings->under, fades(y, ref, end));
        check("no ring free: the head alone, then a fade, an underrun counted", rec_rings->under >= 1u && end < FS / 2u &&
              end > FS / 4u && fades(y, ref, end));
        rcd_poll(now_ms);
        rcd_poll(now_ms + MOD3_RING_IDLE_MS + 1u);
        check("claims nobody reads are taken back after MOD3_RING_IDLE_MS", rings_held() == 0u && rcd.reclaims >= MOD3_RING_N);
    }

    {   /* a new take over a card pad, Clear pad, a short take, a failing card, no card */
        int f0 = card_file(S);
        char old[40];
        snprintf(old, sizeof old, "%s", f0 >= 0 ? fs[f0].name : "");
        uint32_t n = steady(src, FS * 3u, 0.7f);
        uint32_t r = take(0, 0, src, n, &room);
        int f1 = card_file(S);
        check("a new take over a card pad: a new file, the old one gone", r == MOD3_TK_KEPT && f1 >= 0 && fs_find(old) < 0 &&
              fs_find(RCD_TMP) < 0);
        snprintf(old, sizeof old, "%s", f1 >= 0 ? fs[f1].name : "");
        check("Clear pad: the record and its card file gone", !rec_delete_pad(S) && !rec_tab[S].n && fs_find(old) < 0);
        n = steady(src, FS / 8u, 0.7f);
        uint32_t files = fs_files();
        r = take(0, 2, src, n, &room);
        const drk_pad_t *H = pad_head(2u);
        check("a card take as short as a head: a whole flash record, unmarked, no card file", r == MOD3_TK_KEPT && H &&
              !(H->flags & DRK_F_CARD) && fs_files() == files && !rec_card_key(2u));
        rec_delete_pad(2u);
        n = steady(src, FS * 4u, 0.7f);
        fs_fail_writes = 3;
        r = take(0, 3, src, n, &room);
        fs_fail_writes = -1;
        check("the card failing mid-take: nothing kept, no file left", r == MOD3_TK_FLASH && !rec_tab[3].n && !rec_pad_stored(3u) &&
              fs_files() == files);
        card_in = 0;
        n = steady(src, FS * 2u, 0.7f);
        r = take(0, 4, src, n, &room);
        H = pad_head(4u);
        check("no card: a flash take as before (its stage's room, 30 dB, a kick at 22.05 kHz)", r == MOD3_TK_KEPT && H &&
              !(H->flags & DRK_F_CARD) && room <= (int)sizeof stage && fs_files() == files);
        r = take(0, 0, src, n, &room);
        H = pad_head(0u);
        check("... the kick pad too", r == MOD3_TK_KEPT && H && H->inc == 16384u);
        card_in = 1;
    }
    if (fails) { printf("CARD RING: %d FAILED\n", fails); return 1; }
    printf("CARD RING: all checks ok\n");
    return 0;
}
