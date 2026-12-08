/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* MELODEE boot and main loop. Boot order: WDT first, boot-loop guard, fatal vectors,
 * guards; then LCD, input (TIMER5 IRQ, FM1_TICK_HZ: 5 kHz FM-1, 10 kHz SMK-37), audio (ALNK0 IRQ). */
extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _dsp_start[], _dsp_end[], _dsp_load[], _dt_start[], _dt_end[], _dt_load[];
extern uint32_t _audio_start[], _audio_end[], _audio_load[];
extern uint8_t _cpu1_ustack_top[], _app_xip_end[];
#include "boot_lzma.h"
extern uint32_t _pool_start[], _pool_end[], _rt_start[], _rt_end[], _rt_load[];
extern uint32_t _ustack_top[];

/* Stack high-water marks (editor AUDIO_STATS flag 64): fm1_cstart paints each stack below what is in use, a reading
 * finds the lowest word written since. Sizes to trim them by: never measured before */
#define STACK_PAINT 0xA5C3A5C3u
static void stack_paint(uint32_t *lo, uint32_t *hi) { while (lo < hi) *lo++ = STACK_PAINT; }
static uint32_t stack_peak(const uint32_t *lo, const uint32_t *hi)   /* bytes used at most */
{
    const uint32_t *p = lo;
    while (p < hi && *p == STACK_PAINT) p++;
    return (uint32_t)((uintptr_t)hi - (uintptr_t)p);
}
/* v[0..5]: CPU0's user stack used at most, its size, the system stack's, its size; CPU1's user and system stacks used
 * at most (3 KiB user, 1 KiB supervisor; CPU1 keeps IRQs disabled) */
static void stack_report(uint32_t *v)
{
    const uint32_t *u = (const uint32_t *)_ustack_lo, *s = (const uint32_t *)_sstack_lo;
    const uint32_t *c1 = (const uint32_t *)_cpu1_stacks_lo, *c2 = (const uint32_t *)_cpu1_ustack_top;
    v[0] = stack_peak(u, _ustack_top); v[1] = (uint32_t)((uintptr_t)_ustack_top - (uintptr_t)u);
    v[2] = stack_peak(s, (const uint32_t *)_sstack_top); v[3] = (uint32_t)((uintptr_t)_sstack_top - (uintptr_t)s);
    v[4] = stack_peak(c1, c2); v[5] = stack_peak(c2, (const uint32_t *)_cpu1_stacks_hi);
}


/* TIMER5 outranks ALNK0, so the scan keeps its tick's pace (fm1_time.h FM1_TICK_US) while a half buffer renders: before,
 * the ticks stopped for the whole render (0.7 ms idle, several ms loaded), the column lit when it
 * began stayed lit that long (a ~16 Hz flicker over all LEDs, beating with the scan) and the
 * encoders lost frames. Nested in ALNK0 it scans GPIO, counts ms and receives TRS MIDI;
 * USB MIDI polls wait for the first tick after the render,
 * while UART input keeps polling into its single-producer MIDI queue,
 * and the time spent nested is handed to the audio ISR so its load figures stay render-only.
 * The USB audio streams cannot wait for the render (a packet each way per 1 ms frame, a render takes up to
 * ~5 ms): ua_service also runs nested, by elapsed time (every 250 us at most: every other tick at 5 kHz, 2.5 kHz,
 * two or more services in each 1 ms USB frame; work spanning ticks does not stretch the next deadline). It touches only the audio endpoints (INDEX is set on every access) and the
 * USB side of the audio rings (audio.c copies with the IRQs off), and usb_poll never runs nested, so the
 * two never interleave. */
