/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Keyboard, scale, arpeggiator, sequencer and transport.
 * Everything here runs in the audio ISR, once per CTL-sample block, and
 * ends in trk_note_on / trk_note_off: engines never see where a note came from.
 * Four tracks, one transport: every track's pattern loops on its own LEN / DIV /
 * SWING / GATE (polymeter). The keys play the selected track; MIDI IN by GLO > SYSTEM ROUT (G_ROUTE):
 * CH1-4 (0), CH5-8 (2), CH9-12 (3), CH13-16 (4) map only their four channels to tracks 1..4;
 * SEL (1) maps every channel to the selected track. QNT MPC overrides note destinations: E..H -> tracks 1..4.
 * Their CC1 (mod wheel), CC11 (expression) and
 * channel aftertouch go to the same track's modulation matrix (mod.c; the selected track: the one selected then).
 * A note into an armed track (song.rec) while
 * the transport runs preserves its original onset and independent held length
 * (recording.c). The STEP overview uses nearby steps and ties; optional P_RECQ
 * quantizes the newly captured onsets when recording ends. With the ARP on, the notes the arp
 * plays are recorded, not the keys held (what plays back is what was heard). A key or MIDI note plays a
 * chord when the track's CHRD is on (chord.c): its notes go through the same input as so many keys. */
#define KB_SILENT 255u
_Static_assert(KB_SILENT == 255u, "a silent key: an engine's keys() 255 (mod_abi3.h)");
static volatile uint8_t kb_asleep;
static uint32_t kb_prev;
static uint8_t kb_note[27], kb_trk[27];  /* per key: the note it started and on which track */
static uint8_t last_note = 60;
/* Stage's played notes, after scale/chord mapping. The ISR owns the held bits per
 * track; each track's last complete voicing survives release, including a tap between UI frames. */
static uint32_t live_held[NTRK][4], live_last[NTRK][4];
static uint8_t live_velocity[NTRK][128] __attribute__((section(".pool")));
static volatile uint8_t transport_req;   /* 1 start, 2 stop, 3 restart (from the UI) */
/* audio ISR -> the UI's STEP entry (ui_input.c seq_midi_events): the edges of the notes MIDI plays, with the track and
 * the pitch they went to (after the scale layout and the chord), so the UI never guesses after a change */
#define STEP_MIDI_Q 64u
static uint32_t step_midi_q[STEP_MIDI_Q];
static volatile uint32_t step_midi_w, step_midi_r;
static volatile uint8_t step_midi_overflow;
static void step_midi_edge(uint32_t track, uint32_t pitch, uint32_t on, uint32_t ch, uint32_t src)
{
    uint32_t w = step_midi_w;
    if (!song.seq_mode)
        return;
    if (w - step_midi_r >= STEP_MIDI_Q) {
        step_midi_overflow = 1;
        return;
    }
    step_midi_q[w % STEP_MIDI_Q] = (track << 7) | pitch | (on << 10) | (ch << 12) | (src << 16);
    RING_PUBLISH();
    step_midi_w = w + 1u;
}
static volatile uint8_t panic_req;       /* bit per track: release every sounding note (preset / engine change) */
#define MIDI_TRACK_FOLLOW 0x80u
static volatile uint8_t midi_hint;       /* MPC only: FOLLOW | (track + 1), for silent UI selection */

static uint32_t trk_index(const track_t *t) { return (uint32_t)(t - trk); }

static uint32_t trk_midi_ch(uint32_t i)
{ return midi_track_only(&trk[i % NTRK]) ? midi_track_channel(&trk[i % NTRK]) : i % NTRK; }
static uint32_t midi_event_source; /* 0: internal/test dispatch, 1 USB, 2 TRS */
#include "midi_knobs.c"
static int midi_track_accept(const track_t *t)
{
    return !midi_track_only(t) || !midi_event_source ||
           midi_event_source == (uint32_t)song.g[G_MIDI] + 1u || (midi_event_source == 2u && t->p[P_E1]);
}

static void live_note_on(const track_t *t, uint32_t note, uint32_t vel)
{
    uint32_t i, k = trk_index(t);
    if (pads_flag(t, MOD3_PD_HITS))
        return;
    live_held[k][note >> 5] |= 1u << (note & 31u);
    live_velocity[k][note] = (uint8_t)vel;
    for (i = 0; i < 4u; i++)
        live_last[k][i] = live_held[k][i];
}

/* the 27 keys from F: black or white, and the key's place among the keys of its colour (white 0..15, black
 * 0..10). The DRUM grid: white keys are steps, black keys 1..8 lanes, 9 ACC, 10 / 11 the page */
static int key_black(uint32_t k) { return (int)((0x54Au >> ((k + 5u) % 12u)) & 1u); }
static uint32_t key_place(uint32_t k)
{
    uint32_t i, n = 0;
    for (i = 0; i < k; i++)
        n += (uint32_t)(key_black(i) == key_black(k));
    return n;
}
enum { GK_ACC = NLANE, GK_PGDN, GK_PGUP };       /* black keys 9..11 on the grid */

static uint32_t scale_mask(const track_t *t)
{
    const micro_scale_t *s = micro_scale(t);
    if (s) { /* approximate pitch classes for the keyboard LEDs only */
        uint32_t mask = 0;
        for (uint32_t i = 0; i < s->count; i++)
            mask |= 1u << ((s->pitch[i] + 5000) / 10000 % 12);
        return mask;
    }
    if (t->p[P_SCALE] >= (int32_t)SCALE_MICRO_END)      /* (the twelve-tone scales after the pitch tables) */
        return SCALE_MASK[SCALE_LEGACY + clamp(t->p[P_SCALE] - (int32_t)SCALE_MICRO_END, 0, (int32_t)(SCALE_TOTAL - SCALE_MICRO_END) - 1)];
    return SCALE_MASK[clamp(t->p[P_SCALE], 0, SCALE_LEGACY - 1)];
}

static uint32_t scale_count(const track_t *t)
{
    if (micro_scale(t)) return micro_scale(t)->count;
    uint32_t mask = scale_mask(t), count = 0;
    while (mask) {
        count += mask & 1u;
        mask >>= 1;
    }
    return count;
}

static int32_t mpc_degree(const track_t *t) { return clamp(t->p[P_MPCDEG], 1, (int32_t)scale_count(t)); }

/* scale degree `degree` from C4 (0 = the ROOT above C4) in the track's scale, + offset semitones and TRN. strict: a
 * note off the MIDI range is silent (else clamped). Scales of 5, 6, 8 or 12 notes repeat no degree */
static uint32_t scale_degree_map(const track_t *t, int32_t degree, int32_t offset, int strict)
{
    if (micro_active(t)) return micro_degree_map(t, degree, offset, strict);
    uint32_t mask = scale_mask(t), i;
    int32_t count = (int32_t)scale_count(t), oct, n;
    oct = degree / count;
    degree %= count;
    if (degree < 0) {
        degree += count;
        oct--;
    }
    for (i = 0; i < 12u; i++)
        if ((mask >> i) & 1u) {
            if (!degree)
                break;
            degree--;
        }
    n = 60 + t->p[P_ROOT] + 12 * oct + (int32_t)i + offset + t->p[P_TRANS];
    if (strict && (n < 0 || n > 127))
        return KB_SILENT;
    return (uint32_t)clamp(n, 0, 127);
}

/* note n (a key's or a MIDI note) through the WHITE / ALL layouts. WHITE (and MPC on the keys): the white keys walk
 * the scale from C4 = ROOT, the black keys are silent. ALL: every key the next degree of the scale */
