/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Editor protocol: SysEx for the web editor (web/EDITOR_PROTOCOL.md; v2 = user presets + live sync,
 * v3 = four tracks: the v1 / v2 commands act on the selected track, cmds 27-30 reach any track;
 * v4 = TRACK_PARAM (31) and the TRACK_CHANGED push (32), enabled by WATCH bit 1).
 *   F0 7D 46 4C cmd args.. F7     (7D = non-commercial ID, "FL")
 * Values are 14 bit, two 7-bit bytes LSB first, offset by 8192 (so -8192..8191).
 * Every request gets a reply with the same cmd; 23/24/26 are also pushed
 * while watched. Frames arrive through sx_frame (usb.c), replies leave
 * through ota_wire_send(). */
#define ED_HDR0 0x7D
#define ED_HDR1 0x46
#define ED_HDR2 0x4C
enum { ED_INFO = 1, ED_GET, ED_SET, ED_DUMP, ED_DESC, ED_STEP_GET, ED_STEP_SET, ED_PRESET, ED_PROJECT, ED_NAMES,
       ED_SMP_BEGIN, ED_SMP_WRITE, ED_SMP_END, ED_SMP_ERASE, ED_SMP_INFO,
       ED_UP_LIST, ED_UP_GET, ED_UP_PUT, ED_UP_STORE, ED_UP_LOAD, ED_UP_ERASE,   /* v2: user presets */
       ED_WATCH, ED_CHANGED, ED_RELOAD, ED_PING, ED_STEP_CHANGED,              /* v2: live sync */
       ED_TRACK, ED_TRACK_MIX, ED_TRACK_DUMP, ED_TRACK_STEP,                    /* v3: tracks */
       ED_TRACK_PARAM, ED_TRACK_CHANGED, ED_SONG,
       ED_UI_STATE, ED_UI_SET, ED_UI_PALETTES, ED_FAV_GET, ED_FAV_SET,
       ED_CAPS, ED_TRACKS, ED_TRANSPORT,                                       /* Studio (editor_session.c; 42, 43: editor_projects.c) */
       ED_METERS = 55, ED_TRACKS_CHANGED, ED_TRANSPORT_CHANGED,                /* .. its pushes */
       ED_MOTION = 64, ED_BACKUP_LIST, ED_BACKUP_GET, ED_BACKUP_PUT,                               /* v6: song chain */
       ED_AUDIO_STATS = 72, ED_PATTERN, ED_BANK_SONG };                                       /* USB audio diagnostics (85..88: the synths, editor_synth.c) */
#if MELODEE_CORE1_TEST && MELODEE_DUAL_CORE
enum { ED_CORE1_TEST = 79 };                         /* test builds only: CPU1 failure injection */
static void core1_test_stall(void *unused) { (void)unused; for (;;) ; }
#endif

#ifdef FM1_IRQ_TARGET
static void stack_report(uint32_t *v);                  /* main.c: the stacks' high-water marks */
#endif
static uint8_t ed_out[1024];                        /* the longest: a NAMES page (PROPHET pages its 201) */
static uint32_t ed_n;

static void ed_begin(uint32_t cmd)
{
    ed_out[0] = 0xF0;
    ed_out[1] = ED_HDR0;
    ed_out[2] = ED_HDR1;
    ed_out[3] = ED_HDR2;
    ed_out[4] = (uint8_t)cmd;
    ed_n = 5;
}
static void ed_b(uint32_t v)
{
    if (ed_n < sizeof ed_out - 1u)
        ed_out[ed_n++] = (uint8_t)(v & 0x7Fu);
}
#include "editor_wire.h"                      /* the request / reply helpers (they need ed_b only) */
static void ed_v(int32_t v)
{
    ed_u14(clamp(v, -8192, 8191) + 8192);
}
static void ed_xyv(uint32_t x, uint32_t y, int32_t v)  /* two bytes and a value: GET / SET / CHANGED / TRACK_PARAM */
{
    ed_b(x);
    ed_b(y);
    ed_v(v);
}
static uint32_t ed_left(void) { return sizeof ed_out - 1u - ed_n; }   /* paged replies: payload bytes before the F7 */
#if MELODEE_BLE_EDITOR
/* Melodee Studio over Bluetooth (EDITOR_PROTOCOL.md "Studio over Bluetooth"; the link's side: midi_ble.c mbe). ed_link: the
 * link of the request in hand, or (ed_sync) of the pushes: 0 USB, 1 the computer's Bluetooth link. A reply over Bluetooth
 * goes out from ed_out as the link takes it: ed_service does nothing more until it is out (ed_ble_busy) */
static uint8_t ed_link;
static int ed_ble_busy(void)                       /* (no lock: the IRQ only adds to out_at, and only while busy) */
{
    if (mbe.out_at < mbe.out_n && !MB_ED_UP())
        mbe.out_n = 0;                             /* (the link gone: its rest dropped) */
    return mbe.out_at < mbe.out_n;
}
/* the commands Bluetooth takes (bit c: command c), each a request with one reply of at most 1024 bytes: the session,
 * sounds, patterns, song and device. Not the samples (11..15), the backups and kits (65..67), the audio and CPU1
 * diagnostics (72, 79, 100, 101), the radio calibration (81), the resources (82) nor the pushes' numbers: no reply */
static const uint8_t ED_BLE_OK[12] = {0xFE, 0x07, 0x7F, 0xFA, 0xFE, 0xBF, 0x3F, 0x00, 0x01, 0x06, 0xE1, 0x01};
static void ed_frame_done(void)
{
    if (!ed_link) { ota_frame_done(); return; }
    RING_PUBLISH(); mbe.ready = 0;                 /* (the IRQ may gather the next one) */
}
#define ED_FRAME_DONE() ed_frame_done()
#define ED_GONE() (ed_w.link ? !MB_ED_UP() || mbe.epoch != ed_w.resets : !usb.config || usb.resets != ed_w.resets)
#define ED_EPOCH() (ed_link ? mbe.epoch : usb.resets)
#else
#define ED_FRAME_DONE() ota_frame_done()
#define ED_GONE() (!usb.config || usb.resets != ed_w.resets)
#define ED_EPOCH() usb.resets
#endif
static void ed_send(void)
{
    ed_out[ed_n++] = 0xF7;
#if MELODEE_BLE_EDITOR
    if (ed_link) {                                 /* (the link gone: nothing goes) */
        if (MB_ED_UP()) {                          /* (out_n last: the IRQ starts on it; first 0, so out_at can be reset) */
            mbe.out_n = 0; mbe.out = ed_out; mbe.out_ms = fm1_ms; mbe.out_at = 0;
            RING_PUBLISH(); mbe.out_n = ed_n;
        }
        return;
    }
#endif
    ota_wire_send(ed_out, ed_n);
}
static int32_t ed_rv(const uint8_t *p) { return (int32_t)(p[0] | p[1] << 7) - 8192; }

/* 7-bit-safe payload decoding for project/archive transfers. */
static uint32_t ed_unpack7(const uint8_t *a, uint32_t na, uint8_t *out, uint32_t max)
{
    uint32_t n = 0;                                 /* groups: msb byte, then up to 7 bytes */
    while (na && n < max) {
        uint32_t m = *a++, j;
        na--;
        uint32_t k = na > 7u ? 7u : na;
        if (!k || n + k > max || (m >> k))
            return 0;                              /* incomplete group, overflow, or unused mask bits */
        for (j = 0; j < k; j++, na--)
            out[n++] = (uint8_t)(*a++ | ((m >> j) & 1u) << 7);
    }
    return na ? 0u : n;
}
#include "scratch.h"
/* Backup chunks are bounded to 256 bytes. They are consumed synchronously
 * before sending a reply; storage reads here do not use the page-write buf. */
#define ed_transfer_buf (main_scratch.transfer)
/* the engine byte of DUMP / RELOAD / TRACK */
static uint32_t ed_eng(const track_t *t) { return t->eng_req % NENGINES; }
static void ed_sound(const track_t *t)                   /* a track's engine and preset (its high bits: last) */
{
    ed_b(ed_eng(t));
    ed_b(t->preset);
}

/* ---- live sync (v2): while the editor WATCHes, device-side changes are pushed.
 * Shadows of the selected track's p[] + song.g[] and of its steps are kept in step
 * with what the editor knows (its own SET / STEP_SET update them); the main loop
 * compares and pushes CHANGED / STEP_CHANGED, or RELOAD after a load or when another
 * track was selected (v3: RELOAD and STEP_CHANGED carry the selected track). Pushes
 * go out only into a half-empty SysEx ring, so they never wait. */
