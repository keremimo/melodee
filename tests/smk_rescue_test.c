/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * SMK-37 port: Copyright (C) 2026 M. Geisler (genkigenki/makkuro), Glenn Thomas Davis (glennonymous) */
/* SMK-37 boot-loop rescue (main.c fm1_cstart, BOARD_SMK37): two boots in a row that die in their first 30 s ask the
 * boot stub for its rescue (STUB_REQ_RESCUE in the rescue word, then a core reset) instead of the ROM's USB boot.
 * Checks, on the stub's SMK decision (stub_core.h with BOARD_SMK37, the Elite's record):
 *   - main.c's word address and request are the stub's (app.ld's stub words, STUB_REQ_RESCUE), and only under SMK;
 *   - the request with a whole staged loader -> STUB_LOADER at 0xBB000 with the Elite's stock record, one attempt;
 *   - the loader left without an install: the app boots again (a crash loop asks again: the loader, not the ROM);
 *   - the loader tried and back with no whole app -> UBOOT, never a hand-over loop;
 *   - no whole loader (erased, cut off, not ours) -> UBOOT;
 *   - no request and a good app -> a boot, as before. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BOARD_SMK37 1
#define SMK_MODEL "SMK-37 Elite"
#define STUB_PLAIN_WINDOW() ((void)0)
#include "../firmware/stub/stub_core.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                                                 printf(__VA_ARGS__); printf("\n"); } else { printf("ok    "); \
                                                 printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t crc32_ref(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu, i;
    while (n--) {
        c ^= *p++;
        for (i = 0; i < 8u; i++)
            c = c & 1u ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

#define BODY_LEN 4096u
static uint32_t body[BODY_LEN / 4u];
static uint8_t mark[32], ldr[STUB_LDR_LEN];

static void make_marker(void)
{
    uint32_t i;
    for (i = 0; i < BODY_LEN / 4u; i++)
        body[i] = i * 2654435761u;
    wr32(mark, STUB_MARK_MAGIC);
    wr32(mark + 4, STUB_MARK_FORMAT);
    wr32(mark + 8, BODY_LEN);
    wr32(mark + 12, crc32_ref((const uint8_t *)body, BODY_LEN));
    wr32(mark + 16, crc32_ref(mark, 16));
}

/* a staged loader as ota.c leaves it (as tests/boot_stub_test.c make_loader) */
static void make_loader(uint32_t image)
{
    uint8_t *h = ldr, *in = ldr + 32;
    uint32_t p = 0x40, left = image, k = 0;
    memset(ldr, 0xFF, sizeof ldr);
    while (left) {
        uint32_t d = left > 4096u ? 4096u : left, c = 700u + 13u * k;
        wr32(ldr + p, c);
        wr32(ldr + p + 4, d);
        memset(ldr + p + 8, (int)(0x30u + k), c);
        if (!k)
            memcpy(ldr + 0x4C, "FELUCCA-LOADER-1", 16);
        p += 8u + c;
        left -= d;
        k++;
    }
    memset(in, 0, 32);
    wr32(in + 4, image);
    wr32(in + 8, 0x01C0A800u);
    memcpy(in + 16, "usb_hid_ota.bin", 16);
    stub_wr16(in, stub_crc16(in + 2, 30));
    memset(h, 0, 32);
    stub_wr16(h + 2, 0xFFFFu);
    wr32(h + 4, STUB_LDR_OFF);
    wr32(h + 8, p);
    h[12] = 0x41;
    h[13] = 0xFF;
    stub_wr16(h + 14, 0xFFFFu);
    memcpy(h + 16, "LOADER.BIN", 11);
    stub_wr16(h, stub_crc16(h + 2, 30));
}

static stub_result_t run(uint32_t word)
{
    static stub_crc_t k;
    stub_view_t v = { mark, body, ldr };
    stub_result_t r;
    memset(&r, 0xEE, sizeof r);
    stub_decide(&v, &k, 0u, word, &r);              /* the SMK stub has no key: always 0 */
    return r;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *s;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    s = calloc((size_t)n + 1u, 1);
    if (s && fread(s, 1, (size_t)n, f) != (size_t)n) {
        free(s);
        s = NULL;
    }
    fclose(f);
    return s;
}