static uint32_t scale_map(const track_t *t, int32_t n, int32_t offset)
{
    static const int8_t DEGREE[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
    int32_t degree;
    if (t->p[P_QUANT] == Q_ALL)
        return scale_degree_map(t, n - 60, offset, 1);
    if (t->p[P_QUANT] == Q_WHITE || t->p[P_QUANT] == Q_MPC) {
        if ((degree = DEGREE[n % 12]) < 0)
            return KB_SILENT;
        return scale_degree_map(t, degree + (n / 12 - 5) * 7, offset, 0);
    }
    return (uint32_t)clamp(n + offset + t->p[P_TRANS], 0, 127);
}

static uint32_t kb_map(const track_t *t, uint32_t k)
{
    const engine_t *e = ENGINES[eng_idx(t->eng_req)];   /* (the engine it switches to) */
    int32_t n;
    if (e->keys && (n = e->keys(t, k)) >= 0)           /* the engine's own key map (GM kit, slices) */
        return (uint32_t)n;
    n = 53 + (int32_t)k;
    if (t->p[P_QUANT] == Q_SNAP) {                     /* SNAP: every key, rounded down to the scale */
        if (micro_active(t)) {
            uint32_t note = micro_snap(t, n + t->p[P_TRANS]);
            return note == KB_SILENT ? note : micro_degree_map(t, (int32_t)note - 60, 12 * input_octave(t), 1);
        }
        uint32_t mask = scale_mask(t), guard = 12;
        n += 12 * input_octave(t) + t->p[P_TRANS];
        while (guard-- && !((mask >> (uint32_t)((n - t->p[P_ROOT] + 120) % 12)) & 1u))
            n--;
        return (uint32_t)clamp(n, 0, 127);
    }
    return scale_map(t, n, 12 * input_octave(t));
}

/* MPC Sample blank.xpj, data.tracks[0].program.padNoteMap.noteForPad: E01 = 100, F01 = 116
 * (F13 wraps to 0), G01 = 4, H01 = 20. Return E01..H16 as 0..63; A..D are 64..127. */
static uint32_t mpc_pad(uint32_t note) { return (note + 28u) & 127u; }

/* A MIDI note into track t: WHITE and ALL map it as the keys (without the octave buttons), OFF and SNAP move it by TRN.
 * MPC banks E..H play tracks 1..4, each pad 02 on DEG. Other banks / tracks are silent, kits too.
 * DRUM uses its finger-drumming layout; other kits and slices keep their own note map. KB_SILENT: none. */
static uint32_t midi_map(const track_t *t, uint32_t note)
{
    const engine_t *e = ENGINES[eng_idx(t->eng_req)];
    uint32_t pad = mpc_pad(note);
    if (t->p[P_QUANT] == Q_MPC && pad / 16u != trk_index(t))
        return KB_SILENT;
    if (t->p[P_QUANT] == Q_MPC && pads_on(t))
        return pads_mpc_note(t, pad);
    if (e->keys && e->keys(t, 0) >= 0)
        return note;
    if (t->p[P_QUANT] == Q_MPC)
        return scale_degree_map(t, (int32_t)(pad & 15u) - 1 + mpc_degree(t) - 1, 12 * input_octave(t), 1);
    if (t->p[P_QUANT] == Q_WHITE || t->p[P_QUANT] == Q_ALL)
        return scale_map(t, (int32_t)note, 0);
    if (micro_active(t) && t->p[P_QUANT] == Q_SNAP)
        return micro_snap(t, (int32_t)note + t->p[P_TRANS]);
    return (uint32_t)clamp((int32_t)note + t->p[P_TRANS], 0, 127);
}

#include "chord.c"

/* ------------------------------------------------------------- arp --- */
static void arp_add(track_t *t, uint32_t note)
{
    uint32_t i;
    if (t->p[P_AHOLD] && t->arp_phys == 0u)
        t->nheld = 0;                               /* new chord replaces the latched one */
    t->arp_phys++;                                  /* every key-down: arp_remove counts every key-up */
    for (i = 0; i < t->nheld; i++)
        if (t->held[i] == note)
            return;                                 /* repeated note-on: not a new note */
    if (t->nheld < 16u)
        t->held[t->nheld++] = (uint8_t)note;
    if (t->nheld == 1u) {
        t->arp_pos = 0xFFFFFFF;                     /* fire on this block */
        t->arp_idx = 0xFFFFFFFFu;
    }
}

static void arp_remove(track_t *t, uint32_t note)
{
    uint32_t i, k = 0;
    if (t->arp_phys)
        t->arp_phys--;
    if (t->p[P_AHOLD])
        return;
    for (i = 0; i < t->nheld; i++)
        if (t->held[i] != note)
            t->held[k++] = t->held[i];
    t->nheld = (uint8_t)k;
}

static void rec_note(track_t *t, uint32_t note, uint32_t vel);
static void rec_release(track_t *t, uint32_t note);
static volatile uint32_t seq_erase_request, seq_erase_generation;
static uint32_t seq_erase_transport;
static uint8_t seq_started;                     /* since the last block; audio ISR only (midi_sync_out_block) */
static uint32_t seq_advanced;                   /* this block's units so far (an external clock's LFO) */
static uint64_t seq_seek_units;                 /* the next start's place, from the top (midi_clock.c: Song Position) */
static uint8_t seq_erase_seen[NTRK];
#if BOARD_SMK37
static volatile uint32_t seq_erase_button;              /* (EDIT may be calibrated to button 16 or 17) */
static volatile uint32_t seq_erase_allow;               /* the buttons that may be held with EDIT (18 on the SMK-37) */
#define SEQ_ERASE_ALLOW(request) seq_erase_allow
#else
static volatile uint16_t seq_erase_button;
#define SEQ_ERASE_ALLOW(request) (((request) >> 16) & 0x3FFFu)
#endif
static int seq_erase_active(const track_t *t);
static int rec_on(const track_t *t) { return (((song.rec & ~song.rec_wait) >> trk_index(t)) & 1u) && song.playing && !chain.running; }
static int rec_any(void) { return (song.rec & ~song.rec_wait) && song.playing && !chain.running; }
static void recording_undo_capture(track_t *t);
static void recording_undo_clear(void);
static void seq_release(track_t *t);

#include "motion.c"
/* A section-local sound starts a new automation base without seeking the
 * continued note block. Restore the lane values held at its current step. */
static void song_sound_motion_chase(track_t *t)
{
    for (uint32_t step = 0; step <= t->seq_idx && step < (uint32_t)t->p[P_SLEN]; step++) motion_step(t, step, &motion);
}

static void arp_off(track_t *t)                  /* the sounding arp note ends (a recorded one too) */
{
    if (!recording_owns(t, t->arp_note)) trk_note_off(t, t->arp_note);
    if (rec_on(t))
        rec_release(t, t->arp_note);
    t->arp_note = 0;
}

/* n and gate_n: musical units (mix.c); a stopped external
 * transport uses real time converted to them for a tapped note's gate. */
static volatile uint32_t beat_pos, beat_n;      /* clock units into the beat, beat of the bar (0..3) */
static uint32_t punch_clock_samples(void)
{
    uint32_t beat = beat_samples();
    return (uint32_t)((uint64_t)beat_pos * beat / MIDI_BEAT_UNITS);
}
/* destructive edits wait for a track's loop end while it plays (ui_input.c dq_poll): its loop ends so far; the banks one
 * waits to destroy; the tracks kept silent from a loop end until it is done (a UI frame that missed the last step) */
static volatile uint16_t seq_loops[NTRK];
static volatile uint16_t seq_pend[NTRK];          /* a bit a bank (NPAT) */
static volatile uint8_t seq_hush;
static const step_t SEQ_HUSH_STEP = {.time = ST_REST};
static void arp_step(track_t *t, uint32_t n, uint32_t gate_n)
{
    uint32_t period, cnt, list[64], len = 0, i, j, o;
    int32_t sw;
    if (t->arp_note) {
        if (t->arp_off <= gate_n)
            arp_off(t);
        else
            t->arp_off -= gate_n;
    }
    if (!t->p[P_AMODE] || !t->nheld) {
        if (!t->nheld && t->arp_note)
            arp_off(t);
        return;
    }
    period = seq_div_samples((uint32_t)t->p[P_ARATE]);
    sw = t->p[P_ASWING] * (int32_t)period / 250;
    t->arp_pos += n;
    for (;;) {
        if (t->arp_pos < period + (uint32_t)((t->arp_idx & 1u) ? sw : -sw) && t->arp_pos != 0xFFFFFFF + n)
            return;
        if (t->arp_pos >= 0xFFFFFFFu)
            t->arp_pos = 0;
        else
            t->arp_pos -= period + (uint32_t)((t->arp_idx & 1u) ? sw : -sw);
        /* build the note list: held notes (sorted or as played) over OCT octaves */
        len = 0;
        for (i = 0; i < t->nheld; i++)
            list[i] = t->held[i];
        cnt = t->nheld;
        if (!t->p[P_AORDER])
            for (i = 1; i < cnt; i++)
                for (j = i; j > 0 && list[j - 1] > list[j]; j--) {
                    uint32_t x = list[j];
                    list[j] = list[j - 1];
                    list[j - 1] = x;
                }
        for (o = 0; o < (uint32_t)t->p[P_AOCT]; o++)
            for (i = 0; i < cnt && len < 64u; i++)
                if (micro_active(t)) {
                    uint32_t note = micro_degree_map(t, (int32_t)list[i] - 60 + (int32_t)scale_note_period(t) * (int32_t)o, 0, 1);
                    if (note < 128u) list[len++] = note;
                } else {
                    list[len++] = clamp((int32_t)list[i] + 12 * (int32_t)o, 0, 127);
                }
        if (!len) return;
        if (t->p[P_AMODE] == 6) { list[0] = t->held[t->nheld - 1u]; len = 1; } /* REPEAT: last played note, no octave traversal */
        t->arp_idx++;
        switch (t->p[P_AMODE]) {
        case 2:
            j = len - 1u - t->arp_idx % len;
            break;
        case 3: {
            uint32_t cyc = len > 1u ? 2u * len - 2u : 1u, k = t->arp_idx % cyc;
            j = k < len ? k : cyc - k;
            break;
        }
        case 4:
            j = rng() % len;
            break;
        default:
            j = t->arp_idx % len;
            break;
        }
        if (t->arp_note)
            arp_off(t);
        if ((uint32_t)(rng() & 127u) <= (uint32_t)t->p[P_APROB]) {
            t->arp_note = (uint8_t)list[j];
            t->arp_off = period * (uint32_t)t->p[P_AGATE] / 128u;
            if (rec_on(t))
                rec_note(t, t->arp_note, 100);           /* recording: what the arp plays */
            trk_note_on(t, t->arp_note, 100);
            chord_auto_observe(t, t->arp_note);
        }
        /* A recovered clock burst may cross several ARP steps. Consume them all
         * and retain the residual phase, just as the sequencer does. */
        if (t->arp_note) {
            if (t->arp_off <= t->arp_pos) arp_off(t);
            else t->arp_off -= t->arp_pos;
        }
    }
}

static void arp_tick(track_t *t, uint32_t n) { arp_step(t, n, n); }

/* -------------------------------------------------------- note input --- */
/* the length of step idx in samples: SWING (the track's + the global, at most 100) makes the even steps longer
 * and the odd ones shorter, so every odd step starts late */
static uint32_t step_samples(const track_t *t, uint32_t period, uint32_t idx)
{
    return swing_step_len(t, period, idx);   /* core.h: own + global, at most 100 */
}

#include "recording.c"
#include "note_history.c"
#include "recording_undo.c"

/* Capture: the selected track's notes (keys, MIDI, a chord's notes) while the transport runs and no track is recording,
 * with its place: the steps the track has entered since PLAY (cap_step) and the 1/256 of the step, as recording.c
 * keeps them. A ring of 8-byte events (RAM is the audio arena's: kept small); REC held writes the selected track's last
 * bars into its pattern (ui_input.c capture_take). Durations in 1/256 of a step; tr bit 7: still held.
 * A free take (cap_free): stopped, the clock our own, nothing armed, the pattern empty: what is played in its own time,
 * step and dur in ms from its first note; capture_take makes a loop of it. A rest over CAP_FREE_REST_MS starts it again */
#define CAP_N 128u
#define CAP_FREE_REST_MS 8000u
typedef struct { uint16_t step, dur; uint8_t on, note, vel, tr; } cap_ev_t;
static cap_ev_t cap_ev[CAP_N];
static uint32_t cap_w, cap_from;                /* events written; the first of this run of the transport */
static uint8_t cap_track = 255u;               /* one buffer owner; selecting another track discards the old take */
static uint16_t cap_step[NTRK];                 /* the step playing, counted from PLAY (65535 before the first) */
static uint8_t cap_free;
static uint32_t cap_free_t0, cap_free_last;     /* fm1_ms: its first note, its latest */
/* Called in the audio ISR or with audio interrupts paused. */
static void cap_select(uint32_t k)
{
    if (cap_track == k) return;
    cap_from = cap_w;
    cap_track = (uint8_t)k;
    cap_free = 0;
}
static uint32_t cap_frac(const track_t *t)      /* RECORD_UNIT fraction of the step playing */
{
    uint32_t span = step_samples(t, seq_div_samples((uint32_t)t->p[P_SDIV]), t->seq_idx);
    uint32_t on = t->seq_pos >= 0x7FFFFFFFu || !span ? 0u : (uint32_t)(((uint64_t)t->seq_pos * RECORD_UNIT) / span);
    return on > 65535u ? 65535u : on;
}
static uint32_t cap_now(const track_t *t)       /* the place now in 1/256 steps (mod 2^24) */
{
    uint32_t k = trk_index(t), st = t->seq_pos >= 0x7FFFFFFFu ? (uint16_t)(cap_step[k] + 1u) : cap_step[k];
    return (st << 8) + (cap_frac(t) >> 8);
}
static uint32_t cap_len(const cap_ev_t *e, uint32_t now)   /* its length (held: up to now), 1/256 steps */
{
    uint32_t d = (e->tr & 128u) ? (now - ((uint32_t)e->step << 8) - e->on) & 0xFFFFFFu : e->dur;
    return d < 1u ? 1u : d > 65535u ? 65535u : d;
}
static void cap_on(const track_t *t, uint32_t note, uint32_t vel)
{
    uint32_t k = trk_index(t), selected = song.sel, hint = midi_hint;
    /* MPC pads select their track in the next UI frame. Retain their first
     * onset too, using the pending selection published before MIDI playback. */
    if (trk[0].p[P_QUANT] == Q_MPC && (hint & MIDI_TRACK_FOLLOW))
        selected = (hint & ~MIDI_TRACK_FOLLOW) - 1u;
    /* Queued takes have not punched in yet: collect until recording starts,
     * then pause until the active take finishes. Other tracks cost no capture work. */
    if (k != selected || chain.running || rec_any())
        return;
    if (!song.playing) {
        if (chain.armed || song.rec || song.g[G_CLOCK])
            return;
        for (uint32_t i = 0; i < NSTEP; i++)
            if (t->step[i].n || t->step[i].hit)
                return;
    }
    cap_select(k);
    cap_ev_t *e = &cap_ev[cap_w % CAP_N];
    if (song.playing) {
        e->step = t->seq_pos >= 0x7FFFFFFFu ? (uint16_t)(cap_step[k] + 1u) : cap_step[k];
        e->on = (uint8_t)(cap_frac(t) >> 8);
    } else {
        uint32_t ms = fm1_ms;
        if (!cap_free || ms - cap_free_last > CAP_FREE_REST_MS || ms - cap_free_t0 > 65535u) {
            cap_free = 1;
            cap_free_t0 = ms;
            cap_from = cap_w;
        }
        cap_free_last = ms;
        e->step = (uint16_t)(ms - cap_free_t0);
        e->on = 0;
    }
    e->dur = 0;
    e->note = (uint8_t)note;
    e->vel = (uint8_t)vel;
    e->tr = (uint8_t)(k | 128u);
    cap_w++;
}
static void cap_off(const track_t *t, uint32_t note)
{
    uint32_t i, k = trk_index(t);
    if (k != cap_track) return;
    /* A dense jam can put more than 32 onsets between a note's
     * press and release. Close all matching retained onsets, as input_off's
     * source ownership already waits for the final release of this pitch. */
    for (i = 0; i < cap_w - cap_from && i < CAP_N; i++) {
        cap_ev_t *e = &cap_ev[(cap_w - 1u - i) % CAP_N];
        if (e->tr == (k | 128u) && e->note == note) {
            uint32_t ms = fm1_ms - cap_free_t0 - e->step;
            e->dur = cap_free ? (uint16_t)(ms > 65535u ? 65535u : ms) : (uint16_t)cap_len(e, cap_now(t));
            e->tr = (uint8_t)k;
        }
    }
}

/* Jam -> song: while the transport runs (no song), each time track 1 starts its loop the four tracks' patterns are
 * a row: the same as the last row: its repeats + 1 (up to 16), else a new row (up to CHAIN_ROWS). From PLAY on;
 * SEQ > SONG TAKE JAM makes them the song (ui_input.c jam_take) */
static struct { uint8_t n, pat[CHAIN_ROWS][NTRK], rep[CHAIN_ROWS]; } jam;
static void jam_loop(void)
{
    uint32_t r = jam.n, k, same = r != 0u;
    for (k = 0; same && k < NTRK; k++)
        same = jam.pat[r - 1u][k] == trk[k].pattern;
    if (same && jam.rep[r - 1u] < 16u) {
        jam.rep[r - 1u]++;
        return;
    }
    if (r >= CHAIN_ROWS)
        return;
    for (k = 0; k < NTRK; k++)
        jam.pat[r][k] = trk[k].pattern;
    jam.rep[r] = 1;
    jam.n = (uint8_t)(r + 1u);
}

/* The STEP overview rounds to the nearest swung onset, with loop wrap.
 * SEQ > STEP follows playback (ui_input.c). Overdub: a step that
 * holds notes gets this one added (a chord of up to 4; when full, the last note is
 * replaced); MONO / LEGATO / UNISON parts keep one note per step, as step entry does.
 * Held on (synth parts): each further step the sequencer enters while the note is
 * held becomes a TIE (rec_hold), up to the pattern length. Actual held duration
 * sets the last step's fractional gate (rec_finish), independent of track GATE.
 * A note recorded into another step ends the hold before (the step model ties the
 * notes of one step only). */
static void rec_finish(track_t *t);
static void rec_note(track_t *t, uint32_t note, uint32_t vel)
{
    if (seq_erase_active(t)) return;
    uint32_t len = t->p[P_SLEN] > 0 ? (uint32_t)t->p[P_SLEN] : 1u, k;
    uint32_t next = t->seq_pos == 0x7FFFFFFFu;      /* Start and the note in one block: step 0 fires after it */
    uint32_t idx = next ? 0u : t->seq_idx % len;
    step_t *s;
    /* Every recording source rounds to the closest swung onset, including
     * the last-to-first transition. Guard the upcoming live note from
     * being retriggered when that step is entered. */
    if (!next &&
        t->seq_pos >= step_samples(t, seq_div_samples((uint32_t)t->p[P_SDIV]), idx) / 2u) {
        idx = (idx + 1u) % len;
        next = 1;
    }
    if (t->rh_n && t->rh_start != idx)
        rec_finish(t);
    s = &t->step[idx];
    if (!recording_note(t, note, vel, idx)) return;
    if (pads_on(t)) {                            /* DRUM: into the grid, no holds (hits) */
        uint32_t l = pads_lane(t, note);
        if (s->time != ST_NOTE || (!s->n && !s->hit)) {
            s->n = s->hit = s->acc = 0;
            s->flags = 0;
            s->vel = 0;
        }
        s->time = ST_NOTE;
        if (note == lane_note(t, l)) {              /* a lane's note: its hit */
            s->hit |= (uint8_t)(1u << l);
            if (vel > 110)
                s->acc |= (uint8_t)(1u << l);
        } else {                                    /* another GM drum (a low tom, a crash): a note */
            for (k = 0; k < s->n && s->note[k] != note; k++)
                ;
            if (k == s->n) {
                if (s->n < 4u)
                    s->n++;
                s->note[s->n - 1u] = (uint8_t)note;
            }
            if (vel > 110)
                s->flags |= SF_ACCENT;
        }
        if (vel > s->vel)
            s->vel = (uint8_t)vel;
        t->seq_active = 1;
        if (next) {                                 /* it sounds now: step 0 must not trigger it again */
            if (t->rskip_idx != idx)
                t->rskip_n = 0;
            t->rskip_idx = (uint8_t)idx;
            if (t->rskip_n < NLANE)
                t->rskip[t->rskip_n++] = (uint8_t)note;
        }
        s->flags |= SF_RECORDED;
        return;
    }
    if ((!t->rh_n || t->rh_start != idx) && step_gate(s))
        for (k = 1; k < len && t->step[(idx + k) % len].time == ST_TIE; k++) {
            step_t *tail = &t->step[(idx + k) % len];
            memset(tail, 0, sizeof *tail);
            tail->time = ST_REST;
        }
    if (s->time != ST_NOTE || !s->n || trk_vmode(t) != V_POLY) {
        s->n = 0;                                   /* a fresh step */
        s->flags = 0;
        s->vel = 0;
        s->hit = s->acc = 0;
    }
    for (k = 0; k < s->n && s->note[k] != note; k++)
        ;
    if (k == s->n) {
        if (s->n < 4u)
            s->n++;
        s->note[s->n - 1u] = (uint8_t)note;
    }
    s->time = ST_NOTE;
    if (!t->rh_n || t->rh_start != idx)
        s->flags &= (uint8_t)~SF_ACCENT;
    if ((!t->rh_n || t->rh_start != idx) && s->n == 1u)
        s->vel = (uint8_t)vel;
    else if (vel > s->vel)
        s->vel = (uint8_t)vel;
    s->probability = 0;
    t->seq_active = 1;
    if (!s->hit)
        s->acc = 255;                              /* retain the held gate until its actual release */
    if (next) {                                     /* it sounds now: the step must not trigger it again */
        if (t->rskip_idx != idx)
            t->rskip_n = 0;
        t->rskip_idx = (uint8_t)idx;
        if (t->rskip_n < 4u)
            t->rskip[t->rskip_n++] = (uint8_t)note;
    }
    if (!t->rh_n || t->rh_start != idx) {           /* a new hold (one in another step ends) */
        t->rh_n = 0;
        t->rh_start = (uint8_t)idx;
        t->rh_ties = 0;
        t->rh_elapsed = 0;
    }
    for (k = 0; k < t->rh_n && t->rh_note[k] != note; k++)
        ;
    if (k == t->rh_n && t->rh_n < 4u)
        t->rh_note[t->rh_n++] = (uint8_t)note;      /* a chord: held until its last key is up */
    s->flags |= SF_RECORDED;
}

/* the sequencer enters step idx (before playing it): a recorded note still held ties into it */
static void rec_hold(track_t *t, uint32_t idx, uint32_t len)
{
    step_t *s;
    uint32_t k;
    if (!t->rh_n)
        return;
    if (!((song.rec >> trk_index(t)) & 1u) || t->rh_ties + 1u >= len) {
        t->rh_n = 0;                                /* disarmed, or the whole pattern is this note */
        return;
    }
    if (idx == t->rh_start)
        return;                                     /* never over the note's onset */
    s = &t->step[idx];
    if (s->flags & SF_RECORDED) return;             /* another recorded onset keeps its own release */
    t->rh_bak = *s;
    t->rh_last = (uint8_t)idx;
    t->rh_ties++;
    for (k = 0; k < 4u; k++)
        s->note[k] = 0;
    s->n = 0;
    s->time = ST_TIE;
    s->flags = 0;
    s->vel = 0;
    s->hit = 0;
    s->acc = 255;
}

/* Onsets snap to the nearest step, but the duration comes from elapsed input
 * time. Shifting the onset must shift its release by the same amount. Store
 * the final gate in the unused lane-accent byte of a note/tie without hits. */
static void rec_finish(track_t *t)
{
    uint32_t len = t->p[P_SLEN] > 0 ? (uint32_t)t->p[P_SLEN] : 1u;
    uint32_t idx = t->rh_start, duration = t->rh_elapsed, count = 1;
    uint32_t period = seq_div_samples((uint32_t)t->p[P_SDIV]), span;
    if (!t->rh_n && !t->rh_elapsed)
        return;
    span = step_samples(t, period, idx);
    while (duration > span && count < len) {
        duration -= span;
        idx = (idx + 1u) % len;
        count++;
        span = step_samples(t, period, idx);
    }
    if (t->rh_ties && t->rh_last != idx && t->rh_last == (idx + 1u) % len)
        t->step[t->rh_last] = t->rh_bak;
    for (uint32_t i = 1; i < count; i++) {
        step_t *s = &t->step[(t->rh_start + i) % len];
        if (s->flags & SF_RECORDED) continue;
        memset(s, 0, sizeof *s);
        s->time = ST_TIE;
        s->acc = 255;
    }
    if (!t->step[idx].hit)
        t->step[idx].acc = (uint8_t)clamp((int32_t)((uint64_t)duration * 255u / span), 1, 255);
    t->rh_elapsed = 0;
}

/* a key of a recorded note is up: the hold ends with the last one */
static void rec_release(track_t *t, uint32_t note)
{
    recording_release(t, note);
    uint32_t i, k = 0;
    for (i = 0; i < t->rh_n; i++)
        if (t->rh_note[i] != note)
            t->rh_note[k++] = t->rh_note[i];
    if (k == t->rh_n)
        return;
    if (!k)
        rec_finish(t);
    if ((t->rh_n = (uint8_t)k))
        return;                                     /* not one of them, or others still held */
}

/* The UI calls this with audio interrupts paused. Only one track can be armed:
 * finish the previous take before arming another. Arm during playback for the
 * next pattern start; cancelling or finishing seals held durations immediately
 * while physical keys remain available for monitoring. */
static void recording_quantize(track_t *t);
static void rec_disarm(track_t *t)
{
    uint8_t bit = (uint8_t)(1u << trk_index(t));
    recording_seal(t);
    rec_finish(t);
    if (song.playing && (song.rec & ~song.rec_wait & bit)) recording_quantize(t);
    t->rh_n = t->rh_ties = t->rskip_n = 0;
    song.rec &= (uint8_t)~bit;
    song.rec_wait &= (uint8_t)~bit;
    song.rec_pass &= (uint8_t)~bit;
    song.rec_latch &= (uint8_t)~bit;
    recording_undo_finish(t);
}
static void rec_set(track_t *t, uint32_t on)
{
    uint8_t bit = (uint8_t)(1u << trk_index(t));
    if (on) {
        for (uint32_t k = 0; k < NTRK; k++)
            if ((song.rec & (1u << k)) && &trk[k] != t) rec_disarm(&trk[k]);
        if (song.rec & bit) return;
        song.rec |= bit;
        if (song.playing && t->seq_pos < 0x7FFFFFFFu) song.rec_wait |= bit;
        else if (song.playing) song.rec_pass |= bit;
    } else rec_disarm(t);
}

/* A sustained input crossing punch-in starts at zero without retriggering its
 * live voice. Keep its velocity even when the jam capture ring has wrapped.
 * Drum hits are edges; an earlier hit must not become a new hit at punch-in. */
static void rec_begin_held(track_t *t)
{
    uint32_t tr = trk_index(t);
    if (t->p[P_AMODE]) {
        if (t->arp_note) rec_note(t, t->arp_note, 100);
        return;
    }
    for (uint32_t note = 0; note < 128u; note++)
        if (live_held[tr][note >> 5] & (1u << (note & 31u)))
            rec_note(t, note, live_velocity[tr][note]);
}

static void countin_note(track_t *t,uint32_t note,uint32_t vel);
static int rec_note_start(track_t *t);
static void seq_advance(uint32_t n);
#if REC_TAKES
static void kit_rec_hear(const track_t *t, uint32_t note, uint32_t vel);   /* Record kit's sheet: the pad struck */
#else
#define kit_rec_hear(t, note, vel) ((void)0)
#endif
static void input_on(track_t *t, uint32_t note, uint32_t vel)
{
    kit_rec_hear(t, note, vel);
    if (vel) chord_auto_observe(t, note);
    uint32_t started = vel && rec_note_start(t);
    countin_note(t,note,vel);
    last_note = (uint8_t)note;
    live_note_on(t, note, vel);
    cap_on(t, note, vel);
    if (rec_on(t) && !t->p[P_AMODE])               /* (ARP on: arp_tick records its notes) */
        rec_note(t, note, vel);
    if (t->p[P_AMODE])
        arp_add(t, note);
    else
        trk_note_on(t, note, vel);
    /* Record and sound the triggering note before entering step zero, so its
     * overview cannot also replay it and an ARP can fire immediately. */
    if (started) seq_advance(0);
}

static int midi_note_held(const track_t *t, uint32_t note);
static int midi_local_held(const track_t *t, uint32_t note);
static void input_off(track_t *t, uint32_t note)
{
    if (midi_note_held(t, note))
        return;
    kit_rec_hear(t, note, 0);
    live_held[trk_index(t)][note >> 5] &= ~(1u << (note & 31u));
    cap_off(t, note);
    rec_release(t, note);
    arp_remove(t, note);                            /* both: the note may have started in the */
    if (!recording_owns(t, note)) trk_note_off(t, note); /* other mode (ARP switched while held) */
}

#if BOARD_SMK37
/* SMK-37: velocity keys and pads; a key's velocity (a pad: its white key's, smk_input.h) */
#define KEY_VEL(k) ((uint32_t)fm1_in.key_vel[SMK_KEY_F3 + (k)])
#else
#define KEY_VEL(k) 100
#endif
/* A key's note on MIDI OUT (a MIDI Track's left with input_on / input_off). midi_track.c midi_sent: a microtonal note
 * leaves as its nearest semitone, its release goes there, and a semitone shared ends with its last degree. */
static void key_midi_on(track_t *t, uint32_t note, uint32_t vel)
{
    if (midi_track_only(t)) return;
    uint32_t tr = trk_index(t), mc = trk_midi_ch(tr);
    if (micro_active(t)) {
        if (midi_sent_n == MIDI_SENT_N) return;
        uint32_t sent = midi_sent_pitch(t, note);
        if (midi_sent_shared(tr + NTRK, sent)) midi_out_event(0x08u | (0x80u | mc) << 8 | sent << 16); /* struck again */
        midi_sent_add(tr + NTRK, note, sent);
        note = sent;
    }
    midi_out_event(0x09u | (0x90u | mc) << 8 | note << 16 | vel << 24);
}
static void key_midi_off(track_t *t, uint32_t note)
{
    uint32_t tr = trk_index(t);
    int32_t sent = midi_sent_release(tr + NTRK, note);
    if (sent >= 0 && !midi_track_only(t)) midi_out_event(0x08u | (0x80u | trk_midi_ch(tr)) << 8 | (uint32_t)sent << 16);
}

/* Start only this tone's ownership before input_on: note-triggered recording can
 * re-enter seq_advance(0). Shared tones retain the existing single-note policy. */
static void key_chord_tone(uint32_t k, track_t *t)
{
    uint32_t x = kb_chord[k][kb_chn[k]], held = midi_local_held(t, x);
    kb_chn[k]++;
    if (held) return;
    input_on(t, x, KEY_VEL(k));
    key_midi_on(t, x, KEY_VEL(k));
}

static void key_on(uint32_t k, track_t *t)
{
    uint32_t n = chord_build(t, kb_note[k], kb_chord[k]);
    n = chord_strum_begin(t, kb_chord[k], n, &kb_strum[k], KEY_VEL(k));
    kb_chn[k] = 0;
    /* Publish pending work after the first tone: input_on may start transport. */
    for (uint32_t i = 0; i < n; i++) key_chord_tone(k, t);
    if (kb_strum[k].total) kb_strum_pending |= 1u << k;
    last_note = kb_note[k];
}

/* A release cancels unplayed strings and releases exactly the started tones. */
static void key_off(uint32_t k, track_t *t)
{
    uint32_t n = kb_chn[k], i;
    kb_strum_pending &= ~(1u << k);
    kb_strum[k].total = 0;
    kb_chn[k] = 0;
    for (i = 0; i < n; i++) {
        uint32_t x = kb_chord[k][i];
        if (midi_local_held(t, x)) continue;
        input_off(t, x);
        key_midi_off(t, x);
    }
}

static void midi_chord_tone(mchord_t *m)
{
    track_t *t = &trk[m->id - 1u];
    uint32_t note = m->note[m->n];
    uint32_t held = midi_note_held(t, note) || midi_local_held(t, note);
    m->n++;
    /* MPC's duplicate drum pads are separate strikes, even while another pad holds that sound. */
    if (!held || (t->p[P_QUANT] == Q_MPC && pads_on(t))) input_on(t, note, m->strum.vel);
}

/* Return the next string boundary, bounded by this clock advance. Splitting the
 * sequencer here gives the recorder the actual onset, even in batched clocks. */
static uint32_t chord_strum_next(uint32_t limit)
{
    for (uint32_t k = 0; kb_strum_pending && k < 27u; k++) if (kb_strum_pending & (1u << k)) {
        uint32_t due = chord_strum_due(&kb_strum[k], kb_chn[k], 0);
        if (due < limit) limit = due;
    }
    for (uint32_t k = 0; midi_strum_pending && k < MCHORD_N; k++) if (midi_strum_pending & (1u << k)) {
        uint32_t due = chord_strum_due(&mchord[k].strum, mchord[k].n, 0);
        if (due < limit) limit = due;
    }
    return limit;
}

static void chord_strum_tick(uint32_t n)
{
    for (uint32_t k = 0; kb_strum_pending && k < 27u; k++) if (kb_strum_pending & (1u << k)) {
        chord_strum_t *s = &kb_strum[k];
        chord_strum_due(s, kb_chn[k], n);
        while (kb_chn[k] < s->total && !chord_strum_due(s, kb_chn[k], 0)) key_chord_tone(k, &trk[kb_trk[k]]);
        if (kb_chn[k] == s->total) kb_strum_pending &= ~(1u << k);
    }
    for (uint32_t k = 0; midi_strum_pending && k < MCHORD_N; k++) if (midi_strum_pending & (1u << k)) {
        mchord_t *m = &mchord[k];
        chord_strum_due(&m->strum, m->n, n);
        while (m->n < m->strum.total && !chord_strum_due(&m->strum, m->n, 0)) midi_chord_tone(m);
        if (m->n == m->strum.total) midi_strum_pending &= ~(1u << k);
    }
}

#ifdef FM1_INPUT_LAT
/* the press latency stats (hal/fm1_input.h fm1_in_stat, console `inp`): from the first scan that saw
 * key k closed to its note-on here, and to the note's first sample leaving the DMA (kb_out_tick:
 * audio.c, the TIMER4 tick at which the block being rendered starts to play) */
static uint32_t kb_out_tick;
static __attribute__((noinline)) void kb_lat(uint32_t k)
{
    uint32_t t0 = fm1_in.note_t0[k], d = fm1_ticks() - t0, o = kb_out_tick - t0;
    fm1_in_stat.kb_n++;
    fm1_in_stat.kb_sum += d;
    fm1_in_stat.dac_sum += o;
    if (d > fm1_in_stat.kb_max)
        fm1_in_stat.kb_max = d;
    if (o > fm1_in_stat.dac_max)
        fm1_in_stat.dac_max = o;
}
#endif

#if BOARD_SMK37
/* the SMK's 10 keys beyond the FM-1's 27 (C3..E3 below F3, G#5..C6 above G5): the keyboard continued, on the
 * selected track, with velocity, the chord keys, OCT, TRANS and the scale layouts (as kb_map). An engine with its
 * own key map (the DRUM kit: a GM note a key) continues it chromatically. Not while a layer's button is held, on
 * the DRUM grid or in NAME (the 27 keys are the UI's there); a key-up always ends what its key-down started */
static uint8_t ext_chord[FM1_NKEY][CHORD_MAX], ext_chn[FM1_NKEY], ext_trk[FM1_NKEY];
/* the sustain pedal (smk_input.h fm1_in.pedal, mux C address 6): a switch of either polarity, its rest level taken at
 * power-on (nothing plugged: the reading never leaves it), down once it moves SMK_SUS_STEP from the rest. Down, the
 * keys' and the KEYS pads' releases on a synth track wait, as under a controller's sustain: the key stays held
 * (kb_sus for the 27 keys, EXT_SUS in ext_chn for the outer ten), so the arp, the chords and recording see it held;
 * struck again it sounds again (a release and a new note, as a key struck before a full lift); up, the waiting
 * releases go out. Drums ignore it (as MIDI's drum hits do). CC64 goes to the selected track's channel at each edge.
 * A pedal "down" for a minute is a pedal plugged in after power-on (the jack's switch moved the rest): the new rest */
#define SMK_SUS_STEP 200u
#define SMK_SUS_RELEARN_MS 60000u
#define EXT_SUS 0x80u
static uint32_t kb_sus, kb_phys;                      /* the keys let go under the pedal, held on; the keys down last block */
static uint8_t sus_down;
#ifndef SMK_PEDAL_DOWN
static uint16_t sus_rest;
#endif
static uint32_t sus_t0;
static void ext_key_release(uint32_t k)
{
    track_t *t = &trk[ext_trk[k] % NTRK];
    uint32_t i;
    for (i = 0; i < (ext_chn[k] & ~EXT_SUS); i++) {
        input_off(t, ext_chord[k][i]);
        key_midi_off(t, ext_chord[k][i]);
    }
    ext_chn[k] = 0;
}
static uint32_t sustain_poll(void)
{
#ifdef SMK_PEDAL_DOWN
    uint32_t down = SMK_PEDAL_DOWN(), k;              /* (fm1-base: the platform's pedal, its rest and re-learn its own) */
#else
    uint32_t raw = fm1_in.pedal, d, down, k;
    if (fm1_in.frames < 300u) {                       /* (the readings settle) */
        sus_rest = (uint16_t)raw;
        return 0;
    }
    d = raw > sus_rest ? raw - sus_rest : sus_rest - raw;
    down = d > SMK_SUS_STEP;
    if (down && sus_down && fm1_ms - sus_t0 > SMK_SUS_RELEARN_MS) {
        sus_rest = (uint16_t)raw;
        down = 0;
    }
#endif
    if (down != sus_down) {
        sus_down = (uint8_t)down;
        sus_t0 = fm1_ms;
        midi_out_event(0x0Bu | (0xB0u | trk_midi_ch(song.sel)) << 8 | 64u << 16 | (down ? 127u : 0u) << 24);
        if (!down)
            for (k = 0; k < FM1_NKEY; k++)
                if (ext_chn[k] & EXT_SUS)
                    ext_key_release(k);
    }
    return down;
}
static uint32_t smk_ext_map(const track_t *t, int32_t ks)     /* ks: -5..-1 below key 0 (F3), 27..31 above */
{
    const engine_t *e = ENGINES[eng_idx(t->eng_req)];
    int32_t n, b;
    if (pads_keymap(t) && e->keys)               /* a kit whose keys are its own map (a user kit's white keys): every key */
        return (uint32_t)e->keys(t, (uint32_t)ks) & 255u;
    if (e->keys && (b = e->keys(t, 0)) >= 0)
        return (uint32_t)clamp(b + ks, 0, 127);
    n = 53 + ks;
    if (t->p[P_QUANT] == Q_SNAP) {
        if (micro_active(t)) {
            uint32_t note = micro_snap(t, n + t->p[P_TRANS]);
            return note == KB_SILENT ? note : micro_degree_map(t, (int32_t)note - 60, 12 * song.octave, 1);
        }
        uint32_t mask = scale_mask(t), guard = 12;
        n += 12 * song.octave + t->p[P_TRANS];
        while (guard-- && !((mask >> (uint32_t)((n - t->p[P_ROOT] + 120) % 12)) & 1u))
            n--;
        return (uint32_t)clamp(n, 0, 127);
    }
    return scale_map(t, n, 12 * song.octave);
}
static void ext_keys_block(void)
{
    int32_t e;
    while ((e = smk_extkey_take()) >= 0) {
        uint32_t k = (uint32_t)e >> 8, v = (uint32_t)e & 0xFFu, i, n;
        track_t *t;
        if (k >= FM1_NKEY)
            continue;
        if (!v) {                                     /* up: the notes it started, on its track (under the pedal: they
                                                       * wait, unless a drum's) */
            if (sus_down && ext_chn[k] && !pads_flag(&trk[ext_trk[k] % NTRK], MOD3_PD_NOSUS))
                ext_chn[k] |= EXT_SUS;
            else
                ext_key_release(k);
            continue;
        }
        if (ext_chn[k] & EXT_SUS)                     /* struck again under the pedal: sounds again */
            ext_key_release(k);
        if (ext_chn[k] || kb_asleep || kb_lock || (fm1_in.buttons & kb_mask) || song.grid)   /* (as the 27 keys) */
            continue;
        t = TSEL;
        n = smk_ext_map(t, (int32_t)k - (int32_t)SMK_KEY_F3);
        if (n == KB_SILENT)
            continue;
        ext_trk[k] = (uint8_t)song.sel;
        n = chord_build(t, n, ext_chord[k]);
        for (i = 0; i < n; i++) {
            input_on(t, ext_chord[k][i], v);
            key_midi_on(t, ext_chord[k][i], v);
        }
        ext_chn[k] = (uint8_t)n;
    }
}
#endif

static void keyboard_block(void)
{
    uint32_t cur = fm1_in.notes, ch, k;
#if BOARD_SMK37
    uint32_t rt, sus = sustain_poll();
    ext_keys_block();
    {   /* keys struck again before a full lift (smk_input.h): their bit never dropped, so end the note and
         * start it with the new velocity; a key the UI or a layer owns, or that just went down or up: as is */
        uint32_t l = fm1__lock();
        rt = fm1_in.notes_retrig;
        fm1_in.notes_retrig = 0;
        fm1__unlock(l);
    }
    if (sus) {                                        /* the pedal: a note key let go stays held (not a layer's, not a
                                                       * drum's); one struck again sounds again, as the retrigger */
        uint32_t gone = kb_prev & ~cur & ~kb_layer & ~punch_claimed, again = cur & ~kb_phys & kb_sus;
        for (k = 0; gone >> k; k++)
            if (((gone >> k) & 1u) && kb_note[k] != KB_SILENT && !pads_flag(&trk[kb_trk[k] % NTRK], MOD3_PD_NOSUS))
                kb_sus |= 1u << k;
        kb_sus &= ~again;
        rt |= again;
    } else {
        kb_sus = 0;
    }
    kb_phys = cur;
    cur |= kb_sus;
    rt &= cur & kb_prev;
    for (k = 0; rt >> k; k++) {
        if (!((rt >> k) & 1u) || ((kb_layer | punch_claimed) >> k) & 1u || kb_note[k] == KB_SILENT)
            continue;
        key_off(k, &trk[kb_trk[k] % NTRK]);
        key_on(k, &trk[kb_trk[k] % NTRK]);
    }
#endif
    ch = cur ^ kb_prev;                           /* keys also sound while entering steps */
    if (!ch) return;
    for (k = 0; k < 27u; k++) {
        if (!((ch >> k) & 1u))
            continue;
        if ((cur >> k) & 1u) {                    /* the selected track; the key-up goes to the same one */
            kb_trk[k] = song.sel;
            if (kb_asleep) { kb_note[k]=KB_SILENT; continue; }
            if ((fm1_in.buttons & punch_panel_mask) || punch_panel_lock) {
                kb_note[k] = KB_SILENT;
                kb_layer |= 1u << k;
                punch_claimed |= 1u << k;
                punch.req = (int8_t)punch_fx_of_key(k);
                punch.keybit = 1u << k;
                continue;
            }
            if ((fm1_in.buttons & kb_mask) || kb_lock) {       /* a layer's button held: the key is the layer's (ui_layer.c), */
                kb_note[k] = KB_SILENT;           /* a quick-layer key */
                kb_layer |= 1u << k;
                continue;
            }
            if (song.grid == 2u)                  /* NAME / pattern selection: keys belong to the UI */
                kb_note[k] = KB_SILENT;
            else if (song.grid)                   /* the DRUM grid: a lane key plays its lane, the rest are the UI's */
                kb_note[k] = key_black(k) && key_place(k) < NLANE ? (uint8_t)lane_note(&trk[kb_trk[k]], key_place(k)) : KB_SILENT;
            else
                kb_note[k] = (uint8_t)kb_map(&trk[kb_trk[k]], k);
            if (kb_note[k] == KB_SILENT)
                continue;
            key_on(k, &trk[kb_trk[k]]);
#ifdef FM1_INPUT_LAT
            kb_lat(k);
#endif
        } else {
            if (punch_claimed & (1u << k)) {
                punch_claimed &= ~(1u << k);
                if (punch.keybit == (1u << k)) { punch.req = -1; punch.keybit = 0; }
            }
            if ((kb_layer >> k) & 1u) {
                kb_layer &= ~(1u << k);
                continue;
            }
            if (kb_note[k] == KB_SILENT)
                continue;
            key_off(k, &trk[kb_trk[k] % NTRK]);
        }
    }
    kb_prev = cur;
}

#include "click.c"
static volatile uint32_t cin_left;
static uint32_t cin_pos, cin_total;
static uint8_t cin_note[NTRK][8],cin_vel[NTRK][8],cin_n[NTRK];
static void countin_note(track_t *t,uint32_t note,uint32_t vel)
{
    if(cin_left!=1u || cin_pos<beat_samples()/2u)return;
    uint32_t tr=trk_index(t),i;for(i=0;i<cin_n[tr] && cin_note[tr][i]!=note;i++);
    if(i<8u){cin_note[tr][i]=note;cin_vel[tr][i]=vel;if(i==cin_n[tr])cin_n[tr]++;}
}
static int seq_counting(void) { return cin_left != 0; }
static int click_wanted(void) { return settings_click == CLICK_ON || (settings_click == CLICK_REC && song.rec); }
/* Preview has its own bounded lifetime and never enters the recording or MIDI-out paths. */
static volatile uint8_t audition_request;
static uint8_t audition_track, audition_count, audition_notes[12], audition_vel[12];
static uint8_t audition_active, audition_owner, audition_n, audition_played[12];
static uint32_t audition_left, audition_gate;
static int32_t audition_pitch;
static void audition_stop(void)
{
    track_t *t = &trk[audition_owner % NTRK];
    for (uint32_t i=0;i<audition_n;i++) {
        uint32_t note=audition_played[i];
        if (!(live_held[trk_index(t)][note>>5] & (1u<<(note&31u))) && t->arp_note!=note && !recording_owns(t,note)) trk_note_off(t,note);
    }
    audition_active=audition_n=0;
}
static __attribute__((noinline)) void audition_tick(uint32_t n)
{
    if (song.playing || seq_counting()) { audition_request=0; if(audition_active)audition_stop(); return; }
    if (audition_request) {
        audition_stop(); audition_owner=audition_track; audition_left=FS/6u;
        track_t *t=&trk[audition_owner % NTRK];
        note_hit_pitch=audition_pitch;note_hit_len=audition_gate;
        /* Only notes_preview publishes this count, with audio IRQs masked.
         * Engine note-on callbacks cannot change it during this dispatch. */
        uint32_t count=audition_count;
        for(uint32_t i=0;i<count;i++) {
            uint32_t note=audition_notes[i];
            if ((live_held[trk_index(t)][note>>5] & (1u<<(note&31u))) || t->arp_note==note) continue;
            audition_played[audition_n++]=(uint8_t)note; trk_note_on(t,note,audition_vel[i]);
        }
        note_hit_pitch=0;note_hit_len=0;
        audition_active=1; audition_request=0;
    }
    if(audition_active) { if(n>=audition_left)audition_stop(); else audition_left-=n; }
}
/* -------------------------------------------------------- sequencer --- */
static void seq_start(void)
{
    cin_left = 0; /* MIDI Start also cancels a pending local count-in. */
    seq_started = 1;
    int_clock_rem = 0;                             /* every start from the same place: a take repeats exactly */
    uint32_t i;
    seq_erase_request = 0;
    seq_erase_transport++;
    memset(seq_erase_seen, 0, sizeof seq_erase_seen);
    if (!chain.armed && !song.playing) pattern_sound_begin();
    motion_begin();
    chain_start();
    chain.seek_chase = 0;
    memset(chain.seek_phase, 0, sizeof chain.seek_phase);
    song.rec_wait = 0;
    song.rec_pass = song.rec;
    for (i = 0; i < NTRK; i++) {                   /* every track from its step 0, together */
        track_t *t = &trk[i];
        if (t->p[P_LTRIG] && t->p[P_LSYNC]) t->lfo_ph = (uint32_t)t->p[P_LPHASE] << 25;
        t->seq_idx = (uint16_t)(t->p[P_SLEN] - 1);
        t->seq_pos = 0x7FFFFFFF;                   /* step 0 fires on the first block */
        if (!chain.running) chain.seek_samples[i] = seq_seek_units;   /* (a song's are its own: chain_prepare_from) */
        if (chain.seek_samples[i]) {
            uint32_t period = seq_div_samples((uint32_t)t->p[P_SDIV]), loop = recording_loop(t, period);
            uint32_t phase = 0, idx = 0;
            if (loop) chain_div_samples(chain.seek_samples[i], loop, &phase);
            if (chain.seek_samples[i] >= loop) chain.seek_chase |= (uint8_t)(1u << i);
            while (idx + 1u < (uint32_t)t->p[P_SLEN] && phase >= step_samples(t, period, idx)) {
                phase -= step_samples(t, period, idx); idx++;
            }
            t->seq_idx = (uint16_t)((idx + t->p[P_SLEN] - 1u) % t->p[P_SLEN]);
            chain.seek_phase[i] = phase;
        }
        t->rskip_n = 0;
        t->rh_n = 0;
        cap_step[i] = 0xFFFFu;                     /* (capture: step 0 is the first) */
    }
    seq_seek_units = 0;
    cap_from = cap_w;                              /* capture and the jam log: this run */
    cap_free = 0;
    cap_track = song.sel;
    jam.n = 0;
    song.tick = 0;
    beat_pos = 0; beat_n = 0;                      /* the ARP LED's beat from the top too */
    song.playing = 1;
    if (click_wanted()) click_req=2;
}

static void seq_release(track_t *t)
{
    uint32_t i;
    for (i = 0; i < t->seq_n; i++)
        if (!(live_held[trk_index(t)][t->seq_notes[i] >> 5] & (1u << (t->seq_notes[i] & 31u))) &&
            t->arp_note != t->seq_notes[i] && !recording_owns(t, t->seq_notes[i]))
            trk_note_off(t, t->seq_notes[i]);
    t->seq_n = 0;
    t->seq_hold = 0;
    t->slide_glide = 0;                             /* live MONO / LEG keys must not glide after it */
}

#include "seq_erase.c"

/* Map a quantized onset back to the compact tempo-relative event format. The
 * inverse swung pair calculation is constant-time, even at a 64-step boundary. */
static void recording_quant_position(const recorded_note_t *r, uint32_t at, uint32_t a, uint32_t b, uint32_t len, recorded_note_t *out)
{
    uint32_t actual = at / (a + b) * 2u, pos = at % (a + b), span = a;
    if (pos >= a) { actual++; pos -= a; span = b; }
    uint32_t fraction = span <= 65536u ? (pos * RECORD_UNIT + span / 2u) / span :
        (uint32_t)(((uint64_t)pos * RECORD_UNIT + span / 2u) / span);
    *out = *r;
    out->on = (uint16_t)(fraction > 65535u ? 65535u : fraction);
    uint32_t rounded = out->on >= RECORD_UNIT / 2u;
    recorded_set_step(out, actual, rounded, rounded && actual + 1u == len);
}
/* Only this take is committed. Preflight every destination before changing any
 * stored timing; an unrelated manual note or its tie tail is never overwritten.
 * Rebuild the overview in one bounded pass, preserving independent gates and
 * all other banks without allocating memory in the audio interrupt. */
static void recording_quantize(track_t *t)
{
    if (!t->p[P_RECQ]) return;
    uint32_t owner = recording_owner(t), q = (uint32_t)t->p[P_RECQ], period = seq_div_samples((uint32_t)t->p[P_SDIV]);
    uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, NSTEP), blocked = 0;
    uint32_t a = step_samples(t, period, 0), b = step_samples(t, period, 1);
    recording_sync(t, period);
    /* Playback always caches captured onsets. Only punch-out prepares the
     * quantized targets; no alternate grid enters the playback cursor. */
    for (uint32_t i = recording_head[owner]; i < RECORD_MAX; i = recording_next[i])
        if (recording_flags[i] & 8u) recording_due[i] = recording_quant_on(t, &recording[i], period, q);
    if (q) for (uint32_t i = recording_head[owner]; i < RECORD_MAX; i = recording_next[i]) {
        if (!(recording_flags[i] & 8u) || !recording_active(t, i)) continue;
        uint32_t at = recording_due[i], actual = at / (a + b) * 2u, pos = at % (a + b), span = a;
        if (pos >= a) { actual++; pos -= a; span = b; }
        uint32_t rounded = (uint64_t)pos * RECORD_UNIT + span / 2u >= (uint64_t)span * (RECORD_UNIT / 2u);
        uint32_t view = rounded && actual + 1u == len ? 0u : actual + rounded, start = view;
        for (uint32_t n = 0; n < len && t->step[start].time == ST_TIE; n++) start = (start + len - 1u) % len;
        if ((t->step[view].time == ST_TIE || t->step[start].time == ST_NOTE) && !(t->step[start].flags & SF_RECORDED)) {
            blocked = 1; break;
        }
    }
    uint64_t touched = 0;
    for (uint32_t i = recording_head[owner]; i < RECORD_MAX; i = recording_next[i]) {
        if (!(recording_flags[i] & 8u)) continue;
        recording_flags[i] &= (uint8_t)~8u;
        uint32_t at = recording_due[i];
        /* Restore the ordinary stored-timing cache even if a preflight blocked
         * the pass. Once committed, QNT cannot alter this take's playback. */
        recording_due[i] = recording_raw_on(t, &recording[i], period);
        if (!q || blocked || !recording_active(t, i)) continue;
        recorded_note_t target; recording_quant_position(&recording[i], at, a, b, len, &target);
        if (target.on == recording[i].on && target.step == recording[i].step) continue;
        uint32_t source = recording_view(t, &recording[i]), view = recording_view(t, &target);
        if (!(t->step[view].flags & SF_RECORDED)) {
            t->step[view].probability = t->step[source].probability;
            t->step[view].flags = (t->step[source].flags & SF_SLIDE) | SF_RECORDED;
            t->step[view].time = ST_NOTE;
        }
        touched |= (uint64_t)1u << source | (uint64_t)1u << view;
        recording_pitch_remove(i);
        recording[i] = target;
        recording_pitch_add(i);
        recording_due[i] = recording_raw_on(t, &recording[i], period);
    }
    if (touched) {
        seq_erase_rebuild(t, touched);
        recording_generation++;
        recording_schedule[trk_index(t)].period = 0;
        recording_schedule[trk_index(t)].ordered_period = 0;
    }
    if (blocked) recording_quant_blocked |= (uint8_t)(1u << trk_index(t));
}

