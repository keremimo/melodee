/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* Record kit's SOURCE (rec_ui.c) at its tap (mix.c take_src / take_lane, usb_audio_stream.c kt_lane), four tracks
 * playing: a track's lane is, sample for sample, the stem the four-track USB capture takes of it, Master's the stereo
 * capture's mix in mono; the tap never changes the output; take_mute leaves a track out of the mix after its ramp and
 * brings it back; the lane armed starts at the first hit with the pre-roll, cued with the block the transport starts
 * in and ends as it stops, started at once has no pre-roll; no silence ends it; a ring nobody empties ends it over;
 * the USB playback never feeds a take from the lane */
#define MELODEE_USB_AUDIO 1
#define REC_TAKES 1
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/mman.h>
static void fm1_wdt_feed(void) {}
static void kit_rec_hear(const track_t *t, uint32_t note, uint32_t vel) { (void)t; (void)note; (void)vel; }

static int fails;
static void check(const char *s, int ok) { printf("TAKE SOURCE: %-90s %s\n", s, ok ? "ok" : "FAIL"); fails += !ok; }

static void song_setup(void)
{
    static const uint8_t BASS[8] = {45, 0, 45, 57, 0, 48, 45, 0}, CH[4] = {57, 60, 64, 67}, LEAD[6] = {76, 0, 79, 0, 81, 0};
    host_tracks_init();
    song.ntrk = 4;
    song.g[G_BPM] = 120;
    host_power_on_sound(&trk[0], 0);
    host_power_on_sound(&trk[1], 1);
    host_preset(&trk[2], ENGI_SID, 0);
    host_808_kit(&trk[3]);
    for (uint32_t i = 0; i < 8u; i++) { uint8_t n = BASS[i]; put_step(&trk[0], i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, 0); }
    put_step(&trk[1], 0, 4u, CH, ST_NOTE, 0);
    for (uint32_t i = 0; i < 6u; i++) { uint8_t n = LEAD[i]; put_step(&trk[2], i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, 0); }
    for (uint32_t i = 0; i < 8u; i++) { uint8_t n = i % 2u ? 42 : 36; put_step(&trk[3], i, 1u, &n, ST_NOTE, 0); }
    trk[1].p[P_PAN] = -30;                              /* (the stem is before pan) */
    trk[2].p[P_SPRD] = 40;
    transport_req = 1;
}
static void usb_capture(uint32_t channels)              /* ua_capture_active: what mix_block reads */
{
    usb.up = usb.config = 1; usb.suspended = 0;
    ua.cap_alt = (uint8_t)(channels != 0);
    ua_cap_channels = (uint8_t)(channels ? channels : 2u);
}