#define T5_POLL_DIV (FM1_TICK_HZ / 2000u)     /* ticks per USB / UART poll: 2 at 5 kHz (2.5 kHz), 5 at 10 kHz (2 kHz) */
void fm1_timer5_irq(void)
{
    static uint32_t sub, owed;
    uint32_t t0 = fm1_ticks(), usb_due = sub == 0u;
    fm1_timer5_ack();
    melodee_dbg.timer_irqs++;
#if MELODEE_CARD_RINGS
    if (!(melodee_dbg.timer_irqs & 7u)) rcd_kick();   /* (a card kit's rings filled from here too: rec_card.c rcd_pump) */
#endif
    AP_START(input_start);fm1_input_tick();
    if(melodee_dbg.in_audio){AP_END(AP_INPUT,input_start);}
#if BOARD_SMK37
    smo_tick();                                 /* TRS MIDI OUT: at most one byte, never waits */
#endif
    {   /* milliseconds from the 24 MHz TIMER4 (robust to a late tick) */
        static uint32_t last, acc;
        acc += t0 - last;
        last = t0;
        while (acc >= 1000u * FM1_TICKS_PER_US) {
            acc -= 1000u * FM1_TICKS_PER_US;
            fm1_ms++;
        }
    }
    if (usb_due)
        owed |= 1u;                             /* 2..2.5 kHz: all USB SIE traffic lives here */
#if MELODEE_UART
    if (sub == T5_POLL_DIV / 2u)
        owed |= 2u;                             /* the same rate, the other ticks: <= ~7 bytes per call at 31250 baud */
#endif
    if (++sub == T5_POLL_DIV)
        sub = 0;
#if MELODEE_USB_AUDIO
    {
        static uint32_t last_ua;
        uint32_t gap = t0 - last_ua;
        if (!last_ua || gap >= 250u * FM1_TICKS_PER_US) {
            if (last_ua && gap > ua.poll_max_ticks)
                ua.poll_max_ticks = gap;
            last_ua = t0;
            AP_START(usb_start);ua_service();
            if(melodee_dbg.in_audio){AP_END(AP_USB,usb_start);}                       /* at most 4 kHz, independent of coalesced ticks */
            gap = fm1_ticks() - t0;
            if (gap > ua.service_max_ticks)
                ua.service_max_ticks = gap;
        }
    }
#endif
    /* TRS RX only touches its DMA ring and publishes timestamped input. It
     * can safely nest in audio; deferring it made clock jitter depend on load. */
#if MELODEE_UART
    if (owed & 2u) {
        AP_START(midi_start);uart_midi_poll();
        if(melodee_dbg.in_audio){AP_END(AP_MIDI_RX,midi_start);}
        owed &= ~2u;
    }
#endif
#if MELODEE_BLE
    if (!melodee_dbg.in_audio) mel_ble_drain();
#endif
    if (melodee_dbg.in_audio) {
        melodee_dbg.nested++;
        uint32_t elapsed=fm1_ticks()-t0;t5_nested_ticks+=elapsed;
        if(elapsed>audio_timer5_max_ticks)audio_timer5_max_ticks=elapsed;
#if MELODEE_AUDIO_PROFILE
        audio_profile_add(AP_TIMER5,elapsed);
#endif
        return;
    }
    if (owed & 1u)
        usb_poll();
    owed = 0;
    /* The ISR footer can be preempted after the C audio-active flag clears.
     * Its conservative bound therefore needs ordinary TIMER5 service too. */
    uint32_t elapsed=fm1_ticks()-t0;
    if(elapsed>audio_timer5_max_ticks)audio_timer5_max_ticks=elapsed;
}
extern void isr_timer5(void);

static void timer5_start(void)                 /* OSC /4 = 6 MHz, PRD 6 MHz / FM1_TICK_HZ (hal/fm1_timer.h) */
{
    fm1_timer5_start(isr_timer5, 4);   /* above ALNK0 (3): the scan nests into the render (see fm1_timer5_irq) */
#if MELODEE_SD && SD_AHEAD_N
    sd_ahead_attach();                 /* (the card's read ahead: its vector, the source masked until a run) */
#endif
}

/* The voices CPU1 + CPU0 carry at the clock running: the SPL's 360 MHz, or a 320 that a soft reset kept from a
 * 1.3.x / 1.4 rc session until power-off (hal/fm1_clock.h: Melodee never writes the PLL) */
static void clock_boot(void)
{
    uint32_t m = fm1_clock_mult();
    vbudget_cpu1 = VBUDGET * (m ? fm1_clock_mhz_of(m) : 360u) / 360u;
}

static void hexs(char *b, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28u - 4u * i)) & 15u];
    b[8] = 0;
}

#if BOARD_SMK37
#include "smk_controls.h"                   /* TRS MIDI OUT's setting, the faders (shared with the fm1-base build) */
#endif