static void seq_stop(void)
{
    for (uint32_t k = 0; k < NTRK; k++) chord_auto_forget(k);
    punch.req=-1; punch.keybit=0;
    for (uint32_t t = 0; t < NTRK; t++) midi_insert_cancel(t);
    kb_strum_pending = midi_strum_pending = 0; /* STOP cancels the unplayed part of live sweeps. */
    cap_free = 0;
    cin_left=0; click_req=0; clk.env=0; audition_request=0; if(audition_active)audition_stop();
    uint32_t i;
    seq_erase_request = 0;
    seq_erase_transport++;
    uint8_t takes = song.playing ? song.rec & ~song.rec_wait : 0;
    song.playing = 0;
    song.rec_wait = song.rec_pass = 0;
    if (midi_sync_active)                           /* external clock: the arp stops with the transport, */
        for (i = 0; i < NTRK; i++)                 /* its sounding note too (HOLD keeps the latched chord) */
            if (trk[i].arp_note)
                arp_off(&trk[i]);
    for (i = 0; i < NTRK; i++) {
        recording_stop(&trk[i]);
        if (trk[i].rh_n)
            rec_finish(&trk[i]);
        if ((takes >> i) & 1u) recording_quantize(&trk[i]);
        recording_undo_finish(&trk[i]);
        seq_release(&trk[i]);
        if (midi_track_only(&trk[i])) midi_track_all_off(&trk[i]);
        trk[i].rh_n = 0;                           /* a recorded note held over the stop: as far as it got */
    }
    chain_stop();
    for (i = 0; i < NTRK; i++) if (trk[i].pattern_next < NPAT) pattern_switch(&trk[i], trk[i].pattern_next);
    motion_end();
}

