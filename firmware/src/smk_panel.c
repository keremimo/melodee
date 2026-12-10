/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * SMK-37 board layer: Copyright (C) 2026 M. Geisler (genkigenki/makkuro)
 * Melodee SMK-37 port: Copyright (C) 2026 Glenn Thomas Davis (glennonymous) */
/* SMK-37 panel extras (smk37-port.yaml buttons, faders, wheels, knobs.pages), main loop side; ui_input.c includes it.
 *
 * KNOB BANK: the selected part's sound on K5..K8: its first EDIT page; pressed again, its second (EDIT 1 / EDIT 2,
 *   or the engine's own first two), and back. Lit while the second shows.
 * FADER BANK: what the four faders set on parts 1..4: A LEVEL, B TONE (the engine's tone parameter: SID / PROPHET
 *   CUT, DRUM TONE, FM6 MLVL; the legacy engines' CUT, FREQ, BRIT, DCW, TOP, SHIFT; none on CZ-1 or a MIDI track),
 *   C SEND 1, D SEND 2 (into shared FX 1 / 2). Lit off bank A. A fader picks its value up (soft takeover): it
 *   changes nothing until it reaches the value the parameter has, after a bank change, a knob turn or a new sound
 *   too; the top bar shows the fader, its parameter and value (and PICK UP AT while it has not reached it).
 * < / >: the previous / next page of the page's own button (its tap, both ways); in the menu the previous / next row.
 * Wheels: self-calibrating (smk_wheels, after the Felucca layer); smk_play.c plays them.
 * KEY VELOCITY and BEND RANGE (the menu, ui_menu.c): kept with the favorites in row 4 (SAMPLE, retired: no
 *   preset reaches it), bytes 28..31 'S', 'K', 1, value (bits 0..2 KEY VELOCITY, 3..5 BEND RANGE); untagged: the
 *   defaults, DYNAMIC and +-2. The pads are the steps in reading order (smk_pad_grid: 1..8 the top row). */

/* --------------------------------------------------------------------------------------------- settings --- */
#define SMK_PREF_ROW 4u
#define SMK_PREF_BYTE 28u
static const char *const SMK_KV_NAME[KV_N] = {"DYNAMIC", "SOFT", "HARD", "FIXED 64", "FIXED 100", "FIXED 127"};
static uint32_t smk_pref_value(void)
{
    const uint8_t *p = favorites.factory[SMK_PREF_ROW] + SMK_PREF_BYTE;
    return p[0] == 'S' && p[1] == 'K' && p[2] == 1u ? p[3] : 0u;
}
static void smk_prefs_poll(void)                    /* the settings into the audio side (a load, a restore too) */
{
    uint32_t v = smk_pref_value(), kv = v & 7u, br = (v >> 3) & 7u;
    smk_keyvel = (uint8_t)(kv < KV_N ? kv : KV_DYNAMIC);
    smk_bend_ix = (uint8_t)(br < SMK_BEND_N ? br : 0u);
}
static void smk_pref_set(uint32_t kv, uint32_t br)  /* saved with the settings (menu_close) */
{
    uint8_t *p = favorites.factory[SMK_PREF_ROW] + SMK_PREF_BYTE;
    p[0] = 'S'; p[1] = 'K'; p[2] = 1u;
    p[3] = (uint8_t)((kv % KV_N) | (br % SMK_BEND_N) << 3);
    smk_prefs_poll();
}
static uint32_t smk_step(uint32_t v, int32_t s, uint32_t n)   /* the menu's way: KNOB 1 clamps, OCT+ (s 0) wraps */
{
    return s > 0 ? (v + 1u < n ? v + 1u : v) : s < 0 ? (v ? v - 1u : 0u) : (v + 1u) % n;
}

/* ------------------------------------------------------------------------------------------- KNOB BANK --- */
static uint32_t smk_edit_page(uint32_t nth)        /* the sound's nth visible EDIT page (nth 1: the first if none) */
{
    uint32_t i, k = 0, first = page_first(FAM_EDIT);
    for (i = 0; i < NPAGES; i++)
        if (PAGES[i].fam == FAM_EDIT && page_visible(i) && k++ == nth)
            return i;
    return first;
}
static int smk_on_second(void) { return !ui.home && !page_over && ui.page == smk_edit_page(1) && ui.page != smk_edit_page(0); }
static void smk_knob_bank(void)
{
    if (midi_track_only(TSEL))
        return;
    ui.page = (uint8_t)smk_edit_page(!ui.home && !page_over && ui.page == smk_edit_page(0) ? 1u : 0u);
    ui.fam_last[FAM_EDIT] = ui.page;
    ui.home = 0;
    page_entered();
    ui.force = 1;
}

