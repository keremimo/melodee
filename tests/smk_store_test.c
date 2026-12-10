/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Melodee SMK-37 port: Copyright (C) 2026 Glenn Thomas Davis (glennonymous) */
/* Host test of the SMK-37 store (firmware/src/storage.c built with -DBOARD_SMK37=1) against a simulated NOR flash:
 * the layout (smk37-port.yaml flash.store), the owner check at first boot, the stock key mapping's end marker, and
 * the one pool of 51 sectors filled by preset banks and projects up to STORAGE FULL, then read back. The fake flash
 * refuses (and counts) every erase or program outside the store windows and every read outside them, so nothing of
 * the FM-1's layout (0x93000.., 0xFC000..) can be reached.
 *   cc -DBOARD_SMK37=1 -Ifirmware/hal tests/smk_store_test.c */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fm1_cc.h"
#if !BOARD_SMK37
#error "build with -DBOARD_SMK37=1"
#endif
#include "fm1_flash_map.h"

static uint8_t nor[0x100000];
static uint32_t bad_write, bad_read, erases, stocktag_erases;
static int in_store(uint32_t off, uint32_t n) { return FL_STORE_OK(off, n) && !FL_PROTECTED(off, n); }

static int st_read(uint32_t off, void *dst, uint32_t n)
{
    if (!in_store(off, n) && !FL_IN(off, n, FL_STOCKTAG_LO, FL_STOCKTAG_HI))
        bad_read++;
    memcpy(dst, nor + off, n);
    return 0;
}
static void st_stock_release(void);
static int st_in_usrflash(uint32_t off);
static int st_erase(uint32_t off)            /* as storage_hw.c st_erase: the marker released before USRFLASH */
{
    if (!in_store(off, 0x1000u) || (off & 0xFFFu)) { bad_write++; return -8; }
    if (st_in_usrflash(off))
        st_stock_release();
    erases++;
    memset(nor + off, 0xFF, 0x1000);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    if (!in_store(off, n) || (off & 0xFFu) + n > 256u) { bad_write++; return -8; }
    for (uint32_t i = 0; i < n; i++) nor[off + i] &= s[i];
    return 0;
}
static int st_erase_stocktag(void)
{
    stocktag_erases++;
    memset(nor + FL_STOCKTAG_LO, 0xFF, 0x1000);
    return 0;
}
#include "../firmware/src/storage.c"

static int check(const char *what, int ok) { printf("smk store: %-78s %s\n", what, ok ? "ok" : "FAIL"); return !ok; }

static uint8_t keep[0x100000];
static void stock_mapping(void)              /* what st_stock_intact accepts: the stock firmware's USRFLASH */
{
    memset(nor + FL_SMP_LO, 0xFF, FL_STOCKTAG_HI - FL_SMP_LO);
    nor[FL_SMP_LO] = 0xA3; nor[FL_SMP_LO + 1] = 0x3A;
    for (uint32_t n = 0; n < 8u; n++)
        memset(nor + FL_SMP_LO + 0x1000u + n * 0x5000u, 0x5A, 0x2000);   /* each preset's head, its tail erased */
    memcpy(nor + FL_STOCKTAG_OFF, "usrdata", 8);
}
static void foreign_device(void)             /* the stock firmware's VM and mapping, calibration, resources */
{
    for (uint32_t i = 0; i < sizeof nor; i++) nor[i] = (uint8_t)(i * 13u + (i >> 12));
    stock_mapping();
    memcpy(nor + 0xC1224u, "trimdat", 8);
    memcpy(keep, nor, sizeof nor);
}
static int same(uint32_t lo, uint32_t hi) { return !memcmp(nor + lo, keep + lo, hi - lo); }
static int erased(uint32_t lo, uint32_t hi) { for (uint32_t i = lo; i < hi; i++) if (nor[i] != 0xFFu) return 0; return 1; }
static void felu_at(uint32_t at)             /* a sector of another build's store: a commit record first */
{
    st_hdr_t h; memset(&h, 0x11, sizeof h); h.magic = ST_MAGIC;
    memcpy(nor + at, &h, sizeof h);
}
static void fill(uint8_t *b, uint32_t n, uint32_t seed) { for (uint32_t i = 0; i < n; i++) b[i] = (uint8_t)(i * 7u + seed); }