#define ED_PUSH_MAX 4u                                   /* frames per pass */
#define ED_NV (P_COUNT + G_COUNT)
/* v4: the parameters of the tracks that are not selected which TRACK_CHANGED follows (the mixer) */
static const uint8_t ED_TIDS[3] = {P_LEVEL, P_PAN, P_MUTE};
#define ED_TRK NPART                                   /* the tracks the protocol lists (the web editor's four) */
#define ED_NT (NTRK * 3u)                              /* (TRACK_MIX / TRACK_PARAM reach all eight) */
static struct {
    uint8_t on, eng, preset, sel;
    uint8_t v4;                                          /* WATCH bit 1: TRACK_CHANGED pushes too */
    uint8_t bits;                                        /* the WATCH bits known (2: eight tracks, 3: TRACKS / TRANSPORT
                                                          * pushes, 4: METERS), 0 when not watching */
    uint32_t psig[8], m_ms;                              /* (editor_session.c: what TRACKS_CHANGED, TRANSPORT_CHANGED,
                                                          * SONG_CHANGED and PATTERN_CHANGED last said, editor_device.c
                                                          * DEVICE_CHANGED's four: signatures) */
    uint32_t pos, last_ms, run_ms, resets;
    int16_t v[ED_NV];                                    /* TSEL->p[], then song.g[] */
    uint16_t t[ED_NV];                                   /* ms (low 16 bits) of the last push */
    uint32_t st[NSTEP];                                  /* step signatures */
    int16_t tv[ED_NT];                                   /* v4: trk[k].p[ED_TIDS[j]] at k * 3 + j */
    uint16_t tt[ED_NT];
    uint32_t tpos, pattern_gen;
#if MELODEE_BLE_EDITOR
    uint8_t link;                                        /* the link that sent WATCH: the pushes go there (0 USB) */
#endif
} ed_w;
/* the selected track as the protocol lists the tracks: one of the MIDI-only ones (5..8) in the last place, unless the
 * editor watches all eight (WATCH bit 2) */
static uint32_t ed_sel(void) { return song.sel < ED_TRK || (ed_w.bits & 4u) ? song.sel : ED_TRK - 1u; }
static uint32_t ed_session_push(uint32_t n, uint32_t now);   /* editor_session.c */

static int16_t *ed_val(uint32_t i)
{
    return i<P_COUNT?&TSEL->p[i]:i==P_COUNT+G_A4?&tuning_a4:i==P_COUNT+G_BUDGET?&settings_budget:&song.g[i-P_COUNT];
}
static uint32_t ed_step_sig(const step_t *s)
{
    return ((uint32_t)s->note[0] | (uint32_t)s->note[1] << 7 | (uint32_t)s->note[2] << 14 | (uint32_t)s->note[3] << 21) ^
           ((uint32_t)s->n << 28) ^ ((uint32_t)s->time * 0x9E3779B1u) ^ ((uint32_t)s->flags * 0x85EBCA6Bu) ^
           ((uint32_t)s->vel * 0xC2B2AE35u) ^ ((uint32_t)(s->hit | s->acc << 8) * 0x27D4EB2Fu) ^ ((uint32_t)s->probability * 0x165667B1u);
}
static void ed_shadow(void)                              /* the editor is in sync */
{
    uint32_t i;
    for (i = 0; i < ED_NV; i++)
        ed_w.v[i] = *ed_val(i);
    for (i = 0; i < NSTEP; i++)
        ed_w.st[i] = ed_step_sig(&seq_steps(TSEL)[i]);
    for (i = 0; i < ED_NT; i++)
        ed_w.tv[i] = trk[i / 3u].p[ED_TIDS[i % 3u]];
    ed_w.eng = (uint8_t)ed_eng(TSEL);
    ed_w.preset = TSEL->preset;
    ed_w.sel = song.sel; ed_w.pattern_gen = TSEL->pattern_gen;
    sync_reload = 0;
}
#if MELODEE_BLE_EDITOR
static int ed_room(void) { return ed_link ? !ed_ble_busy() : so_w - so_r + 8u <= SXQ / 2u; }   /* (Bluetooth: one at a time) */
#else
static int ed_room(void) { return so_w - so_r + 8u <= SXQ / 2u; }
#endif
static void ed_known(uint32_t k, uint32_t id)            /* the editor's own change of trk[k].p[id]: no push */
{
    uint32_t j;
    if (k == song.sel) {
        ed_w.v[id] = trk[k].p[id];
        return;
    }
    for (j = 0; j < 3u; j++)
        if (ED_TIDS[j] == id)
            ed_w.tv[k * 3u + j] = trk[k].p[id];
}

static void ed_sync(void)                                /* main loop */
{
    uint32_t i, n = 0, now = fm1_ms;
    if (!ed_w.on || now - ed_w.run_ms < 5u)
        return;
    ed_w.run_ms = now;
    if (ED_GONE() || now - ed_w.last_ms > 3000u) {
        ed_w.on = 0;                                     /* no host, USB reset (Bluetooth: link gone), or 3 s without a request */
        return;
    }
    if (sync_reload || TSEL->pattern_gen != ed_w.pattern_gen || ed_eng(TSEL) != ed_w.eng || TSEL->preset != ed_w.preset || song.sel != ed_w.sel) {
        if (!ed_room())
            return;
        ed_shadow();
        ed_begin(ED_RELOAD);
        ed_sound(TSEL);
        ed_b(ed_sel());
        ed_b(TSEL->preset >> 7);                     /* presets past 127 (PROPHET): high bits last */
        ed_send();
        return;
    }
    for (i = 0; i < NSTEP && n < ED_PUSH_MAX; i++) {
        uint32_t h = ed_step_sig(&seq_steps(TSEL)[i]);
        if (h == ed_w.st[i])
            continue;
        if (!ed_room())
            return;
        ed_w.st[i] = h;
        ed_begin(ED_STEP_CHANGED);
        ed_b(i);
        ed_b(ed_sel());
        ed_send();
        n++;
    }
    for (i = 0; i < ED_NV && n < ED_PUSH_MAX; i++) {    /* round robin: nothing starves */
        uint32_t k = (ed_w.pos + i) % ED_NV;
        int16_t v = *ed_val(k);
        if (v == ed_w.v[k] || (uint16_t)(now - ed_w.t[k]) < 20u)
            continue;                                    /* coalesced: the latest value goes out later */
        if (!ed_room())
            return;
        ed_w.v[k] = v;
        ed_w.t[k] = (uint16_t)now;
        ed_begin(ED_CHANGED);
        ed_xyv(k < P_COUNT ? 0u : 1u, k < P_COUNT ? k : k - P_COUNT, v);
        ed_send();
        n++;
        ed_w.pos = k + 1u;
    }
    uint32_t nt = (ed_w.bits & 4u ? NTRK : ED_TRK) * 3u;
    for (i = 0; ed_w.v4 && i < nt && n < ED_PUSH_MAX; i++) {   /* v4: the other tracks' mix */
        uint32_t k = (ed_w.tpos + i) % nt, tr = k / 3u, id = ED_TIDS[k % 3u];
        int16_t v = trk[tr].p[id];
        if (tr == song.sel || v == ed_w.tv[k] || (uint16_t)(now - ed_w.tt[k]) < 20u)
            continue;                                    /* (the selected track: CHANGED above) */
        if (!ed_room())
            return;
        ed_w.tv[k] = v;
        ed_w.tt[k] = (uint16_t)now;
        ed_begin(ED_TRACK_CHANGED);
        ed_xyv(tr, id, v);
        ed_send();
        n++;
        ed_w.tpos = k + 1u;
    }
    ed_session_push(n, now);
}

/* descriptor of parameter id of track t: the engine parameters of the engine it asked for
 * (t->engine follows in the audio ISR, after a short fade) */
static const param_desc_t *ed_tdesc(const track_t *t, uint32_t id)
{
    if (midi_track_audio_disabled(t->eng_req, id)) return track_desc(t, id);
    return param_desc_of(t->eng_req % NENGINES, id);
}
/* descriptor and value slot of (scope, id): scope 0 = the selected track, 1 = global */
static const param_desc_t *ed_desc(uint32_t scope, uint32_t id, int16_t **vp)
{
    if (scope == 0 && id < P_COUNT) {
        *vp = &TSEL->p[id];
        return ed_tdesc(TSEL, id);
    }
    if (scope == 1 && id < G_COUNT) {
        *vp = ed_val(P_COUNT + id);
        return global_desc(id);
    }
    return 0;
}

/* a step as STEP_SET / TRACK_STEP send it (na bytes): n, 4 notes, time, flags, vel, then (v5) the lane hits
 * and their accents: hit & 127, acc & 127, bit 7 of each (bit 0 hit, bit 1 acc); each value made valid. 8
 * bytes (an editor of before the grid): the hits stay */