/* ------------------------------------------------------------------------------------------------ < / > --- */
static uint32_t smk_btn_fam(uint32_t fam)          /* GLO's pages: the mixer and the GLO family (ui.c open_global) */
{
    return fam == FAM_TRK ? FAM_GLO : fam;
}
static void smk_page_step(int32_t d)
{
    uint32_t n, i = ui.page, fam;
    if (ui.home || page_over)
        return;
    fam = smk_btn_fam(cur_page()->fam);
    for (n = 0; n < NPAGES; n++) {
        i = (i + (d > 0 ? 1u : NPAGES - 1u)) % NPAGES;
        if (smk_btn_fam(PAGES[i].fam) == fam && page_visible(i))
            break;
    }
    if (i == ui.page)
        return;
    ui.page = (uint8_t)i;
    ui.fam_last[PAGES[i].fam] = ui.page;
    page_entered();
    ui.force = 1;
}

/* ---------------------------------------------------------------------------------------------- faders --- */
enum { FB_LEVEL, FB_TONE, FB_SEND1, FB_SEND2, FB_N };
static const char *const FB_NAME[FB_N] = {"A LEVEL", "B TONE", "C SEND 1", "D SEND 2"};
static uint8_t smk_fbank, smk_fb_caught;          /* the bank; bit i: fader i has picked its value up */
static int16_t smk_fb_last[4] = {-1, -1, -1, -1}, smk_fb_wrote[4];
static uint32_t smk_fader_param(uint32_t part)    /* the parameter fader part sets in this bank; P_COUNT: none */
{
    track_t *t = &trk[part];
    if (midi_track_only(t))
        return P_COUNT;
    if (smk_fbank == FB_LEVEL)
        return P_LEVEL;
    if (smk_fbank == FB_SEND1)
        return P_FXSEND;
    if (smk_fbank == FB_SEND2)
        return P_FXSEND2;
    for (uint32_t k = 0; k < 8u; k++) {
        const param_desc_t *d = track_desc(t, P_E0 + k);
        if (d && d->max > d->min && smk_tone_label(d->label))
            return P_E0 + k;
    }
    return P_COUNT;
}
static void smk_fader_bank(void)
{
    smk_fbank = (uint8_t)((smk_fbank + 1u) % FB_N);
    smk_fb_caught = 0;
    ui_say("FADER BANK ", FB_NAME[smk_fbank]);
}
static void smk_faders(void)
{
    char m[24], v[12];
    const char *unit;
    for (uint32_t i = 0; i < 4u && i < NPART; i++) {
        int32_t f = fm1_in.fader[i], cur, at, nv;
        uint32_t id = smk_fader_param(i), bit = 1u << i;
        const param_desc_t *d;
        if (fm1_in.frames < 200u || smk_fb_last[i] < 0) {   /* (the first readings settle) */
            smk_fb_last[i] = (int16_t)f;
            continue;
        }
        if (f == smk_fb_last[i])
            continue;
        int32_t was = smk_fb_last[i];
        smk_fb_last[i] = (int16_t)f;
        m[0] = (char)('1' + i); m[1] = ' '; m[2] = 0;
        if (id == P_COUNT) {
            ui_say(m, smk_fbank == FB_TONE ? "NO TONE" : "-");
            continue;
        }
        d = track_desc(&trk[i], id);
        cur = trk[i].p[id];
        if ((smk_fb_caught & bit) && cur != smk_fb_wrote[i])
            smk_fb_caught &= (uint8_t)~bit;              /* changed elsewhere: pick it up again */
        at = smk_fader_at(cur, d->min, d->max);          /* the value as a fader position */
        if (!(smk_fb_caught & bit) && smk_pickup(was, f, at))
            smk_fb_caught |= (uint8_t)bit;
        str_cpy(m + 2, d->label, sizeof m - 2);
        if (!(smk_fb_caught & bit)) {
            param_format(d, cur, v, &unit);
            str_cpy(m + str_len(m), " ", sizeof m - str_len(m));
            str_cpy(m + str_len(m), v, sizeof m - str_len(m));
            ui_say(m, f < at ? "  PICK UP ^" : "  PICK UP v");
            continue;
        }
        nv = smk_fader_value(f, d->min, d->max);
        if (nv != cur) {
            trk[i].p[id] = (int16_t)nv;
            motion_capture(&trk[i], id, trk[i].p[id]);
        }
        smk_fb_wrote[i] = trk[i].p[id];
        param_format(d, trk[i].p[id], v, &unit);
        str_cpy(m + str_len(m), " ", sizeof m - str_len(m));
        ui_say(m, v);
        ui.force = 1;
    }
}