/* play one step: TIE extends, REST releases, NOTE (re)triggers its notes, then its lane hits (their lanes'
 * notes, pads.c lane_note; an accented hit at 127); a SLIDE on the previous step makes this one legato with a
 * glide (acid style). skip: bit k = note k, bit 8 + l = the hit of lane l already sounds from live
 * recording (not triggered, not released here). */
static __attribute__((noinline)) void seq_step(track_t *t, const step_t *s, uint32_t period, uint32_t skip)
{
    skip = recording_step_skip(t, s, skip);
    uint32_t i, j, gate = step_gate(s) ? period * step_gate(s) / 255u : period * (uint32_t)t->p[P_SGATE] / 128u;
    uint32_t vel = (s->flags & SF_ACCENT) ? 127u : (s->vel ? s->vel : 96u);
    uint32_t slide_in = t->seq_hold && t->seq_n;
    uint32_t len = t->p[P_SLEN] ? (uint32_t)t->p[P_SLEN] : 1u;
    uint32_t next_tie = seq_steps(t)[(t->seq_idx + 1u) % len].time == ST_TIE;
    uint8_t nn[4 + NLANE], vv[4 + NLANE];           /* the notes it plays: its notes, then its hits */
    uint32_t m = 0, sk = 0;
    if (step_chance(s) < 100u && rng() % 100u >= step_chance(s)) {
        seq_release(t);
        return;
    }
    if (s->time == ST_TIE) {
        if (t->seq_n) {
            t->seq_off = step_gate(s) ? gate : gate + period / 2u;
            t->seq_hold = (s->flags & SF_SLIDE) != 0 || next_tie;   /* chains hold at any GATE / swing */
        }
        return;
    }
    if (s->time == ST_REST || (!s->n && !s->hit)) {
        seq_release(t);
        return;
    }
    for (i = 0; i < s->n && i < 4u; i++, m++) {
        nn[m] = s->note[i];
        vv[m] = (uint8_t)vel;
        sk |= ((skip >> i) & 1u) << m;
    }
    for (i = 0; i < NLANE; i++)
        if ((s->hit >> i) & 1u) {
            nn[m] = (uint8_t)lane_note(t, i);
            vv[m] = (uint8_t)((s->acc >> i) & 1u ? 127u : vel);
            sk |= ((skip >> (8u + i)) & 1u) << m;
            m++;
        }
    t->slide_glide = (uint8_t)slide_in;
    if (!slide_in)
        seq_release(t);
    for (i = 0; i < m; i++)
        if (!((sk >> i) & 1u)) {
            trk_note_on(t, nn[i], vv[i]);
            chord_auto_observe(t, nn[i]);
        }
    if (slide_in)                                   /* release what is not held over */
        for (i = 0; i < t->seq_n; i++) {
            for (j = 0; j < m && nn[j] != t->seq_notes[i]; j++)
                ;
            if (j == m)
                trk_note_off(t, t->seq_notes[i]);
        }
    t->seq_n = 0;
    for (i = 0; i < m; i++)
        if (!((sk >> i) & 1u))
            t->seq_notes[t->seq_n++] = nn[i];
    t->seq_off = gate;
    t->seq_hold = (s->flags & SF_SLIDE) != 0 || next_tie;   /* next step a TIE: keep the notes to it */
}

