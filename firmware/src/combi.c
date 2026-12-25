/* SPDX-License-Identifier: GPL-3.0-only */
/* COMBI: 12 performances, opened by holding SEQ and letting go. "Light": each layer keeps WHICH sound it plays (factory or user slot), plus the
 * mode, split, shifts, MIDI channels, bend ranges, level, pan and effects. Edits to the sound itself are not kept.
 * Stored beside the Bluetooth record (ble_save.c). */
#define COMBI_N 12u
#define COMBI_NP 17u
enum { CK_FACTORY, CK_USER, CK_NATIVE };
typedef struct {
    uint8_t used, mode, split, fxmode;
    uint8_t kind[2], eng[2];
    uint16_t idx[2];
    uint8_t ch[2], bend[2];
    int8_t oct[2], sem[2];
    int16_t fxret, p[2][COMBI_NP];
    char name[2][12];
} combi_t;
static combi_t combi[COMBI_N] __attribute__((section(".pool")));   /* not zeroed at boot: ble_save_load */
static uint8_t combi_dirty, combi_row, combi_saving;
static uint32_t combi_sig;
static int native_load(uint32_t e, uint32_t k, uint32_t tr);

static uint32_t combi_param(uint32_t i)
{
    return i < 4u ? P_FXTYPE + i : i < 8u ? P_FX2TYPE + i - 4u : i < 12u ? P_FX3TYPE + i - 8u :
           i == 12u ? P_FXSEND : i == 13u ? P_FXSEND2 : i == 14u ? P_FXSEND3 : i == 15u ? P_LEVEL : P_PAN;
}

static void combi_store(uint32_t s)
{
    combi_t *c = &combi[s];
    uint32_t a = song.sel % NTRK;
    memset(c, 0, sizeof *c);
    for (uint32_t l = 0; l < 2u; l++) {
        uint32_t k = l ? atmos_b_track(a, NTRK) : a;
        const track_t *t = &trk[k];
        char nm[16];
        c->eng[l] = t->eng_req;
        c->kind[l] = t->user ? (t->user_native ? CK_NATIVE : CK_USER) : CK_FACTORY;
        c->idx[l] = (uint16_t)(t->user ? t->user - 1u : t->preset);
        c->ch[l] = atmos_ch[l];
        c->bend[l] = (uint8_t)atmos_bend[l];
        c->oct[l] = atmos_oct[l];
        c->sem[l] = atmos_sem[l];
        for (uint32_t i = 0; i < COMBI_NP; i++) c->p[l][i] = t->p[combi_param(i)];
        trk_short_name(k, nm);
        str_cpy(c->name[l], nm, sizeof c->name[l]);
    }
    c->mode = atmos.mode;
    c->split = atmos.split_point;
    c->fxmode = (uint8_t)song.g[G_FXMODE];
    c->fxret = song.g[G_FXRETURN];
    c->used = 1;
    combi_dirty = 1;                               /* written when no voice sounds */
    ui.force = 1;
    ui_message("COMBI SAVED");
}