/* ---------------------------------------------------------------------------------------------- wheels --- */
/* the wheels (mux C address 4 pitch, 5 mod), self-calibrating: the pitch wheel's rest is its centre (taken at
 * power-on, followed slowly while it rests), each range grows to what it has reached (one unit: raw ~445..640
 * pitch, ~474..629 mod). Pitch: -8192..8191 with a dead band around the centre; mod: 0..127, up (lower raw) more */
static void smk_wheels(void)
{
    enum { DEAD = 12, SPAN0 = 80, MOD_LO = 485, MOD_HI = 615 };
    static int32_t pc, plo, phi, mlo, mhi, rest;
    int32_t p = fm1_in.wheel[0], mo = fm1_in.wheel[1], d, b, mw;
    if (fm1_in.frames < 300u)
        return;
    if (!pc) {
        pc = p;
        plo = p - SPAN0;
        phi = p + SPAN0;
        mlo = mo < MOD_LO ? mo : MOD_LO;
        mhi = mo > MOD_HI ? mo : MOD_HI;
    }
    if (p < plo) plo = p;
    if (p > phi) phi = p;
    if (mo < mlo) mlo = mo;
    if (mo > mhi) mhi = mo;
    d = p - pc;
    if (d > -DEAD && d < DEAD) {
        b = 0;
        if (++rest > 200) {                             /* resting: the centre follows a slow drift */
            pc += d > 0 ? 1 : d < 0 ? -1 : 0;
            rest = 0;
        }
    } else {
        rest = 0;
        b = d > 0 ? (d - DEAD) * 8191 / (phi - pc - DEAD > 1 ? phi - pc - DEAD : 1)
                  : (d + DEAD) * 8192 / (pc - plo - DEAD > 1 ? pc - plo - DEAD : 1);
        b = clamp(b, -8192, 8191);
    }
    mw = mhi - mo <= DEAD ? 0 : (mhi - mo - DEAD) * 127 / (mhi - mlo - DEAD > 1 ? mhi - mlo - DEAD : 1);
    smk_bend14 = (int16_t)b;
    smk_modw = (uint8_t)clamp(mw, 0, 127);
}

/* ------------------------------------------------------------------------------------------------ input --- */
static int smk_btn_free(uint32_t id)               /* an SMK button keeps its job unless calibration gave it a label */
{
    for (uint32_t b = 0; b < NB; b++)
        if (panel.btn[b] == id)
            return 0;
    return 1;
}
/* ui_input, before the menu: the four SMK buttons; returns pressed without them */
static uint32_t smk_panel_input(uint32_t pressed, uint32_t lay)
{
    uint32_t mine = 0, id;
    for (id = SMK_BTN_KNOB_BANK; id <= SMK_BTN_RIGHT; id++)
        if (smk_btn_free(id))
            mine |= 1u << id;
    uint32_t p = pressed & mine;
    int32_t lr = (p >> SMK_BTN_RIGHT) & 1u ? 1 : (p >> SMK_BTN_LEFT) & 1u ? -1 : 0;
    if ((p >> SMK_BTN_FADER_BANK) & 1u)
        smk_fader_bank();
    if (ui.menu == 1u) {
        if (lr) {
            ui.menu_sel = (uint8_t)((ui.menu_sel + (lr > 0 ? 1u : MI_COUNT - 1u)) % MI_COUNT);
            ui.force = 1;
        }
    } else if (!ui.menu && !ui.confirm && !name_on() && !new_on() && !lay && !ui.ly) {
        if ((p >> SMK_BTN_KNOB_BANK) & 1u)
            smk_knob_bank();
        if (lr)
            smk_page_step(lr);
    }
    return pressed & ~mine;
}
