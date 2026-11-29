/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* What the firmware keeps for a synth that plays pads (mod_schema.h MOD3_R_PADS: pads.c reads its pads block) and for
 * its data records (rec_store.c), before the engines: a module reads these through its host table (mod_abi3.h host 4),
 * a host build's built-in engine by these names. */
#pragma once
#ifndef MELODEE_RECORDS
#define MELODEE_RECORDS 1                        /* data records (rec_store.c): 8 pool slots a synth's own (recorded kits) */
#endif
/* Record kit (rec_ui.c): the device itself, with USB audio and flash; host builds of the UI never show it */
#ifndef REC_TAKES                               /* (a host test of the take's tap sets it: tests/take_source_test.c) */
#if defined(FM1_IRQ_TARGET) && MELODEE_RECORDS && MELODEE_USB_AUDIO && MELODEE_FLASH
#define REC_TAKES 1
#else
#define REC_TAKES 0
#endif
#endif
/* a note's own pitch and length as the sequencer starts it (seq.c, recording.c: a pads synth's recorded hit, semitones
 * and samples; 0 / 0 a plain note): host 4 note_pitch / note_len, read in note_on */
static int32_t note_hit_pitch;
static uint32_t note_hit_len;
/* the lanes struck since the UI last looked, a bit per lane (pads.c pads_lane) and track: voice.c sets them as a part
 * with pads starts a note, Stage lights the lanes' names (ui_stage.c) */
static volatile uint8_t pads_flash[NTRK];
/* the pad records' places (rec_store.c keeps them in the main loop; host 6 rec, rec_list, rec_gen, rec_base): odd
 * rec_gen while they change; the kits' names as their name records hold them ("": none) */
static mod_rec_v3 rec_tab[MOD3_NSMP];
static uint8_t rec_list[MOD3_REC_LIST];
static volatile uint32_t rec_gen;
static char rec_nm[MOD3_NREC][8];
/* host 7: the rings a card record's tail streams through (rec_card.c fills them from the m-card in the main loop; the
 * audio only reads them). A build without the card has none: no card record is ever listed there */
#ifndef MELODEE_CARD_RINGS
#if defined(MELODEE_SD) && MELODEE_SD
#define MELODEE_CARD_RINGS 1
#else
#define MELODEE_CARD_RINGS 0
#endif
#endif
#if MELODEE_CARD_RINGS
static mod_rings_v3 rec_ring_tab __attribute__((section(".pool")));
static mod_cpad_v3 rec_cpad_tab[MOD3_NCKIT * MOD3_RPAD] __attribute__((section(".pool")));   /* card kits' heads
                                                  * (rec_card.c: RAM it borrows from the audio arena), under rec_gen */
#define rec_rings (&rec_ring_tab)
#define rec_cpad ((const mod_cpad_v3 *)rec_cpad_tab)
static const char *rck_name(uint32_t c);         /* (rec_card.c: card kit slot c's name, "" none) */
static int card_ready(void);                     /* (card.c) */
static uint32_t rck_n(void);
static const char *rck_listed(uint32_t i);
static int32_t rck_find(const char *name);
static int32_t rck_bind(const char *name, int quiet, const track_t *self);
static int32_t rck_of(const track_t *t);
static const char *rck_project(void);
static int32_t rck_new(void);
static int rck_delete(uint32_t c);
static int rck_ready(uint32_t c);
static uint32_t rcd_stage_n(void);
static uint32_t rcd_stats(uint32_t *v, int reset);   /* (editor command 95: the rings' counters, how many) */                /* (a card take's stage: its bytes) */
static uint32_t rcd_log_out(uint32_t *v);        /* (editor command 95, 2: the dropout log) */
#else
#define rec_rings ((mod_rings_v3 *)0)
#define rec_cpad ((const mod_cpad_v3 *)0)
#endif
#ifndef REC_BASE
#ifdef FM1_IRQ_TARGET
#include "fm1_xip.h"
#define REC_BASE ((const uint8_t *)FM1_XIP(0))   /* (the data flash reads plain: fl_plain_window_init) */
#else
#define REC_BASE ((const uint8_t *)0)            /* (host builds without a flash image: no records play) */
#endif
#endif
/* the host's record calls (host 4): rec_store.c sets the hooks at its boot scan; a build without it (no flash, a host
 * test of a part of the firmware) answers -1 */
static struct {
    int (*begin)(uint32_t slot, uint32_t len);
    int (*write)(const void *src, uint32_t n);
    int (*commit)(uint32_t slot);
    int (*del)(uint32_t slot);
    void (*recheck)(void);                       /* (a module came into SRAM: its stored records checked, listed) */
    int (*take_begin)(uint32_t slot);            /* host 6: a take streamed into a pad record */
    int (*take_write)(uint32_t off, const void *src, uint32_t n);
    int (*take_end)(uint32_t slot, uint32_t len);
    void (*take_abort)(void);
    int (*take_card)(void);                      /* host 7: the take goes to the card (a card kit's pad) */
    int (*read)(uint32_t slot, uint32_t off, void *dst, uint32_t n);   /* host 8: a record's bytes, rewritten */
    int (*edit)(uint32_t slot, const void *head, uint32_t hn, uint32_t skip);
} rec_hook;
static int mod_h4_rec_begin(uint32_t slot, uint32_t len) { return rec_hook.begin ? rec_hook.begin(slot, len) : -1; }
static int mod_h4_rec_write(const void *src, uint32_t n) { return rec_hook.write ? rec_hook.write(src, n) : -1; }
static int mod_h4_rec_commit(uint32_t slot) { return rec_hook.commit ? rec_hook.commit(slot) : -1; }
static int mod_h4_rec_delete(uint32_t slot) { return rec_hook.del ? rec_hook.del(slot) : -1; }
static int mod_h6_take_begin(uint32_t slot) { return rec_hook.take_begin ? rec_hook.take_begin(slot) : -1; }
static int mod_h6_take_write(uint32_t off, const void *src, uint32_t n) { return rec_hook.take_write ? rec_hook.take_write(off, src, n) : -1; }
static int mod_h6_take_end(uint32_t slot, uint32_t len) { return rec_hook.take_end ? rec_hook.take_end(slot, len) : -1; }
static void mod_h6_take_abort(void) { if (rec_hook.take_abort) rec_hook.take_abort(); }
#if MELODEE_CARD_RINGS
static int mod_h7_take_card(void) { return rec_hook.take_card ? rec_hook.take_card() : 0; }
#else
static int mod_h7_take_card(void) { return 0; }  /* (no card: never a card take; the host table names none) */
#endif
static int mod_h8_rec_read(uint32_t slot, uint32_t off, void *dst, uint32_t n) { return rec_hook.read ? rec_hook.read(slot, off, dst, n) : -1; }
static int mod_h8_rec_edit(uint32_t slot, const void *head, uint32_t hn, uint32_t skip) { return rec_hook.edit ? rec_hook.edit(slot, head, hn, skip) : -1; }
#ifdef FM1_IRQ_TARGET
static void mod_h4_wdt(void) { fm1_wdt_feed(); }
#else
static void mod_h4_wdt(void) {}                  /* (host builds: no watchdog) */
#endif
