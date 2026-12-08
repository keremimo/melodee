/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* MELODEE: one compilation unit (the HAL is header-only). Each file uses what the files above it
 * define, so the order matters. */

/* ---------------------------------------------------- build options --- */
#include "fm1_cc.h"              /* BOARD_SMK37: 0 = FM-1 (default), 1 = SMK-37 */
/* build.py: MELODEE_<NAME>=0 / 1 in the environment overrides these. Elsewhere: MELODEE_SLICE
 * (core.h: the SLICE engine), MELODEE_ICONS (icons.c, the parameter icons; on by default),
 * MELODEE_OTA_RAMONLY (ota.c). */
#include "build_options.h"      /* defaults shared with crt0.S */
#ifndef MELODEE_CORE1_TEST
#define MELODEE_CORE1_TEST 0    /* editor command 79 injects CPU1 failures (tools/core1_fault_test.py); never release */
#endif
#ifndef MELODEE_FLASH
#define MELODEE_FLASH 1         /* flash driver + storage.c: settings, projects, user presets */
#endif
#ifndef MELODEE_OTA
#define MELODEE_OTA 1            /* M-UPGRADE update entry and the editor SysEx; needs MELODEE_FLASH */
#endif
#ifndef MELODEE_OTA_DRYRUN
#define MELODEE_OTA_DRYRUN 0     /* 1 = stage, ask "success", then undo: no record, no reset */
#endif
#ifndef MELODEE_USB_AUDIO
#define MELODEE_USB_AUDIO 1      /* Duplex USB audio (usb_audio.c): "Melodee" plays through the FM-1 and
                                  * records stereo master or four tracks; 16 / 24 bit, 44.1 kHz. Needs EP2 / EP3: no CDC */
#endif
#ifndef MELODEE_USB_HOST
#define MELODEE_USB_HOST 1       /* USB MIDI host (usb_host.c): the menu's USB HOST turns the USB-C port into a host
                                  * for a class compliant controller, alone or behind a powered hub. Off at every boot */
#endif
#ifndef MELODEE_CDC
#define MELODEE_CDC !MELODEE_USB_AUDIO   /* USB CDC-ACM serial console */
#endif
#ifndef MELODEE_UART
#if BOARD_SMK37
#define MELODEE_UART 0           /* SMK-37: TRS MIDI OUT (UART1 TX, PC7), no MIDI IN; PH8 is a key-matrix
                                  * row there and must never become UART RX */
#else
#define MELODEE_UART 1           /* TRS MIDI IN on UART1 / PH8 */
#endif
#endif
#ifndef MELODEE_BLE
#define MELODEE_BLE 1           /* Optimist LE MIDI: one bidirectional peripheral or central link */
#endif
#if BOARD_SMK37 && MELODEE_UART
#error "BOARD_SMK37: midi_uart.c is the FM-1 MIDI IN driver (RX on PH8, a key-matrix row on the SMK)"
#endif
#ifndef MELODEE_ID
#if BOARD_SMK37
#define MELODEE_ID SMK_MODEL "_900"  /* package identity (build.py: the .fwsc marker string) */
#else
#define MELODEE_ID "FM-1_900"    /* package identity (build.py: the .fwsc marker string) */
#endif
#endif
#ifndef MELODEE_VERSION
#define MELODEE_VERSION "v1.6.1" /* shown in the menu, the console and the editor; build.py --release X.Y[.Z] */
#endif
#if MELODEE_OTA && !MELODEE_FLASH
#error "MELODEE_OTA needs MELODEE_FLASH"
#endif
#ifndef MELODEE_BLE_EDITOR
#define MELODEE_BLE_EDITOR (MELODEE_BLE && MELODEE_OTA)   /* Melodee Studio over Bluetooth: editor frames on the
                                 * computer's link (midi_ble.c mbe, EDITOR_PROTOCOL.md "Studio over Bluetooth"). On
                                 * wherever the build has Bluetooth and the editor; MELODEE_BLE_EDITOR=0 leaves it out */
