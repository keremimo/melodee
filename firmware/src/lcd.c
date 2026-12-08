/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* ST7789-class 240x240 panel on SPI1:
 * PC9 CLK, PC10 DO, PC7 CS, PC8 D/C, backlight PA2 active low. Polled DMA
 * transfers; every source buffer must be in RAM.
 * A pixel transfer is left running (lcd_busy): the next LCD access, or a write
 * to its source buffer (lcd_sync), waits for it, so the main loop works
 * while the last strip of a frame goes out. */
/* pins and SPI1: hal/fm1_lcd_hw.h */
#ifndef LCD_BAUD
#define LCD_BAUD 4u                /* lsb/(BAUD+1): 4 = 12 MHz */
#endif

static uint8_t lcd_small[64];
static uint8_t lcd_busy;           /* a lcd_data DMA may still run; CS is low */

static void lcd_spin(uint32_t n)
{
    for (volatile uint32_t i = 0; i < n; i++)
        ;
}

/* The m-card (MELODEE_SD): the card shares SPI1. Every card session ends before it returns, and the USB drive's
 * streams are ended by its own loop before the UI draws (card.c), so no transfer here meets an open one: nothing of
 * the card's in this path (the crash screen's, kept in SRAM) */
#if MELODEE_SD
static void sd_wake(uint32_t lcd_baud);
static void sd_bus_lend(void);
#define LCD_SD_PARK() fm1_sd_park() /* D/C high between transfers: the selected card's DO idles high (fm1_sd_hw.h) */
#define LCD_SD_LEND() sd_bus_lend() /* a card stream left open (a ring's, sd.c sd_app_*): its side ended, its blocks read
                                     * ahead kept, opened again after them at its next take */
/* A card kit's pads stream from the card while the screen draws (rec_card.c): a transfer longer than LCD_BAND bytes
 * goes out in bands of whole rows, each its own window, and between two bands (the bus the card's for a moment) the
 * card's rings are served (lcd_svc), so a hit's ring waits a band (~2.7 ms at 12 MHz), never a whole frame. Only while
 * the main loop draws with a card kit bound (lcd_svc_on: ui_draw, rck_live), never inside a card session or from the
 * crash screen; with none the screen goes out as it always did. lcd_svc waits for the
 * bus (lcd_sync) only when a ring wants the card: otherwise a blit still leaves its transfer running */
#define LCD_BAND 4096u
static uint8_t lcd_svc_on;
static void lcd_svc(void);
static void lcd_due(void);
#define LCD_DUE() do { if (lcd_svc_on) lcd_due(); } while (0)   /* (gfx.c: the rings served inside a canvas's drawing,
                                    * once a few ms have gone by without a blit) */
#else
#define LCD_DUE() ((void)0)
#define LCD_SD_PARK() ((void)0)
#define LCD_SD_LEND() ((void)0)
#endif
static void lcd_sync(void)          /* finish the running transfer (before touching its buffer) */
{
    if (!lcd_busy)
        return;
    fm1_lcd_wait();
    fm1_lcd_deselect();
    lcd_busy = 0;
}

static void lcd_cmd(uint8_t c)
{
    lcd_sync();
    LCD_SD_LEND();
    fm1_lcd_send_cmd(c);
    fm1_lcd_wait();
    fm1_lcd_deselect();
    LCD_SD_PARK();
}

static void lcd_data(const void *p, uint32_t n)
{
    if (!n)
        return;                    /* SPI_CNT = 0 never completes */
    lcd_sync();
    LCD_SD_LEND();
    fm1_lcd_send_data(p, n);
    lcd_busy = 1;                  /* completed by lcd_sync */
}

static void lcd_window(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    LCD_DUE();                     /* (a run of small fills and blits, none a band long: the card's rings served
                                    * between them too; 17-37 ms went by without, 2026-12-08) */
    lcd_sync();
    lcd_small[0] = (uint8_t)(x0 >> 8);
    lcd_small[1] = (uint8_t)x0;
    lcd_small[2] = (uint8_t)(x1 >> 8);
    lcd_small[3] = (uint8_t)x1;
    lcd_cmd(0x2A);
    lcd_data(lcd_small, 4);
    lcd_small[4] = (uint8_t)(y0 >> 8);       /* own bytes: the x transfer may still read [0..3] */
    lcd_small[5] = (uint8_t)y0;
    lcd_small[6] = (uint8_t)(y1 >> 8);
    lcd_small[7] = (uint8_t)y1;
    lcd_cmd(0x2B);
    lcd_data(lcd_small + 4, 4);
    lcd_cmd(0x2C);
}