static void combi_load(uint32_t s)
{
    const combi_t *c = &combi[s];
    uint32_t a = song.sel % NTRK, missing = 0;
    if (!c->used) { ui_message("EMPTY COMBI"); return; }
    atmos.mode = ATMOS_SINGLE;
    for (uint32_t l = 0; l < 2u; l++) {
        uint32_t k = l ? atmos_b_track(a, NTRK) : a, e = c->eng[l] % NENGINES, i = c->idx[l];
        track_t *t = &trk[k];
        int bad = 0;
        panic_req |= (uint8_t)(1u << k);
        if (c->kind[l] == CK_NATIVE)
            bad = native_load(e, i, k);
        else if (c->kind[l] == CK_USER) {
            uint8_t was = song.sel;                /* up_load writes the selected track */
            song.sel = (uint8_t)k;
            bad = up_load(i);
            song.sel = was;
        } else
            engine_load_of(t, e, i < ENGINES[e]->npresets ? i : 0u);
        missing |= (uint32_t)(bad != 0);
        fm1_irq_off();
        for (uint32_t j = 0; j < COMBI_NP; j++) {
            uint32_t p = combi_param(j);
            t->p[p] = (int16_t)clamp(c->p[l][j], TP[p].min, TP[p].max);
        }
        fm1_irq_on();
        atmos_ch[l] = c->ch[l] <= 16u ? c->ch[l] : 0u;
        atmos_bend[l] = c->bend[l] <= 12u ? c->bend[l] : 2u;
        atmos_oct[l] = c->oct[l];
        atmos_sem[l] = c->sem[l];
        uint32_t b = atmos_bank_of(t->eng_req);
        if (b < ATMOS_NBANK) {
            uint8_t pi = (uint8_t)(!t->user && t->preset < ATMOS_NPRE ? t->preset : 0u);
            if (l) { atmos.b_bank = (uint8_t)b; atmos.b_preset = pi; }
            else { atmos.bank = (uint8_t)b; atmos.preset = pi; }
        }
    }
    atmos.mode = (uint8_t)(c->mode < ATMOS_NMODE ? c->mode : ATMOS_SINGLE);
    atmos.split_point = c->split & 127u;
    song.g[G_FXMODE] = c->fxmode != 0u;
    song.g[G_FXRETURN] = (int16_t)clamp(c->fxret, 0, 127);
    sync_reload = 1;
    ui.force = 1;
    settings_save();
    ui_message(missing ? "A SOUND IS MISSING" : "COMBI LOADED");
}

static void combi_page_open(void) { ui.menu = 4; combi_saving = 0; ui.force = 1; }

static void combi_page_input(uint32_t oct)
{
    int32_t d = panel_enc(EN_PRESET) + panel_enc(EN_K2), mode = panel_enc(EN_K3);
    combi_row = (uint8_t)clamp((int32_t)combi_row + d, 0, (int32_t)COMBI_N - 1);
    if (mode) combi_saving = mode > 0;
    enc_drop();
    if (oct & 1u) { ui.menu = 0; ui.force = 1; return; }
    if (!(oct & 2u)) return;
    if (!combi_saving) combi_load(combi_row);
    else if (combi[combi_row].used) { ui.menu = 0; confirm_open(CF_COMBI_SAVE, 0); }
    else combi_store(combi_row);
    ui.force = 1;
}

#define COMBI_ROWS 6u
static void draw_combi_page(void)
{
    uint32_t sig = 1u + combi_row + combi_saving * 32u + (ui.menu == 4) * 64u;
    if (!ui.force && sig == combi_sig) return;
    combi_sig = sig;
    cv_begin(240, 24, T_BG);
    cv_text(8, 2, &AF_M, "Combi", T_TEXT);
    cv_blit(0, Y_HEAD);
    uint32_t first = combi_row >= COMBI_ROWS ? combi_row - (COMBI_ROWS - 1u) : 0;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        int32_t top = pass ? 132 : 24;
        cv_begin(240, 108, T_BG);
        cv_oy = -top;
        for (uint32_t r = first; r < first + COMBI_ROWS; r++) {
            const combi_t *c = &combi[r];
            int32_t y = 28 + (int32_t)(r - first) * 26;
            int sel = ui.menu == 4 && r == combi_row;
            uint16_t bg = sel ? T_LIFT : T_BG;
            char num[3] = {(char)('0' + (r + 1u) / 10u), (char)('0' + (r + 1u) % 10u), 0};
            if (sel) { cv_rect(0, y, 240, 22, T_LIFT); cv_rect(0, y, 3, 22, T_THEME); }
            cv_text_on(8, y + 4, &AF_S, num, T_MID, bg);
            cv_text_on(34, y + 4, &AF_S, c->used ? c->name[0] : "---", sel ? T_TEXT : T_SEC, bg);
            if (c->used && c->mode != ATMOS_SINGLE) cv_text_r(234, y + 4, &AF_S, c->name[1], T_MID, bg);
        }
        cv_text(8, 190, &AF_S, ui.menu != 4 ? "" : combi_saving ? "KNOB 3: SAVE" : "KNOB 3: LOAD", T_TEXT);
        cv_text(8, 214, &AF_S, "OCT+ OK   OCT- BACK", T_MID);
        cv_oy = 0;
        cv_blit(0, (uint32_t)top);
    }
}