#if BOARD_SMK37
/* the wheels (stock: mux C address 4 = pitch, 5 = mod), self-calibrating: the pitch wheel's rest is its centre
 * (taken at power-on, followed slowly while it rests), each wheel's range grows to what it has reached (the
 * travel is short: raw ~445..640 pitch, ~474..629 mod on a unit). Pitch: a 14-bit bend with a dead band around
 * the centre; mod: 0..127, up (lower raw) = more. Both go to the selected synth track (voice.c), as a MIDI
 * controller's would, and only when they change, so MIDI IN's bend and CC1 keep working; selecting another
 * track takes them off the old one */

static void smk_wheels(void)
{
    enum { DEAD = 12, SPAN0 = 80, MOD_LO = 485, MOD_HI = 615 };
    static int32_t pc, plo, phi, mlo, mhi, rest, sent_b, sent_m = -1;
    static uint8_t tsel = 0xFF;
    int32_t p = fm1_in.wheel[0], m = fm1_in.wheel[1], d, b, mw;
    track_t *t;
    if (fm1_in.frames < 300u)                     /* (the readings settle) */
        return;
    if (!pc) {
        pc = p;
        plo = p - SPAN0;
        phi = p + SPAN0;
        mlo = m < MOD_LO ? m : MOD_LO;
        mhi = m > MOD_HI ? m : MOD_HI;
    }
    if (p < plo)
        plo = p;
    if (p > phi)
        phi = p;
    if (m < mlo)
        mlo = m;
    if (m > mhi)
        mhi = m;
    d = p - pc;
    if (d > -DEAD && d < DEAD) {
        b = 0;
        if (++rest > 200) {                        /* resting: the centre follows a slow drift */
            pc += d > 0 ? 1 : d < 0 ? -1 : 0;
            rest = 0;
        }
    } else {
        rest = 0;
        b = d > 0 ? (d - DEAD) * 8191 / (phi - pc - DEAD > 1 ? phi - pc - DEAD : 1)
                  : (d + DEAD) * 8192 / (pc - plo - DEAD > 1 ? pc - plo - DEAD : 1);
        b = clamp(b, -8192, 8191);
    }
    mw = mhi - m <= DEAD ? 0 : (mhi - m - DEAD) * 127 / (mhi - mlo - DEAD > 1 ? mhi - mlo - DEAD : 1);
    mw = clamp(mw, 0, 127);
    smk_bend = b;
    if (tsel != song.sel) {                        /* another track: the old one back at rest */
        if (tsel < NTRK && (sent_b || sent_m > 0)) {
            t = &trk[tsel];
            t->bend_raw = 0;
            midi_bend_target[tsel] = 0;
            t->mw = 0;
        }
        tsel = (uint8_t)song.sel;
        sent_b = 0;
        sent_m = -1;
    }
    t = TSEL;
    smk_wheel_trk = (uint8_t)song.sel;
    smk_modw = pads_flag(t, MOD3_PD_NOBEND) ? 0u : (uint8_t)mw;
    if (pads_flag(t, MOD3_PD_NOBEND))           /* a kit ignores bend and the wheel (as MIDI's drums) */
        return;
    if (b != sent_b) {
        sent_b = b;
        t->bend_raw = (int16_t)b;                  /* PROPHET (its BEND) and FM6 (its DX7 range) read this */
        if (!eng_of(t->eng_req)->bend_range)       /* (else the engine's own range: voice.c trk_bend_own) */
            midi_bend_target[song.sel % NTRK] = b * (SMK_BEND_ST * 256) / (b < 0 ? 8192 : 8191);
    }
    if (mw != sent_m) {
        sent_m = mw;
        t->mw = (uint8_t)mw;
    }
}
#endif

#if MELODEE_DUAL_CORE && MELODEE_CORE1_FALLBACK
/* CPU1 retired (audio_worker.h): barred until power-off, unless it faulted in a synth module's own code (that
 * module's bug: CPU1 comes back at the next start) */
static void fm1_core1_retired(void)
{
#if MELODEE_MODULES
    if (fm1_core1_fault.count && mod_spare_core1(fm1_core1_fault.pc, 0))
        return;
#endif
    fm1_core1_bar_set();
}
#endif

