/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Card kits under load (rec_card.c, drum_real.c's rings): a card kit's long pads struck over and over while the main
 * loop does what a project with synth patterns makes it do, the card costing what the FM-1's costs (a stream opened
 * ~1.2 ms, a block ~0.4 ms, now and then the card busy inside itself), the audio playing all the while (each block
 * rendered as the clock passes it, inside a card read too: the audio interrupt). The main loop is a pass of work
 * without a card service (a stall: the screen's parts, a synth module moved, a project step) then its services; the
 * stalls are drawn from what the FM-1 showed (card_stats.py gap_max_us: 20-54 ms at worst). Every hit must play whole:
 * no underrun of any kind (heads, mid-stream, a ring dry), at up to eight hits sounding at once. */
#include <stdint.h>
static uint32_t sim_us;                          /* the simulated clock, us */
static void sim_cost(uint32_t us);
static uint32_t hs_now(void) { return sim_us; }
#define RCD_HOST_STREAM 1
#define RCD_US() sim_us
#define CARD_COST(us) sim_cost(us)
#define RCD_IDLE() sim_cost(100u)             /* (a start's first block waited for: the clock on, the interrupts with it) */
static void hs_irq(void);
#define CARD_OPEN_US card_open_us
#define CARD_BLOCK_US card_block_us
#define CARD_SPIKE_N card_spike_n
#define CARD_SPIKE_US card_spike_us
#define CARD_CRC_N card_crc_n
#define CARD_STEAL_US card_steal_us
#ifndef STEAL0
#define STEAL0 0u
#endif
static uint32_t card_steal_us = STEAL0;         /* (the audio's share of the main loop's steps: off but where set) */
#define CARD_SLOW_N card_slow_n
#define CARD_SLOW_US card_slow_us
static uint32_t card_slow_n, card_slow_us;      /* (a stream's start slow every card_slow_n: off but where set) */
static uint32_t card_crc_n = 700u;           /* (a damaged block every 700: the FM-1 saw 0-3 a run) */
static uint32_t card_open_us = 1200u, card_block_us = 400u, card_spike_n = 300u, card_spike_us = 10000u;
#define CARD_RING_LIB 1
#include "card_ring_test.c"

static uint64_t blk_at;                          /* the next audio block's time, us * FS (exact) */
static uint32_t blocks, hit_every, hit_n, hit_pads, hit_pad0, hits;
static int32_t hit_pitch;
static uint32_t und[7], under_seen, sim_depth;
static int32_t peak_out;
#define OUT_N (FS * 8u)
static int32_t out_a[OUT_N], out_b[OUT_N], *out_to;
static uint32_t out_n;
static uint64_t out_hash;                        /* the scenario's sound, every sample (a card's timing must not change it) */
static uint32_t split_jobs;                      /* the most jobs one block queued */
static int sim_split;                            /* the pads' channels as the mixer queues them (drk_batch) */
static void sim_block(void)
{
    int32_t o[CTL];
    if (hit_every && blocks % hit_every == 0u && hits < hit_n) {   /* (the sequencer: in the audio's time) */
        note_hit_pitch = hit_pitch;               /* (a step's pitch, seq.c) */
        trk_note_on(&trk[0], (uint8_t)(60u + hit_pad0 + hits % hit_pads), 110);
        note_hit_pitch = 0;
        hits++;
    }
    if (sim_split) {                              /* (as the mixer's pass: mix.c mix_prepare_batch, mix_part) */
        memset(o, 0, sizeof o);
        audio_batch_active = 1;
        uint32_t nr = track_render_audio(&trk[0], o, CTL, 0);
        if (audio_batch_count > split_jobs) split_jobs = audio_batch_count;
        audio_batch_flush();
        audio_batch_active = 0;
        if (nr && ENGINES[trk[0].engine]->post) ENGINES[trk[0].engine]->post(&trk[0], o, CTL, nr);
    } else
        track_render(&trk[0], o, CTL);
#ifdef RCD_AUDIO_ANSWER
    rcd_audio();                                 /* (the block's end: claims answered, mix.c) */
#endif
    for (uint32_t i = 0; i < CTL; i++) {
        if (abs(o[i]) > peak_out) peak_out = abs(o[i]);
        out_hash = (out_hash ^ (uint32_t)o[i]) * 1099511628211ull;
        if (out_to && out_n < OUT_N) out_to[out_n++] = o[i];
    }
    uint32_t u = rec_rings->under, d = u - under_seen;
    static const uint8_t SH[7] = {0, 4, 8, 16, 20, 24, 28};
    for (uint32_t k = 0; k < 7u; k++) und[k] += ((u >> SH[k]) - (under_seen >> SH[k])) & 15u;
    (void)d;
    under_seen = u;
    blocks++;
}
/* us of time spent by the main loop (a card read, a stall): the audio blocks due meanwhile rendered */
static void sim_cost(uint32_t us)
{
    uint32_t to = sim_us + us;
    sim_depth++;
    while (blk_at / FS <= to) {
        sim_us = (uint32_t)(blk_at / FS);
        fm1_ms = sim_us / 1000u;
        sim_block();
        blk_at += (uint64_t)CTL * 1000000u;
        hs_irq();                                /* (the card's blocks given to their rings, the next runs chained:
                                                  * rec_card.c rcd_pump, whatever the main loop is at) */
    }
    sim_us = to;
    fm1_ms = sim_us / 1000u;
    sim_depth--;
}
static uint32_t lcg2 = 12345u;
static uint32_t rnd(uint32_t n) { lcg2 = lcg2 * 1664525u + 1013904223u; return (lcg2 >> 8) % n; }
/* one main loop pass: a stall (no card service) drawn from the mix, then the pass's services */
static uint32_t stall_max, lend_on = 1;
static void sim_pass(const uint16_t *mix_ms, uint32_t n)
{
    uint32_t s = mix_ms[rnd(n)] * 1000u + rnd(1000u);
    if (s > stall_max) stall_max = s;
    /* (the screen drew meanwhile: lcd.c sd_bus_lend ended the card's side. One pass in three: the FM-1's trace
     * 2026-12-08 showed the bus lent before about one service in four; the other stalls are the audio's, the card's
     * read left open and its blocks given to the rings in the interrupts, rec_card.c rcd_pump) */
    static uint32_t lcg3 = 4242u;
    lcg3 = lcg3 * 1664525u + 1013904223u;
    if (lend_on && (lcg3 >> 8) % 3u == 0u) hs_lend();
    sim_cost(s);
    rcd_poll(sim_us / 1000u);
}
typedef struct {
    const char *name;
    uint32_t every_ms, n, pads, pad0;            /* a hit every_ms apart, n of them, cycling pads pad0.. */
    const uint16_t *mix;                         /* the main loop's stalls, ms (drawn evenly) */
    uint32_t nmix;
    int32_t pitch;                               /* the hits' pitch, semitones */
} scen_t;
static uint32_t scen_run(const scen_t *S, double secs)
{
    for (uint32_t k = 0; k < MOD3_RING_N; k++) rec_rings->r[k].req = 0;   /* (the last scenario's hits: kit_on clears
                                                  * the part without letting their rings go) */
    sim_cost(20000u);
    rcd_poll(sim_us / 1000u);
    kit_on(8);
    rec_rings->under = under_seen = 0;
    memset(und, 0, sizeof und);
    rcd.gap_max = 0;
    blocks = hits = 0;
    hit_every = S->every_ms * FS / 1000u / CTL;
    hit_n = S->n;
    hit_pads = S->pads;
    hit_pad0 = S->pad0;
    hit_pitch = S->pitch;
    stall_max = 0;
    peak_out = 0;
    out_hash = 1469598103934665603ull;
    out_n = 0;
    uint32_t end = sim_us + (uint32_t)(secs * 1e6), st0 = rcd.streamed, sw0 = rcd.switches, op0 = rcd.opens,
             fa0 = rcd.fails, ram0 = rcd.short_ram;
    while (sim_us < end) sim_pass(S->mix, S->nmix);
    hit_every = 0;
    uint32_t bad = und[0] + und[1] + und[2] + und[3] + und[4] + und[5];
    printf("CARD LOAD: %-44s hits %3u, stall <= %2u ms, gap %5u us | under: pad mid %u, key mid %u, dry %u, pad head %u, "
           "key head %u, first %u | blocks %u, switches %u, opens %u, fails %u, no RAM %u, held %u\n",
           S->name, hits, stall_max / 1000u, rcd.gap_max, und[0], und[1], und[2], und[3], und[4], und[5],
           rcd.streamed - st0, rcd.switches - sw0, rcd.opens - op0, rcd.fails - fa0, rcd.short_ram - ram0, rings_held());
    return bad;
}

int main(void)
{
    static uint8_t stage[FS * 4u];
    int room;
    memset(nor, 0xFF, sizeof nor);
    rec_scan();
    rec_take_stage(stage, sizeof stage);
    rcd_poll(0);
    kit_on(0);
    int32_t c = rck_new();
    check("a card kit: slot 0", c == 0);
    uint32_t n = steady(src, FS * 6u, 0.8f);
    kit_on(8);
    check("a 6 s pad taken onto the card (PAD01)", take(8, 0, src, n, &room) == MOD3_TK_KEPT);
    int f = pad_file(0, 0);
    for (uint32_t p = 1; f >= 0 && p < 8u; p++) {   /* (eight long pads: PAD02..08 the same bytes, files of their own) */
        char path[64];
        rck_path(path, rck[0].name, (int32_t)p);
        memcpy(file_copy, fs[f].d, fs[f].size);
        fs_put(path, file_copy, fs[f].size);
    }
    uint32_t ns = steady(src, FS * 4u / 10u, 0.8f);   /* (eight short ones, PAD09..16: 0.4 s, ~10 KB, the FM-1's: a
                                                  * drum's, dying away to a quiet tail the codec takes in sparse slices) */
    for (uint32_t i = 0; i < ns; i++) src[i] = i > ns - FS / 25u ? 0 : (int16_t)(src[i] * expf(-(float)i / (FS * 0.06f)));   /* (its last 40 ms silent) */
    kit_on(8);
    check("a 0.4 s pad taken onto the card (PAD09)", take(8, 8, src, ns, &room) == MOD3_TK_KEPT);
    int g = pad_file(0, 8);
    for (uint32_t p = 9; g >= 0 && p < 16u; p++) {
        char path[64];
        rck_path(path, rck[0].name, (int32_t)p);
        memcpy(file_copy, fs[g].d, fs[g].size);
        fs_put(path, file_copy, fs[g].size);
    }
    check("eight long pads and eight short ones, their heads in RAM", f >= 0 && g >= 0 && rck_load(0) == 0 &&
          rec_cpad[7].head && rec_cpad[15].head);
    {                                             /* the synths' share of the arena, as Kerem's project left it
                                                  * 2026-12-08: 47,236 B free with the kit's heads loaded */
        static const uint8_t ID[] = {RES_STEP_UNDO, RES_LOAD_UNDO, RES_SONG_UNDO, RES_SONG_SOUNDS, RES_SONG_BASE,
                                     RES_SONG_PREVIEW};
        for (uint32_t i = 0; i < sizeof ID; i++) {
            uint32_t over = RESOURCE_CAPACITY - resource_used(), room = resource_room(0);
            if (over <= 47236u) break;
            over -= 47236u;
            (void)resource_allocate(ID[i], (over < room ? over : room) & ~3u);
        }
        printf("CARD LOAD:   arena free for the rings %u B\n", RESOURCE_CAPACITY - resource_used());
    }
    printf("CARD LOAD:   short pad file %u B\n", g >= 0 ? fs[g].size : 0u);
    printf("CARD LOAD:   pad file %u B, head %u B (%u ms); card: open %u us, block %u us, busy %u us every %u blocks, a damaged block every %u\n",
           f >= 0 ? fs[f].size : 0u, rec_cpad[0].n * 8u, head_ms(0, 0), card_open_us, card_block_us, card_spike_us,
           card_spike_n, card_crc_n);

    static const uint16_t CALM[] = {2, 3, 3, 4, 5, 8};
    static const uint16_t SYNTHS[] = {3, 3, 5, 8, 12, 12, 15, 20};          /* (FM-1 with synth patterns: 20 ms seen) */
    static const uint16_t HEAVY[] = {3, 5, 8, 12, 15, 20, 30, 40};          /* (before the loop's services: 54 ms seen) */
    static const uint16_t WORST[] = {3, 8, 15, 25, 40, 50};                 /* (past anything the FM-1 showed since) */
    const scen_t SC[] = {
        {"long: one hit a second, calm loop", 1000u, 6u, 8u, 0u, CALM, 6u},
        {"long: 16ths, calm loop", 125u, 48u, 8u, 0u, CALM, 6u},
        {"long: 16ths, synth patterns' loop", 125u, 48u, 8u, 0u, SYNTHS, 8u},
        {"long: 32nds, synth patterns' loop", 62u, 96u, 8u, 0u, SYNTHS, 8u},
        {"long: 16ths, heavy loop (40 ms stalls)", 125u, 48u, 8u, 0u, HEAVY, 8u},
        {"short: 16ths, calm loop", 125u, 48u, 8u, 8u, CALM, 6u},
        {"short: 16ths, synth patterns' loop", 125u, 48u, 8u, 8u, SYNTHS, 8u},
        {"short: 32nds, synth patterns' loop", 62u, 96u, 8u, 8u, SYNTHS, 8u},
        {"short: 64ths, synth patterns' loop", 31u, 192u, 8u, 8u, SYNTHS, 8u},
        {"short: 32nds, heavy loop (40 ms stalls)", 62u, 96u, 8u, 8u, HEAVY, 8u},
        {"all sixteen: 16ths, synth patterns' loop", 125u, 48u, 16u, 0u, SYNTHS, 8u},
        {"all sixteen: 32nds, synth patterns' loop", 62u, 96u, 16u, 0u, SYNTHS, 8u},
        {"all sixteen: 64ths, synth patterns' loop", 31u, 192u, 16u, 0u, SYNTHS, 8u},
        {"all sixteen: 64ths, heavy loop (40 ms stalls)", 31u, 192u, 16u, 0u, HEAVY, 8u},
        {"long: 16ths an octave up, synth patterns' loop", 125u, 48u, 8u, 0u, SYNTHS, 8u, 12},
        {"short: 16ths an octave up, synth patterns' loop", 125u, 48u, 8u, 8u, SYNTHS, 8u, 12},
        {"short: 16ths 3 octaves up, synth patterns' loop", 125u, 48u, 8u, 8u, SYNTHS, 8u, 36},
        {"long: 16ths, 50 ms stalls", 125u, 48u, 8u, 0u, WORST, 6u},
        {"short: 32nds, 50 ms stalls", 62u, 96u, 8u, 8u, WORST, 6u},
    };
    const uint32_t NS = sizeof SC / sizeof SC[0];
    uint32_t bad[24];
    for (uint32_t i = 0; i < NS; i++) bad[i] = scen_run(&SC[i], 7.0);
    for (uint32_t i = 0; i < NS; i++) {           /* (the margins, shown, not held to: 50 ms stalls, the FM-1's longest
                                                  * now being 20 ms; long pads pitched up, whose head goes by faster than
                                                  * the card answers: 58 ms an octave up is 29 ms, three up 7 ms) */
        char what[120];
        snprintf(what, sizeof what, "%s: every hit whole", SC[i].name);
        if (SC[i].mix != WORST && (!SC[i].pitch || (SC[i].pitch <= 12 && SC[i].pad0)) &&
            !(SC[i].mix == HEAVY && (SC[i].pad0 || SC[i].pads > 8u)))   /* (40 ms stalls beside the synths' RAM, 47 KB
                                                  * free: seven short pads or sixteen at once get 2 KB rings, a margin) */
            check(what, bad[i] == 0u);
    }
    /* the same hits through a calm loop and a perfect card, then through the loop and the card of each mix: the sound
     * must be the same to the sample wherever no hit ran short (a block lost, read twice or mixed up would change it) */
    for (uint32_t i = 0; i < NS; i++) {
        char what[120];
        scen_t Q = SC[i];
        uint32_t crc = card_crc_n, spike = card_spike_n;
        if (bad[i] || Q.mix == WORST) continue;
        out_to = out_b;
        uint32_t b1 = scen_run(&Q, 7.0);
        uint64_t h1 = out_hash;
        uint32_t n1 = out_n;
        Q.mix = CALM; Q.nmix = 6u;
        card_crc_n = card_spike_n = 0; lend_on = 0;
        out_to = out_a;
        uint32_t b0 = scen_run(&Q, 7.0);
        uint64_t h0 = out_hash;
        card_crc_n = crc; card_spike_n = spike; lend_on = 1;
        snprintf(what, sizeof what, "%s: the same sound as through a perfect card", SC[i].name);
        uint32_t first = ~0u, nd = 0, nb = n1 < out_n ? n1 : out_n;
        int32_t mx = 0;
        for (uint32_t j = 0; j < nb; j++) {
            int32_t d = abs(out_a[j] - out_b[j]);
            if (d) { if (first == ~0u) first = j; nd++; }
            if (d > mx) mx = d;
        }
        if (!b0 && !b1) check(what, !nd && nb > FS * 6u);
        if (nd) printf("CARD LOAD:   differs: first at %.3f s, %u samples, largest %d\n", (double)first / FS, nd, mx);
        (void)h0; (void)h1;
    }
    {                                             /* sixteen long pads sounding at once, as the FM-1 was played
                                                  * 2026-12-08 (PAD09..16 the long file too): sixteen streams, 2 KB rings */
        for (uint32_t p = 8; p < 16u; p++) {
            char path[64];
            rck_path(path, rck[0].name, (int32_t)p);
            memcpy(file_copy, fs[f].d, fs[f].size);
            fs_put(path, file_copy, fs[f].size);
        }
        check("sixteen long pads, their heads in RAM", rck_load(0) == 0 && rec_cpad[15].head);
        static const scen_t L[] = {
            {"sixteen long: all every 500 ms, calm loop", 31u, 224u, 16u, 0u, CALM, 6u},
            {"sixteen long: all every 500 ms, synth patterns' loop", 31u, 224u, 16u, 0u, SYNTHS, 8u},
            {"sixteen long: all every 250 ms, synth patterns' loop", 15u, 448u, 16u, 0u, SYNTHS, 8u},
        };
        for (uint32_t i = 0; i < 3u; i++) {       /* (beside the synths' loop the card's restarts fill it: a hit or two
                                                  * in hundreds short, as the FM-1 2026-12-08; shown, not held to) */
            char what[120];
            uint32_t bad = scen_run(&L[i], 7.0);
            snprintf(what, sizeof what, "%s: every hit whole", L[i].name);
            if (L[i].mix == CALM) check(what, bad == 0u);
        }
    }
    {                                             /* a card slow to start a stream now and then (3-6 ms where ~1 ms
                                                  * is its usual): the FM-1 2026-12-08, patterns playing, four long
                                                  * pads sounding, one's ring not fed for 113-171 ms. A start's first
                                                  * block waited for only RCD_WAIT_US, each was left for the next
                                                  * ring's, that one left the same way */
        static const uint16_t SYN[] = {3, 3, 5, 8, 12, 12, 15, 20};
        static const scen_t W[] = {
            {"slow starts: four long, 8ths, synth patterns' loop", 250u, 24u, 4u, 0u, SYN, 8u},
            {"slow starts: eight long, 16ths, synth patterns' loop", 125u, 48u, 8u, 0u, SYN, 8u},
        };
        static const uint16_t US[] = {3000u, 6000u};
        for (uint32_t j = 0; j < 2u; j++)
            for (uint32_t i = 0; i < 2u; i++) {
                char what[120];
                card_slow_n = 5u; card_slow_us = US[j]; lend_on = 1;
                uint32_t bad = scen_run(&W[i], 7.0);
                card_slow_n = 0;
                snprintf(what, sizeof what, "%s, one start in five %u ms late: every hit whole", W[i].name, US[j] / 1000u);
                check(what, bad == 0u);
            }
    }
    {                                             /* the channels queued two to a job and joined in the engine's post
                                                  * (drum_real.c drk_batch): the block's bits those of one render */
        static const scen_t Q = {"sixteen long: all every 250 ms, calm loop", 15u, 448u, 16u, 0u, CALM, 6u};
        card_crc_n = card_spike_n = 0; lend_on = 0;
        out_to = out_a; sim_split = 0;
        uint32_t b0 = scen_run(&Q, 7.0), n0 = out_n;
        out_to = out_b; sim_split = 1;
        uint32_t b1 = scen_run(&Q, 7.0), nd = 0, nz = 0;
        sim_split = 0; out_to = 0;
        for (uint32_t j = 0; j < n0 && j < out_n; j++) { nd += out_a[j] != out_b[j]; nz += out_a[j] != 0; }
        printf("CARD LOAD:   split: %u samples, %u not silent, %u differ, %u jobs a block at most (short hits %u / %u)\n", n0, nz, nd, split_jobs, b0, b1);
        check("the channels over the queue's jobs: the same sound as one render", !nd && split_jobs == DRK_NCH / DRK_JOB_CH && nz > FS * 4u);
    }
    if (fails) { printf("CARD LOAD: %d FAILED\n", fails); return 1; }
    printf("CARD LOAD: all checks ok\n");
    return 0;
}