static int16_t ring[1u << 16];
int main(void)
{
    int32_t o[2u * CTL], ref[2u * CTL];
    uint32_t bad = 0, blocks = 2u * FS / CTL, sound = 0;

    /* a track's lane == its four-track stem; the output untouched by the tap */
    for (uint32_t k = 0; k < NPART; k++) {
        song_setup();
        usb_capture(4u);
        take_src = (uint8_t)(k + 1u);
        for (uint32_t b = 0; b < blocks; b++) {
            mix_block(o, CTL);
            for (uint32_t i = 0; i < CTL; i++) {
                bad += take_lane[i] != track_capture[i * NPART + k];
                sound |= take_lane[i] != 0;
            }
        }
    }
    check("Track 1..4: the lane is the track's four-track USB stem, every sample of 2 s", !bad && sound);
    bad = sound = 0;
    song_setup();
    usb_capture(2u);
    take_src = TAKE_MASTER;
    for (uint32_t b = 0; b < blocks; b++) {
        mix_block(o, CTL);
        for (uint32_t i = 0; i < CTL; i++) {
            bad += take_lane[i] != (track_capture[2u * i] >> 1) + (track_capture[2u * i + 1u] >> 1);
            sound |= take_lane[i] != 0;
        }
    }
    check("Master: the lane is the stereo USB capture's mix (before MASTER) in mono", !bad && sound);
    bad = 0;
    {   /* the same song from the same state (a process each), without the tap and with each source */
        enum { NB = 400u, W = 2u * CTL * NB };
        int32_t *a = mmap(0, (TAKE_MASTER + 1u) * W * sizeof *a, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
        song_setup(); usb_capture(0);
        for (uint32_t src = 0; src <= TAKE_MASTER; src++) {
            pid_t pid = fork();
            if (!pid) { take_src = (uint8_t)src; for (uint32_t b = 0; b < NB; b++) mix_block(a + src * W + 2u * CTL * b, CTL); _exit(0); }
            waitpid(pid, 0, 0);
        }
        for (uint32_t src = 1; src <= TAKE_MASTER; src++) bad += memcmp(a, a + src * W, W * sizeof *a) != 0;
        for (uint32_t i = 0; i < W; i++) sound |= a[i] != 0;
        bad += !sound;
        take_src = 0;
    }
    check("the output is bit for bit the same with every source tapped", !bad);

    /* take_mute: track 4 out of the mix after 128 samples, back after 128 more */
    song_setup(); usb_capture(4u);
    for (uint32_t b = 0; b < 200u; b++) mix_block(o, CTL);
    take_mute = 1u << 3;
    for (uint32_t b = 0; b < 4u; b++) mix_block(o, CTL);
    uint32_t loud = 0;
    for (uint32_t b = 0; b < 200u; b++) { mix_block(o, CTL); for (uint32_t i = 0; i < CTL; i++) loud |= track_capture[i * NPART + 3u] != 0; }
    int muted = !loud && solo_gain[3] == 0;
    take_mute = 0;
    for (uint32_t b = 0; b < 4u; b++) mix_block(o, CTL);
    check("take_mute: the track playing the recorded kit leaves the mix in 128 samples, comes back", muted && solo_gain[3] == 32768);

    /* kt_lane: armed, the first hit with the pre-roll; no silence ends it */
    int32_t lane[CTL];
    memset(&kt, 0, sizeof kt);
    kt.buf = ring; kt.cap = sizeof ring / sizeof *ring; kt.lane = 1; kt.state = KT_ARMED;
    song.playing = 0;
    for (uint32_t i = 0; i < CTL; i++) lane[i] = (i == 200u % CTL ? 20000 : 3) * MIX_ONE;
    for (uint32_t i = 0; i < CTL; i++) if (i != 200u % CTL) lane[i] = (int32_t)(i % 7u) * MIX_ONE;
    for (uint32_t b = 0; b < 6u; b++) kt_lane(lane, CTL);      /* (the hit at 8 in block 0: the 8 before it in front) */
    int first = kt.state == KT_REC && kt.n == 6u * CTL && ring[8] == 20000 && ring[0] == 0;
    memset(lane, 0, sizeof lane);
    for (uint32_t b = 0; b < 20u * FS / 100u / CTL; b++) { kt_lane(lane, CTL); kt.r = kt.n; }
    check("armed: starts at the first hit (its pre-roll in front); 200 ms of silence does not end it", first && kt.state == KT_REC);
    /* cued: waits for the transport, starts with its first block, ends as it stops */
    memset(&kt, 0, sizeof kt);
    kt.buf = ring; kt.cap = sizeof ring / sizeof *ring; kt.lane = 1; kt.state = KT_ARMED; kt.cue = 1;
    for (uint32_t i = 0; i < CTL; i++) lane[i] = 9000 * MIX_ONE;
    for (uint32_t b = 0; b < 10u; b++) kt_lane(lane, CTL);
    int waited = kt.state == KT_ARMED && kt.n == 0;
    song.playing = 1;
    for (uint32_t b = 0; b < 10u; b++) { kt_lane(lane, CTL); kt.r = kt.n; }
    int ran = kt.state == KT_REC && kt.n == 10u * CTL && kt.cue == 2u;
    song.playing = 0;
    kt_lane(lane, CTL);
    check("cued: waits through a loud lane, starts with the transport's first block, ends as it stops",
          waited && ran && kt.state == KT_DONE && kt.n == 10u * CTL);
    /* started at once (rec_ui.c kt_now): no pre-roll; full scale clipped; a ring nobody empties ends it over */
    memset(&kt, 0, sizeof kt);
    kt.buf = ring; kt.cap = 4096u; kt.lane = 1; kt.state = KT_REC;
    for (uint32_t i = 0; i < CTL; i++) lane[i] = (i & 1u ? -40000 : 40000) * MIX_ONE;
    kt_lane(lane, CTL);
    int clip = ring[0] == 32767 && ring[1] == -32768 && kt.n == CTL;
    for (uint32_t b = 0; b < 200u && kt.state == KT_REC; b++) kt_lane(lane, CTL);
    check("started at once: no pre-roll, clipped to 16 bits; a ring nobody empties ends it over",
          clip && kt.state == KT_DONE && kt.over && kt.n == 4096u);
    /* the USB playback never feeds a take from the lane (ua_audio) */
    memset(&kt, 0, sizeof kt);
    kt.buf = ring; kt.cap = 4096u; kt.lane = 1; kt.state = KT_ARMED;
    usb_capture(0);
    ua.play_alt = 1; ua.play_ready = 1; ua.pr = 0; ua.pw = UA_RING / 2u;
    for (uint32_t i = 0; i < UA_RING * 2u; i++) ua.play[i] = 20000;
    for (uint32_t i = 0; i < 2u * CTL; i++) ref[i] = 0;
    ua_audio(ref, 0, CTL, 4096u);
    int deaf = kt.state == KT_ARMED && kt.pw == 0;
    kt.lane = 0;
    ua.pr = 0;
    ua_audio(ref, 0, CTL, 4096u);
    check("the USB playback feeds USB's take only, never one from a track or the mix", deaf && kt.state == KT_REC);
    printf("TAKE SOURCE: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