static void fm1_fault(const fm1_crash_t *c)
{
    char b[12];
    uint32_t t0;
#if MELODEE_DUAL_CORE && MELODEE_CORE1_FALLBACK
#if MELODEE_MODULES
    if (audio_worker_online && !mod_spare_core1(c->pc, 1))   /* (a module's own fault: once a power-on, not CPU1's) */
#else
    if (audio_worker_online)
#endif
        fm1_core1_bar_set();                          /* one core on every boot until power-off */
#endif
    fm1_audio_stop();
    mod_run.crashed = 1;                              /* (the next boot leaves out the module whose code ran) */
    mod_run.pc = c->pc;
#if MELODEE_MODULES
    mod_fault_own(c->pc);                             /* (a fault in a module's own code: that one, whatever the markers) */
#endif
    scr_wake_now();
    lcd_fill(0, 0, 240, 240, UI_CRASH_BG);            /* fixed, outside the palettes */
    draw_text_line(0, 10, 240, TY_TX, "Melodee crash", UI_CRASH_INK, UI_CRASH_BG, 1);   /* (large type) */
    hexs(b, c->vec);
    draw_text_line(10, 48, 220, TY_TX, b, UI_CRASH_INK, UI_CRASH_BG, 0);
    hexs(b, c->pc);
    draw_text_line(10, 76, 220, TY_TX, b, UI_CRASH_INK, UI_CRASH_BG, 0);
    hexs(b, c->emu);
    draw_text_line(10, 112, 220, TY_TX, b, UI_CRASH_INK, UI_CRASH_BG, 0);
    hexs(b, c->dbg);
    draw_text_line(10, 140, 220, TY_TX, b, UI_CRASH_INK, UI_CRASH_BG, 0);
    hexs(b, c->rets);
    draw_text_line(10, 168, 220, TY_TX, b, UI_CRASH_INK, UI_CRASH_BG, 0);
    t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < 4000u * 1000u * FM1_TICKS_PER_US)
        ;
    fm1_reboot();
}

/* power-on: the parts with their default sounds (TRK_DEF); the sequencers empty */
static void melodee_init(void)
{
    msx_reset();                                     /* the synths' SysEx: the router, the host table's calls */
    uint32_t i;
    trk_voices_bind();
    midi_insert_init();
    punch_reset();
    chain_defaults(&chain_config);
    pattern_init();
    for (i = 0; i < G_COUNT; i++)
        song.g[i] = GP[i].def;
    undo_depth++;                             /* (no undo copy of the power-on loads) */
    sch_info_sync();                          /* (the synths' patches: schema.c) */
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        track_defaults(t);
        set_engine_of(t, trk_def_engine(i));
        apply_preset_to(t, trk_def_preset(i));    /* with its sends */
        t->engine = t->eng_req;
        track_defaults_steps(t);              /* (a sound load never touches them) */
        pat_sig[i] = steps_sig(t);            /* (empty: not the user's) */
        pat_last[i] = 0;
    }
    undo_depth--;
    song.sel = 0;
    song.master_q12 = 2048;
    ui.home = 1;
    ui.force = 1;
}

