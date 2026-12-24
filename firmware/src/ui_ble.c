/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* GLO > BLUETOOTH: PRESETS/K2 chooses, OCT+ acts, OCT- returns. Mode CONNECT OUT lists what the scan
 * finds; VISIBLE lists nothing (Melodee is the one found).
 * The ongoing connection state and passkey stay in the shared header. */
static uint8_t ble_row;
static void enc_drop(void);             /* ui_menu.c */
static uint32_t ble_page_sig;

static int ble_start_quiet(void)
{
    if (mb.started) return 1;
    if (transport_busy()) return 0;
    for (uint32_t k = 0; k < NPART; k++)
        for (uint32_t v = 0; v < NVOICE; v++) if (trk[k].v[v].active) return 0;
#if MELODEE_USB_AUDIO
    if (ua.play_alt || ua.cap_alt) return 0;
#endif
    return 1;
}
/* power-on: the radio as it was left, at the first quiet moment (its start holds interrupts) */
static void ble_boot_poll(void)
{ if (mb.boot && ble_start_quiet()) (void)mel_ble_set(1); }
static uint32_t ble_found_n(void) { return mb_saved.flags & MB_VISIBLE ? 0u : mb.count; }   /* (VISIBLE: no list) */
static void ble_page_open(void)
{ ui.menu = 3; ble_row = 0; ui.force = 1; mel_ble_scan(1); }

static void ble_page_input(uint32_t oct)
{
    int32_t delta = panel_enc(EN_PRESET) + panel_enc(EN_K2);
    ble_row = (uint8_t)clamp((int32_t)ble_row + delta, 0, (int32_t)ble_found_n() + 4);
    int32_t turn = panel_enc(EN_K1), link = panel_enc(EN_K4);
    if (oct & 1u) { mel_ble_scan(0); ui.menu = 1; ui.force = 1; return; }
    if ((oct & 2u) || turn || link) {
        if (ble_row == 0) {
            int on = turn ? turn > 0 : !mb.on;
            if (on && !ble_start_quiet()) ui_message("STOP AUDIO TO START BLE");
            else if (!mel_ble_set(on)) ui_message(RES_OK() ? "RADIO CALIBRATION MISSING" : "FINISH SETUP IN WEB APP");
            mel_ble_scan(1);
        } else if (ble_row == 1) {
            mel_ble_visible(turn ? turn > 0 : !(mb_saved.flags & MB_VISIBLE)); mel_ble_scan(1);
        } else if (ble_row == 2) {
            mel_ble_disconnect(); mel_ble_scan(1);
        } else if (ble_row == 3) {
            (void)mel_ble_last();
        } else if (ble_row == 4) {
            mel_ble_scan(0); ui.menu = 0; confirm_open(CF_BLE_FORGET, 0);
        } else {
            (void)mel_ble_connect(ble_row - 5u);
        }
        ui.force = 1;
    }
    /* A scan is a page action, never a background reconnection/pairing loop. */
    if (mb.on && !(mb_saved.flags & MB_VISIBLE) && !mb.attempt && !ble_connected() && !mb.scanning && !mb.failure[0])
        mel_ble_scan(1);
    enc_drop();
}

static char ble_pin_text[12];
static void ble_pin_poll(void)                  /* the pairing code, on whatever screen is up */
{
    static uint32_t at;
    uint32_t code = mel_ble_code();
    if (code == BLE_NO_PASSKEY) return;
    str_cpy(ble_pin_text, "PIN 000000", sizeof ble_pin_text);
    for (uint32_t i = 9u; i >= 4u; i--, code /= 10u) ble_pin_text[i] = (char)('0' + code % 10u);
    if (ui.menu == 3 || fm1_ms - at < 500u) return;
    at = fm1_ms; ui_message(ble_pin_text);
}

#define BLE_ROWS 6u
static void draw_ble_page(void)
{
    uint32_t sig = mel_ble_signature() + ble_row * 1009u + mb_saved.flags * 7919u + ui.menu * 104729u, n = ble_found_n();
    if (!ui.force && sig == ble_page_sig) return;
    ble_page_sig = sig;
    cv_begin(240, 24, T_BG);
    cv_text(8, 2, &AF_M, "Bluetooth", T_TEXT);
    cv_blit(0, Y_HEAD);
    uint32_t first = ble_row >= BLE_ROWS ? ble_row - (BLE_ROWS - 1u) : 0;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        int32_t top = pass ? 132 : 24;
        cv_begin(240, 108, T_BG);
        cv_oy = -top;
        for (uint32_t r = first; r < first + BLE_ROWS && r < 5u + n; r++) {
            int32_t y = 28 + (int32_t)(r - first) * 26;
            int sel = ui.menu == 3 && r == ble_row;
            uint16_t bg = sel ? T_LIFT : T_BG;
            char name[32], value[24]; value[0] = 0;
            if (r == 0) { str_cpy(name, "Radio", sizeof name); str_cpy(value, mb.on ? "ON" : "OFF", sizeof value); }
            else if (r == 1) {
                str_cpy(name, "Mode", sizeof name);
                str_cpy(value, mb_saved.flags & MB_VISIBLE ? "VISIBLE" : "CONNECT OUT", sizeof value);
            }
            else if (r == 2) str_cpy(name, "Disconnect", sizeof name);
            else if (r == 3) { str_cpy(name, "Last device", sizeof name); ble_store_name(&mb.store, value); }
            else if (r == 4) str_cpy(name, "Forget pairings", sizeof name);
            else {
                const struct ble_found *f = &mb.found.e[mb.idx[r - 5u]];
                if (f->name[0]) str_cpy(name, f->name, sizeof name);
                else ble_addr_text(f->addr, name);
            }
            if (sel) { cv_rect(0, y, 240, 22, T_LIFT); cv_rect(0, y, 3, 22, T_THEME); }
            cv_text_on(12, y + 4, &AF_S, name, sel ? T_TEXT : T_SEC, bg);
            if (value[0]) cv_text_r(228, y + 4, &AF_S, value, sel ? T_THEME : T_MID, bg);
        }
        cv_text(8, 190, &AF_S, mel_ble_code() != BLE_NO_PASSKEY ? ble_pin_text : mel_ble_status(), T_TEXT);
        cv_text(8, 214, &AF_S, ui.menu == 3 ? "OCT+ OK   OCT- BACK" : "OCT+ EDIT   OCT- HOME", T_MID);
        cv_oy = 0;
        cv_blit(0, (uint32_t)top);
    }
}