static void seq_grid_tick(track_t *t, uint32_t n)
{
    uint32_t period, len;
    if (t->seq_n && !t->seq_hold) {
        if (t->seq_off <= n)
            seq_release(t);
        else
            t->seq_off -= n;
    }
    if (!song.playing)
        return;
    if (t->rh_n)
        t->rh_elapsed += n;
    period = seq_div_samples((uint32_t)t->p[P_SDIV]);
    len = (uint32_t)t->p[P_SLEN];
    t->seq_pos += n;
    for (;;) {
        uint32_t cur_len = step_samples(t, period, t->seq_idx);
        if (t->seq_pos < cur_len && t->seq_pos != 0x7FFFFFFFu + n)
            break;
        uint32_t starting = t->seq_pos >= 0x7FFFFFFFu;
        uint32_t punch_in = 0;
        t->seq_pos = starting ? (chain.running ? chain.carry : 0u) : t->seq_pos - cur_len;
        if (starting) {
            t->seq_pos += chain.seek_phase[trk_index(t)]; chain.seek_phase[trk_index(t)] = 0;
        }
        t->seq_idx = (uint16_t)((t->seq_idx + 1u) % (len ? len : 1u));
        if (!t->seq_idx && !starting && !chain.running) {
            uint8_t bit = (uint8_t)(1u << trk_index(t));
            if (song.rec_pass & (uint8_t)~song.rec_latch & bit) rec_set(t, 0);
            else if (song.rec & song.rec_wait & bit) {
                song.rec_wait &= (uint8_t)~bit;
                song.rec_pass |= bit;
                punch_in = 1;
            }
        }
        if (!t->seq_idx && !chain.running && t->pattern_next < NPAT) {
            pattern_switch(t, t->pattern_next);
            t->seq_idx = 0;
            period = seq_div_samples((uint32_t)t->p[P_SDIV]);
            len = (uint32_t)t->p[P_SLEN];
        }
        if (!t->seq_idx && !starting) {                 /* a loop end: an edit waiting on the bank now playing keeps it
                                                         * silent until the UI has done it */
            uint32_t k = trk_index(t);
            seq_loops[k]++;
            if ((seq_pend[k] >> t->pattern) & 1u)
                seq_hush |= (uint8_t)(1u << k);
        }
        cap_step[trk_index(t)]++;
        if (!t->seq_idx && t == &trk[0] && !chain.running)
            jam_loop();
        if (starting && chain.seek_samples[trk_index(t)] && !chain_rest(t)) {
            if (chain.seek_chase & (1u << trk_index(t)))
                for (uint32_t j = 0; j < len; j++) motion_step(t, j, &motion);
            for (uint32_t j = 0; j < t->seq_idx; j++) motion_step(t, j, &motion);
        }
        if (!chain_rest(t)) motion_step(t, t->seq_idx, &motion);
        if (punch_in) rec_begin_held(t);
        seq_erase_pass(t, t->seq_idx, 1);
        if (!seq_erase_active(t)) rec_hold(t, t->seq_idx, len ? len : 1u);
        {
            const step_t *s = &seq_steps(t)[t->seq_idx];
            uint32_t skip = 0, i, k;
            if (t->rskip_n && t->rskip_idx == t->seq_idx) {
                for (k = 0; k < t->rskip_n; k++) {
                    for (i = 0; i < s->n; i++)
                        if (s->note[i] == t->rskip[k])
                            skip |= 1u << i;
                    for (i = 0; i < NLANE; i++)
                        if (((s->hit >> i) & 1u) && lane_note(t, i) == t->rskip[k])
                            skip |= 1u << (8u + i);
                }
                t->rskip_n = 0;
            }
            if (chain_rest(t) || ((seq_hush >> trk_index(t)) & 1u))
                s = &SEQ_HUSH_STEP;
            if (starting && chain.seek_samples[trk_index(t)] && s->time == ST_TIE) {
                uint32_t j = t->seq_idx;
                for (uint32_t count = 0; count < len && seq_steps(t)[j].time == ST_TIE; count++) j = (j + len - 1u) % len;
                if (seq_steps(t)[j].time == ST_NOTE) seq_step(t, &seq_steps(t)[j], period, skip);
            }
            seq_step(t, s, step_gate(s) ? step_samples(t, period, t->seq_idx) : period, skip);
            if (starting) chain.seek_samples[trk_index(t)] = 0;
        }
    }
}