#if MELODEE_BLE
static int mel_ble_flash_read(void *ctx, uint32_t off, uint8_t *dst, uint32_t n)
{
    (void)ctx;
    /* Read only. Never erase or write a stock VM candidate. */
    if (off > 0x100000u || n > 0x100000u - off) return -1;
    return st_read(off, dst, n);
}
static void mel_ble_radio_start(const struct ble_rf_trims *t)
{
    uint32_t ie = fm1_icfg(); fm1_irq_off();
    audio_silence();
    /* No render can start while IRQs are off; CPU1 is in its resident idle loop. */
    ble_hw_wl82_start(t);
    fm1_icfg_set(ie);
}
#endif
static void fm1_main(void)
{
    int32_t knob = 512 * 16;
    fm1__pc_out(6,0);                         /* codec held quiet before flash and splash */
    settings_init();                           /* a readable default palette before loading flash */
    lcd_init();                                /* maintenance must be visible before any boot writes */
    lcd_fill(0, 0, 240, 240, T_BG);
    draw_text_box(0, 70, 240, TY_HR, "MELODEE", T_THEME, 1);   /* (large type) */
    draw_text_box(0, 140, 240, TY_TX, "Starting up", T_MID, 1);
    draw_text_box(0, 176, 240, TY_LB, MELODEE_VERSION, T_MID, 1);   /* (#86: the version at power-on) */
    lcd_sync();
    dsp_tables_init();                        /* the RAM lookup tables (FM6), before anything renders */
    persist_boot();
#if MELODEE_BLE
    mel_ble_boot();
#endif
#if MELODEE_OTA
    if (flash_ok && boot_work.state != 2u)
        ota_boot_cleanup();                             /* staging area left by an update */
#endif
    settings_init();
    clock_boot();                             /* the voice budget at the clock found (never changed) */
    if (boot_work.state != 2u) {
        lcd_fill(0, 0, 240, 240, T_BG);
        draw_text_box(0, 70, 240, TY_HR, "MELODEE", T_THEME, 1);
        draw_text_box(0, 140, 240, TY_TX, "Multi-engine synth", T_MID, 1);
        draw_text_box(0, 176, 240, TY_LB, MELODEE_VERSION, T_MID, 1);
    }
    if (melodee_dbg.magic != DBG_MAGIC) {
        memset(&melodee_dbg, 0, sizeof melodee_dbg);
        melodee_dbg.magic = DBG_MAGIC;
    }
    melodee_dbg.boots++;
    melodee_dbg.max_us = 0;
    melodee_dbg.in_audio = 0;                       /* .noinit: a reset inside the audio ISR left it set, and
                                                       TIMER5 would treat every tick as nested (no USB poll) */
    melodee_dbg.prev_stage = melodee_dbg.stage;     /* a WDT reset leaves the last breadcrumb here */
    melodee_dbg.prev_page = melodee_dbg.page;
    melodee_dbg.prev_home = melodee_dbg.home;
    melodee_dbg.prev_frames = melodee_dbg.ui_frames;
    melodee_dbg.prev_rst = fm1_boot.p3_rst;
    fm1_input_init();
    fm1_adc_init();
#if BOARD_SMK37 && MELODEE_FLASH
    if (flash_ok || st_foreign)                     /* the factory key / pad velocity curves (USRTRIM, read only) */
        smk_trim_load(fm1_xip_ptr(SMK_TRIM_FLASH));
#endif
    panel_init();
    melodee_init();
#if MELODEE_DUAL_CORE
    /* Default recovery chooses one core after failed supply setup, an early
     * crash, or a retained CPU1 bar. No-fallback diagnostics bypass the last
     * two choices and halt on failed supply setup instead. */
    if (fm1_core1_boot_allowed(fm1_power_ready, bootguard.failed))
        fm1_multicore_start();              /* bounded handshake; selected policy handles failure */
    /* CPU1 starts through mask-ROM before it reaches our RAM worker. Restrict
     * instruction fetch only after that bootstrap has returned, or stopped
     * the core on timeout. The captured first-device fault was DBG bit 10
     * (c1_pc_limit_err_r) while CPU0 waited for the ready handshake. */
    fm1_guard_enable(FM1_GUARD_PC);
#endif
    audio_init();
    usb_start();
#if MELODEE_UART
    uart_midi_init();
#endif
#if BOARD_SMK37
    smk_uart1_tx_init();                      /* TRS MIDI OUT (before TIMER5 sends) */
#endif
    timer5_start();
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_delay_ms(30);
    if ((fm1_in.buttons & FM1_OCT_BOTH) == FM1_OCT_BOTH) {
        panel_setup();                        /* OCT- + OCT+ held at power-on */
        settings_save();
    }
    glo_restore();                            /* CLK TUNE MIDI ROUT as last used, */
    project_boot();                           /* then the BOOT project or the template (theirs win, not CLK) */
    fm1_delay_ms(400);
    fm1_audio_unmute();                       /* the codec settled on silent I2S since audio_init: no cold-boot click */
    if (boot_work.state != 2u)
        lcd_fill(0, 0, 240, 240, T_BG);
#if MELODEE_MODULES
    if (mod_blamed && !boot_work.state) {     /* the last run crashed in a synth module's code: it is left out */
        boot_work.state = 5u;
        ui.force = 1;
    }
#endif
#ifdef RES_BASE
    if (flash_ok && (!res_ok || !SHIPPED_OK()) && !boot_work.state) {   /* the resource region or a shipped synth
                                                      * module missing: ask for an install (ui_boot.c) */
        boot_work.state = 4u;
        ui.force = 1;
    }
#endif

#if MELODEE_SD                                  /* a card kit's rings served between the loop's steps too */
#define CARD_SVC() do { if (card.state == CARD_READY) lcd_svc(); } while (0)
#else
#define CARD_SVC() ((void)0)
#endif
    for (;;) {
        uint32_t m = fm1_ms;
        wire_release();                                 /* last turn's jobs are done with the scratch */
        fm1_wdt_feed();
        melodee_dbg.stage = 20;
        pattern_poll();
        melodee_dbg.stage = 21;
#if MELODEE_SD
        card_poll(fm1_ms);                              /* the m-card's card: looked for, mounted, asked after; before
                                                         * mod_service (a card's synths bound first) */
#endif
        CARD_SVC();
        melodee_dbg.stage = 22;
#ifdef MODULE_STORE
        mod_service(fm1_ms);                            /* synth modules: the used ones in SRAM, the idle ones out */
#endif
#if MELODEE_USB_HOST
        uh_task(fm1_ms);                                /* before usb_retry: a host port is not retried as a device */
        if (uh.msg) {
            /* Each UH_MSG_* as the toast the user sees, then (if there is something to do) a hint shown as the second
             * message. ON / OFF have no text: they are the header's HOST tag (docs/design/README.md, HOST). */
            static const char *const UH_TEXT[][2] = {
                [UH_MSG_MIDI] = {"USB MIDI CONNECTED", ""},
                [UH_MSG_LOST] = {"USB MIDI DISCONNECTED", ""},
                [UH_MSG_NOMIDI] = {"NOT A USB-MIDI DEVICE", ""},
                [UH_MSG_LOW] = {"LOW-SPEED USB DEVICE", "NOT SUPPORTED"},
                [UH_MSG_NOLINE] = {"NOTHING ON THE USB PORT", "USE A POWERED HUB"},
                [UH_MSG_NOANSWER] = {"USB DEVICE NOT ANSWERING", "UNPLUG IT, PLUG IT BACK"},
                [UH_MSG_HUB_EMPTY] = {"HUB FOUND", "PLUG IN A MIDI DEVICE"},
                [UH_MSG_HUB_NOMIDI] = {"NO MIDI DEVICE ON THE HUB", ""},
            };
            if (uh.msg < sizeof UH_TEXT / sizeof UH_TEXT[0] && UH_TEXT[uh.msg][0]) {
                ui_message(UH_TEXT[uh.msg][0]);
                str_cpy(ui.msg2, UH_TEXT[uh.msg][1], sizeof ui.msg2);
            }
            uh.msg = 0;
        }
#endif
        CARD_SVC();
        melodee_dbg.stage = 23;
        usb_retry(fm1_ms);
#if MELODEE_USB_AUDIO
        int usb_change=ua_off_apply(fm1_ms);
        if (usb_change==1) {                           /* USB direction or capture mode changed: the host re-reads */
            settings_save();                            /* while off the bus: no USB deadline missed */
            ui_say("USB ", "RECONNECTING");
        }else if(usb_change==2)ui_message("USB MEMORY FULL");
#endif
        if (fm1_ms > 30000u && bootguard.pending) {     /* a crash or hang in the first 30 s counts */
            bootguard.pending = 0;
            bootguard.failed = 0;
        }
        {
            int32_t b = fm1_adc_read(FM1_ADC_BATT);     /* battery: slow IIR */
            if (b > 0)
                song.batt_raw = song.batt_raw ? song.batt_raw + (b - song.batt_raw) / 32 : b;
        }
        {
            int32_t a = fm1_adc_read(FM1_ADC_MASTER);
            if (a >= 0) {
                uint32_t k10;
                knob += (a * 16 - knob) / 8;
                k10 = (uint32_t)(knob / 16);
                midi_master_physical((k10 * k10) >> 8);       /* physical pot, then MIDI master attenuation */
            }
        }
        {   /* OCT- + OCT+ held 5 s: enter UBOOT with RAM intact (debug / update); a countdown
             * shows from 2 s over the whole screen (the menu and the dialogs too: ui_draw), letting
             * go cancels it */
            static uint32_t t0;
            uint32_t both = (1u << panel.btn[B_OCTDN]) | (1u << panel.btn[B_OCTUP]);
            if ((fm1_in.buttons & both) != both) {
                if (ui.uboot) {
                    ui.uboot = 0;
                    ui.force = 1;                       /* what the countdown covered */
                    ui_message("UPDATE CANCELLED");
                }
                t0 = fm1_ms;
            } else if (fm1_ms - t0 > 2000u && fm1_ms - t0 <= 5000u) {
                uint32_t left = (5000u - (fm1_ms - t0) + 999u) / 1000u;
                if (left != ui.uboot) {
                    ui.uboot = (uint8_t)left;
                    ui.force = 1;
                }
            } else if (fm1_ms - t0 > 5000u) {
                fm1_audio_stop();
                scr_wake_now();
                lcd_fill(0, 0, 240, 240, T_BG);
                draw_text_box(0, 100, 240, TY_VL, "UBOOT", T_THEME, 1);
                usb_detach();
                fm1_delay_ms(30);
                reset_intended();
                fm1_enter_uboot();
            }
        }
        CARD_SVC();
        melodee_dbg.stage = 24;
        msx_service();                                  /* the synths' SysEx: a frame to its module */
#if MELODEE_OTA
        ed_service();                                   /* web editor SysEx */
        ota_service();                                  /* M-UPGRADE handshake */
        if (usb.ota_req) {                              /* M-UPGRADE upgrade command */
            usb.ota_req = 0;
            panic_req = (1u << NTRK) - 1u;               /* every track (bit per track) */
            if (flash_ok)
                ota_session();                          /* returns only if nothing was committed */
            lcd_fill(0, 0, 240, 240, T_BG);
            ui.force = 1;
        }
#endif
        if (usb.uboot_req) {                            /* SysEx F0 22 24 35 7D F7 from the host */
            fm1_audio_stop();
            lcd_fill(0, 0, 240, 240, T_BG);
            draw_text_box(0, 100, 240, TY_VL, "UBOOT (USB)", T_THEME, 1);
            fm1_delay_ms(20);
            usb_detach();
            fm1_delay_ms(30);
            reset_intended();
            fm1_enter_uboot();
        }
        CARD_SVC();
        melodee_dbg.stage = 25;
#if MELODEE_CDC
        cdc_task();
#endif
        melodee_dbg.ui_frames++;
        melodee_dbg.page = ui.page;
        melodee_dbg.home = ui.home;
        melodee_dbg.stage = 1;
        ui_input();
        glo_poll();                                     /* a kept GLO value changed: the settings, later */
#if MELODEE_BLE
        ble_boot_poll();
        mel_ble_poll();
        if (mb_revision != mb_committed) persist_pending = 1;
#endif
        settings_poll();                              /* queued settings save: only while stopped */
        CARD_SVC();
        melodee_dbg.stage = 2;
#if BOARD_SMK37
        smk_pads_sync();                                /* the pads' map and mode (ui_input.c) */
        smo_sync();
#endif
        ui_leds();
#if BOARD_SMK37
        smk_faders();
        smk_wheels();
        padled_flush();                                 /* the pads' colours, between LCD transfers */
#endif
#if MELODEE_SD
        lcd_svc_on = (uint8_t)rck_live();               /* (a card kit's rings served between the screen's bands;
                                                         * none bound: the screen goes out as before) */
#endif
        CARD_SVC();
        ui_draw();
#if MELODEE_SD
        lcd_svc_on = 0;
#endif
        melodee_dbg.stage = 9;
        while (fm1_ms - m < 15u) {                               /* ~60 UI frames/s at most */
#if MELODEE_SD
            if (card.state == CARD_READY) lcd_svc();    /* (a claim made while the loop waits) */
#endif
            ui_input();
#if BOARD_SMK37
            smk_wheels();                       /* (bends follow the wheel, not the screen) */
            smk_pads_sync();                                /* the pads' map and mode (ui_input.c) */
#endif
#if MELODEE_OTA
            ed_service();                       /* editor replies without waiting for the next frame */
#endif
        }
    }
}

