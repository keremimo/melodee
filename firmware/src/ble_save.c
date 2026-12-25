/* SPDX-License-Identifier: GPL-3.0-only */
/* Bluetooth state (address, Mode, Radio, calibration, bonds) in its own two sectors, 0x9D000 and 0x9E000
 * (free: the retired projects' place, storage.c). The settings record and its format are not touched.
 * Newest valid copy wins; the header is programmed last. */
#define BLE_SAVE_A 0x9D000u
#define BLE_SAVE_B 0x9E000u
typedef struct { uint32_t magic, seq, len, crc; } ble_save_hdr_t;
#define BLE_SAVE_MAGIC 0x53454C42u
#define COMBI_AT 512u                          /* in the same sector: {magic, crc, combi[]} */
#define COMBI_MAGIC 0x49424D43u
_Static_assert(COMBI_AT + 8u + sizeof combi <= 4096u, "Combis fit the sector");
_Static_assert(sizeof(ble_save_hdr_t) + sizeof(mel_ble_saved_t) <= 256u, "BLE record fits one page");
static uint32_t ble_save_seq;
static uint8_t ble_save_copy;                  /* 0: A holds the newest (or none), 1: B */

static void ble_save_load(void)
{
    memset(combi, 0, sizeof combi);
    if (!flash_ok) return;
    for (uint32_t c = 0; c < 2u; c++) {
        uint32_t at = c ? BLE_SAVE_B : BLE_SAVE_A;
        ble_save_hdr_t h;
        mel_ble_saved_t s;
        if (st_read(at, &h, sizeof h) || h.magic != BLE_SAVE_MAGIC || h.len != sizeof s) continue;
        if (st_read(at + sizeof h, &s, sizeof s) || st_crc32(&s, sizeof s) != h.crc || s.magic != MEL_BLE_MAGIC) continue;
        if (ble_save_seq && h.seq <= ble_save_seq) continue;
        ble_save_seq = h.seq; ble_save_copy = (uint8_t)c; mb_saved = s;
        uint32_t ch[2];
        if (!st_read(at + COMBI_AT, ch, sizeof ch) && ch[0] == COMBI_MAGIC
            && !st_read(at + COMBI_AT + 8u, combi, sizeof combi) && st_crc32(combi, sizeof combi) == ch[1]) continue;
        memset(combi, 0, sizeof combi);
    }
}

static int ble_save_quiet(void)                /* a sector erase stalls the audio */
{
    if (transport_busy()) return 0;
    for (uint32_t k = 0; k < NPART; k++)
        for (uint32_t v = 0; v < NVOICE; v++) if (trk[k].v[v].active) return 0;
    return 1;
}

static void ble_save_poll(void)
{
    static uint32_t failed_at;
    if ((mb_revision == mb_committed && !combi_dirty) || !flash_ok || !ble_save_quiet()) return;
    if (failed_at && fm1_ms - failed_at < 5000u) return;
    uint32_t rev = mb_revision, c = ble_save_seq ? !ble_save_copy : 0u, at = c ? BLE_SAVE_B : BLE_SAVE_A;
    static mel_ble_saved_t s;
    mb_lock(); s = mb_saved; mb_unlock();
    ble_save_hdr_t h = {BLE_SAVE_MAGIC, ble_save_seq + 1u, sizeof s, st_crc32(&s, sizeof s)};
    uint32_t ch[2] = {COMBI_MAGIC, st_crc32(combi, sizeof combi)};
    if (st_erase(at) || st_prog(at + COMBI_AT, ch, sizeof ch) || st_prog(at + COMBI_AT + 8u, combi, sizeof combi)
        || st_prog(at + sizeof h, &s, sizeof s) || st_prog(at, &h, sizeof h)) { failed_at = fm1_ms | 1u; return; }
    failed_at = 0; ble_save_seq = h.seq; ble_save_copy = (uint8_t)c; mb_committed = rev; combi_dirty = 0;
}