static uint16_t lcd_fillbuf[240];

static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, n, k, sw = (uint16_t)((c >> 8) | (c << 8));
    if (!w || !h || x >= 240u || y >= 240u)
        return;
    if (x + w > 240u)
        w = 240u - x;
    if (y + h > 240u)
        h = 240u - y;
    lcd_sync();
    k = 240u / w * w;                       /* whole rows per transfer (narrow fills: one DMA) */
    for (i = 0; i < k; i++)
        lcd_fillbuf[i] = (uint16_t)sw;
#if MELODEE_SD
    if (lcd_svc_on && w * h * 2u > LCD_BAND) {   /* (bands of whole rows: lcd_blit) */
        uint32_t r = LCD_BAND / 2u / w, y1 = y + h;
        for (; y < y1; y += r) {
            if (r > y1 - y) r = y1 - y;
            lcd_window(x, y, x + w - 1u, y + r - 1u);
            for (n = w * r; n; n -= k) {
                if (k > n) k = n;
                lcd_data(lcd_fillbuf, k * 2u);
            }
            if (y + r < y1) lcd_svc();
        }
        return;
    }
#endif
    lcd_window(x, y, x + w - 1u, y + h - 1u);
    for (n = w * h; n; n -= k) {
        if (k > n)
            k = n;
        lcd_data(lcd_fillbuf, k * 2u);
    }
}

static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px)
{
    if (!w || !h)
        return;
#if MELODEE_SD
    if (lcd_svc_on) lcd_svc();               /* (nothing waiting: no wait for the bus either) */
    if (lcd_svc_on && w * h * 2u > LCD_BAND) {   /* bands of whole rows, the rings served between them */
        uint32_t r = LCD_BAND / 2u / w;
        if (!r) r = 1;
        for (uint32_t i = 0; i < h; i += r) {
            if (r > h - i) r = h - i;
            lcd_window(x, y + i, x + w - 1u, y + i + r - 1u);
            lcd_data(px + i * w, w * r * 2u);
            if (i + r < h) lcd_svc();
        }
        return;
    }
#endif
    lcd_window(x, y, x + w - 1u, y + h - 1u);
    lcd_data(px, w * h * 2u);
}

/* ST7789V init: reset, then 16-bit colour, scan direction and IPS inversion;
 * voltage and gamma stay at the defaults. Format: cmd, n, n data bytes;
 * cmd 0x00 = wait (data byte: ~ms).
 * The SMK-37's panel (also an ST7789V 240x240 IPS, the window at RAM 0,0 with MADCTL 0x00) takes the same
 * sequence: after SWRESET the datasheet's reset values stand for PORCTRL (B2h 0C 0C 00 33 33), GCTRL (B7h 35),
 * VCOMS (BBh 20), LCMCTRL (C0h 2C), VDVVRHEN (C2h 01 FF), VRHS (C3h 0B), VDVS (C4h 20), FRCTRL2 (C6h 0F, 60 Hz),
 * PWCTRL1 (D0h A4 A1) and the gamma curves (E0h / E1h); CASET / RASET are lcd_window's, DISPON lcd_init's. */
static const uint8_t LCD_SEQ[] = {
    0x01, 0,                     /* SWRESET */
    0x00, 1, 150,
    0x11, 0,                     /* SLPOUT */
    0x00, 1, 120,
    0x3A, 1, 0x55,               /* COLMOD: RGB565 */
    0x36, 1, 0x00,               /* MADCTL: top-left origin, RGB order */
    0x21, 0,                     /* INVON: IPS panel */
    0x13, 0,                     /* NORON */
};

