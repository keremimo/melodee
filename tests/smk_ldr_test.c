/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Melodee SMK-37 port: Copyright (C) 2026 Glenn Thomas Davis (glennonymous) */
/* Host test of the update loader built for the SMK-37 (firmware/loader/ldr_core.c, -DBOARD_SMK37=1): a fake host
 * serves an SMK package over the SysEx protocol (as tests/ldr_test.c does for the FM-1); the "device" flash holds the
 * SMK's own areas with recognisable contents. Every erase and program is checked against what the SMK loader may
 * touch: the allow-list (fm1_flash_map.h FL_LDR_RANGE_OK), the RAM driver's own net (FL_PROTECTED) and loader.c's
 * program window (the app area, the resource region). Bait update records sit in BTIF and USRFLASH: the record drop
 * must stop below 0xC0000.
 *   smk_ldr_test SMK.fwsc      (build with -DBOARD_SMK37=1 -Ifirmware/hal) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fm1_cc.h"
#if !BOARD_SMK37
#error "build with -DBOARD_SMK37=1"
#endif
#include "fm1_flash_map.h"

#define MELODEE_ID "ota-" SMK_MODEL "_900"
#define MELODEE_OTA_DRYRUN 0

static uint8_t nor[0x100000], *logical;
static size_t logical_len;
static uint8_t rx[1024];
static uint32_t rx_len, rx_full, now_ms, requests, erases, progs, bad_range, record_cleared, f0_asked;

static uint32_t pack7(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint32_t acc = 0, nb = 0, o = 0;
    while (n--) {
        acc |= (uint32_t)*in++ << nb;
        nb += 8;
        while (nb >= 7) { out[o++] = acc & 0x7F; acc >>= 7; nb -= 7; }
    }
    if (nb) out[o++] = acc & 0x7F;
    return o;
}
static uint32_t unpack7h(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint32_t acc = 0, nb = 0, o = 0;
    while (n--) {
        acc |= (uint32_t)*in++ << nb;
        nb += 7;
        if (nb >= 8) { out[o++] = (uint8_t)acc; acc >>= 8; nb -= 8; }
    }
    return o;
}

static int ota_wire_send(const uint8_t *p, uint32_t n)
{
    uint8_t u[64], m[600];
    uint32_t addr, len, i, s = 0;
    unpack7h(p + 1, n - 2, u);
    if (u[2] == 0x11) return 0;
    addr = u[7] | u[8] << 8 | u[9] << 16 | (uint32_t)u[10] << 24;
    len = u[11] | u[12] << 8 | u[13] << 16;
    requests++;
    memcpy(m, "\x00\x59\x30", 3);
    m[3] = (uint8_t)(len + 8); m[4] = (uint8_t)((len + 8) >> 8); m[5] = 0; m[6] = 0;
    memcpy(m + 7, &addr, 4);
    m[11] = (uint8_t)len; m[12] = (uint8_t)(len >> 8); m[13] = 0;
    if (addr >= 0xE0000000u) {
        f0_asked += addr == 0xF0000000u;
        memset(m + 14, 0, len);
        memcpy(m + 14, "success", 8);
    } else {
        if (addr + len > logical_len) { printf("read past the package %#x\n", addr); exit(1); }
        memcpy(m + 14, logical + addr, len);
    }
    for (i = 6; i < 14 + len; i++) s += m[i];
    m[14 + len] = (uint8_t)~s;
    rx_len = pack7(m, 15 + len, rx);
    rx_full = 1;
    return 0;
}
static int ota_frame_get(const uint8_t **p, uint32_t *n) { if (!rx_full) return 0; *p = rx; *n = rx_len; return 1; }
static void ota_frame_done(void) { rx_full = 0; }
static uint32_t ota_now_ms(void) { return now_ms; }
static void ota_idle(void) { now_ms++; }
static int ota_erase(uint32_t off) { (void)off; return -1; }
static int ota_prog(uint32_t off, const void *p, uint32_t n) { (void)off; (void)p; (void)n; return -1; }
static int ota_fread(uint32_t off, void *p, uint32_t n) { memcpy(p, nor + off, n); return 0; }
static void ota_show(uint32_t step, int32_t code) { (void)step; (void)code; }
static void ota_commit(const uint8_t *parm) { (void)parm; }
#include "../firmware/src/ota.c"

/* what loader.c lets through on the SMK: FL_RANGE_OK = FL_LDR_RANGE_OK, FL_GUARD's net, its own program window */
static int ldr_allowed(uint32_t off, uint32_t n, int prog)
{
    if (!FL_LDR_RANGE_OK(off, n) || FL_PROTECTED(off, n))
        return 0;
    return !prog || FL_IN(off, n, 0x4000u, 0x9D000u) || FL_IN(off, n, 0xAB000u, 0xBB000u);
}
static int ldr_fread(uint32_t off, void *p, uint32_t n) { memcpy(p, nor + off, n); return 0; }
static int ldr_erase(uint32_t off)
{
    if (!ldr_allowed(off, 0x1000u, 0) || (off & 0xFFFu)) { bad_range++; return -1; }
    erases++;
    memset(nor + off, 0xFF, 0x1000);
    return 0;
}
static int ldr_prog(uint32_t off, const void *p, uint32_t n)
{
    const uint8_t *s = p;
    uint32_t i;
    if (!ldr_allowed(off, n, 1) || ((off & 0xFFu) + n) > 256u) { bad_range++; return -1; }
    progs++;
    for (i = 0; i < n; i++) nor[off + i] &= s[i];
    return 0;
}
static void ldr_record_clear(void) { record_cleared++; }
static void ldr_progress(uint32_t done, uint32_t total) { (void)done; (void)total; }
#include "../firmware/loader/ldr_core.c"

