/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Record kit: the sound's sheet on a track whose synth records its pads (mod_schema.h MOD3_PD_RECORD: its kits' pad
 * records, rec_store.c; a take streamed into a pad's record by the synth as it comes, engine_t.rec_stream), "Record
 * kit..." opens the kit's own sheet:
 *   Pad          KNOB 1 (or OCT+) the pad the next take goes to
 *   Source       KNOB 1: USB (the computer's or the phone's playback), a track (its output after its level, as the
 *                four-track USB capture takes it) or Master (the mix before MASTER, as the stereo capture, in mono).
 *                Neither offers the sound the take is for: a track playing the kit recorded into is not a source, and
 *                Master leaves such tracks out while its take may run (they fall silent), so no pad feeds itself
 *   Record       OCT+: it waits for audio from the computer or the phone on USB; the take starts at the first hit
 *                and ends at 150 ms of silence, or when the RAM it is encoded into is full ("Full": as long as the
 *                arena has room, so a track that leaves its synth unloaded gives a longer one); it is written once it
 *                has ended and kept at once (the keys play it). From a track or Master it is "Ready" once the store
 *                is: OCT+ starts it there and then, PLAY starts it with the transport, or the first hit does; OCT+
 *                ends it, or STOP (one PLAY started), or the pad held to start it let go; no silence ends it. The
 *                transport stops before it is written
 *   From card    (an m-card with WAV files: MELODEE_SD) KNOB 1 picks a file, OCT+ makes it the Pad's take: read,
 *                mixed to mono and resampled to FS as it is fed to the synth, as a take from USB is (card.c card_wav_*)
 *   Clear pad    the pad's take gone (red)
 *   Delete kit   the whole kit, after its question
 * A pad struck while the sheet is open (a key, an SMK-37 pad, a note from MIDI in) plays its take and becomes the
 * Pad; held KT_HOLD_MS it is Record's OCT+ too. The track plays the kit recorded into while the sheet is open: its
 * own, or the first empty kit (the track's kit back when the sheet goes without a take kept). The transport stays
 * stopped; the take's ring and the RAM it is encoded into are borrowed from the audio arena while the sheet is open
 * (kit_rec_poll gives them back when the sheet goes), and the main loop feeds the synth from the ring while the take is
 * recorded. The card alone redraws as its values change (sheet_draw's sig): no page under it. */
#define KT_HOLD_MS 500u
#define KT_FEED 2048u                                   /* samples a call to the synth, at most */
#define KT_FEED_MS 30u                                  /* a poll feeds until caught up or this long (a frame that draws
                                                         * the card takes ~100 ms: 4096 samples a poll fell behind) */
#define KT_RING 16384u                                  /* the take's ring (bytes): 186 ms the main loop may fall behind */
#define KT_SPARE 4096u                                  /* arena bytes left free beside the take's stage */
static struct { uint8_t on, slot, pad, saving, msg, trk, held, stop, prep, load, wav, src, hrec, snd, sndw, made; int16_t prev; uint32_t t, f, fed; } ks;
                                                  /* made: 1 + the card kit the sheet made as it opened (gone again if
                                                   * it goes with nothing kept) */
enum { KR_PAD, KR_SRC, KR_REC, KR_SND, KR_CARD };                  /* the sheet's rows (Clear pad, Delete kit after them) */
#define KR_EDIT (KT_CARD() ? KR_CARD + 1u : KR_CARD)    /* Edit pad... (Clear pad, Delete kit after it) */
#if MELODEE_SD
static int card_ready(void);                            /* card.c */
static uint32_t card_wav_n(void);
static void card_wav_name(uint32_t i, char *b, uint32_t cap);
static int card_wav_open(uint32_t i);
static int32_t card_wav_pull(int16_t *out, uint32_t max);
static void card_wav_close(void);
static const char *card_said;
#define KT_CARD() card_ready()
#else
#define KT_CARD() 0
#define card_wav_close() ((void)0)
#endif
enum { KLD_OFF, KLD_PREP, KLD_FEED, KLD_END };              /* ks.load: From card's take (kit_rec_poll) */
/* the sheet's track struck (input_on / input_off, the audio ISR's or the UI's): the drum, when, still down */
static volatile struct { uint8_t note, down, news, rel, rels; uint32_t t; } kh;   /* (rel: a note let go: its pad
                                                  * the last struck one's, the press ends: kit_rec_poll) */
static const sheet_row_t SHEET_KIT[], SHEET_KITC[];
static uint32_t kt_rows(int card);                     /* (below the sheets: their rows) */
#define KS_PAR 10u                                      /* Sound's rows from the synth, at most (its rec_par) */
static sheet_row_t ks_rows[1u + KS_PAR];                /* Sound: the Pad, then the synth's rows */
static char ks_lab[KS_PAR][MOD3_RP_TEXT];
static uint8_t ped_on(void);                            /* rec_edit_ui.c: Edit pad is open */
static int kt_sheet_on(void)
{
    return (pop.on == POP_SHEET && (pop.rows == SHEET_KIT || pop.rows == SHEET_KITC || pop.rows == ks_rows)) || ped_on();
}
static int32_t kt_par(uint32_t row, int32_t turn, char *label, char *value);
/* the kit track t records into: its KIT 1..8 record, a card kit's (MOD3_NREC + slot), -1 none */
static int32_t kt_kit_of(const track_t *t)
{
#if MELODEE_CARD_RINGS
    int32_t c = rck_of(t);
    if (c >= 0) return (int32_t)MOD3_NREC + c;
#endif
    return pads_rec(t);
}
static void kit_rec_hear(const track_t *t, uint32_t note, uint32_t vel)
{
    if (!ks.on || t != &trk[ks.trk] || kt_kit_of(t) < 0)
        return;
    if (vel) { kh.note = (uint8_t)note; kh.t = fm1_ms; kh.down = 1; kh.news = 1; kh.rels = 0; }
    else { kh.rel = (uint8_t)note; kh.rels = 1; }
}
static const pads_c_t *kt_pads(void) { return pads_of(&trk[ks.trk]); }
static void kt_kit(int32_t kit)                         /* the sheet's track to this kit (its synth's selector) */
{
    track_t *t = &trk[ks.trk];
    const pads_c_t *c = kt_pads();
    if (c && c->sel < P_COUNT) t->p[c->sel] = (int16_t)kit;
    load_extend(t);
}
static int32_t kt_value(uint32_t u) { const pads_c_t *c = kt_pads(); return c ? c->rec0 + (int32_t)u : 0; }
static uint32_t kt_slot(void) { return ks.slot * MOD3_RPAD + ks.pad; }   /* the Pad's record (a card kit's: past
                                                  * MOD3_NSMP, rec_card.c) */
static int kt_taken(void)                               /* the Pad has a take */
{
#if MELODEE_CARD_RINGS
    if (REC_CARD_SLOT(kt_slot())) return rec_cpad_tab[kt_slot() - MOD3_NSMP].head != 0;
#endif
    return rec_tab[kt_slot()].n != 0;
}
static void kt_sheet(uint32_t sel)
{
    char t[12];
    const track_t *k = &trk[ks.trk];
    const pads_c_t *c = kt_pads();
    if (!rec_name(ks.slot, t, 12)) {                     /* (no name: the selector's name for it, "KIT 1") */
        const param_desc_t *d = c && c->sel >= P_E0 && c->sel < P_E0 + 8u ? track_desc(k, c->sel) : 0;
        int32_t v = kt_value(ks.slot);
        str_cpy(t, d && d->fmt == F_ENUM && d->names && v >= d->min && v <= d->max ? d->names[v] : "", 6);
    }
    if (KT_CARD()) sheet_open(t, "record", SHEET_KITC, kt_rows(1));
    else sheet_open(t, "record", SHEET_KIT, kt_rows(0));
    pop.sel = (uint8_t)sel;
}
/* the synth's rec_stream (MOD3_TS_*): MOD3_TK_* */
static uint32_t kt_stream(const int16_t *x, uint32_t n, uint32_t op)
{
    uint32_t e = eng_idx(trk[ks.trk].eng_req);
    const engine_t *g = ENGINES[e];
    return mod_idle(e) || !g->rec_stream ? MOD3_TK_FLASH : MOD_MAIN(e, g->rec_stream(ks.slot, ks.pad, x, n, op));
}
/* a take begun (Preparing, Waiting) or going on: dropped, its record never published */
static void kt_stop(void)
{
    uint8_t st = kt.state;
    kt.state = KT_OFF;
    kt.cue = 0;
    ks.hrec = 0;
    if (st == KT_ARMED || st == KT_REC || st == KT_DONE || ks.load == KLD_FEED || ks.load == KLD_END)
        (void)kt_stream(0, 0, MOD3_TS_ABORT);
    if (ks.load >= KLD_FEED) card_wav_close();
    ks.load = KLD_OFF;
    ks.saving = 0;
}
static void ped_release(void);                          /* rec_edit_ui.c */
#if MELODEE_CARD_RINGS
/* the card kit the sheet made as it opened, still empty: gone (the track back to the kit before) */
static void kt_unmake(void)
{
    uint32_t c = ks.made ? ks.made - 1u : MOD3_NCKIT, p = 0;
    ks.made = 0;
    if (c >= MOD3_NCKIT) return;
    while (p < MOD3_RPAD && !rec_cpad_tab[c * MOD3_RPAD + p].head) p++;
    if (p < MOD3_RPAD) return;
    if (rck_of(&trk[ks.trk]) == (int32_t)c) kt_kit(ks.prev);
    (void)rck_delete(c);
}
#endif
static void kt_release(void)
{
    kt_stop();
    ped_release();
    UA_MEMORY_GUARD_OFF();
    kt.buf = 0;
    rec_take_stage(0, 0);
    resource_release(RES_KIT_TAKE);
    resource_release(RES_KIT_STAGE);
    UA_MEMORY_GUARD_ON();
    (void)kt_par(ks.snd || ks.sndw ? MOD3_RP_COMMIT : MOD3_RP_DROP, 0, 0, 0);
    ks.snd = ks.sndw = 0;
    ks.on = 0;
    take_src = take_mute = 0;
    if (ks.prev && !rec_used(ks.slot) && pads_rec(&trk[ks.trk]) == (int32_t)ks.slot)
        kt_kit(ks.prev);                                /* nothing kept: the kit it played before */
#if MELODEE_CARD_RINGS
    kt_unmake();
#endif
}
/* Source: 0 USB, k + 1 track k, TAKE_MASTER the mix (mix.c take_src). The tracks playing the kit recorded into (the
 * sheet's own always): no source of the take (Master leaves them out: take_mute) */
static uint32_t kt_mask(void)
{
    uint32_t m = 1u << ks.trk;
    for (uint32_t k = 0; k < trk_parts(); k++)
        if (kt_kit_of(&trk[k]) == (int32_t)ks.slot) m |= 1u << k;
    return m;
}
static int kt_src_ok(uint32_t v)
{
    if (!v || v == TAKE_MASTER) return 1;
    return v - 1u < trk_parts() && trk[v - 1u].engine != ENGI_MIDI && !((kt_mask() >> (v - 1u)) & 1u);
}
static void kt_src_v(char *b)
{
    if (!ks.src) str_cpy(b, "USB", 10);
    else if (ks.src == TAKE_MASTER) str_cpy(b, "Master", 10);
    else { str_cpy(b, "Track ", 10); b[6] = (char)('0' + ks.src); b[7] = 0; }
}
static void kt_src_turn(int32_t s)
{
    if (kt.state != KT_OFF || ks.load) return;          /* (a take's source stays its own) */
    uint32_t v = ks.src;
    do v = (v + (s > 0 ? 1u : TAKE_MASTER)) % (TAKE_MASTER + 1u); while (!kt_src_ok(v));
    ks.src = (uint8_t)v;
}
static void kt_src_act(void) { kt_src_turn(1); kt_sheet(KR_SRC); }
/* the take's tap as the sheet stands: the mix's lane and the tracks it leaves out while a take from a track or the mix
 * may run (kit_rec_poll, after each pass) */
static void kt_tap_sync(void)
{
    uint32_t on = ks.on && kt.lane && (kt.state == KT_ARMED || kt.state == KT_REC);
    take_src = (uint8_t)(on ? ks.src : 0u);
    take_mute = (uint8_t)(on && ks.src == TAKE_MASTER ? kt_mask() : 0u);
}
/* a take from a track or the mix: started now (no pre-roll), or ended (the main loop writes what came) */
static void kt_now(void)
{
    fm1_irq_off();
    kt.w = 0; kt.n = kt.r = 0; kt.ri = 0; kt.over = 0; kt.quiet = 0; kt.cue = 0;
    kt.state = KT_REC;
    fm1_irq_on();
}
static void kt_end(void)
{
    fm1_irq_off();
    if (kt.state == KT_REC) kt.state = KT_DONE;
    fm1_irq_on();
}
/* PLAY on the sheet, from a track or the mix (ui_input.c): the transport, a take Ready started with it; 0 not ours */
static int kit_rec_play(void)
{
    if (!ks.on || !kt_sheet_on() || !ks.src || ks.load || kt.state == KT_PREP) return 0;
    if (transport_busy()) { transport_req = 2; return 1; }
    if (kt.state == KT_ARMED) kt.cue = 1;
    transport_req = 1;
    return 1;
}
/* the take's RAM, borrowed from the arena while the sheet is open: its ring (kt.buf, kt.cap: the cache's RAM first,
 * only the CPU touches it) and its stage (a card kit's: rcd_stage_n bytes of SRAM, SPI1's DMA does not reach the
 * cache's; else the widest room left, at least 16 KB: both orders tried). 0: none (nothing kept) */
#define KT_CACHE_ONLY (((1u << RESOURCE_BANKS) - 1u) & ~(1u << RESOURCE_CACHE_BANK))
static uint32_t kt_room(void)
{
    uint32_t r = resource_room(0) & ~3u;
    return r > KT_SPARE ? r - KT_SPARE : 0u;
}
static void *kt_ring(uint32_t *b)
{
    void *p;
    *b = KT_RING;
    if ((p = resource_allocate_impl(RES_KIT_TAKE, *b, 0, KT_CACHE_ONLY)) != 0) return p;
    if ((p = resource_allocate(RES_KIT_TAKE, *b)) != 0) return p;
    return resource_allocate(RES_KIT_TAKE, *b /= 2u);
}
static int kt_mem_try(int card);
static int kt_mem(int card)                         /* (short: the card kits' idle rings given back, once more) */
{
    if (kt_mem_try(card)) return 1;
#if MELODEE_CARD_RINGS
    if (rcd_idle_free()) return kt_mem_try(card);
#endif
    return 0;
}
static int kt_mem_try(int card)
{
    void *p = 0, *q = 0;
    uint32_t b = KT_RING, room = 0;
    UA_MEMORY_GUARD_OFF();
#if MELODEE_CARD_RINGS
    if (card) {
        room = rcd_stage_n();
        if ((q = resource_allocate_impl(RES_KIT_STAGE, room, 0, 1u << RESOURCE_CACHE_BANK)) != 0) p = kt_ring(&b);
    } else
#endif
    {
        (void)card;
        if ((p = kt_ring(&b)) != 0 && (room = kt_room()) >= 16384u)
            q = resource_allocate(RES_KIT_STAGE, room);
        if (!q) {                                       /* (the ring took the widest room: the stage first) */
            resource_release(RES_KIT_TAKE);
            p = 0;
            if ((room = kt_room()) >= 16384u + KT_RING / 2u && (q = resource_allocate(RES_KIT_STAGE, room - KT_RING / 2u)) != 0)
                room -= KT_RING / 2u, p = kt_ring(&b);
        }
    }
    if (!p || !q) { resource_release(RES_KIT_TAKE); resource_release(RES_KIT_STAGE); p = q = 0; }
    UA_MEMORY_GUARD_ON();
    if (!p) return 0;
    rec_take_stage(q, room);
    kt.buf = p;
    kt.cap = b / 2u;
    return 1;
}
static void kit_rec_open(void)
{
    const pads_c_t *c = pads_of(TSEL);
    int32_t kit = c && c->sel < P_COUNT ? TSEL->p[c->sel] : 0, r = pads_rec(TSEL), made = -1;
    uint32_t u = 0, n = c ? c->nrec : 0u;
    if (transport_busy()) { ui_message("STOP FIRST"); return; }
    if (!c || !(c->flags & MOD3_PD_RECORD) || !n) return;
#if MELODEE_CARD_RINGS
    if (rck_of(TSEL) >= 0) {                            /* a card kit: its own (its folder there) */
        uint32_t ck = (uint32_t)rck_of(TSEL);
        if (!rck_ready(ck)) { ui_say("CARD KIT MISSING", rck_name(ck)); return; }
        r = (int32_t)(MOD3_NREC + ck);
    } else if (card_ready() && (made = rck_new()) >= 0)
        r = (int32_t)(MOD3_NREC + (uint32_t)made);      /* a card in: always a card kit (takes as long as the card) */
#endif
    if (r >= 0) u = (uint32_t)r;
    else while (u < n && rec_used(u)) u++;              /* (a pad the audio does not list is still the kit's) */
    if (r < 0 && u >= n) { ui_message("8 KITS IN USE"); return; }   /* (a card kit's u: past them) */
    ks.trk = (uint8_t)song.sel; ks.prev = 0; ks.made = (uint8_t)(made + 1);
    if (r != (int32_t)u || made >= 0) {                 /* the keys play the kit recorded into (the kit before: ks.prev) */
        ks.prev = (int16_t)kit;
        kt_kit(c->rec0 + (int32_t)u);
    }
    int card = 0, ok;
#if MELODEE_CARD_RINGS
    card = u >= MOD3_NREC;                              /* a card kit's take: a small stage, the rest on the card */
#endif
    (void)eng_state_prepare(TSEL);                      /* its part in the arena before the take's */
    ok = kt_mem(card);
#if MELODEE_CARD_RINGS
    if (!ok && !card && card_ready() && (made = rck_new()) >= 0) {   /* no room for a take into RAM: the card's */
        ks.prev = (int16_t)kit;
        ks.made = (uint8_t)(made + 1);
        u = MOD3_NREC + (uint32_t)made;
        kt_kit(c->rec0 + (int32_t)u);
        (void)eng_state_prepare(TSEL);
        card = 1;
        if ((ok = kt_mem(1)) != 0) ui_say("TAKES GO TO CARD", rck_name((uint32_t)made));
    }
#endif
    if (!ok) {
        if (ks.prev || ks.made) kt_kit(ks.prev);
#if MELODEE_CARD_RINGS
        kt_unmake();
#endif
        ui_message("NO MEMORY");
        return;
    }
    kt.state = KT_OFF;
    ks.slot = (uint8_t)u; ks.pad = 0; ks.msg = MOD3_TK_NONE; ks.saving = 0; ks.hrec = 0;
    kh.news = kh.down = kh.rels = 0; ks.held = 1;
    ks.on = 1;
    if (!kt_src_ok(ks.src)) ks.src = 0;                 /* (the Source picked before, while it still is one) */
    kt_sheet(KR_REC);
}
static void kt_pad_v(char *b) { str_cpy(b, pads_name(&trk[ks.trk], ks.pad), 8); }
static void kt_pad_to(uint32_t pad)                     /* the Pad: a take waiting goes to it (made ready again) */
{
    uint8_t st = kt.state;
    if (pad == ks.pad) return;
    if (ks.snd && kt_par(MOD3_RP_COMMIT, 0, 0, 0) < 0) ui_message("NOT SAVED");   /* (Sound's edits of the pad left) */
    if (st == KT_ARMED) kt_stop();
    ks.pad = (uint8_t)pad;
    ks.msg = MOD3_TK_NONE;
    if (st == KT_ARMED || st == KT_PREP) { kt.state = KT_PREP; ks.prep = 0; }
}
static void kt_pad_turn(int32_t s)
{
    uint32_t n = pads_count(&trk[ks.trk]);
    if (kt.state == KT_REC || kt.state == KT_DONE || ks.load) return;
    kt_pad_to((ks.pad + (s > 0 ? 1u : n - 1u)) % n);
}
static void kt_pad_act(void) { kt_pad_turn(1); kt_sheet(0); }
#define KT_FULL (MOD3_TK_FLASH + 1u)                    /* ks.msg: kept, its RAM (or the store) full */
#define KT_CUT (MOD3_TK_FLASH + 2u)                     /* .. kept, the synth fell behind */
#define KT_HIDDEN (MOD3_TK_FLASH + 3u)                  /* .. the pad holds a take the audio does not list */
static void kt_rec_v(char *b)
{
    static const char *const MSG[] = {0, "Kept", "Too quiet", "No room", "Not saved", "Full", "Cut short", "In use"};
    if (kt.state == KT_PREP) str_cpy(b, "Preparing", 10);
    else if (kt.state == KT_ARMED) str_cpy(b, !kt.lane ? "Waiting" : kt.cue ? "On PLAY" : "Ready", 10);
    else if (kt.state == KT_REC) { fmt_fix(b, (int32_t)(kt.n * 10u / FS), 1); str_cpy(b + str_len(b), " s", 3); }
    else if (kt.state == KT_DONE) str_cpy(b, "Saving", 10);
    else if (ks.load) str_cpy(b, "Loading", 10);
    else if (ks.msg) str_cpy(b, MSG[ks.msg], 11);
    else str_cpy(b, kt_taken() ? "Taken" : "Empty", 10);
}
static int kt_go(void)                                  /* Record: the store made ready, then the first hit awaited */
{
    if (transport_busy()) { ui_message("STOP FIRST"); return 0; }
    if (rec_hidden(kt_slot())) { ks.msg = KT_HIDDEN; return 0; }   /* (Delete kit still empties it) */
    ks.msg = MOD3_TK_NONE;
    ks.prep = 0;
    ks.hrec = 0;
    kt.lane = (uint8_t)(ks.src != 0);
    kt.endless = (uint8_t)(ks.slot >= MOD3_NREC);       /* (a card kit's: until OCT+, no silence ends it) */
    kt.cue = 0;
    kt.state = KT_PREP;
    return 1;
}
static void kt_arm(void)                                /* Record's OCT+: made ready; from a track or the mix: */
{                                                       /* started, ended */
    if (kt.state == KT_OFF && !ks.load) kt_go();
    else if (kt.lane && kt.state == KT_ARMED) kt_now();   /* (cued too: from now) */
    else if (kt.state == KT_ARMED) kt_stop();           /* (USB, nothing heard yet: not armed) */
    else if (kt.state == KT_REC) kt_end();              /* (any take: OCT+ ends it) */
    kt_sheet(KR_REC);
}
static void kt_clear(void)
{
    kt_stop();
    if (rec_hidden(kt_slot())) ks.msg = KT_HIDDEN;
    else ks.msg = (uint8_t)(rec_delete_pad(kt_slot()) ? MOD3_TK_FLASH : MOD3_TK_NONE);
    kt_sheet(KR_EDIT + 1u);
}
#if MELODEE_SD
static void kt_wav_v(char *b)                           /* From card: the file KNOB 1 picked */
{
    uint32_t n = card_wav_n();
    if (!n) { str_cpy(b, "No WAV", 10); return; }
    card_wav_name(ks.wav % n, b, 11);
}
static void kt_wav_turn(int32_t s)
{
    uint32_t n = card_wav_n();
    if (n) ks.wav = (uint8_t)((ks.wav + (s > 0 ? 1u : n - 1u)) % n);
}
static void kt_wav_load(void)                           /* From card's OCT+: the file into the Pad (kit_rec_poll) */
{
    if (kt.state != KT_OFF || ks.load) return;
    if (!card_wav_n()) { ui_message("NO WAV ON CARD"); return; }
    if (kt_go()) { kt.state = KT_OFF; kt.lane = 0; ks.load = KLD_PREP; }   /* (kt_go's checks; its PREP is ours) */
    kt_sheet(KR_CARD);
}
#endif
/* Sound: the Pad's sound settings, the synth's rows (rec_par: MODE, ROOT, LOOP, the Keys ADSR); its turns sound at
 * once, written into the pad's record when Sound is left (OCT- back to the sheet: "Saving" drawn first) or the Pad
 * changes */
static int32_t kt_par(uint32_t row, int32_t turn, char *label, char *value)
{
    uint32_t e = eng_idx(trk[ks.trk].eng_req);
    const engine_t *g = ENGINES[e];
    if (mod_idle(e) || !g->rec_par) return row >= MOD3_RP_DROP ? 0 : -1;
    return MOD_MAIN(e, g->rec_par(ks.slot, ks.pad, row, turn, label, value));
}
static void kt_snd_build(void);
static void kt_par_v(uint32_t k, char *b) { b[0] = 0; (void)kt_par(k, 0, 0, b); }
static void kt_par_turn(uint32_t k, int32_t s)
{
    int32_t n = kt_par(k, s, 0, 0);
    if (n != (int32_t)pop.n - 1) kt_snd_build();        /* (Mode, Loop: rows come and go) */
}
#define KT_PAR(k) static void kt_p##k##_v(char *b) { kt_par_v(k, b); } static void kt_p##k##_t(int32_t s) { kt_par_turn(k, s); } \
    static void kt_p##k##_a(void) { kt_par_turn(k, 1); kt_snd_build(); }
KT_PAR(0) KT_PAR(1) KT_PAR(2) KT_PAR(3) KT_PAR(4) KT_PAR(5) KT_PAR(6) KT_PAR(7) KT_PAR(8) KT_PAR(9)
#undef KT_PAR
static void (*const KT_PV[KS_PAR])(char *) = {kt_p0_v, kt_p1_v, kt_p2_v, kt_p3_v, kt_p4_v, kt_p5_v, kt_p6_v, kt_p7_v, kt_p8_v, kt_p9_v};
static void (*const KT_PT[KS_PAR])(int32_t) = {kt_p0_t, kt_p1_t, kt_p2_t, kt_p3_t, kt_p4_t, kt_p5_t, kt_p6_t, kt_p7_t, kt_p8_t, kt_p9_t};
static void (*const KT_PA[KS_PAR])(void) = {kt_p0_a, kt_p1_a, kt_p2_a, kt_p3_a, kt_p4_a, kt_p5_a, kt_p6_a, kt_p7_a, kt_p8_a, kt_p9_a};
static void kt_snd_pad_turn(int32_t s)
{
    kt_pad_turn(s);
    kt_snd_build();
}
static void kt_snd_pad_act(void) { kt_snd_pad_turn(1); }
static void kt_snd_build(void)
{
    int32_t n = kt_par(0, 0, 0, 0);
    uint32_t sel = pop.rows == ks_rows ? pop.sel : 1u;   /* (OCT+ closed the sheet before its act: the row it was on) */
    n = n < 0 ? 0 : n > (int32_t)KS_PAR ? (int32_t)KS_PAR : n;
    ks_rows[0] = (sheet_row_t){"Pad", kt_pad_v, kt_snd_pad_turn, kt_snd_pad_act, 0};
    for (uint32_t k = 0; k < (uint32_t)n; k++) {
        ks_lab[k][0] = 0;
        (void)kt_par(k, 0, ks_lab[k], 0);
        ks_rows[1u + k] = (sheet_row_t){ks_lab[k], KT_PV[k], KT_PT[k], KT_PA[k], 0};
    }
    if (pop.on != POP_SHEET || pop.rows != ks_rows) {
        char t[12];
        str_cpy(t, pads_name(&trk[ks.trk], ks.pad), 8);
        sheet_open(t, "sound", ks_rows, 1u + (uint32_t)n);
    }
    pop.n = (uint8_t)(1u + (uint32_t)n);
    pop.sel = (uint8_t)(sel < pop.n ? sel : pop.n - 1u);
}
static void kt_snd_v(char *b)
{
    if (ks.sndw) { str_cpy(b, "Saving", 10); return; }
    b[0] = 0;
    if (kt_taken()) (void)kt_par(0, 0, 0, b);           /* (its first row: Drums, Keys) */
}
static void kt_snd(void)                                /* Sound's OCT+ */
{
    if (kt.state != KT_OFF || ks.load || ks.sndw) { kt_sheet(KR_SND); return; }
    if (kt_par(0, 0, 0, 0) <= 0) { kt_sheet(KR_SND); return; }   /* (an empty Pad: nothing to set) */
    ks.snd = 1;
    kt_snd_build();
}
static void kt_del(void) { kt_stop(); confirm_open(CF_DEL_KIT, ks.slot); }
static void kit_rec_delete(uint32_t u)                  /* CF_DEL_KIT's answer (ui_input.c) */
{
#if MELODEE_CARD_RINGS
    if (u >= MOD3_NREC) { if (rck_delete(u - MOD3_NREC)) ui_message("NOT DELETED"); return; }
#endif
    if (rec_delete(u)) ui_message("NOT DELETED");
}
#if MELODEE_CARD_RINGS
static void kt_new_card(void)                           /* New card kit: a folder of its own, the track plays it */
{
    int32_t c;
    if (kt.state != KT_OFF || ks.load) return;
    if ((c = rck_new()) < 0) return;
    kt_kit(kt_value(MOD3_NREC + (uint32_t)c));
    ks.slot = (uint8_t)(MOD3_NREC + (uint32_t)c);
    ks.pad = 0;
    ks.msg = MOD3_TK_NONE;
    kt_sheet(KR_REC);
}
#endif
/* ---- Edit pad (phase 4: its own file, its rows below) ---- */
#include "rec_edit_ui.c"
#define KT_EDIT_ROW {"Edit pad\x85", 0, 0, ped_open, 0},
static const sheet_row_t SHEET_KIT[] = {{"Pad", kt_pad_v, kt_pad_turn, kt_pad_act, 0}, {"Source", kt_src_v, kt_src_turn, kt_src_act, 0},
                                        {"Record", kt_rec_v, 0, kt_arm, 0}, {"Sound\x85", kt_snd_v, 0, kt_snd, 0},
                                        KT_EDIT_ROW
                                        {"Clear pad", 0, 0, kt_clear, SR_RED}, {"Delete kit", 0, 0, kt_del, CF_DEL_KIT}};
#if MELODEE_SD
static const sheet_row_t SHEET_KITC[] = {{"Pad", kt_pad_v, kt_pad_turn, kt_pad_act, 0},
                                         {"Source", kt_src_v, kt_src_turn, kt_src_act, 0}, {"Record", kt_rec_v, 0, kt_arm, 0},
                                         {"Sound\x85", kt_snd_v, 0, kt_snd, 0}, {"From card", kt_wav_v, kt_wav_turn, kt_wav_load, 0},
                                         KT_EDIT_ROW
                                         {"Clear pad", 0, 0, kt_clear, SR_RED}, {"Delete kit", 0, 0, kt_del, CF_DEL_KIT},
                                         {"New card kit", 0, 0, kt_new_card, 0}};
#else
static const sheet_row_t SHEET_KITC[1];
#endif
static uint32_t kt_rows(int card) { return card ? (uint32_t)(sizeof SHEET_KITC / sizeof SHEET_KITC[0]) : (uint32_t)(sizeof SHEET_KIT / sizeof SHEET_KIT[0]); }
/* a frame drawn since the state was shown (ui_input runs between frames): "Preparing" and "Saving" are on the screen
 * before the main loop goes away for them */
static int kt_drawn(void)
{
    if (!ks.saving) { ks.saving = 1; ks.t = fm1_ms; ks.f = ui.frame; return 0; }
    if (ui.frame == ks.f && fm1_ms - ks.t < 100u) return 0;
    ks.saving = 0;
    return 1;
}
/* the ring into the synth until it has caught up, KT_FEED_MS at most: its word (MOD3_TK_NONE while it goes on) */
static uint32_t kt_feed_ring(void)
{
    uint32_t t0 = fm1_ms, st = MOD3_TK_NONE;
    while (kt.r != kt.n && fm1_ms - t0 < KT_FEED_MS) {
        uint32_t k = kt.n - kt.r;
        if (k > kt.cap - kt.ri) k = kt.cap - kt.ri;
        if (k > KT_FEED) k = KT_FEED;
        st = kt_stream(kt.buf + kt.ri, k, MOD3_TS_FEED);
        kt.ri = kt.ri + k == kt.cap ? 0u : kt.ri + k;
        kt.r += k;
        if (st != MOD3_TK_NONE) break;
    }
    return st;
}
#if MELODEE_SD
/* From card's take: the store made ready ("Loading" drawn first), the file read, resampled and fed to the synth
 * KT_FEED_MS a poll (the ring's RAM its buffer), then kept as a recorded take is (its quiet tail, its level: the
 * synth's). The take is as long as the store's room: a longer file is cut there ("Full") */
static void kt_load_poll(void)
{
    if (ks.load == KLD_PREP) {
        if (!kt_drawn()) return;
        int room = rec_take_begin(kt_slot());
        if (room < 0) { ks.load = KLD_OFF; ks.msg = (uint8_t)(room == -5 ? MOD3_TK_ROOM : MOD3_TK_FLASH); return; }
        if (kt_stream(0, (uint32_t)room, MOD3_TS_BEGIN) != MOD3_TK_NONE) { rec_take_abort(); ks.load = KLD_OFF; ks.msg = MOD3_TK_FLASH; return; }
        if (card_wav_open(ks.wav % (card_wav_n() ? card_wav_n() : 1u))) {
            (void)kt_stream(0, 0, MOD3_TS_ABORT);
            ks.load = KLD_OFF;
            ui_message(card_said ? card_said : "NOT LOADED");
            return;
        }
        ks.fed = 0;
        ks.stop = MOD3_TK_NONE;
        ks.load = KLD_FEED;
        return;
    }
    if (ks.load == KLD_FEED) {
        uint32_t t0 = fm1_ms, m = kt.cap < KT_FEED ? kt.cap : KT_FEED;
        while (fm1_ms - t0 < KT_FEED_MS) {
            int32_t n = card_wav_pull(kt.buf, m);
            if (n < 0) { kt_stop(); ui_message(card_said ? card_said : "NOT LOADED"); return; }
            if (!n) { ks.load = KLD_END; break; }
            uint32_t st = kt_stream(kt.buf, (uint32_t)n, MOD3_TS_FEED);
            ks.fed += (uint32_t)n;
            if (st != MOD3_TK_NONE) { ks.stop = (uint8_t)st; ks.load = KLD_END; break; }
        }
        return;
    }
    if (!kt_drawn()) return;                            /* ("Loading" on the screen while it is kept) */
    card_wav_close();
    uint32_t end = kt_stream(0, ks.fed, MOD3_TS_END);
    ks.msg = (uint8_t)(end != MOD3_TK_KEPT ? end : ks.stop == MOD3_TK_ROOM ? KT_FULL : MOD3_TK_KEPT);
    if (ks.stop == MOD3_TK_FLASH) ks.msg = MOD3_TK_FLASH;
    ks.load = KLD_OFF;
    if (end == MOD3_TK_KEPT && pads_rec(&trk[ks.trk]) != (int32_t)ks.slot)
        kt_kit(kt_value(ks.slot));
}
#endif
/* the main loop: a pad struck (the Pad; held: Record), the store made ready, the take fed to the synth as it comes and
 * kept once it ends, the ring back when the sheet goes. Every change shows through the card's values (sheet_draw
 * redraws it when one differs) */
static void kit_rec_step(void);
static void kit_rec_poll(void)
{
    if (!ks.on) return;
    kit_rec_step();
    if (ks.on) kt_tap_sync();
}
static void kit_rec_step(void)
{
    if (ks.snd && !(pop.on == POP_SHEET && pop.rows == ks_rows)) {   /* Sound left: back to the sheet, its edits kept */
        ks.snd = 0;
        if (pop.on == POP_NONE) { ks.sndw = 1; kt_sheet(KR_SND); return; }
        (void)kt_par(MOD3_RP_COMMIT, 0, 0, 0);
    }
    if (!kt_sheet_on()) { kt_release(); return; }
    if (ks.sndw) {                                      /* "Saving" drawn first, then the record written */
        if (!kt_drawn()) return;
        ks.sndw = 0;
        if (kt_par(MOD3_RP_COMMIT, 0, 0, 0) < 0) ui_message("NOT SAVED");
        return;
    }
    if (ped.on) { ped_poll(); return; }                 /* (Edit pad: its job, its sheet) */
    if ((kt.state != KT_OFF || ks.load) && transport_busy() && (!kt.lane || kt.state == KT_PREP || ks.load))
        kt_stop();                                      /* (a take from a track or the mix goes on with the song) */
#if MELODEE_SD
    if (ks.load) { kt_load_poll(); return; }
#endif
    uint32_t hp = pads_pad_of(&trk[ks.trk], kh.note);   /* (the pad the last note struck) */
    if (kh.rels) {                                      /* a note let go: the press of its pad ends */
        kh.rels = 0;
        if (pads_pad_of(&trk[ks.trk], kh.rel) == hp) kh.down = 0;
    }
    if (kh.news) {                                      /* struck: that pad (not while a take runs: it is another's) */
        kh.news = 0;
        ks.held = 0;
        if (kt.state != KT_REC && kt.state != KT_DONE && !ks.load) kt_pad_to(hp);
    }
    if (kh.down && !ks.held && fm1_ms - kh.t >= KT_HOLD_MS) {   /* held: Record, once a press */
        ks.held = 1;
        if (kt.state == KT_OFF && ks.pad == hp && kt_go()) { pop.sel = KR_REC; ks.hrec = kt.lane; }
    }
    if (ks.hrec && !kh.down && kt.state == KT_REC) kt_end();   /* (the pad held let go) */
    if (kt.state == KT_PREP) {                          /* the store's room counted ("Preparing" drawn first) */
        if (!kt_drawn()) return;
        int room = rec_take_begin(kt_slot());
        if (room < 0) { kt.state = KT_OFF; ks.msg = (uint8_t)(room == -5 ? MOD3_TK_ROOM : MOD3_TK_FLASH); return; }
        if (kt_stream(0, (uint32_t)room, MOD3_TS_BEGIN) != MOD3_TK_NONE) { rec_take_abort(); kt.state = KT_OFF; ks.msg = MOD3_TK_FLASH; return; }
        kt.pw = 0;
        kt.n = kt.r = 0;
        ks.stop = MOD3_TK_NONE;
        kt.state = KT_ARMED;
        if (ks.hrec) {                                  /* (the pad still held: from now; let go meanwhile: Ready) */
            if (kh.down) kt_now();
            else ks.hrec = 0;
        }
        return;
    }
    if (kt.state == KT_REC || (kt.state == KT_DONE && kt.r != kt.n && !ks.stop)) {
        uint32_t st = kt_feed_ring();
        if (st != MOD3_TK_NONE) { ks.stop = (uint8_t)st; kt.state = KT_DONE; }   /* (a full store: what came is the take) */
        return;
    }
    if (kt.state != KT_DONE) return;
    if (kt.lane && transport_busy()) { transport_req = 2; return; }   /* (written once the transport has stopped) */
    if (!kt_drawn()) return;                            /* "Saving" drawn first */
    uint32_t end = kt_stream(0, kt.r, MOD3_TS_END);
    ks.msg = (uint8_t)(end != MOD3_TK_KEPT ? end : ks.stop == MOD3_TK_ROOM ? KT_FULL : kt.over ? KT_CUT : MOD3_TK_KEPT);
    if (ks.stop == MOD3_TK_FLASH) ks.msg = MOD3_TK_FLASH;
#if MELODEE_CARD_RINGS
    if (ks.msg == KT_FULL && ks.slot < MOD3_NREC && card_ready()) ui_say("TAKE FULL", "LONGER: NEW CARD KIT");
#endif
    kt.state = KT_OFF;
    kt.cue = 0;
    ks.hrec = 0;
    if (end == MOD3_TK_KEPT && pads_rec(&trk[ks.trk]) != (int32_t)ks.slot)
        kt_kit(kt_value(ks.slot));                      /* the track plays the kit it records */
}
