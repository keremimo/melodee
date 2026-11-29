/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Edit pad (Record kit's sheet, rec_ui.c: "Edit pad..." on a Pad that has a take): the take edited by its synth
 * (engine_t.rec_job, mod_abi3.h host 8: it reads, decodes and writes its own records; the firmware never looks
 * inside one). A sheet of its own under the take's level drawn as a strip (the synth's SCAN, read when the sheet
 * opens and after every change), the trim and the level marked on it:
 *   Start, End   KNOB 1 the trim (a step a 500th of the take, faster as it turns); OCT+ plays it
 *   Level        KNOB 1 in 0.5 dB (0: its peak at full scale); OCT+ plays it
 *   Normalize    the trim's peak to full scale
 *   Fade in, Fade out   KNOB 1 the length; OCT+ (its question) fades it into the recording
 *   Reverse      (its question) the take backwards
 *   Chop         KNOB 1 2, 4, 8 slices or At hits; OCT+ (its question): the trim cut onto the empty pads after it
 *   Apply trim   (its question) the trim's samples alone kept, the rest's room freed
 * Start, End and Level are heard as they turn (the pad struck plays them: the synth's HEAR) and written when the sheet
 * goes back to Record kit's (the header alone: its SAVE); the rest write a new recording at once (the old one plays
 * until it is replaced), a step each main loop pass (ED_FEED_MS: its progress in the sheet's corner), the card's rings
 * served meanwhile. The take's ring of Record kit (its 16 KB, idle while no take runs) is the synth's RAM for them;
 * the stage its new record's, as a take's. */
#define ED_FEED_MS 30u
#define ED_HEAR_MS 250u                                 /* the knobs still this long: the pad heard from the trim */
static const sheet_row_t SHEET_PADED[];
static void notes_audition(const uint8_t *nn, const uint8_t *vv, uint32_t count, int32_t pitch, uint32_t gate);
#if MELODEE_CARD_RINGS
static void rcd_tick(void);                             /* rec_card.c: the card's rings served */
#endif
static const uint16_t ED_FADE_MS[] = {2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000};
static const char *const ED_CHOP[] = {"2 slices", "4 slices", "8 slices", "At hits"};
enum { EDA_NONE, EDA_FIN, EDA_FOUT, EDA_REV, EDA_CHOP, EDA_CROP };
static struct {
    uint8_t on, job, ask, go, sheet, dirty, chop, fin, fout, hear, scanned;
    int32_t start, end, gain, s0, e0, g0;               /* the trim and the level now, as written */
    uint32_t n, rate, prog, t;
} ped;
/* the call's struct at the head of Record kit's take ring (kt.buf, the arena's: no RAM of its own), the jobs' RAM after
 * it */
#define PED_HEAD 176u
_Static_assert(sizeof(mod_edit_v3) <= PED_HEAD, "Edit pad's call in the ring's head");
#define PE (*(mod_edit_v3 *)(void *)kt.buf)
static int ped_ok(void)                                 /* the synth edits its records and is in SRAM */
{
    uint32_t e = eng_idx(trk[ks.trk].eng_req);
    return !mod_idle(e) && ENGINES[e]->rec_job;
}
static int32_t ped_call(uint32_t op)
{
    uint32_t e = eng_idx(trk[ks.trk].eng_req);
    if (mod_idle(e) || !ENGINES[e]->rec_job) return -(int32_t)MOD3_TK_FLASH;
    PE.slot = ks.slot; PE.pad = ks.pad;
    PE.start = ped.start; PE.end = ped.end; PE.gain = ped.gain;
    PE.mem = (uint8_t *)(void *)kt.buf + PED_HEAD; PE.mem_n = kt.cap * 2u - PED_HEAD;
    return MOD_MAIN(e, ENGINES[e]->rec_job(&PE, op));
}
static uint8_t ped_on(void) { return ped.on; }
static void ped_release(void)                           /* Record kit's RAM given back: the synth lets go first */
{
    if (ped.on) { if (ped.job) (void)ped_call(MOD3_ED_ABORT); (void)ped_call(MOD3_ED_DROP); }
    ped.on = ped.job = ped.ask = 0;
}
static int ped_sheet_is(const sheet_row_t *r) { return r == SHEET_PADED; }
static int ped_sheet_on(void) { return pop.on == POP_SHEET && pop.rows == SHEET_PADED; }
static void ped_sheet(uint32_t sel)
{
    char t[12];
    str_cpy(t, pads_name(&trk[ks.trk], ks.pad), sizeof t);
    sheet_open(t, "", SHEET_PADED, 9u);
    pop.sel = (uint8_t)sel;
}
/* the sheet's corner: a job's word and its progress, else the take's length */
static void ped_sub(void)
{
    static const char *const W[] = {"", "", "", "Reading", "Saving", "Reading", "Reversing", "Fading", "Trimming", "Chopping"};
    char *b = pop.sub;
    if (!ped_sheet_on()) return;
    if (ped.job && ped.job < sizeof W / sizeof W[0] && W[ped.job][0]) {
        str_cpy(b, W[ped.job], 12);
        uint32_t l = str_len(b);
        b[l] = ' ';
        fmt_int(b + l + 1u, (int32_t)(ped.prog / 10u));
        str_cpy(b + str_len(b), "%", 2);
    } else {
        fmt_fix(b, (int32_t)(ped.rate ? ped.n * 10u / ped.rate : 0u), 1);
        str_cpy(b + str_len(b), " s", 3);
    }
}
/* a job begun (MOD3_ED_*): 0, or refused (its word on the screen) */
static void ped_said(uint32_t op, int32_t r)
{
    ui_message(r == -(int32_t)MOD3_TK_ROOM ? (op == MOD3_ED_CHOP ? "NO EMPTY PADS" : "NO ROOM") : "NOT SAVED");
}
static void ped_begin(uint32_t op)
{
    if (op != MOD3_ED_HEAR && op != MOD3_ED_SCAN && op != MOD3_ED_NORM && transport_busy()) { ui_message("STOP FIRST"); return; }
    if (ped.job) (void)ped_call(MOD3_ED_ABORT);
    ped.job = (uint8_t)op;
    ped.prog = 0;
    int32_t r = ped_call(op);
    if (r == MOD3_ED_MORE || r == MOD3_ED_WAIT) return;
    ped.job = 0;
    if (r < 0) { ped_said(op, r); return; }
    ped.job = (uint8_t)op;                              /* (done at once: its end below) */
    ped.prog = 1000;
}
static void ped_strike(void)                            /* the pad heard (the synth plays it from the trim: HEAR) */
{
    uint8_t nn = (uint8_t)pads_note(&trk[ks.trk], ks.pad), vv = 110;
    notes_audition(&nn, &vv, 1, 0, 0);
}
/* a job's end: what it found or made */
static void ped_done(uint32_t op)
{
    if (op == MOD3_ED_SCAN) {
        ped.scanned = 1;
        ped.gain = ped.g0 = PE.gain;
        if (!ped.hear) ped.hear = 1, ped.t = fm1_ms - ED_HEAR_MS;   /* (the strikes play the trim from now on) */
    } else if (op == MOD3_ED_HEAR) {
        if (ped.hear == 2) ped_strike();
        ped.hear = 0;
    } else if (op == MOD3_ED_NORM) {
        ped.gain = PE.gain;
        ped.hear = 2;
        ped.t = fm1_ms - ED_HEAR_MS;
    } else if (op == MOD3_ED_SAVE) {
        ped.s0 = ped.start; ped.e0 = ped.end; ped.g0 = ped.gain;
    } else {                                            /* a new recording: read again */
        if (op == MOD3_ED_CHOP) {
            uint32_t m = PE.made, k = 0;
            while (m) k += m & 1u, m >>= 1;
            char b[24];
            str_cpy(b, "CHOPPED ONTO ", 24);
            fmt_int(b + str_len(b), (int32_t)k);
            str_cpy(b + str_len(b), k == 1u ? " PAD" : " PADS", 6);
            ui_message(b);
        }
        if (op == MOD3_ED_CROP || op == MOD3_ED_REVERSE) { ped.start = PE.start; ped.end = PE.end; }
        (void)ped_call(MOD3_ED_INFO);
        ped.n = PE.n;
        ped.s0 = PE.start; ped.e0 = PE.end;       /* (the new record plays all of itself: a trim left is saved) */
        ped.scanned = 0;
        ped_begin(MOD3_ED_SCAN);
    }
}
static int32_t ped_unit(void) { int32_t u = (int32_t)(ped.n / 500u), ms = (int32_t)(ped.rate / 1000u); return u > ms ? u : ms; }
static void ped_heard(void) { ped.hear = 2; ped.t = fm1_ms; }
/* ---- the rows ---- */
static void ped_time(char *b, int32_t s)
{
    int32_t ms = ped.rate ? (int32_t)((uint32_t)s * 1000u / ped.rate) : 0;
    fmt_fix(b, ms, 3);
    str_cpy(b + str_len(b), " s", 3);
}
static void ped_start_v(char *b) { ped_time(b, ped.start); }
static void ped_end_v(char *b) { ped_time(b, ped.end); }
static void ped_start_turn(int32_t s)
{
    if (!ped.scanned) return;
    ped.start = clamp(ped.start + accel(EN_K1, s, 1000) * ped_unit(), 0, ped.end - (int32_t)(ped.rate / 100u));
    if (ped.start < 0) ped.start = 0;
    ped_heard();
}
static void ped_end_turn(int32_t s)
{
    if (!ped.scanned) return;
    ped.end = clamp(ped.end + accel(EN_K1, s, 1000) * ped_unit(), ped.start + (int32_t)(ped.rate / 100u), (int32_t)ped.n);
    ped_heard();
}
static void ped_gain_v(char *b)
{
    if (ped.gain > 0) { b[0] = '+'; b++; }
    fmt_fix(b, ped.gain, 1);
    str_cpy(b + str_len(b), " dB", 4);
}
static void ped_gain_turn(int32_t s) { if (ped.scanned) { ped.gain = clamp(ped.gain + (s > 0 ? 5 : -5), -240, 240); ped_heard(); } }
static void ped_hear_act(void) { ped_heard(); ped.t = fm1_ms - ED_HEAR_MS; ped_sheet(pop.sel); }
static void ped_norm(void) { ped_begin(MOD3_ED_NORM); ped_sheet(3); }
static void ped_ms(char *b, uint32_t ms)
{
    if (ms >= 1000u) { fmt_fix(b, (int32_t)(ms / 100u), 1); str_cpy(b + str_len(b), " s", 3); }
    else { fmt_int(b, (int32_t)ms); str_cpy(b + str_len(b), " ms", 4); }
}
static void ped_fin_v(char *b) { ped_ms(b, ED_FADE_MS[ped.fin]); }
static void ped_fout_v(char *b) { ped_ms(b, ED_FADE_MS[ped.fout]); }
static void ped_fin_turn(int32_t s) { ped.fin = (uint8_t)clamp(ped.fin + (s > 0 ? 1 : -1), 0, (int32_t)(sizeof ED_FADE_MS / 2u) - 1); }
static void ped_fout_turn(int32_t s) { ped.fout = (uint8_t)clamp(ped.fout + (s > 0 ? 1 : -1), 0, (int32_t)(sizeof ED_FADE_MS / 2u) - 1); }
static void ped_chop_v(char *b) { str_cpy(b, ED_CHOP[ped.chop % 4u], 10); }
static void ped_chop_turn(int32_t s) { ped.chop = (uint8_t)clamp(ped.chop + (s > 0 ? 1 : -1), 0, 3); }
/* the destructive rows: their question first (CF_PAD_EDIT, ped_question), then the job (ped_answer) */
static void ped_ask(uint32_t a)
{
    if (!ped.scanned) return;
    if (transport_busy()) { ui_message("STOP FIRST"); ped_sheet(pop.sel); return; }
    ped.sheet = pop.sel;
    ped.ask = (uint8_t)a;
    confirm_open(CF_PAD_EDIT, a);
}
static void ped_ask_fin(void) { ped_ask(EDA_FIN); }
static void ped_ask_fout(void) { ped_ask(EDA_FOUT); }
static void ped_ask_rev(void) { ped_ask(EDA_REV); }
static void ped_ask_chop(void) { ped_ask(EDA_CHOP); }
static void ped_ask_crop(void) { ped_ask(EDA_CROP); }
static void ped_question(uint32_t a, char *q, char *b)  /* (ui_draw.c's question) */
{
    static const char *const Q[] = {"", "FADE IN?", "FADE OUT?", "REVERSE PAD?", "", "APPLY TRIM?"};
    if (a == EDA_CHOP) {
        str_cpy(q, ped.chop == 3u ? "CHOP AT HITS?" : "CHOP INTO ", 24);
        if (ped.chop < 3u) { fmt_int(q + str_len(q), (int32_t)(2u << ped.chop)); str_cpy(q + str_len(q), "?", 2); }
        str_cpy(b, "Onto the empty pads after it", 32);
    } else {
        str_cpy(q, Q[a % 6u], 24);
        str_cpy(b, a == EDA_CROP ? "The rest of the take goes" : "Written into the recording", 32);
    }
}
static void ped_answer(uint32_t a)                      /* (ui_input.c: the question's yes) */
{
    ped.go = (uint8_t)a;
}
static const sheet_row_t SHEET_PADED[] = {
    {"Start", ped_start_v, ped_start_turn, ped_hear_act, 0}, {"End", ped_end_v, ped_end_turn, ped_hear_act, 0},
    {"Level", ped_gain_v, ped_gain_turn, ped_hear_act, 0}, {"Normalize", 0, 0, ped_norm, 0},
    {"Fade in", ped_fin_v, ped_fin_turn, ped_ask_fin, CF_PAD_EDIT}, {"Fade out", ped_fout_v, ped_fout_turn, ped_ask_fout, CF_PAD_EDIT},
    {"Reverse", 0, 0, ped_ask_rev, CF_PAD_EDIT}, {"Chop", ped_chop_v, ped_chop_turn, ped_ask_chop, CF_PAD_EDIT},
    {"Apply trim", 0, 0, ped_ask_crop, CF_PAD_EDIT}};

/* Record kit's "Edit pad...": the Pad's take read, its sheet open */
static void ped_open(void)
{
    if (kt.state != KT_OFF || ks.load || !kt.buf) return;
    if (!kt_taken()) { ui_message("NOTHING RECORDED"); kt_sheet(pop.sel); return; }
    if (!ped_ok()) { ui_message("NOT EDITABLE"); kt_sheet(pop.sel); return; }
    memset(&ped, 0, sizeof ped);
    memset(&PE, 0, sizeof PE);
    if (ped_call(MOD3_ED_INFO) != MOD3_ED_DONE) { ui_message("NOT EDITABLE"); kt_sheet(pop.sel); return; }
    ped.n = PE.n; ped.rate = PE.rate ? PE.rate : FS;
    ped.start = ped.s0 = PE.start; ped.end = ped.e0 = PE.end;
    ped.fin = 2; ped.fout = 4;
    ped.on = 1;
    ped_sheet(0);
    ped_begin(MOD3_ED_SCAN);
}
/* the sheet gone: its trim and level written (the transport stopped first), the synth let go, Record kit's again */
static int ped_leave(void)
{
    if (ped.job) return 0;
    if (ped.scanned && (ped.start != ped.s0 || ped.end != ped.e0 || ped.gain != ped.g0)) {
        if (transport_busy()) { transport_req = 2; return 0; }
        ped.s0 = ped.start; ped.e0 = ped.end; ped.g0 = ped.gain;
        ped_begin(MOD3_ED_SAVE);
        if (ped.job) return 0;
    }
    (void)ped_call(MOD3_ED_DROP);
    ped.on = 0;
    kh.news = 0;
    kt_sheet(KR_EDIT);
    return 1;
}
/* the main loop while Edit pad is open (kit_rec_step): the job's steps, the card served between them, the question,
 * the audition */
static void ped_poll(void)
{
    if (ped.ask && !ui.confirm) {                       /* the question answered */
        uint32_t a = ped.ask, go = ped.go;
        ped.ask = ped.go = 0;
        ped_sheet(ped.sheet);
        if (go == a) {
            uint32_t fin = ED_FADE_MS[ped.fin] * (ped.rate / 1000u), fout = ED_FADE_MS[ped.fout] * (ped.rate / 1000u);
            PE.a = a == EDA_FIN ? (int32_t)fin : a == EDA_CHOP ? (ped.chop < 3u ? (int32_t)(2u << ped.chop) : 0) : 0;
            PE.b = a == EDA_FOUT ? (int32_t)fout : 0;
            ped_begin(a == EDA_REV ? MOD3_ED_REVERSE : a == EDA_CHOP ? MOD3_ED_CHOP : a == EDA_CROP ? MOD3_ED_CROP : MOD3_ED_FADE);
        }
    }
    if (ped.ask) return;
    if (ped.job) {
        uint32_t t0 = fm1_ms, op = ped.job;
        int32_t r = ped.prog == 1000u ? MOD3_ED_DONE : MOD3_ED_MORE;
        while (r != MOD3_ED_DONE && fm1_ms - t0 < ED_FEED_MS) {
            r = ped_call(MOD3_ED_STEP);
            if (r < 0) break;
#if MELODEE_CARD_RINGS
            if (r == MOD3_ED_WAIT) rcd_tick();
#endif
        }
        ped.prog = PE.prog;
        if (r < 0) { ped.job = 0; ped_said(op, r); if (op != MOD3_ED_SCAN) ped_begin(MOD3_ED_SCAN); }
        else if (r == MOD3_ED_DONE) { ped.job = 0; ped_done(op); }
        ped_sub();
        return;
    }
    if (!ped_sheet_on()) { (void)ped_leave(); return; }
    if (ped.hear && fm1_ms - ped.t >= ED_HEAR_MS) ped_begin(MOD3_ED_HEAR);
    ped_sub();
}
/* the strip over the sheet's card: the take's level a column (its trim in the track's colour, the rest dim), the trim's
 * ends marked; a job's progress as a line under it */
static uint32_t ped_sig(void)
{
    uint32_t s = ped.prog * 7u + (uint32_t)ped.start * 3u + (uint32_t)ped.end + ped.scanned * 977u + ped.job * 131u;
    for (uint32_t i = 0; kt.buf && i < MOD3_ED_PEAKS; i += 4u) s = s * 33u + PE.peaks[i];
    return s;
}
static void ped_wave_draw(int32_t y, int32_t h)
{
    int32_t mid = h / 2, xs = ped.n ? (int32_t)((uint32_t)ped.start * (BOX_W - 4u) / ped.n) + 2 : 2,
            xe = ped.n ? (int32_t)((uint32_t)ped.end * (BOX_W - 4u) / ped.n) + 2 : BOX_W - 2;
    if (h < 24 || !kt.buf) return;
    for (uint32_t band = 0; band < (uint32_t)h; band += CV_MAX / BOX_W) {
        cv_begin_band(BOX_W, (uint32_t)h, T_BG, band);
        cv_rrect(0, 0, BOX_W, h, 10, T_SURF, T_BG);
        for (uint32_t c = 0; ped.scanned && c < MOD3_ED_PEAKS; c++) {
            int32_t x = 2 + (int32_t)c * 2, a = (int32_t)PE.peaks[c] * (mid - 6) / 255 + 1;
            cv_rect(x, mid - a, 2, 2 * a, x >= xs && x < xe ? T_THEME : T_DIM);
        }
        if (ped.scanned) {
            cv_rect(xs, 4, 1, h - 8, T_ACCENT);
            cv_rect(xe - 1, 4, 1, h - 8, T_ACCENT);
        }
        if (ped.job && ped.job != MOD3_ED_HEAR)
            cv_rect(8, h - 5, (int32_t)((BOX_W - 16u) * ped.prog / 1000u), 2, T_ACCENT);
        cv_blit_band(BOX_X, (uint32_t)y);
    }
}