/* Split at pattern boundaries so raw playback follows bank changes and fires
 * loop zero once. MIDI batches may cross several boundaries in one call. */
static void seq_tick(track_t *t, uint32_t n)
{
    if (chain_rest(t)) { seq_grid_tick(t, n); return; }
    seq_erase_pass(t, t->seq_idx, 0);
    if (!((recording_tracks | song.rec) & (1u << trk_index(t)))) { seq_grid_tick(t, n); return; }
    if (!song.playing) { seq_grid_tick(t, n); return; }
    if (t->seq_pos >= 0x7FFFFFFFu) {
        uint32_t seek = chain.seek_samples[trk_index(t)] != 0;   /* (the first step clears it) */
        seq_grid_tick(t, n);
        recording_zero(t, seek);
        return;
    }
    while (n) {
        uint32_t period = seq_div_samples((uint32_t)t->p[P_SDIV]);
        uint32_t span = step_samples(t, period, t->seq_idx);
        uint32_t chunk = t->seq_pos < span ? span - t->seq_pos : 1u;
        if (chunk > n) chunk = n;
        uint32_t before = t->seq_idx;
        if (recording_tracks & (1u << trk_index(t))) recording_tick(t, chunk);
        seq_grid_tick(t, chunk);
        if (!t->seq_idx && (before || t->p[P_SLEN] == 1) && t->seq_pos < chunk) recording_zero(t, 0);
        n -= chunk;
    }
}