static void ed_step_put(step_t *st, const uint8_t *a, uint32_t na)
{
    uint32_t i, gate = step_gate(st);
    st->n = (uint8_t)(a[0] > 4u ? 4u : a[0]);
    for (i = 0; i < 4u; i++)
        st->note[i] = a[1 + i] & 0x7Fu;
    st->time = (uint8_t)(a[5] > ST_REST ? ST_REST : a[5]);
    st->flags = a[6] & (SF_ACCENT | SF_SLIDE);
    st->vel = a[7] & 0x7Fu;
    if (na >= 11u) {
        st->hit = (uint8_t)((a[8] & 0x7Fu) | (a[10] & 1u) << 7);
        st->acc = st->hit ? (uint8_t)(((a[9] & 0x7Fu) | (a[10] & 2u) << 6) & st->hit) : (uint8_t)gate;
    }
    if (!st->hit && st->time == ST_REST) st->acc = 0;
    if (na >= 12u) step_set_chance(st, a[11] <= 100u ? a[11] : 100u);
    ui.force = 1;
}
static void ed_step_reply(const step_t *st)              /* the same 11 bytes */
{
    uint32_t i;
    ed_b(st->n);
    for (i = 0; i < 4u; i++)
        ed_b(st->note[i]);
    ed_b(st->time);
    ed_b(st->flags & (SF_ACCENT | SF_SLIDE));
    ed_b(st->vel);
    ed_b(st->hit & 0x7Fu);
    ed_b(st->hit ? st->acc & 0x7Fu : 0u);
    ed_b((uint32_t)(st->hit >> 7) | (st->hit ? (uint32_t)(st->acc >> 7) << 1 : 0u));
    ed_b(step_chance(st));
}

static void ed_track_values(track_t *t)                  /* DUMP / TRACK_DUMP: the sound, P_COUNT x v14 */
{
    ed_sound(t);
    for (uint32_t i = 0; i < P_COUNT; i++)
        ed_v(motion_base_value(t, i));
}
static int32_t ed_value(const param_desc_t *d, const uint8_t *a)   /* a v14 into d's range (SET / TRACK_PARAM) */
{
    return enum_orig(d, clamp(ed_rv(a), d->min, d->max));
}

/* a flash write from the editor while the transport runs: stop it first (the erase silences the audio and
 * stalls the sequencer; the device's own SAVE refuses with "STOP TO SAVE", the editor's confirmed save stops) */
static int ed_flash_stop(void)
{
    uint32_t t0 = fm1_ms;
    if (!transport_busy())
        return 0;
    transport_req = 2;
    while ((song.playing || seq_counting() || chain_busy()) && fm1_ms - t0 < 100u)          /* the audio ISR stops it at its next block */
        fm1_wdt_feed();
    return song.playing || seq_counting() || chain_busy();
}

#include "editor_preferences.c"
#if MELODEE_BLE
#include "editor_ble.c"
#endif
#ifdef RES_BASE                          /* (the firmware: res.c) */
#include "editor_res.c"
#endif
#ifdef MODULE_STORE                      /* (the firmware: module_store.c) */
#include "editor_module.c"
#endif
#include "editor_backup.c"
#include "editor_library.c"
#include "editor_synth.c"                    /* the synths: schemas, patches, SysEx, parameters by id */
#include "editor_cpu_lab.h"
#include "editor_song.c"
#include "editor_patterns.c"
#include "editor_device.c"
#include "editor_session.c"
#include "editor_projects.c"

static void ed_motion_reply(uint32_t k, uint32_t bank, uint32_t rc)   /* (the count: of the bank's, after them) */
{
    uint32_t at, c = 0;
    ed_b(k); ed_b(rc); ed_b(motion_enabled(&trk[k])); at = ed_n; ed_b(0); ed_b(MOTION_MAX);
    for (uint32_t i = 0; i < motion.count; i++) {
        const motion_event_t *e = &motion.event[i];
        if ((e->place >> 6) != k || motion_pattern[i] != bank) continue;
        ed_b((e->place & 63u) | ((e->param & 128u) >> 1)); ed_b(e->param); ed_v(e->value);
        c++;
    }
    ed_out[at] = (uint8_t)c;
}
/* argument lengths: bit n set = n argument bytes accepted (n <= 15); 0 = the handler checks its own (variable
 * payloads, sub-operations). Commands past the table check their own too. */
#define ED_N(n) (1u << (n))
static const uint16_t ED_ARGN[ED_FAV_SET + 1] = {
    [ED_INFO] = ED_N(0), [ED_DUMP] = ED_N(0), [ED_SMP_INFO] = ED_N(0), [ED_PING] = ED_N(0),
    [ED_UI_STATE] = ED_N(0), [ED_UI_PALETTES] = ED_N(0),
    [ED_GET] = ED_N(2), [ED_DESC] = ED_N(2) | ED_N(3), [ED_PROJECT] = ED_N(2), [ED_UP_LIST] = ED_N(2),
    [ED_PRESET] = ED_N(2) | ED_N(3), [ED_TRACK_PARAM] = ED_N(2) | ED_N(4), [ED_SET] = ED_N(4),
    [ED_STEP_GET] = ED_N(1), [ED_SMP_BEGIN] = ED_N(1), [ED_SMP_ERASE] = ED_N(1), [ED_UP_GET] = ED_N(1),
    [ED_UP_LOAD] = ED_N(1), [ED_UP_ERASE] = ED_N(1), [ED_WATCH] = ED_N(1) | ED_N(2), [ED_TRACK_DUMP] = ED_N(1),
    [ED_NAMES] = ED_N(1) | ED_N(3),
    [ED_STEP_SET] = ED_N(9) | ED_N(12) | ED_N(13),      /* notes only, or the complete grid extension */
    [ED_TRACK] = ED_N(0) | ED_N(1), [ED_TRACK_MIX] = ED_N(1) | ED_N(4),
    [ED_TRACK_STEP] = ED_N(2) | ED_N(10) | ED_N(13) | ED_N(14),
};
static int ed_args_ok(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    uint32_t m = cmd < sizeof ED_ARGN / sizeof *ED_ARGN ? ED_ARGN[cmd] : 0u;
    if (m && (n > 15u || !(m >> n & 1u)))
        return 0;
    switch (cmd) {
    case ED_STEP_SET:
        return n != 13u || a[12] <= 100u;           /* the chance */
    case ED_TRACK_STEP:
        return n != 14u || a[13] <= 100u;
    case ED_MOTION: {
        uint32_t k = a[0];
        if (n > 2u && a[1] == 5u) {                   /* (Studio: track, 5, bank, then as for the bank playing) */
            if (a[2] >= NPAT) return 0;
            a += 2; n -= 2;
        }
        return (n == 1u || (n == 2u && a[1] == 2u) || (n == 3u && a[1] == 1u && a[2] <= 1u) ||
                (n == 6u && a[1] == 3u) || ((n == 4u || n == 6u) && a[1] == 4u)) && k < NPART;
    }
    case ED_BANK_SONG:
        if (n && a[0] == 4u) return n == 2u;
        /* fall through */
    case ED_SONG:
        return n && (a[0] == 1u || n == 1u || (a[0] == 2u && n == 2u));
    default:
        return 1;                                  /* variable payloads validate in their handler */
    }
}

/* the command families with their own files, asked in turn: each answers 1 when the command is its own (the reply
 * is then sent), else 0 (new families: one more entry) */