static void lcd_init(void)
{
    uint32_t r, x;
    fm1_lcd_hw_init();
#if MELODEE_SD
    sd_wake(fm1_lcd_cur_baud);                       /* a card still in SD mode from power-on reads the panel's data
                                                      * line as commands: CMD0 puts it in SPI mode first (sd.c) */
#endif
    lcd_spin(2000000u);
    for (r = 0; r < sizeof LCD_SEQ; r += 2u + LCD_SEQ[r + 1u]) {
        if (LCD_SEQ[r] == 0x00u) {                       /* pseudo command: wait */
            lcd_spin(LCD_SEQ[r + 2u] * 25000u);          /* ~1 ms per unit (lcd_spin(3000000) ~ 120 ms) */
            continue;
        }
        lcd_cmd(LCD_SEQ[r]);
        for (x = 0; x < LCD_SEQ[r + 1u]; x++)
            lcd_small[x] = LCD_SEQ[r + 2u + x];
        if (LCD_SEQ[r + 1u])
            lcd_data(lcd_small, LCD_SEQ[r + 1u]);
    }
    fm1_lcd_baud(LCD_BAUD);
    lcd_fill(0, 0, 240, 240, 0);
    lcd_cmd(0x29);
}

/* MENU > SCREEN OFF (ui.c scr_frame): the panel dark while the sound goes on. s 0: DISPOFF, SLPIN; 1: SLPOUT (the
 * panel wants 120 ms after it, and 120 ms after SLPIN before it: ui.c waits, a frame at a time, never here); 2: DISPON
 * (after the frame that redrew it all). The panel keeps its RAM asleep, but the UI redraws everything before it shows
 * (ui.force). The backlight stays on: PA2 is also the key matrix 595's /OE, so with it
 * high no button, key or knob reads and nothing could wake the screen (#157 follow-up, found on 1.1.5) */
static void lcd_power(uint32_t s)
{
    if (s == 1u)
        lcd_cmd(0x11);                             /* SLPOUT */
    else if (s == 2u)
        lcd_cmd(0x29);                             /* DISPON */
    else {
        lcd_cmd(0x28);                             /* DISPOFF */
        lcd_cmd(0x10);                             /* SLPIN */
    }
}
/* the crash screen, UPDATE, UBOOT: the panel on at once if SCREEN OFF had it asleep (blocking, ~240 ms; the IRQs
 * left as they are: the crash handler calls it) */
static void lcd_wake_now(void)
{
    lcd_spin(3000000u);                            /* (120 ms after a SLPIN) */
    lcd_cmd(0x11);
    lcd_spin(3000000u);
    lcd_cmd(0x29);
}

#if BOARD_SMK37
/* The 16 RGB pads (SMK-37): WS2812-class LEDs on SPI1 group B (PC10), one SPI byte per
 * LED bit (0xF0 = 1, 0xC0 = 0, MSB first, GRB), 250 zero bytes of reset first (~300 us; the
 * stock firmware's 36 bytes = 43 us are too short for newer WS2812 parts: a glitch on PC10 at the
 * pin switch then counts as a first bit and shifts the chain by one, so a lit pad turns its chain
 * neighbour green). The frame goes out between LCD transfers (LCD CS high), blocking for ~0.8 ms;
 * padled_flush() only sends when a colour changed. */
#define PADLED_N 16u
#define PADLED_LATCH 250u
static uint8_t padled_buf[PADLED_LATCH + PADLED_N * 24u] __attribute__((section(".pool"), aligned(4)));   /* (zeroed at boot: the latch; RAM is full) */
static uint32_t padled_rgb[PADLED_N];
static uint8_t padled_dirty = 1;
static uint32_t padled_hold_until;              /* (console padtest: the UI leaves the pads alone until then) */
/* hardware pad (0..7 top row, 8..15 bottom row, left to right; smk_input.h SMK_PAD_OF_WHITE) -> position in
 * the chain (stock table) */
static const uint8_t PADLED_SLOT[PADLED_N] = {0, 15, 14, 13, 12, 11, 10, 9, 1, 2, 3, 4, 5, 6, 7, 8};

static void padled_set(uint32_t pad, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t c = (uint32_t)g << 16 | (uint32_t)r << 8 | b;
    if (pad < PADLED_N && padled_rgb[pad] != c) {
        padled_rgb[pad] = c;
        padled_dirty = 1;
    }
}

static void padled_flush(void)
{
    uint32_t p, i;
    if (!padled_dirty)
        return;
    padled_dirty = 0;
    for (p = 0; p < PADLED_N; p++) {
        uint8_t *o = padled_buf + PADLED_LATCH + PADLED_SLOT[p] * 24u;
        for (i = 0; i < 24u; i++)
            o[i] = (padled_rgb[p] >> (23u - i)) & 1u ? 0xF0u : 0xC0u;
    }
    lcd_sync();
    fm1_padled_send(padled_buf, sizeof padled_buf);
    fm1_lcd_wait();
    fm1_padled_done();
}
#endif
