/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * SMK-37 board layer: Copyright (C) 2026 M. Geisler (genkigenki/makkuro)
 * Melodee SMK-37 port: Copyright (C) 2026 Glenn Thomas Davis (glennonymous) */
/* SMK-37 playing (smk37-port.yaml keys, wheels, pedal), audio ISR side; seq.c includes it after key_off.
 *
 * Velocity: every key and pad press carries the unit's own velocity (smk_input.h: the factory curves), shaped by
 * KEY VELOCITY (the menu, smk_panel.c): DYNAMIC as played, SOFT (a light touch plays louder), HARD (a firm one
 * needed), FIXED 64 / 100 / 127 (100: what the FM-1's keys play). One helper, smk_vel, for keys, pads and outer keys.
 *
 * Outer keys: the keybed's 10 keys beyond the FM-1's 27 (C3..E3 below F3, G#5..C6 above G5) are keys 27..36 of
 * key_on / key_off: the selected part's key map past either end (kb_map: scale, octave, chords and strums; a DRUM
 * part's GM kit continues, so they play drums there). They play only while the keys play: not asleep, no layer or
 * punch key held, no DRUM grid or NAME keys.
 *
 * Pedal: sustain on the part it was pressed for. Down: a key released keeps its notes (input_off waits), and CC64
 * goes to MIDI OUT on that part's channel (a MIDI track holds its notes on the receiver). Up: the waiting notes end
 * unless a key holds them again. The jack reads ~985 with nothing in it; which way a pedal moves it differs, so the
 * level at power-on is its rest and a move of SMK_PEDAL_MOVE away from it is down (either polarity).
 *
 * Wheels (main loop smk_wheels: self-calibrating, smk_bend14 / smk_modw): the selected part's pitch bend and mod
 * wheel, as a MIDI controller on its channel would be (also sent to MIDI OUT). Bend: BEND RANGE (the menu, default
 * +-2 semitones); FM6 and PROPHET bend by their patch's own range, as for MIDI (bend_raw). Mod wheel: CC1 (the mod
 * matrix's MODW; FM6's wheel assign and PROPHET's LFO amount use it as on the instruments), and on the parts without
 * a mod wheel of their own (SID, CZ-1) a vibrato, 5.5 Hz, up to +-1/2 semitone (docs/06 FoMni). Another part
 * selected: the one before is left unbent, its wheel at 0. */

#include "smk_map.h"
static volatile uint8_t smk_keyvel, smk_bend_ix;           /* the menu's (smk_panel.c smk_prefs_poll) */
static volatile int16_t smk_bend14;                         /* the pitch wheel, -8192..8191 (smk_panel.c smk_wheels) */
static volatile uint8_t smk_modw;                           /* the mod wheel, 0..127 */
#define SMK_PEDAL_MOVE 300                                  /* raw counts away from rest: down */

/* ------------------------------------------------------------------------------------------------ pedal --- */
static uint8_t smk_sus_trk = 0xFF;                          /* the part the pedal is down for (0xFF: up) */
static uint32_t smk_sus[4];                                 /* its notes a released key left sounding */
static int smk_sus_keeps(const track_t *t, uint32_t note)   /* key_off: this tone waits for the pedal */
{
    if (smk_sus_trk != trk_index(t) || midi_track_only(t))
        return 0;
    smk_sus[note >> 5] |= 1u << (note & 31u);
    return 1;
}
static void smk_sus_release(void)
{
    track_t *t = &trk[smk_sus_trk % NTRK];
    for (uint32_t note = 0; note < 128u; note++)
        if ((smk_sus[note >> 5] >> (note & 31u)) & 1u && !midi_local_held(t, note))
            input_off(t, note);
    memset(smk_sus, 0, sizeof smk_sus);
    smk_sus_trk = 0xFF;
}
static void smk_pedal_block(void)
{
    static int32_t rest = -1;
    static uint8_t down;
    int32_t raw = fm1_in.pedal, d;
    if (fm1_in.frames < 300u)                               /* (the readings settle) */
        return;
    if (rest < 0)
        rest = raw;
    d = raw - rest;
    d = d < 0 ? -d : d;
    if (!down && d > SMK_PEDAL_MOVE) {
        uint32_t sel = song.sel % NTRK;
        down = 1;
        smk_sus_trk = (uint8_t)sel;
        midi_out_event(0x0Bu | (0xB0u | trk_midi_ch(sel)) << 8 | 64u << 16 | 127u << 24);
    } else if (down && d < SMK_PEDAL_MOVE / 2) {            /* (hysteresis) */
        uint32_t tr = smk_sus_trk % NTRK;
        down = 0;
        midi_out_event(0x0Bu | (0xB0u | trk_midi_ch(tr)) << 8 | 64u << 16);
        smk_sus_release();
    }
}
static void smk_sus_forget(uint32_t track)                  /* midi_forget_track: a panic, a new sound */
{
    if (smk_sus_trk == track)
        memset(smk_sus, 0, sizeof smk_sus);
}