static int (*const ED_HANDLERS[])(uint32_t cmd, const uint8_t *a, uint32_t n) = {
    ed_synth_handle,
#if MELODEE_BLE
    ed_ble_handle,
#endif
#ifdef RES_BASE
    ed_res_handle,
#endif
#ifdef MODULE_STORE
    ed_module_handle,
#endif
    ed_ui_handle, ed_backup_handle, ed_library_handle,
    ed_session_handle, ed_projects_handle, ed_song_handle, ed_patterns_handle, ed_device_handle,
};
static void ed_handle(const uint8_t *f, uint32_t n)   /* f: the bytes between F0 and F7 */
{
    if (n < 4u)
        return;
    uint32_t cmd = f[3], i;
    const uint8_t *a = f + 4;
    uint32_t na = n - 4u;
    int16_t *vp;
    const param_desc_t *d;
    if (!ed_args_ok(cmd, a, na))
        return;
    if(cmd==ED_SET || (cmd==ED_TRACK_PARAM && na==4u) || ((cmd==ED_PATCH || cmd==ED_PARAM) && na && a[0]==1u))momentary_restore();
    ed_begin(cmd);
    for (i = 0; i < sizeof ED_HANDLERS / sizeof *ED_HANDLERS; i++)
        if (ED_HANDLERS[i](cmd, a, na)) {
            ed_send();
            return;
        }
    switch (cmd) {
#if MELODEE_AUDIO_PROFILE && MELODEE_AUDIO_BENCH
    case 101:
        ed_cpu_reply(a, na);
        break;
#endif
#if MELODEE_CARD_RINGS
    case 95: {                                     /* card kits' rings: 1 resets the longest wait (tools/card_stats.py) */
        uint32_t v[30], n = na && a[0] == 2u ? rcd_log_out(v) : rcd_stats(v, na && a[0]);   /* (2: the dropout log) */
        ed_b(0); ed_b(n);
        ed_u35s(v, n);
        break;
    }
#endif
    case 100: {
#ifdef FM1_IRQ_TARGET
        if(na){ed_b(1);break;}
        uint32_t values[8u+NPART];fm1_irq_off();
        values[0]=fm1_clock_mhz_of(fm1_clock_mult());values[1]=audio_timer5_max_ticks;values[2]=audio_irq_max_ticks;
        values[3]=MELODEE_AUDIO_PROFILE;values[4]=MELODEE_AUDIO_BENCH;values[5]=MELODEE_ADMISSION;values[6]=HALF_FRAMES;
        for(uint32_t p=0;p<NPART;p++)values[7u+p]=trk_nvoice(&trk[p]);
        values[7u+NPART]=(uint32_t)settings_budget;
        fm1_irq_on();ed_b(0);ed_b(2);ed_b(8u+NPART);
        ed_u35s(values,8u+NPART);
#else
        ed_b(2);
#endif
        break;
    }
    case 98: {
#if MELODEE_AUDIO_PROFILE
#if MELODEE_AUDIO_BENCH
        /* Guarded, RAM-only scheduler calibration. One group's split is
         * fixed at publication; the next group sees a new allowance. */
        if(na && a[0]==5u){
            if((na!=1u && na!=6u) || (na==6u && (a[5]>15u || (ed_bk_r32(a+1u)>31000u && ed_bk_r32(a+1u)!=AUDIO_BATCH_SERVICE_AUTO)))){ed_b(1);break;}
            if(na==6u){
                if(!AUDIO_LAB_GUARDED()){ed_b(3);break;}
                audio_batch_service_allowance=ed_bk_r32(a+1u);
            }
            ed_b(0);ed_b(5);ed_u35(audio_batch_service_allowance);break;
        }
#endif
        if(na==1u && a[0]==4u){
            /* Actual committed headers, including settings (backup inventory
             * exports live preferences). Reads validate object CRCs as usual. */
            ed_b(0);ed_b(4);ed_b(OBJ_COUNT);
            for(uint32_t obj=0;obj<OBJ_COUNT;obj++){
                st_hdr_t h;int cur=st_current(obj,&h);
                ed_b(cur>=0);
                ed_u35(cur>=0?h.len:0);ed_u35(cur>=0?h.crc:0);ed_u35(cur>=0?h.seq:0);
                fm1_wdt_feed();
            }
            break;
        }
        if(na && a[0]==3u){
            static uint8_t original_slot;
            if(na>2u || (na==2u && a[1]>1u)){ed_b(1);break;}
            if(na==2u){
                if(a[1] && !audio_lab_guard){
                    uint32_t busy=transport_busy() || momentary.active || template_old();
                    for(uint32_t p=0;p<NPART;p++)for(uint32_t v=0;v<NVOICE;v++)busy|=trk[p].v[v].active;
                    if(busy){ed_b(3);break;}
                    original_slot=proj_cur;
                }
                if(!a[1] && audio_lab_guard)proj_cur=original_slot;
                audio_lab_guard=a[1];
            }
            ed_b(0);ed_b(3);ed_b(audio_lab_guard);break;
        }
        if(na==1u && a[0]==2u){
            uint32_t hist[AP_HIST_BINS],peak;
            fm1_irq_off();memcpy(hist,audio_profile_hist,sizeof hist);peak=audio_profile_irq_max;fm1_irq_on();
            ed_b(0);ed_b(2);ed_b(AP_HIST_BINS);
            ed_u35(AP_HIST_TICKS);
            ed_u35(peak);
            ed_u35s(hist,AP_HIST_BINS);
            break;
        }
        uint32_t values[AP_COUNT*3u+5u];
        if(na>1u || (na && a[0]>1u)){ed_b(1);break;}
        fm1_irq_off();
        for(uint32_t k=0;k<AP_COUNT;k++){
            values[k*3u]=audio_profile[k].ticks;values[k*3u+1u]=audio_profile[k].calls;values[k*3u+2u]=audio_profile[k].max_ticks;
        }
#if MELODEE_DUAL_CORE
        values[AP_COUNT*3u]=audio_worker.job_ticks;values[AP_COUNT*3u+1u]=audio_worker.wait_ticks;
        values[AP_COUNT*3u+2u]=audio_worker.jobs;values[AP_COUNT*3u+3u]=audio_worker.waits;
#else
        for(uint32_t k=0;k<4u;k++)values[AP_COUNT*3u+k]=0;
#endif
#ifdef FM1_IRQ_TARGET
        values[AP_COUNT*3u+4u]=fm1_clock_mhz_of(fm1_clock_mult());
#else
        values[AP_COUNT*3u+4u]=0;
#endif
        if(na && a[0]){
            memset(audio_profile,0,sizeof audio_profile);
            memset(audio_profile_hist,0,sizeof audio_profile_hist);
            audio_profile_irq_pending=audio_profile_irq_max=0;
#if MELODEE_DUAL_CORE
            audio_worker.job_ticks=audio_worker.wait_ticks=audio_worker.waits=0;
#endif
        }
        fm1_irq_on();ed_b(0);ed_b(1);ed_b(AP_COUNT);
        ed_u35s(values,AP_COUNT*3u+5u);
#else
        ed_b(2);
#endif
        break;
    }
#if MELODEE_AUDIO_BENCH
    case 99: {
        if(na!=1u || a[0]>1u){ed_b(1);break;}
        fm1_irq_off();audio_bench_until=a[0]?fm1_ticks()+30u*24000000u:0;fm1_irq_on();
        ed_b(0);break;
    }
#endif
#if defined(MELODEE_FX_PROFILE) && MELODEE_FX_PROFILE && defined(FM1_IRQ_TARGET)
    case 97: {
        uint32_t rc=0;
        if((na==6u || (na==7u && a[6]<=1u)) && a[0]<=15u && a[1]<FX_AUDIO_COUNT && a[2]<FX_AUDIO_COUNT && a[3]<FX_AUDIO_COUNT){
            fx_profile_request=a[0]?((uint32_t)(na==7u?a[6]:0u)<<30u)|((uint32_t)a[0]<<26u)|((uint32_t)a[5]<<19u)|((uint32_t)a[4]<<12u)|((uint32_t)a[3]<<8u)|((uint32_t)a[2]<<4u)|a[1]:0;
        }else if(na)rc=1;
        uint32_t values[14];fm1_irq_off();values[0]=fx_profile_control;values[13]=fx_hw_status;
        for(uint32_t k=0;k<4u;k++){values[1+k*3]=fx_profile_ticks[k];values[2+k*3]=fx_profile_blocks[k];values[3+k*3]=fx_profile_max[k];}fm1_irq_on();
        ed_b(rc);ed_u35s(values,14u);
        break;
    }
#endif
#if MELODEE_USB_AUDIO
    case ED_AUDIO_STATS: {                         /* flags: 1 resets maxima, 2 voices, 4 cores, 8 memory, 16 part victims,
                                                    * 32 complete timing, 64 stack high-water marks */
        /* the highest flag of 64..2 picks the counters: their count and the reply's format (8..3; none: 20, format 2) */
        static const uint8_t ED_AS_COUNT[7] = {70u, 64u, 55u, 47u, 32u, 26u, 20u};
        uint32_t snapshot[70] = {0}, form = 0, count;
        while (form < 6u && !(na && (a[0] & (64u >> form))))
            form++;
        count = ED_AS_COUNT[form];
        fm1_irq_off();
        snapshot[0] = ua.play_alt;
        snapshot[1] = ua.cap_alt;
        snapshot[2] = UA_RATE;
        snapshot[3] = UA_RATE;
        snapshot[4] = ua.pw - ua.pr;
        snapshot[5] = ua.cw - ua.cr;
        snapshot[6] = ua.play_underruns;
        snapshot[7] = ua.play_overruns;
        snapshot[8] = ua.cap_underruns;
        snapshot[9] = ua.cap_overruns;
        snapshot[10] = ua.bad_packets;
        snapshot[11] = ua.rx_packets;
        snapshot[12] = ua.tx_packets;
        snapshot[13] = ua.missed_frames;
        snapshot[14] = ua.poll_max_ticks / FM1_TICKS_PER_US;
        snapshot[15] = ua.service_max_ticks / FM1_TICKS_PER_US;
        snapshot[16] = melodee_dbg.late;
        snapshot[17] = ua_feedback();
        snapshot[18] = melodee_dbg.max_us;            /* render time excludes TIMER5; shedding includes it */
        snapshot[19] = song.cpu_q8;
        if (count >= 26u) {
            for (uint32_t p = 0; p < NPART; p++) {
                for (uint32_t v = 0; v < NVOICE; v++) {
                    snapshot[20] += trk[p].v[v].active && trk[p].v[v].stage != 4u;
                    snapshot[21] += trk[p].v[v].active && trk[p].v[v].gate;
                }

            }
            snapshot[24] = shed_count;
            snapshot[25] = voice_kills;
        }
#if MELODEE_DUAL_CORE
        if (count >= 32u) {
            snapshot[26] = audio_worker_online;
            snapshot[27] = audio_worker.jobs;
            snapshot[28] = audio_worker.max_job_ticks / FM1_TICKS_PER_US;
            snapshot[29] = audio_worker.max_wait_ticks / FM1_TICKS_PER_US;
            snapshot[30] = audio_worker.timeouts;
            snapshot[31] = eng_paired;
            snapshot[22] = audio_worker.rejected;    /* (22, 23: OBXF's, retired) misread requests, */
            snapshot[23] = fm1_core1_fault.count;     /* CPU1 faults: either retires the worker */
        }
#endif
        if (count >= 47u) {
            snapshot[32] = fm1_cache.status;
            snapshot[33] = fm1_cache.con_before;
            snapshot[34] = fm1_cache.data_before;
            snapshot[35] = fm1_cache.instruction_before;
            snapshot[36] = fm1_cache.con_after;
            snapshot[37] = fm1_cache.data_after;
            snapshot[38] = fm1_cache.instruction_after;
            snapshot[39] = fm1_cache.failure_address;
            snapshot[40] = fm1_cache.test_ticks / FM1_TICKS_PER_US;
            snapshot[41] = RESOURCE_CAPACITY;
            snapshot[42] = resource_used();
            snapshot[43] = resource_peak;
            snapshot[44] = resource_failures;
            snapshot[45] = RESOURCE_CACHE_AVAILABLE ? 28672u : 0u;
            for (uint32_t r = 0; r < RES_COUNT; r++)
                if ((uintptr_t)resource[r].ptr >= (uintptr_t)_resource_cache_start &&
                    (uintptr_t)resource[r].ptr < (uintptr_t)_resource_cache_end)
                    snapshot[46] += resource[r].size;
        }
        if (count >= 55u)
            for (uint32_t p = 0; p < NPART; p++) {
                snapshot[47u+p] = shed_part[p];
                snapshot[51u+p] = voice_kills_part[p];
            }
        if(count>=64u){
            /* Upper envelope includes measured C entry/exit and allows one
             * TIMER5 preemption during the short assembly footer, plus 4 us
             * for register/timestamp/return overhead at supported clocks. */
            uint32_t upper=(audio_irq_max_ticks+audio_timer5_max_ticks+96u+23u)/24u;
            snapshot[55]=audio_full_max_us>upper?audio_full_max_us:upper;snapshot[56]=audio_full_last_us;
            snapshot[57]=audio_deadline_misses;snapshot[58]=audio_target_exceeded;
            snapshot[59]=audio_batch_pairs;snapshot[60]=capacity_steals;snapshot[61]=admission_rejections;
            snapshot[62]=MELODEE_ADMISSION;
#if MELODEE_AUDIO_BENCH
            snapshot[63]=(uint32_t)audio_bench_active()|(audio_bench_shed_requests<<1u);
#endif
        }
#ifdef FM1_IRQ_TARGET
        if (count == 70u)
            stack_report(snapshot + 64);           /* main.c */
#endif
        if (na && (a[0] & 1u)) {
            audio_full_max_us=0;
            audio_irq_max_ticks=0;
            audio_timer5_max_ticks=0;
            ua.poll_max_ticks = ua.service_max_ticks = melodee_dbg.max_us = 0;
#if MELODEE_DUAL_CORE
            audio_worker.max_job_ticks = audio_worker.max_wait_ticks = 0;
#endif
        }
        fm1_irq_on();
        ed_b(8u - form);
        ed_u35s(snapshot, count);
        break;
    }
#endif
#if MELODEE_CORE1_TEST && MELODEE_DUAL_CORE
    case ED_CORE1_TEST: {        /* mode: 0 report, 1 misread request, 2 null job, 3 stalled job, 4 reboot */
        uint32_t mode = na ? a[0] : 0u, rc = 0, waited = 0, v[16];
        if (mode == 4u) {                           /* (a[1] 1: keep fm1_core1_bar, else clear it as power-off does) */
            reset_intended();
            if (!(na > 1u && a[1]))
                fm1_core1_bar.magic = 0;
            fm1_reboot();
        }
        if (mode == 10u) {                          /* a CPU0 crash (the master_out report): fetch from 0 */
            void (*volatile crash)(void) = 0;
            crash();
        }
        if (mode == 9u) {                           /* 9: raw P33 0x00..0x3F, then 0x72 0x74 0x90 0x92 0x9B, 7 bits + 1 */
            static const uint8_t extra[5] = { 0x72, 0x74, 0x90, 0x92, 0x9B };
            uint8_t r[69];
            fm1_irq_off();
            for (i = 0; i < 64u; i++)
                r[i] = fm1_p33_read(i);
            for (i = 0; i < 5u; i++)
                r[64 + i] = fm1_p33_read(extra[i]);
            fm1_irq_on();
            ed_b(mode); ed_b(rc);
            for (i = 0; i < 69u; i++) {
                ed_b(r[i] & 0x7Fu);
                ed_b(r[i] >> 7);
            }
            break;
        }
        if (mode == 5u || mode == 7u || mode == 8u) {   /* 5 rails + clock (read only), 7 count misreads only */
            fm1_irq_off();                          /* (a[1]), 8 hold (a[1]) / release eight notes on track 0 */
            if (mode == 8u)
                for (i = 0; i < 8u; i++) {
                    if (na > 1u && a[1])
                        trk_note_on(&trk[0], 41u + 3u * i, 100u);
                    else
                        trk_note_off(&trk[0], 41u + 3u * i);
                }
            if (mode == 7u)
                core1_test_count_only = na > 1u && a[1];
            for (i = 0; i < FM1_RAILS; i++)
                v[i] = fm1_power_get(i);
            v[3] = (uint32_t)fm1_core1_barred(); v[4] = bootguard.failed;
            v[5] = 0;                           /* (reserved: the boot retune's undo flag until 1.3.4 / 1.4, which never retune) */
            fm1_clock_regs(v + 6);
            v[11] = audio_worker.misread; v[12] = fm1_core1_fault.count;
            v[13] = fm1_cpu_ticks();
            fm1_irq_on();
            v[14] = audio_worker.rejected; v[15] = (uint32_t)audio_worker_online;
            ed_b(mode); ed_b(rc);
            ed_u35s(v, 16u);
            break;
        }
        if (mode >= 1u && mode <= 3u && !audio_worker_online)
            rc = 1;                                 /* no worker (any more) */
        else if (mode >= 1u && mode <= 3u) {
            uint32_t t0 = fm1_ticks();
            fm1_irq_off();                          /* the audio ISR neither submits nor checks meanwhile */
            if (mode == 1u) {                       /* what an affected unit's CPU1 reads (#17) */
                uint32_t r = fm1_aw_load(&audio_worker.request);
                fm1_aw_store(&audio_worker.request, r + 0x00200000u);
                while (fm1_ticks() - t0 < 1000u * FM1_TICKS_PER_US)
                    ;
                fm1_aw_store(&audio_worker.request, r);
                audio_worker_check();
            } else {                                /* a fetch from 0 (#18's idle crash) or a hung job */
                audio_worker_submit(mode == 2u ? (audio_worker_fn)0 : core1_test_stall, 0);
                rc = audio_worker_join() ? 2u : 0u; /* 2: it "completed" */
            }
            waited = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
            fm1_irq_on();                           /* (a masked exception would be taken here) */
        }
        v[0] = (uint32_t)audio_worker_online; v[1] = audio_worker.rejected; v[2] = fm1_core1_fault.count;
        v[3] = fm1_core1_fault.cpu; v[4] = fm1_core1_fault.dbg; v[5] = fm1_core1_fault.pc;
        v[6] = fm1_core1_fault.rets; v[7] = audio_worker.timeouts; v[8] = melodee_dbg.halves; v[9] = waited;
        v[10] = fm1_core1_fault.emu;
        ed_b(mode); ed_b(rc);
        ed_u35s(v, 11u);
        break;
    }
#endif
    case ED_MOTION: {                                      /* (track, 5, bank, ..: another bank, ed_args_ok) */
        track_t *t = &trk[a[0]]; uint32_t rc = 0, k = a[0], bk = t->pattern;
        if (na > 2u && a[1] == 5u) { bk = a[2]; a += 2; na -= 2; }
        if (na > 1u && chain_busy()) rc = 3;
        else if (na > 1u) {
            if (a[1] == 1u) motion_set_enabled(t, a[2]);
            else if (a[1] == 2u) { load_begin(t, UNDO_PAT); motion_clear_bank(t, bk); load_end(t); }
            else if (a[1] == 3u) rc = motion_set_event_at(t, bk, a[2] & 63u, a[3] | ((a[2] & 64u) << 1), (int16_t)ed_rv(a + 4));
            else if (a[1] == 4u) {
                uint32_t id = a[3] | ((a[2] & 64u) << 1);
                if (motion_param(id) || (id >= MO_NATIVE && id < MO_NATIVE + MO_NATIVE_N))
                    motion_delete_event_at(t, bk, a[2] & 63u, na==6u ? id|(motion_native_event(id,ed_rv(a+4))?256u:0u) : id|512u);
                else rc = 1;
            }
            else rc = 1;
            ui.force = 1;
            ed_pat_own();
        }
        ed_motion_reply(k, bk, rc);
        break;
    }
    case ED_INFO: {
        static const uint8_t info[] = {
            NENGINES, P_COUNT, G_COUNT, NSTEP, P_E0,                /* [0..4], then the engines' names by handle */
            ED_TRK,                                                 /* [5] v3 */
            0,                                                      /* project-based SONG retired: tagged bank SONG below */
            0x55, 1,                                                /* [7] tagged preferences v1: commands 34..38 (caps) */
            0x4d, 2, MOTION_MAX, 1,                                 /* [9] motion v2: native ids, chance v1 */
            0x42, 1, 3,                                             /* bounded full-backup read + restore */
            0x50, 4, NPAT, CHAIN_ROWS,                              /* bank controls: 73/74 */
            0x55, 1, UP_SLOTS & 127u, UP_SLOTS >> 7,                /* shared library, command 80 */
            0x53, 1, ED_CAPS,                                       /* Studio: CAPS (39) says what else */
            0x59, 1, ED_SCHEMA,                                     /* the synths: SCHEMA, PATCH, SYSEX, PARAM (85..88) */
            0x49, 1, ENGI_MIDI, USER_GENERAL, USER_NATIVE_FM, USER_NATIVE_CZ, USER_NATIVE_P5 };   /* 2.0: handles mean
                                                                     * nothing past this session (84 op 6 names their IDs):
                                                                     * the MIDI Track's, the user kinds of FAV_GET/SET */
        ed_str("MELODEE " MELODEE_VERSION, 24);
        ed_bytes(info, 5u);
        for (i = 0; i < NENGINES; i++)
            ed_str(eng_name(i), 8);
        ed_bytes(info + 5, 4u);
        ed_b(ed_ui_caps());
        ed_bytes(info + 9, sizeof info - 9u);
        break;
    }
    case ED_GET:
    case ED_SET:
        if (!(d = ed_desc(a[0], a[1], &vp)))         /* (ed_args_ok: GET 2 bytes, SET 4) */
            return;
        if (cmd == ED_SET && !(a[0] ? global_reserved(a[1]) : param_reserved(a[1])) && !(chain_busy() && !a[0] && a[1] >= P_SLEN && a[1] <= P_SGATE)) {
            if (a[0] == 1 && a[1] == G_ENGSEL) {          /* engine change: the safe path */
                set_engine((uint32_t)clamp(ed_rv(a + 2), 0, NENGINES - 1));
            } else if (d->max > d->min) {
                int32_t value=ed_value(d,a+2);
                if(a[0]==1 && a[1]>=G_MFXTYPE && a[1]<=G_MFX3TYPE && (a[1]-G_MFXTYPE)%FX_PARAMS==0u){
                    uint32_t flags=motion_guard();shared_fx_select(song.g,(a[1]-G_MFXTYPE)/FX_PARAMS,value);motion_unguard(flags);
                }else{
                    if (a[0] == 0 && a[1] == P_SCALE)
                        scale_tuning_follow(TSEL, (uint32_t)*vp, (uint32_t)value);
                    *vp=(int16_t)value;
                }
                if (a[0] == 1 && (a[1] == G_A4 || a[1] == G_BUDGET))
                    settings_save();
                if (a[0] == 0) {
                    (void)motion_capture(TSEL, a[1], *vp);
                    load_extend(TSEL);                      /* (ui.c undo: an audition's values after G_ENGSEL) */
                    if (scale_shared(a[1]))
                        scale_share(TSEL);
                }
            }
            ui.force = 1;
            ed_w.v[a[0] ? P_COUNT + a[1] : a[1]] = *vp;   /* the editor's own change: no push */
        }
        ed_xyv(a[0], a[1], *vp);
        break;
    case ED_DUMP:
        for (i = 0; i < ED_NV; i++)                       /* the editor gets them all here */
            ed_w.v[i] = *ed_val(i);
        ed_track_values(TSEL);
        for (i = 0; i < G_COUNT; i++)
            ed_v(*ed_val(P_COUNT + i));
        ed_b(TSEL->preset >> 7);
        break;
    case ED_DESC: {                       /* scope, id [, count (CAPS R)]: with a count, from id on, each as its length (14
                                           * bits) and the one-id body, as many whole ones as fit (one at least): a Bluetooth
                                           * read is a round trip a request */
        uint32_t k = 0, at;
        ed_bytes(a, 2u);
        do {
            if (!(d = ed_desc(a[0], a[1] + k, &vp)))
                break;
            at = ed_n;
            if (na > 2u)
                ed_n += 2u;
            ed_b(d->fmt);
            ed_v(d->min);
            ed_v(d->max);
            ed_v(d->def);
            ed_str(d->label, 8);
            ed_str(d->unit, 8);
            if (d->fmt == F_ENUM && d->names)              /* the full SCL catalogue fits the 1024-byte reply */
                for (i = 0; i <= (uint32_t)(d->max - d->min) && i < 96u; i++)
                    ed_str(d->names[i+d->min], 8);
            if (k && ed_n >= sizeof ed_out - 1u) {         /* (cut: the next request starts with it) */
                ed_n = at;
                break;
            }
            if (na > 2u) {
                ed_out[at] = (uint8_t)((ed_n - at - 2u) & 127u);
                ed_out[at + 1u] = (uint8_t)((ed_n - at - 2u) >> 7);
            }
        } while (++k < (na > 2u ? a[2] : 1u));
        if (!k)
            return;
        break;
    }
    case ED_STEP_GET:
    case ED_STEP_SET:
    case ED_TRACK_STEP: {                                  /* [track,] index [, step] -> [track,] index, step (11 bytes) */
        uint32_t tk = cmd == ED_TRACK_STEP, k = tk ? a[0] : song.sel, s = a[tk];   /* (STEP_*: the selected track) */
        track_t *t = &trk[k];
        if (k >= NTRK || s >= NSTEP)
            return;
        if (cmd != ED_STEP_GET && na - tk >= 9u && !chain_busy())
            ed_step_put(&t->step[s], a + 1 + tk, na - 1u - tk);
        if (k == song.sel)
            ed_w.st[s] = ed_step_sig(&seq_steps(t)[s]);
        ed_bytes(a, 1u + tk);
        ed_step_reply(&seq_steps(t)[s]);
        break;
    }
    case ED_PRESET:                                        /* engine, preset */
        if (a[0] >= NENGINES)
            return;
        if (a[0] != TSEL->eng_req)
            set_engine(a[0]);
        apply_preset(a[1] | (na >= 3u ? (uint32_t)a[2] << 7 : 0u));   /* [, high bits]: PROPHET has 201 */
        ui.force = 1;
        ed_sound(TSEL);
        ed_b(TSEL->preset >> 7);
        break;
    case ED_PROJECT:                                       /* 0 = load, 1 = save, 2 = query; slot 0..3 */
        if (a[0] > 2u || a[1] >= 4u)
            return;
        if (a[0] == 1u) {
            if (ed_flash_stop() || project_save(a[1]))
                return;                              /* the legacy reply has no failure bit: do not confirm a failed save */
        }
        else if (a[0] == 0u)
            project_load(a[1] & 3u);
        ed_b(a[0]);
        ed_b(a[1] & 3u);
        ed_b(project_used(a[1] & 3u));
        break;
    case ED_NAMES: {                                       /* engine [, first lo, hi] -> preset names of an engine */
        const engine_t *en;
        uint32_t s0, n = 0, room, np;
        char nm[MOD_PST_NAME + 1u];                        /* (a synth module's names: its file's, not loaded) */
        if (a[0] >= NENGINES)
            return;
        en = ENGINES[a[0]];
        np = eng_npresets(a[0]);
        s0 = na >= 3u ? a[1] | (uint32_t)a[2] << 7 : 0u;
        /* the names that fit (at most 127): engine, count, names, titles (2 x 9), total and first (4) */
        room = ed_left() - 2u - 18u - 4u;
        for (i = s0; i < np && n < 127u; i++, n++) {
            uint32_t len = 0;
            eng_preset_name(a[0], i, nm, sizeof nm);
            while (len < 20u && nm[len])
                len++;
            if (len + 1u > room)
                break;
            room -= len + 1u;
        }
        ed_b(a[0]);
        ed_b(n);
        for (i = 0; i < n; i++) {
            eng_preset_name(a[0], s0 + i, nm, sizeof nm);
            ed_str(nm, 20);
        }
        for (i = 0; i < 2u; i++)                           /* then the two edit-page titles */
            ed_str(en->page_title[i], 8);
        ed_u14(np);                                        /* then all presets and this page's first: the */
        ed_u14(s0);                                        /* editor asks again from s0 + n until it has them */
        break;
    }
    case ED_SMP_BEGIN: case ED_SMP_WRITE: case ED_SMP_END: case ED_SMP_ERASE:
        return;                                           /* retired: never write pattern storage */
    case ED_SMP_INFO:
        ed_b(0); ed_b(0);                                  /* no sample slots/material */
        break;
    case ED_UP_LIST: {                                     /* start, count -> start, count, total, per slot: used, engine, name */
        uint32_t s0 = a[0], cnt = ed_page(s0, a[1] > 16u ? 16u : a[1], 128u);
        ed_b(s0);
        ed_b(cnt);
        ed_b(128u);
        for (i = s0; i < s0 + cnt; i++) {
            char nm[13] = {0};
            uint32_t u = (uint32_t)up_used(i);
            if (u)
                memcpy(nm, up_rec(i)->name, 12u);
            ed_b(u);
            ed_b(u ? up_rec(i)->engine : 0u);
            ed_str(nm, 12);
        }
        break;
    }
    case ED_UP_GET: {                                      /* slot -> slot, used, engine, name, P_COUNT x v14, 16 x (note,
                                                            * flags), (v5) kind [, 16 x hi] (upreset.c up_parse) */
        int16_t v[P_COUNT];
        char nm[13] = {0};
        const up_rec_t *r;
        uint32_t u;
        if (a[0] >= 128u)
            return;
        r = up_rec(a[0]);
        u = (uint32_t)up_used(a[0]);
        if (u)
            up_values(r, v);                               /* today's P_* order, clamped */
        if (u)
            memcpy(nm, r->name, 12u);
        ed_b(a[0]);
        ed_b(u);
        ed_b(u ? up_engine(a[0]) : 0u);
        ed_str(nm, 12);
        for (i = 0; i < P_COUNT; i++)
            ed_v(u ? v[i] : 0);
        for (i = 0; i < 16u; i++) {
            ed_b(u ? r->note[i] & 0x7Fu : 0u);
            ed_b(u ? r->flags[i] & 0x7Fu : 0u);
        }
        ed_b(u && up_grid(r));                  /* kind: 1 = a drum grid, then bit 7 of each step's */
        for (i = 0; u && up_grid(r) && i < 16u; i++)   /* hits (bit 0) and accents (bit 1) */
            ed_b((uint32_t)(r->note[i] >> 7) | (uint32_t)(r->flags[i] >> 7) << 1);
        break;
    }
    case ED_UP_PUT: {                                      /* slot, engine, name, values, pattern -> slot, rc */
        static up_rec_t r;
        uint32_t slot = 0, rc;
        if (na < 1u)
            return;
        rc = (uint32_t)up_parse(a, na, &r, &slot);
        if (!rc && ed_flash_stop())
            rc = 2;
        if (!rc) {
            int16_t v[P_COUNT];
            up_values(&r, v);                              /* each value inside its range */
            for (i = 0; i < P_COUNT; i++)
                up_set_value(&r, i, v[i]);                 /* the record's own form (v4: a byte each) */
            rc = up_put(slot, &r) ? 2u : 0u;
        }
        ed_b(a[0]);
        ed_b(rc);
        break;
    }
    case ED_UP_STORE: {                                    /* slot, name -> slot, rc */
        char nm[13] = {0};
        uint32_t n0, rc = 1;
        if (na < 1u)
            return;
        for (n0 = 0; 1u + n0 < na && a[1 + n0] && n0 < 13u; n0++)
            ;
        if (a[0] < 128u && (!n0 || up_name_ok(a + 1, n0)) &&
            (1u + n0 == na || (2u + n0 == na && !a[1u + n0]))) {   /* "" = automatic name */
            for (i = 0; i < n0; i++)
                nm[i] = (char)a[1 + i];
            int r;
            r = ed_flash_stop() ? 2 : up_store(a[0], nm);
            rc = r ? 2u : 0u;
        }
        ed_b(a[0]);
        ed_b(rc);
        break;
    }
    case ED_UP_LOAD:                                       /* slot -> slot, rc */
        ed_b(a[0]);
        ed_b(a[0] < 128u && !up_load(a[0]) ? 0u : 1u);
        break;
    case ED_UP_ERASE:
        ed_b(a[0]);
        ed_b(a[0] >= 128u ? 1u : ed_flash_stop() || up_put(a[0], 0) ? 2u : 0u);
        break;
    case ED_WATCH: {                                       /* on [, bits 7..] -> on [, bits 7..] */
        uint32_t was = ed_w.on ? ed_w.bits : 0u, bits = a[0] | (na > 1u ? (a[1] & 1u) << 7 : 0u);   /* (3 s without a
                                                                                             * request: not watching) */
        ed_w.on = a[0] & 1u;
        ed_w.v4 = (uint8_t)(ed_w.on && (a[0] & 2u));     /* v4: also TRACK_CHANGED; the reply says it is known */
        ed_w.bits = (uint8_t)(ed_w.on ? bits : 0u);       /* Studio: bits 2..4 (editor_session.c), 5 (editor_song.c),
                                                           * 6 (editor_patterns.c), 7 (editor_device.c: a second byte) */
        ed_w.resets = ED_EPOCH();
#if MELODEE_BLE_EDITOR
        ed_w.link = ed_link;                             /* (the pushes go where WATCH came from) */
#endif
        if (ed_w.on && (!(was & 1u) || bits < 4u)) {     /* (Studio's WATCH while watching: no push is lost) */
            ed_shadow();
            ed_w.psig[0] = ed_tracks_body(0);              /* (what the pushes compare with; then the reply) */
            ed_w.psig[1] = ed_tp_body();
            ed_w.psig[2] = se.signature;
            ed_w.psig[3] = ed_pat_sig();
            ed_dev_known();
            ed_begin(ED_WATCH);
        }
        if (ed_w.bits & ~was & 16u)
            memset(peak_seen[1], 0, sizeof peak_seen[1]);   /* METERS from now on */
        ed_b(ed_w.bits);
        if (na > 1u)
            ed_b(ed_w.bits >> 7);
        break;
    }
    case ED_PING:
        ed_b(0);
        break;
    case ED_TRACK:                                         /* [track] -> selected, NTRK, per track: engine, preset, level, mute, armed */
        if (na >= 1u && a[0] < NTRK && a[0] != song.sel) {
            track_select(a[0]);
            if (ed_w.on)
                ed_shadow();                               /* the editor re-reads it: no RELOAD for this */
        }
        ed_b(ed_sel());
        ed_b(ED_TRK);
        for (i = 0; i < ED_TRK; i++) {
            ed_sound(&trk[i]);
            ed_v(trk[i].p[P_LEVEL]);
            ed_b(trk[i].p[P_MUTE] != 0);
            ed_b((song.rec >> i) & 1u);
        }
        for (i = 0; i < ED_TRK; i++)                       /* the presets' high bits, last */
            ed_b(trk[i].preset >> 7);
        break;
    case ED_TRACK_MIX: {                                   /* track [, level v14, mute] -> track, level, mute */
        track_t *t;
        int16_t *lv;
        if (a[0] >= NTRK)
            return;
        t = &trk[a[0]];
        lv = &t->p[P_LEVEL];
        if (na >= 4u) {
            if (!midi_track_only(t)) *lv = (int16_t)clamp(ed_rv(a + 1), 0, 127);
            t->p[P_MUTE] = (int16_t)(a[3] ? 1 : 0);
            ed_known(a[0], P_LEVEL);                       /* the editor's own change: no push */
            ed_known(a[0], P_MUTE);
            ui.force = 1;
        }
        ed_b(a[0]);
        ed_v(*lv);
        ed_b(t->p[P_MUTE] != 0);
        break;
    }
    case ED_TRACK_DUMP:                                    /* track -> track, engine, preset, P_COUNT x v14 */
        if (a[0] >= NTRK)
            return;
        ed_b(a[0]);
        ed_track_values(&trk[a[0]]);
        ed_b(trk[a[0]].preset >> 7);
        break;
    case ED_TRACK_PARAM: {                                 /* track, id [, v14] -> track, id, v14 */
        track_t *t;
        if (a[0] >= NTRK || a[1] >= P_COUNT)
            return;
        t = &trk[a[0]];
        d = ed_tdesc(t, a[1]);
        if (na >= 4u && !param_reserved(a[1]) && !(chain_busy() && a[1] >= P_SLEN && a[1] <= P_SGATE)) {
            if (d->max > d->min) {                         /* as SET: clamped; a fixed value stays */
                int32_t value = ed_value(d, a + 2);
                if (a[1] == P_SCALE)
                    scale_tuning_follow(t, (uint32_t)t->p[P_SCALE], (uint32_t)value);
                t->p[a[1]] = (int16_t)value;
            }
            (void)motion_capture(t, a[1], t->p[a[1]]);
            if (scale_shared(a[1]))
                scale_share(t);
            ed_known(a[0], a[1]);
            ui.force = 1;
        }
        ed_xyv(a[0], a[1], t->p[a[1]]);
        break;
    }
    case ED_PATTERN: {          /* (Studio: 2 with a 5th byte copies to that track, as PATTERNS' Copy to; 3 clears bank a[2],
                                 * 4 halves it, 5 doubles it, as SEQ's dialog: pattern_dialog.c) */
        uint32_t to = a[1] == 2u && na == 5u ? a[4] : NTRK;
        if (na < 2u || a[0] >= NTRK || a[1] > 5u || na != (a[1] == 0u ? 2u : a[1] == 2u ? (to < NTRK ? 5u : 4u) : 3u)) return;
        track_t *t = &trk[a[0]]; uint32_t rc = 0;
        if (a[1] == 1u) rc = pattern_request(t, a[2]);
        if (a[1] == 2u) rc = (uint32_t)pattern_copy_to(t, a[2], &trk[to < NTRK ? to : a[0]], a[3], 0);
        if (a[1] > 2u)
            rc = a[2] >= trk_npat(a[0]) ? 1u : (uint32_t)(a[1] == 3u ? pattern_key_delete(a[0], a[2]) : pattern_key_len(a[0], a[2], a[1] == 5u));
        ed_pat_own();
        ed_bytes(a, 2u); ed_b(rc); ed_b(t->pattern); ed_b(t->pattern_next < NPAT ? t->pattern_next : 127u); ed_b(trk_npat(a[0]));
        ui.force = 1;
        break;
    }
    case ED_BANK_SONG:                                     /* (ed_args_ok: an operation byte at least) */
    case ED_SONG: {
        uint32_t rc = 0, op = a[0];
        struct { uint8_t count; chain_row_t row[CHAIN_ROWS]; } c;
        if (op > (cmd == ED_SONG ? 3u : 4u)) return;
        if (op == 2u) rc = chain_prepare_from(na == 2u ? a[1] : 0u);   /* play (from a row) */
        else if (op == 3u) transport_req = 2;                          /* stop */
        else if (cmd == ED_SONG && op == 1u) {                         /* SONG: rows of (slot, repeats) */
            memset(&c, 0, sizeof c);
            if (na < 2u || a[1] > CHAIN_ROWS || na != 2u + 2u * a[1]) rc = 1;
            else {
                c.count = a[1];
                for (i = 0; i < c.count; i++) {
                    c.row[i].slot = a[2u + 2u * i];
                    c.row[i].repeat = a[3u + 2u * i];
                }
                for (i = 0; i < c.count; i++)
                    if (c.row[i].slot > CHAIN_HOLD || !c.row[i].repeat || c.row[i].repeat > 16u ||
                        (c.row[i].slot == CHAIN_HOLD && (!i || c.row[i-1u].slot == CHAIN_REST))) rc = 1;
                if (!rc && chain_busy()) rc = 2;
                if (!rc) {
                    chain_defaults(&chain_config); chain_config.count = c.count;
                    memcpy(chain_config.row, c.row, c.count * sizeof(chain_row_t));
                    for (uint32_t row = 0; row < c.count; row++) memset(chain_patterns[row], c.row[row].slot, NTRK);
                    ui.song_row = 0; ui.force = 1;
                }
            }
        } else if (op == 1u) {                                         /* BANK_SONG: rows of 4 banks + repeats */
            if (na < 2u || a[1] > CHAIN_ROWS || na != 2u + a[1] * 5u) rc = 1;
            else if (chain_busy()) rc = 2;
            else {
                for (uint32_t row = 0; row < a[1]; row++) {
                    for (uint32_t k = 0; k < ED_TRK; k++) if (a[2u + row * 5u + k] > CHAIN_HOLD || (a[2u + row * 5u + k] == CHAIN_HOLD && (!row || a[2u + (row-1u) * 5u + k] == CHAIN_REST))) rc = 1;
                    if (!a[6u + row * 5u] || a[6u + row * 5u] > 16u) rc = 1;
                }
                if (!rc) {
                    uint8_t loop = chain_config.rsv[CHAIN_LOOP];
                    chain_defaults(&chain_config); chain_config.rsv[CHAIN_LOOP] = loop; memset(chain_patterns, 0, sizeof chain_patterns);
                    chain_config.count = a[1];
                    for (uint32_t row = 0; row < a[1]; row++) {
                        memcpy(chain_patterns[row], a + 2u + row * 5u, ED_TRK);
                        chain_config.row[row] = (chain_row_t){chain_patterns[row][0], a[6u + row * 5u]};
                    }
                    ui.song_row = 0; ui.force = 1;
                }
            }
        } else if (op == 4u) {
            if (a[1] > 1u) rc = 1;
            else if (chain_busy()) rc = 2;
            else song_loop_set(a[1]);
        }
        ed_b(op); ed_b(rc); ed_b(chain_config.count); ed_b(chain.running); ed_b(chain.row); ed_b(chain.remaining);
        if (cmd == ED_SONG) {                              /* per row: the slot, the repeats */
            for (i = 0; i < chain_config.count; i++) {
                ed_b(chain_config.row[i].slot); ed_b(chain_config.row[i].repeat);
            }
            break;
        }
        for (uint32_t row = 0; row < chain_config.count; row++) {
            for (uint32_t k = 0; k < ED_TRK; k++) ed_b(chain_patterns[row][k]);
            ed_b(chain_config.row[row].repeat);
        }
        ed_b(chain_config.rsv[CHAIN_LOOP]);
        break;
    }
    default:
        return;
    }
    ed_send();
}