static uint8_t *load_logical(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *raw = malloc(0x200000), *lg;
    size_t n, i;
    if (!f) { perror(path); exit(2); }
    n = fread(raw, 1, 0x200000, f);
    fclose(f);
    lg = malloc(n);
    for (i = 0; i < 20; i++) memcpy(lg + i * 47, raw + i * 48, 47);
    memcpy(lg + 20 * 47, raw + 20 * 48, n - 20 * 48);
    *len = n - 20;
    free(raw);
    return lg;
}
static uint32_t entry_off(const uint8_t *lg, uint32_t type, uint32_t *size)   /* an entry's offset, 0 if none */
{
    uint8_t h[0x400];
    uint32_t i, n;
    memcpy(h, lg, sizeof h);
    ota_jl_enc(h, 0x40);
    n = ota_rd16(h + 8);
    for (i = 0; i < n; i++) {
        uint8_t *e = h + 0x40 + i * 0x50u;
        ota_jl_enc(e, 0x50);
        if (ota_rd16(e) == type) { if (size) *size = ota_rd32(e + 12); return ota_rd32(e + 8); }
    }
    return 0;
}
static void set_fl_size(uint8_t *lg, uint32_t size)     /* flash.bin's entry size, the list's CRCs repaired */
{
    uint8_t header[64];
    uint32_t k, count;
    memcpy(header, lg, 64); ota_jl_enc(header, 64); count = ota_rd16(header + 8);
    for (k = 0; k < count; k++) {
        uint8_t *e = lg + 0x40 + k * 0x50u;
        ota_jl_enc(e, 0x50);
        if (ota_rd16(e) == 0) ota_wr32(e + 12, size);
        ota_jl_enc(e, 0x50);
    }
    ota_wr16(header + 2, ota_crc16(lg + 0x40, count * 0x50u, 0)); ota_wr16(header, ota_crc16(header + 2, 62, 0));
    ota_jl_enc(header, 64); memcpy(lg, header, 64);
}
static void record_at(uint32_t at)                      /* a valid UPDATA_PARM at a sector's end - 256 */
{
    uint8_t r[112] = {0};
    ota_wr16(r + 2, 0x5A0Du); ota_wr16(r + 4, 0x5A01u); ota_wr16(r + 6, 0x5441u);
    memcpy(r + 8, "ota-SMK-37 Pro_016", 18);
    ota_wr32(r + 72, 0xBB000u);
    ota_wr16(r, ota_crc16(r + 2, 78, 0));
    memcpy(nor + at, r, sizeof r);
}

static int check(const char *what, int ok) { printf("smk ldr: %-74s %s\n", what, ok ? "ok" : "FAIL"); return ok ? 0 : 1; }