/* the SRAM load images, one boot-compressed stream at _rt_load (tools/boot_audio.py: MAGIC, packed bytes, raw bytes, 0,
 * the stream: .dsp_tables, .data, .ram_text, .dsp_text, .audio_text). It unpacks up to _audio_end, so .audio_text lands
 * in place and the rest in the tail of .pool (zeroed after this; app.ld checks the room), copied out from there. The
 * decoder's tables borrow the audio working arena, unused until resources_init. Anything not exact: update mode */
static __attribute__((noinline)) void boot_images(void)
{
    const uint32_t *rec = _rt_load;
    uint32_t audio = (uint32_t)((uintptr_t)_audio_end - (uintptr_t)_audio_start);
    uint32_t bytes = audio + (uint32_t)((uintptr_t)_dt_end - (uintptr_t)_dt_start) +
                     (uint32_t)((uintptr_t)_data_end - (uintptr_t)_data_start) +
                     (uint32_t)((uintptr_t)_rt_end - (uintptr_t)_rt_start) +
                     (uint32_t)((uintptr_t)_dsp_end - (uintptr_t)_dsp_start), packed;
    uint32_t *unpack = _audio_end - bytes / 4u;
    const uint32_t *at = unpack;
    if ((uintptr_t)(rec + 4) > (uintptr_t)_app_xip_end || rec[0] != BOOT_LZMA_MAGIC || rec[2] != bytes || rec[3] != 0)
        fm1_enter_uboot();
    packed = rec[1];
    if (packed > (uintptr_t)_app_xip_end - (uintptr_t)(rec + 4) ||
        !boot_lzma((uint8_t *)unpack, bytes, (const uint8_t *)(rec + 4), packed, (uint16_t *)_resource_start))
        fm1_enter_uboot();
    at = boot_take(_dt_start, _dt_end, at);
    boot_undelta(_dt_start, _dt_end);
    at = boot_take(_data_start, _data_end, at);
    at = boot_take(_rt_start, _rt_end, at);
    (void)boot_take(_dsp_start, _dsp_end, at);
    boot_uncall((uint8_t *)_audio_start, audio);
}
_Static_assert(BOOT_LZMA_PROBS * 2u <= 49152u, "boot decoder tables fit the audio working arena's minimum");