int main(void)
{
    int bad = 0;
    static uint8_t buf[ST_PROJECT_MAX], got[ST_PROJECT_MAX];

    {   /* 1. the layout */
        uint32_t ok = 1, distinct = 1, i, j;
        for (i = 0; i < ST_U_N; i++) {
            uint32_t at = st_pool_at(i);
            ok &= in_store(at, 0x1000u) && !(at >= 0xAB000u && at < 0xBB000u) && at != ST_SMK_OWNER &&
                  at != ST_SMK_SET && at != ST_SMK_SET + 0x1000u;
            for (j = 0; j < i; j++) distinct &= st_pool_at(j) != at;
        }
        bad += check("pool: 51 sectors, 11 in the VM and 40 in USRFLASH (FM-1: 79)", ST_U_N == 51u &&
                     st_pool_at(0) == 0xA0000u && st_pool_at(10) == 0xAA000u && st_pool_at(11) == 0xC2000u &&
                     st_pool_at(50) == 0xE9000u && st_pool_at(51) == 0u);
        bad += check("every pool sector in the store windows, none in the resources, tag or settings", ok && distinct);
        bad += check("settings A/B 0x9D000 / 0x9E000, the owner tag 0x9F000, all writable",
                     st_sector(OBJ_SETTINGS, 0) == 0x9D000u && st_sector(OBJ_SETTINGS, 1) == 0x9E000u &&
                     in_store(0x9D000u, 0x3000u));
        ok = 1;
        for (uint32_t o = 0; o < OBJ_COUNT; o++)
            for (uint32_t c = 0; c < 2u; c++)
                ok &= o == OBJ_SETTINGS ? st_copy_ok(o, c) : !st_copy_ok(o, c);
        bad += check("no FM-1 legacy fixed pairs: only the settings have copies 0 / 1", ok);
    }

    {   /* 2. first boot over the stock firmware: its VM cleared, its intact key mapping kept */
        foreign_device();
        bad_write = bad_read = erases = stocktag_erases = 0;
        st_owner_check();
        uint8_t want[16]; st_owner_want(want);
        bad += check("tag \"SMK37DATAMELODEE\" written (16 bytes, no NUL)",
                     !memcmp(nor + ST_SMK_OWNER, "SMK37DATAMELODEE", 16) && !memcmp(want, "SMK37DATAMELODEE", 16));
        bad += check("settings and the VM part of the pool erased", erased(0x9D000u, 0x9F000u) &&
                     erased(0xA0000u, 0xAB000u) && st_owner_cleared);
        bad += check("an intact stock key mapping in USRFLASH and its marker kept", same(FL_SMP_LO, FL_STOCKTAG_HI) &&
                     !stocktag_erases);
        bad += check("resources, OTA, BTIF/USRTRIM, USR, key_mac, the app area untouched",
                     same(0xAB000u, 0xC2000u) && same(0xEB000u, 0x100000u) && same(0, 0x9D000u));
        bad += check("nothing written or read outside the store", !bad_write && !bad_read);
        erases = 0;
        st_owner_check();
        bad += check("second boot: ours, nothing erased", !erases && !stocktag_erases);
    }

    {   /* 3. another build's store in USRFLASH: its records go, the marker over it is released */
        foreign_device();
        felu_at(0xC5000u); felu_at(0xE9000u);
        memcpy(keep, nor, sizeof nor);
        bad_write = bad_read = stocktag_erases = 0;
        st_owner_check();
        bad += check("USRFLASH sectors holding commit records erased, the others untouched",
                     erased(0xC5000u, 0xC6000u) && erased(0xE9000u, 0xEA000u) && same(0xC6000u, 0xE9000u) &&
                     same(0xC2000u, 0xC5000u));
        bad += check("the marker over a broken mapping released (once)", stocktag_erases == 1u &&
                     erased(FL_STOCKTAG_LO, FL_STOCKTAG_HI));
        bad += check("nothing written or read outside the store", !bad_write && !bad_read);
    }

    {   /* 4. the stock mapping intact: the first erase in USRFLASH releases its marker first */
        foreign_device();
        st_owner_check();
        stocktag_erases = 0;
        fill(buf, 3000u, 1u);
        int rc = st_save(OBJ_CZBANK0, buf, 3000u);       /* preset banks fill the pool from the top: USRFLASH */
        bad += check("a preset bank into USRFLASH: saved, the marker released before", rc == 0 &&
                     stocktag_erases == 1u && erased(FL_STOCKTAG_LO, FL_STOCKTAG_HI));
    }

    {   /* 5. the pool to STORAGE FULL: settings, every preset bank, projects; then all read back */
        foreign_device();
        st_owner_check();
        bad_write = bad_read = 0;
        uint32_t nsmall = 0, nproj = 0, used = 0, ok = 1;
        int rc;
        fill(buf, 2000u, 9u);
        ok &= st_save(OBJ_SETTINGS, buf, 2000u) == 0;
        for (uint32_t o = 0; o < OBJ_COUNT; o++) {
            if (!st_small(o)) continue;
            fill(buf, 3000u, o);
            ok &= st_save(o, buf, 3000u) == 0;
            nsmall++;
        }
        used = nsmall;
        for (uint32_t s = 0; s < ST_NPROJ; s++) {
            uint32_t len = s % 2u ? ST_PROJECT_MAX : 3u * ST_POOL_PAYLOAD_MAX;   /* full ones and small ones */
            fill(buf, len, 100u + s);
            rc = st_save(st_proj_obj(s), buf, len);
            if (rc == -5) break;
            ok &= rc == 0;
            nproj++;
            used += (len + ST_POOL_PAYLOAD_MAX - 1u) / ST_POOL_PAYLOAD_MAX;
        }
        bad += check("settings and all 22 preset banks saved", ok && nsmall == 22u);
        printf("  %u projects saved (1 + 8-sector records alternating), %u of 51 sectors in use\n", nproj, used);
        bad += check("projects until STORAGE FULL (-5), never past 51 sectors", rc == -5 && nproj >= 3u && used <= ST_U_N);
        ok = 1;
        for (uint32_t o = 0; o < OBJ_COUNT; o++) {
            if (!st_small(o)) continue;
            fill(buf, 3000u, o);
            ok &= st_load(o, got, sizeof got) == 3000 && !memcmp(got, buf, 3000u);
        }
        for (uint32_t s = 0; s < nproj; s++) {
            uint32_t len = s % 2u ? ST_PROJECT_MAX : 3u * ST_POOL_PAYLOAD_MAX;
            fill(buf, len, 100u + s);
            ok &= st_load(st_proj_obj(s), got, sizeof got) == (int)len && !memcmp(got, buf, len);
        }
        fill(buf, 2000u, 9u);
        ok &= st_load(OBJ_SETTINGS, got, sizeof got) == 2000 && !memcmp(got, buf, 2000u);
        bad += check("every record reads back after STORAGE FULL", ok);
        bad += check("a project deleted frees its sectors: the next one fits", !st_project_delete(st_proj_obj(1)) &&
                     st_save(st_proj_obj(nproj), (fill(buf, ST_PROJECT_MAX, 7u), buf), ST_PROJECT_MAX) == 0);
        bad += check("nothing written or read outside the store", !bad_write && !bad_read);
    }
    printf("%s\n", bad ? "SMK STORE TEST FAILED" : "smk store test passed");
    return bad != 0;
}