#endif
#ifndef MELODEE_SD
#define MELODEE_SD 0             /* a microSD card on the m-card board (sd.c, sd_fs.c): projects, presets, kits, samples,
                                 * synths and a USB drive on the card. Its own build (MELODEE_SD=1 ./build.sh: the
                                 * package build/melodee-card.fwsc), FM-1 only (the board sits on its LCD cable): the
                                 * standard build holds none of it, the card's part of SAMPLER included */
#endif
#ifndef MELODEE_MSC
#define MELODEE_MSC (MELODEE_SD && MELODEE_USB_AUDIO)   /* GLO > CARD's USB drive: the card as a USB mass-storage device
                                                         * (usb.c, msc.c), the USB functions off meanwhile */
#endif
#if MELODEE_MSC && !MELODEE_SD
#error "MELODEE_MSC: the card's (MELODEE_SD)"
#endif
#if MELODEE_SD && (BOARD_SMK37 || !MELODEE_FLASH || !MELODEE_OTA)
#error "MELODEE_SD: the FM-1's m-card board, with MELODEE_FLASH and MELODEE_OTA (the backup objects)"
#endif
#if MELODEE_BLE_EDITOR && !(MELODEE_BLE && MELODEE_OTA)
#error "MELODEE_BLE_EDITOR needs MELODEE_BLE and MELODEE_OTA"
#endif

/* the resource region (res.c): data read in place at 0xEA020 (app.ld .mres), installed after an update */
#define MELODEE_RES __attribute__((section(".mres"), aligned(4)))
#define RES_OK() (res_ok != 0u)
#if BOARD_SMK37
/* the SMK-37's app area tail (smkx.c): read-only data at flash 0x93000.. (app.ld .smkx, build.py), part of the image */
#define MELODEE_SMKX __attribute__((section(".smkx")))
#if MELODEE_FLASH
#define SMKX_OK() (smkx_ok != 0u)
#endif
#endif
/* (the FM-1's 16 and 24 px icon cells: in the app again since the synths left it, 2026-11: the resource region's
 * sectors they took went to the pool) */

/* ------------------------------------------------------------- HAL --- */
#include <stdint.h>
static uint8_t res_ok;                  /* res.c: installed and this build's; else the readers fall back */
#if BOARD_SMK37 && MELODEE_FLASH
static uint8_t smkx_ok;                 /* smkx.c: the app area tail is this build's; else its readers fall back */
#endif
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_power.h"
#include "fm1_clock.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_cache.h"
#if MELODEE_DUAL_CORE
#include "fm1_multicore.h"
#endif
#include "audio_profile.h"
#define FM1_INPUT_PROFILE_START(name) AP_START(name)
#define FM1_INPUT_PROFILE_END(id,name) AP_END(id,name)
#if BOARD_SMK37
#include "smk_input.h"           /* keys, buttons, encoders, LEDs, pads, faders, wheels, battery */
#else
#include "fm1_input.h"
#endif
#include "fm1_timer.h"
#include "fm1_audio.h"
#if !BOARD_SMK37
#include "fm1_adc.h"
#endif
#include "fm1_lcd_hw.h"
#if MELODEE_SD
#include "fm1_sd_hw.h"           /* the m-card board: a microSD card on the LCD's SPI1 */
#endif
#include "melodee_tables.h"      /* generated by build.py (tools/gen_tables.py) */

/* ----------------------------------------------------- base, display --- */
#include "libc.c"
#include "lcd.c"
#include "gfx.c"