void fm1_cstart(void)
{
    uint32_t *s, *d, p3, src, wdt;
    fm1_time_init();
    fm1_reset_reason();
    p3 = fm1_boot.p3_rst;
    src = fm1_boot.rst_src;
    wdt = fm1_boot.wdt_con;
    fm1_wdt_arm(0x0D);
    fm1_core1_stop();                      /* hold CPU1 before clearing/copying application RAM */
    if (bootguard.magic != BOOTGUARD_MAGIC) {
        bootguard.magic = BOOTGUARD_MAGIC;
        bootguard.failed = 0;
        bootguard.pending = 0;
    }
    if (bootguard.pending && (p3 & 0x44u))           /* (only a watchdog or soft reset is a crash: power-on, a long
                                                      * press of the power key, VDDIO low are the user switching it off) */
        bootguard.failed++;
    bootguard.pending = 1;
    if (bootguard.failed >= 2u) {
        bootguard.failed = 0;
        bootguard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    {   /* (IRQs off, CPU1 held: the system stack and CPU1's are unused; this frame's own is kept) */
        uint32_t here;
        stack_paint((uint32_t *)_ustack_lo, (uint32_t *)((uintptr_t)&here & ~3u) - 64);
        stack_paint((uint32_t *)_sstack_lo, (uint32_t *)_sstack_top);
        stack_paint((uint32_t *)_cpu1_stacks_lo, (uint32_t *)_cpu1_stacks_hi);
    }
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    if (_rt_load[0] == BOOT_LZMA_MAGIC) {
        boot_images();
    } else {                                    /* MELODEE_COMPRESS_AUDIO=0: the raw-copy reference profile */
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;                                /* flash driver code that must run from RAM */
    for (s = _dsp_load, d = _dsp_start; d < _dsp_end; s++, d++)
        *d = *s;                                /* DSP code: audio is stopped while NOR is busy */
    for (s = _dt_load, d = _dt_start; d < _dt_end; s++, d++)
        *d = *s;                                /* the oscillator correction tables */
    for (s = _audio_load, d = _audio_start; d < _audio_end; s++, d++)
        *d = *s;
    }
    for (d = _pool_start; d < _pool_end; d++)   /* (after the images: they unpack through its tail) */
        *d = 0;
    fm1_code_sync();
    fm1_mailbox_clear();
    fm1_power_ready = (uint8_t)fm1_power_init(); /* stock V15 supplies before cache, peripherals or CPU1 */
#if !MELODEE_CORE1_FALLBACK
    if (!fm1_power_ready) fm1_core1_failure(); /* failed setup must not become a one-core session */
#endif
#if MELODEE_CACHE_RAM
    {   /* XIP-to-SRAM exceeds the direct-call range on pi32v2. */
        void (*volatile init)(uint32_t) = fm1_cache_init;
        init(bootguard.failed);             /* copied RAM code; IRQs off, CPU1 held */
    }
#endif
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS
#if !MELODEE_DUAL_CORE
                     | FM1_GUARD_PC
#endif
                     );
    fm1_boot.p3_rst = (uint8_t)p3;
    fm1_boot.rst_src = src;
    fm1_boot.wdt_con = (uint8_t)wdt;
    fm1_main();
    for (;;)
        ;
}