int main(void)
{
    char *m = slurp("firmware/src/main.c"), *ld = slurp("firmware/app.ld"), *h = slurp("firmware/hal/fm1_sys.h"), *g,
         *e;
    char want[64];
    stub_result_t r;
    uint8_t parm[STUB_PARM_LEN];

    /* the app's side */
    CHECK(m && ld && h, "main.c, app.ld and hal/fm1_sys.h read");
    if (!m || !ld || !h)
        return 1;
    snprintf(want, sizeof want, "FM1_STUB_REQ_RESCUE 0x%08Xu", STUB_REQ_RESCUE);
    CHECK(strstr(h, want) != NULL, "the HAL's request is stub_core.h's STUB_REQ_RESCUE (%s)", want);
    g = strstr(h, "#if defined(BOARD_SMK37) && BOARD_SMK37\n/* SMK-37: ask the boot stub");
    CHECK(g && strstr(h, "#define FM1_STUB_WORD_ADDR 0x01C7C000u") > g &&
              strstr(g, "*(volatile uint32_t *)FM1_STUB_WORD_ADDR = FM1_STUB_REQ_RESCUE;\n    fm1_core_reset();") &&
              strstr(ld, "0x01C7C000..0x01C7C01F belongs to the boot stub") != NULL &&
              strstr(ld, "NOINIT (rw)  : ORIGIN = 0x01C7C020") != NULL,
          "the HAL writes the stub's first word (app.ld: the stub's, below NOINIT), then a core reset, SMK only");
    g = strstr(m, "if (bootguard.failed >= 2u) {");
    e = g ? strstr(g, "fm1_enter_uboot();") : NULL;
    CHECK(g && e && strstr(g, "#if BOARD_SMK37") < e && strstr(g, "fm1_stub_rescue();") < e && strstr(g, "#endif") < e,
          "the boot guard asks for the rescue under BOARD_SMK37 only, before its UBOOT fall-back");

    /* the stub's SMK decision */
    CHECK(STUB_LDR_OFF == 0xBB000u, "SMK staged loader at 0xBB000 (ota.c OTA_AREA)");
    make_marker();
    make_loader(0x9000u);
    r = run(0u);
    CHECK(r.decision == STUB_BOOT && r.word == 0u, "no request, a good app: boot (decision %u)", r.decision);
    r = run(STUB_REQ_RESCUE);
    CHECK(r.decision == STUB_LOADER && r.ld == STUB_LD_OK && r.word == (STUB_RSC_MAGIC | 1u) && r.req == 1u,
          "the request, a whole loader: the update loader, one attempt counted (decision %u, word %08X)",
          r.decision, r.word);
    r = run(r.word);
    CHECK(r.decision == STUB_BOOT && r.word == 0u,
          "the loader left without an install, the app whole: the app again, the count cleared (decision %u)",
          r.decision);
    r = run(STUB_REQ_RESCUE);
    CHECK(r.decision == STUB_LOADER, "it crash-loops again: the guard asks again, the loader again (no ROM)");
    wr32(mark, 0u);
    r = run(STUB_RSC_MAGIC | 1u);
    CHECK(r.decision == STUB_UBOOT && r.word == 0u,
          "the loader tried and back, the app not whole: UBOOT, never a hand-over loop (decision %u)", r.decision);
    r = run(0u);
    CHECK(r.decision == STUB_LOADER, "the app not whole, a cold start: the loader (an install cut short)");
    make_marker();
    memset(ldr, 0xFF, sizeof ldr);
    r = run(STUB_REQ_RESCUE);
    CHECK(r.decision == STUB_UBOOT && r.ld == STUB_LD_HEAD, "the request, an erased staging: UBOOT");
    make_loader(0x9000u);
    memcpy(ldr + 0x4C, "OFFICIAL-LOADER!", 16);
    r = run(STUB_REQ_RESCUE);
    CHECK(r.decision == STUB_UBOOT && r.ld == STUB_LD_NOT_OURS, "the request, a loader not ours: UBOOT");
    make_loader(0x9000u);
    wr32(ldr + 8, 0x3000u);
    stub_wr16(ldr, stub_crc16(ldr + 2, 30));
    r = run(STUB_REQ_RESCUE);
    CHECK(r.decision == STUB_UBOOT && r.ld == STUB_LD_BLOCKS, "the request, a cut-off loader: UBOOT");

    make_loader(0x9000u);
    r = run(STUB_REQ_RESCUE);
    CHECK(stub_key_held(0u, 0u, 0u) == 0u && (stub_info(r.decision) & 0xFFu) == STUB_LOADER &&
              (stub_detail(&r, 0u) >> 25 & 1u) == 1u,
          "the mailbox shows the loader and the app's request (SysEx 73 DEBUG)");

    /* the record the stub hands the SPL */
    stub_record(parm);
    CHECK(memcmp(parm + 8, "ota-SMK-37 Elite_016", 20) == 0 && parm[28] == 0,
          "the Elite's stock record name, ota-SMK-37 Elite_016");
    CHECK(stub_rd16(parm + 72) == 0xB000u && stub_rd16(parm + 74) == 0x000Bu &&
              stub_rd16(parm) == stub_crc16(parm + 2, 78),
          "the record points at 0xBB000, CRC good");

    printf("%s: %d checks, %d failed\n", fails ? "SMK RESCUE TEST FAILED" : "smk rescue ok", checks, fails);
    free(m);
    free(ld);
    free(h);
    return fails ? 1 : 0;
}