/* ----------------------------------------------------------- sound --- */
#include "core.h"
#if MELODEE_SD
#include "sd.c"                  /* the m-card board's microSD card: SPI mode on the LCD's bus */
#include "sd_fs.c"               /* .. its FAT (FatFs) */
#endif
#include "engines.c"             /* dsp.c, the eng_*.c files, the factory patterns */
#include "params.c"
#include "mod.c"               /* the modulation matrix, used by voice.c and mix.c */
#if BOARD_SMK37
#include "smk_uart_tx.h"         /* TRS MIDI OUT: UART1 TX on PC7 */
#define SMO_SECTION __attribute__((section(".pool"), aligned(4)))
#include "smk_midi_out.h"        /* what goes out over USB MIDI, to the TRS jack too (voice.c: midi_track.c; usb.c) */
#endif
#include "voice.c"
#include "mix.c"

/* ------------------------------------------------- MIDI, sequencer --- */
#define MIDI_TIME_NOW() fm1_ticks()
#define MIDI_TICKS_PER_MS (1000u * FM1_TICKS_PER_US)
#if MELODEE_BLE
#include "midi_ble.h"
#endif
#if MELODEE_MIDI_THRU
static void midi_thru(uint32_t pkt, uint32_t source);   /* midi_thru.c, after the UI (GLO_SELECT) */
#define MIDI_THRU(pkt, source) midi_thru(pkt, source)
#endif
#include "usb.c"
#if MELODEE_BLE
#include "midi_ble.c"
#endif
#if MELODEE_UART
#include "midi_uart.c"
#endif
#include "song_chain.c"
#include "seq.c"
#include "audio.c"

/* -------------------------------------------------------------- UI --- */
#include "panel.c"
#include "ui.c"
#include "icons.c"               /* parameter icons (MELODEE_ICONS), used by ui_draw.c */
#include "ui_graph.c"
#include "ui_draw.c"
#include "ui_menu.c"
#if MELODEE_MIDI_THRU
#include "midi_thru.c"           /* the menu's MIDI THRU (usb.c midi_enqueue's hook) */
#endif
#include "ui_input.c"
#include "ui_layer.c"              /* the quick layers (GLO SCL held) */

/* --------------------------------------------- storage, update, editor --- */
#if MELODEE_FLASH
#include "fm1_flash.h"
#include "storage_hw.c"
#include "storage.c"
#include "res.c"                 /* the resource region (needs the storage hooks) */
#if BOARD_SMK37
#include "smkx.c"                /* the SMK-37's app area tail (st_crc32) */
#endif
#if MELODEE_RECORDS
#include "rec_store.c"           /* the synths' data records in the pool (a pads synth's recorded kits) */
#endif
#if MELODEE_MODULES
#include "module_store.c"        /* synth modules in the pool (eng_module.c plays them) */
#endif
#if REC_TAKES
#include "rec_ui.c"              /* Record kit: a pads track's sheet, a take from USB audio for its synth */
#endif
#endif
#include "upreset.c"             /* user presets (RAM mirror; flash with MELODEE_FLASH) */
#include "project.c"
#include "storage_items.c"        /* GLO > STORAGE: what the flash keeps, its deletion */
#include "sysex_route.c"          /* the synths' SysEx: frames to their modules, the sends */
#if MELODEE_OTA
#define OTA_SCRATCH proj_wire_borrow()   /* the update entry stages in the project staging RAM */
#include "ota.c"
#include "ota_hw.c"
#include "installer_report.c"
#define INSTALLER_REPORT_FRAME installer_report_frame
#include "editor.c"              /* web editor SysEx (needs the OTA SysEx plumbing) */
#if MELODEE_MSC
#include "sd_disk.c"             /* the card as a USB drive: its blocks streamed (fm1-base lib/sd_fs.c) */
#include "msc.c"                 /* .. the computer's side: bulk-only transport, SCSI (fm1-base device/msc.c) */
#endif
#if MELODEE_SD
#include "card.c"                /* the m-card's microSD card as Melodee's library (GLO > CARD) */
#ifdef REC_STORE
#include "rec_card.c"            /* .. its card records: SAMPLER's takes past the flash, their rings */
#endif
#endif
#endif
#if MELODEE_CDC
#include "console.c"
#endif
#include "main.c"