/* A range is a strict input filter, including the DRUM channel (the first track with pads). SEL keeps its stored value 1.
 * Return 0 for channels outside the range or tracks not in use; releases keep their original owner. */
static track_t *midi_track(uint32_t ch)
{
    uint32_t k, route = (uint32_t)song.g[G_ROUTE];
    uint32_t first = route > 1u ? (route - 1u) * 4u : 0u;
    if (route != 1u && (ch < first || ch - first >= 4u))
        return 0;
    if (settings_drumch && ch + 1u == settings_drumch) {
        for (k = 0; k < trk_n(); k++)
            if (pads_on(&trk[k]))
                return &trk[k];
    }
    if (route == 1u)
        return TSEL;
    return ch - first < trk_n() ? &trk[ch - first] : 0;
}

/* QNT is shared. MPC note routing overrides ROUT and DRUM on every input channel; controllers
 * retain their channel routing and held-note targets. Note-offs use the original saved owner. */
static track_t *midi_note_track(uint32_t ch, uint32_t note)
{
    if (trk[0].p[P_QUANT] == Q_MPC) {
        uint32_t k = mpc_pad(note) / 16u;
        return k < 4u && k < trk_n() ? &trk[k] : 0;
    }
    return midi_track(ch);
}

#include "midi_control.c"
#include "midi_clock.c"

/* An armed stopped track starts with its first musical note, without a count-in.
 * A count-in explicitly started with PLAY keeps its normal pickup behavior.
 * Match local PLAY's clock ownership: a running MIDI clock stays owned by its
 * source; a selected input or a stopped master does not take over internal timing. */
static int rec_note_start(track_t *t)
{
    if (song.playing || cin_left || !(song.rec & (1u << trk_index(t))) || chain.armed || chain.running)
        return 0;
    resource_release(RES_NOTE_HISTORY);
    if (midi_clock_local_start(fm1_ms)) midi_clock_transport(0xFAu, fm1_ms);
    else seq_start();
    return 1;
}