/* main loop: editor frames first; anything else stays for ota_service() */
static void ed_service(void)
{
    const uint8_t *p;
    uint32_t n;
#if MELODEE_BLE_EDITOR
    if (ed_ble_busy())
        return;                                            /* (a reply still going out over Bluetooth: ed_out is its) */
    ed_link = ed_w.link;
#endif
    ed_sync();                                             /* v2 pushes (while watched) */
    if (fm1_ms - ed_w.last_ms > 3000u)
        ed_punch_release();                                /* (PUNCH: 3 s without a request, the editor's effect stops) */
    ed_device_poll();                                      /* (MLEARN's wait, BLE's scan) */
#if MELODEE_BLE_EDITOR
    ed_link = 0;
    if (!ota_frame_get(&p, &n)) {
        if (!mbe.ready)
            return;
        RING_PUBLISH();                                    /* (the frame after its length) */
        p = mbe.in; n = mbe.ready; ed_link = 1;
        if (n < 4u || p[0] != ED_HDR0 || p[1] != ED_HDR1 || p[2] != ED_HDR2 || p[3] >= 96u || !(ED_BLE_OK[p[3] >> 3] >> (p[3] & 7u) & 1u)) {
            ed_frame_done();                               /* (not Studio's, or USB only: no reply) */
            return;
        }
        goto editor;
    }
#else
    if(!ota_frame_get(&p,&n))return;
#endif
#ifdef INSTALLER_REPORT_FRAME
    if (INSTALLER_REPORT_FRAME(p,n)) { ota_frame_done();return; }
#endif
    if(general_sysex_frame(p,n)){ota_frame_done();return;}
    if (n < 4u || p[0] != ED_HDR0 || p[1] != ED_HDR1 || p[2] != ED_HDR2)
        return;
#if MELODEE_BLE_EDITOR
editor:
#endif
    ed_w.last_ms = fm1_ms;                                 /* any request keeps WATCH alive */
    if (p[3] >= ED_SMP_BEGIN) {                            /* large frames: handled in place, then freed */
        ed_handle(p, n);
        ED_FRAME_DONE();
        return;
    }
    {
        static uint8_t f[64];
        uint32_t k = n > sizeof f ? sizeof f : n, i;
        for (i = 0; i < k; i++)
            f[i] = p[i];
        ED_FRAME_DONE();                                   /* free the frame buffer before replying */
        ed_handle(f, k);
    }
}