/* ------------------------------------------------------------------------------------------- outer keys --- */
static void smk_outer_keys(void)
{
    int32_t e;
    while ((e = smk_extkey_take()) >= 0) {
        uint32_t key = (uint32_t)e >> 8, v = (uint32_t)e & 0x7Fu, k = smk_outer_of_key(key, SMK_KEY_F3, FM1_NKEY);
        if (k >= KB_N)
            continue;
        if (!v) {
            if (kb_note[k] != KB_SILENT && kb_chn[k])
                key_off(k, &trk[kb_trk[k] % NTRK]);
            kb_note[k] = KB_SILENT;
            continue;
        }
        if (kb_chn[k] && kb_note[k] != KB_SILENT)           /* (a lost release: end it first) */
            key_off(k, &trk[kb_trk[k] % NTRK]);
        kb_note[k] = KB_SILENT;
        if (kb_asleep || song.grid || (fm1_in.buttons & (kb_mask | punch_panel_mask)) || kb_lock || punch_panel_lock)
            continue;
        kb_trk[k] = (uint8_t)(song.sel % NTRK);
        kb_note[k] = (uint8_t)kb_map(&trk[kb_trk[k]], smk_outer_place(k));
        if (kb_note[k] == KB_SILENT)
            continue;
        kb_kvel[k] = (uint8_t)smk_vel(v, smk_keyvel);
        key_on(k, &trk[kb_trk[k]]);
    }
}

/* ------------------------------------------------------------------------------------------------ wheels --- */
static int smk_own_wheel(const track_t *t)                  /* the engines that use the mod wheel themselves */
{
    const engine_t *e = ENGINES[eng_idx(t->eng_req)];
    return e == &ENG_FM6 || t->eng_req == ENGI_PROPHET || e == &ENG_DRUM;
}
static void smk_wheels_block(uint32_t n)
{
    static uint8_t prev = 0xFF, lm = 0xFF, vib_was;
    static int32_t lb = 0x7FFFFFFF;
    static uint32_t ph;
    uint32_t sel = song.sel % NTRK, mc = trk_midi_ch(sel), m = smk_modw, moved;
    int32_t b = smk_bend14;
    track_t *t = &trk[sel];
    if (sel != prev) {
        if (prev < NTRK) {
            midi_bend_target[prev] = 0;
            trk[prev].bend_raw = 0;
            trk[prev].mw = 0;
        }
        prev = (uint8_t)sel;
        lb = 0x7FFFFFFF;
        lm = 0xFF;
        vib_was = 0;
    }
    moved = b != lb;
    if (moved) {
        uint32_t u = (uint32_t)(b + 8192);
        lb = b;
        t->bend_raw = (int16_t)b;
        midi_out_event(0x0Eu | (0xE0u | mc) << 8 | (u & 0x7Fu) << 16 | ((u >> 7) & 0x7Fu) << 24);
    }
    if (m != lm) {
        lm = (uint8_t)m;
        t->mw = (uint8_t)m;
        midi_out_event(0x0Bu | (0xB0u | mc) << 8 | 1u << 16 | m << 24);
    }
    if (drum_track(t))
        return;
    /* the target only when the wheel moved or the vibrato runs (and once as it stops): an incoming MIDI bend for
     * the same part wins until then (PROPHET: p5_update_bend makes its own from bend_raw) */
    uint32_t vib = m && !smk_own_wheel(t);
    if (moved || vib || vib_was) {
        int32_t q8 = smk_bend_q8(b, SMK_BEND_SEMIS[smk_bend_ix % SMK_BEND_N]);
        if (vib) {
            ph += smk_vib_step(n, FS);
            q8 += smk_vib_q8(ph, m);
        }
        midi_bend_target[sel] = q8;
    }
    vib_was = (uint8_t)vib;
}