static void seq_advance_part(uint32_t n)
{
    uint32_t i, beat = seq_beat_samples(), nt = trk_n();
    if (nt < NPART) nt = NPART;                       /* unused MIDI slots have no clock state to maintain */
    chain_tick(n);
    for (i = 0; i < nt; i++)
        seq_tick(&trk[i], n);
    chain_fx_tick();
    for (i = 0; i < nt; i++)
        /* Held keys play at the local tempo while the selected master is
         * stopped. A released HOLD chord still waits for external transport. */
        arp_step(&trk[i], song.playing || !song.g[G_CLOCK] || trk[i].arp_phys ? n : 0u, n);
    beat_pos += n;
    while (beat_pos >= beat) {
        beat_pos -= beat;
        beat_n = (beat_n + 1u) & 3u;
        if(song.playing && click_wanted())click_req=beat_n?1:2;
    }
}

static void seq_advance(uint32_t n)
{
    seq_advanced += n;
    do {
        uint32_t chunk = chord_strum_next(n);
        seq_advance_part(chunk);
        chord_strum_tick(chunk);
        n -= chunk;
    } while (n);
}

/* everything that happens between two rendered blocks */
static void events_block(uint32_t n)
{
    chord_auto_tick(n);
    seq_advanced = 0;
    uint32_t i, pr;
    if(song.playing || transport_req==1u)resource_release(RES_NOTE_HISTORY);
    uint32_t selected_clock = (uint32_t)song.g[G_CLOCK];
    if (midi_clock.selected != selected_clock) {
        seq_stop();
        midi_clock_mode(0);
        memset(&midi_clock, 0, sizeof midi_clock);
        midi_clock.selected = (uint8_t)selected_clock;
        midi_beat_samples = 0;
    }
    if (transport_req == 1u)
        midi_clock_local_start(fm1_ms);               /* (a silent master: PLAY runs on the internal clock) */
    uint32_t clock_mode = midi_clock.mode;
    if (transport_req == 1u) {
        if (clock_mode)
            midi_clock_transport(0xFAu, fm1_ms);
        else if(settings_countin && song.rec && !chain.armed && !chain.running) {
            seq_stop(); memset(cin_n,0,sizeof cin_n);cin_total=cin_left=settings_countin*4u; cin_pos=0; click_req=2;
        } else seq_start();
        transport_req = 0;
    } else if (transport_req == 2u) {
        seq_stop();
        transport_req = 0;
    } else if (transport_req == 3u) {                 /* GLO + PLAY: from the top without stopping (INT clock) */
        if (!clock_mode) {
            seq_stop();
            seq_start();
        }
        transport_req = 0;
    }
    pr = panic_req;
    panic_req = 0;
    static uint32_t usb_discard_until;
    static uint8_t usb_discard;
    uint32_t usb_lost = midi_usb_lost;
    if (usb_lost) {
        midi_knob_usb_epoch++;                       /* a replug starts a new absolute controller position */
        midi_usb_lost = 0;
        usb_discard_until = mi_w;
        usb_discard = 1;
        /* A controller cannot send the missing releases after unplug. Keep local keys and TRS owners. */
        for (uint32_t ch = 0; ch < 16u; ch++)
            for (uint32_t note = 0; note < 128u; note++)
                if (mn_get(ch, note) && midi_note_source(ch, note) == 1u) {
                    midi_ch[ch].pedal = 0;
                    midi_release(ch, note);
                }
        for (uint32_t tr = 0; tr < NTRK; tr++) midi_track_all_off(&trk[tr]);
    }
#if MELODEE_BLE
    static uint32_t ble_discard_until;
    static uint8_t ble_discard;
    if (midi_ble_lost) {
        midi_knob_ble_epoch++;
        midi_ble_lost = 0; ble_discard_until = mi_w; ble_discard = 1;
        for (uint32_t ch = 0; ch < 16u; ch++)
            for (uint32_t note = 0; note < 128u; note++)
                if (mn_get(ch, note) && midi_note_source(ch, note) == 3u) {
                    midi_ch[ch].pedal = 0; midi_release(ch, note);
                }
        if (midi_clock.mode == 3u) { seq_stop(); midi_clock_mode(0); }
        for (uint32_t tr = 0; tr < NTRK; tr++) midi_track_all_off(&trk[tr]);
    }
#endif
    if (midi_in_overflow) {                            /* a lost note-off must never leave a held note */
        midi_knob_overflow = 1;
        mi_r = mi_w;
        memset(midi_sel_on, 0, sizeof midi_sel_on);
        memset(midi_ch, 0, sizeof midi_ch);
        memset(midi_owners, 0, sizeof midi_owners);
        midi_strum_pending = 0;
        memset(mchord, 0, sizeof mchord);
        midi_hint = 0;
        for (i = 0; i < NTRK; i++) {
            trk[i].rh_n = trk[i].rskip_n = 0;
            trk[i].seq_n = trk[i].seq_hold = trk[i].slide_glide = 0;
        }
        pr |= (1u << NTRK) - 1u;
        RING_PUBLISH();
        midi_in_overflow = 0;
    }
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        midi_track_service(t);
        if (i >= NPART && i >= trk_n() && !((pr >> i) & 1u))
            continue;                                  /* releases still drain; an unused MIDI slot has no engine */
        if ((pr >> i) & 1u) {
            midi_forget_track(i);
            recording_stop(t);
            t->rh_n = t->rskip_n = 0;
            trk_all_off(t);
            t->nheld = 0;
            t->arp_phys = 0;
            t->arp_note = 0;
        }
        engine_block(t);                              /* engine switch: fade, then switch (voice.c) */
        /* ARP turned off, or HOLD released with no key down: drop the latched chord */
        if ((t->armp && !t->p[P_AMODE]) || (t->aholdp && !t->p[P_AHOLD] && !t->arp_phys)) {
            t->nheld = 0;
            if (!t->p[P_AMODE])
                t->arp_phys = 0;
            if (t->arp_note) {
                trk_note_off(t, t->arp_note);
                t->arp_note = 0;
            }
        }
        t->armp = t->p[P_AMODE];
        t->aholdp = t->p[P_AHOLD];
    }
    audition_tick(n);
    keyboard_block();
    midi_insert_tick(n, beat_samples());
    uint32_t midi_dispatch_left=64u;
    while (mi_r != mi_w && midi_dispatch_left) {       /* bounded USB-MIDI/TRS burst, order retained */
        uint32_t at = mi_r % MQ, pkt = midi_in_q[at], status = (pkt >> 8) & 0xFFu;
        uint32_t st = status & 0xF0u, ch = status & 0x0Fu;
        uint32_t d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        uint32_t source = midi_in_source[at] ? midi_in_source[at] : 1u, ms = midi_in_ms[at];
        uint32_t time = midi_in_time[at];
        uint16_t pulse_count = midi_in_pulse[at];
        uint32_t stale_usb = usb_discard && source == 1u && (int32_t)(mi_r - usb_discard_until) < 0;
#if MELODEE_BLE
        stale_usb |= ble_discard && source == 3u && (int32_t)(mi_r - ble_discard_until) < 0;
#endif
        if (stale_usb) { mi_r++; midi_dispatch_left--; continue; }
        if (midi_render_timed && (int32_t)(time - midi_render_time) > 0)
            break;
        mi_r++;midi_dispatch_left--;
        if (status == 0xF2u) {
            if (selected_clock == source) midi_clock_position(d1 | d2 << 7);
        } else if (status >= 0xF8u) {
            if (selected_clock == source) {
                if (status == 0xFAu || status == 0xFBu || status == 0xFCu) {
                    if (!clock_mode) midi_clock_mode(source);
                    clock_mode = source;
                }
                if (!clock_mode) continue; /* clocks alone cannot claim local transport */
                if (status == 0xF8u)
                    midi_clock_pulse(ms, time, pulse_count);
                else {
                    if (song.playing)
                        seq_advance(midi_clock_advance(time));
                    midi_clock_transport(status, ms);
                    if (status == 0xFAu || status == 0xFBu) {
                        midi_clock.pulse_count = pulse_count;
                        midi_clock.count_valid = 1;
                    }
                }
                if (song.playing)
                    seq_advance(midi_clock_advance(time));
            }
        } else {
            if (clock_mode && song.playing)
                seq_advance(midi_clock_advance(time));
            midi_event_source = source;
            midi_event(st, ch, d1, d2);
            midi_event_source = 0;
        }
    }
    if (usb_discard && (int32_t)(mi_r - usb_discard_until) >= 0) usb_discard = 0;
#if MELODEE_BLE
    if (ble_discard && (int32_t)(mi_r - ble_discard_until) >= 0) ble_discard = 0;
#endif
    if(song.playing)resource_release(RES_NOTE_HISTORY);
    uint32_t sync_units = 0;
    if (clock_mode) {
        if (song.playing) {
            uint32_t last = midi_clock.have_pulse ? midi_clock.last_ms : midi_clock.start_ms;
            if (fm1_ms - last > 500u) {
                seq_stop();                         /* cable loss must not leave a running held note */
                midi_clock.tempo_valid = 0;
            } else
                seq_advance(midi_clock_advance(midi_render_timed ? midi_render_time : MIDI_TIME_NOW()));
        }
        if (!song.playing) {
            uint32_t elapsed = (uint32_t)((uint64_t)n * MIDI_BEAT_UNITS / beat_samples());
            chord_strum_tick(elapsed);
            for (i = 0; i < NTRK; i++)
                arp_step(&trk[i], trk[i].arp_phys ? elapsed : 0u, elapsed);
            sync_units = elapsed;
        } else
            sync_units = lfo_ext_units(n, seq_advanced);
    } else {
        uint32_t left=n;
        if(cin_left) {
            uint32_t beat=beat_samples();if(cin_pos>=beat)cin_pos=beat-1u;
            while(cin_left && left) {
                uint32_t take=beat-cin_pos; if(take>left)take=left;
                cin_pos+=take; left-=take;
                if(cin_pos>=beat) {
                    cin_pos=0; cin_left--;
                    if(cin_left)click_req=((cin_total-cin_left)&3u)?1:2;
                    else { seq_start(); seq_advance(0);
                        for(uint32_t tr=0;tr<NTRK;tr++)if(rec_on(&trk[tr]) && !trk[tr].p[P_AMODE])
                          for(uint32_t i=0;i<cin_n[tr];i++) { uint32_t note=cin_note[tr][i];
                            if(live_held[tr][note>>5]&(1u<<(note&31u)))rec_note(&trk[tr],note,cin_vel[tr][i]); }
                        if(!click_wanted())click_req=2; }
                }
            }
        }
        sync_units = int_clock_units(n - left);        /* (the clock out runs through a count-in) */
        if(left) { uint32_t units = int_clock_units(left); seq_advance(units); sync_units += units; }
    }
    midi_sync_out_block(sync_units);
    lfo_block_units = sync_units;
    if (song.playing)
        song.tick++;
}