/* the SMK's own areas with recognisable bytes, the head from the package (its chip key), trimdat, bait records */
static uint8_t keep[0x100000];
static void device(uint32_t fl, int trim)
{
    uint32_t i;
    for (i = 0; i < sizeof nor; i++)
        nor[i] = (uint8_t)(i * 7u + (i >> 12));
    memcpy(nor, logical + fl, 0x4000);                  /* the head (SPL, isd_config: this chip's key) */
    if (trim)
        memcpy(nor + LDR_TRIM_OFF, "trimdat", 8);       /* USRTRIM 0xC1000: the calibration record's marker */
    record_at(0xBFF00u);                                /* ota.c's record: dropped after the install */
    record_at(0xC0F00u);                                /* bait in BTIF: never erased */
    record_at(0xC1F00u);                                /* bait in USRTRIM */
    record_at(0xC2F00u);                                /* bait in USRFLASH: outside the record window */
    record_at(0xF4F00u);                                /* bait in USR */
    memcpy(keep, nor, sizeof keep);
}
static int same(uint32_t lo, uint32_t hi) { return !memcmp(nor + lo, keep + lo, hi - lo); }

int main(int argc, char **argv)
{
    int bad = 0, rc;
    uint32_t fl, fl_size = 0, res_off, res_size = 0;
    if (argc < 2) { printf("usage: smk_ldr_test SMK.fwsc\n"); return 2; }
    logical = load_logical(argv[1], &logical_len);
    fl = entry_off(logical, 0, &fl_size);
    res_off = entry_off(logical, LDR_RES_TYPE, &res_size);
    bad += check("the package: flash.bin 0x9D000 (the SMK's PRCT), res.bin in whole sectors",
                 fl && fl_size == 0x9D000u && res_off && res_size && !(res_size & 0xFFFu) &&
                 res_size <= LDR_RES_HI - LDR_RES_LO);

    /* 0. not an SMK (no calibration marker): refused before anything is read from the host or written */
    device(fl, 0);
    erases = progs = bad_range = requests = 0;
    rc = ldr_session();
    bad += check("no trimdat at 0xC1224 (an FM-1): -50, no request, nothing written", rc == -50 && !requests &&
                 !erases && !progs && !bad_range && !memcmp(nor, keep, sizeof nor));

    /* 1. an FM-1 package's flash.bin (0x93000): refused before anything is erased */
    device(fl, 1);
    set_fl_size(logical, 0x93000u);
    erases = progs = bad_range = 0;
    rc = ldr_session();
    bad += check("an FM-1 package (flash.bin 0x93000): -3, nothing written", rc == -3 && !erases && !progs &&
                 !memcmp(nor, keep, sizeof nor));
    set_fl_size(logical, 0x9D000u);

    /* 2. the install */
    device(fl, 1);
    erases = progs = bad_range = record_cleared = f0_asked = 0;
    rc = ldr_session();
    bad += check("install completes", rc == 0);
    bad += check("no erase / program outside the SMK loader's windows (FL_LDR_RANGE_OK, FL_PROTECTED)",
                 bad_range == 0 && erases && progs);
    bad += check("app area [0x4000, 0x9D000) == the package's flash.bin",
                 !memcmp(nor + 0x4000, logical + fl + 0x4000, 0x9D000u - 0x4000u));
    bad += check("flash head [0, 0x4000) untouched", same(0, 0x4000u));
    bad += check("resource region 0xAB000 == res.bin, the rest blank",
                 !memcmp(nor + LDR_RES_LO, logical + res_off, res_size) &&
                 ({ uint32_t i, b = 1; for (i = LDR_RES_LO + res_size; i < LDR_RES_HI; i++) b &= nor[i] == 0xFFu; b; }));
    bad += check("store window below the resources untouched but for dropped records", same(0x9D000u, 0x9E000u - 0x100u));
    bad += check("BTIF + USRTRIM 0xC0000-0xC1FFF untouched (bait records kept, trimdat kept)",
                 same(0xC0000u, 0xC2000u) && !memcmp(nor + LDR_TRIM_OFF, "trimdat", 8));
    bad += check("USRFLASH 0xC2000-0xEAFFF untouched (bait record kept)", same(0xC2000u, 0xEB000u));
    bad += check("USR 0xF4000-0xFDFFF and key_mac 0xFF000- untouched", same(0xEB000u, 0x100000u));
    bad += check("ota.c's record at 0xBFF00 dropped (RAM + flash), finish asked",
                 record_cleared && nor[0xBFF06] == 0xFFu && f0_asked >= 1);

    /* 3. the same package again: nothing to write */
    erases = progs = bad_range = 0;
    memcpy(keep, nor, sizeof keep);
    rc = ldr_session();
    bad += check("re-run with the same package erases nothing outside the windows", rc == 0 && !bad_range &&
                 same(0xC0000u, 0x100000u) && same(0, 0x4000u));

    printf("%s\n", bad ? "SMK LDR TEST FAILED" : "smk ldr test passed");
    return bad != 0;
}
