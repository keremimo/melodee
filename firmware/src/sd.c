/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Julius Vitkauskas
 * Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* A microSD card in SPI mode on the m-card board (FM-1 only: MELODEE_SD), from fm1-base's device/sd.c (94bfb85): the
 * card layer on hal/fm1_sd_hw.h. The file system on top is sd_fs.c (FatFs). Melodee's changes: fm1_ms for the clock,
 * the error codes here (SD_E_*), the panel's baud from fm1_lcd_hw.h, no app streams (sd_fs.c's USB drive keeps the
 * multi-block streams below) and no read-ahead interrupt.
 *
 * Main loop only, as the screen it shares SPI1 with: every call is one session between two LCD transfers (lcd_sync
 * first, the panel's SPI set back after), and blocks until it is done. A sector at 20 MHz is ~0.3 ms. Never before
 * TIMER5 runs (persist_boot): every wait here is bounded by fm1_ms.
 *
 * Start (sd_card_start): 400 kHz; CMD0, CMD8, ACMD41, CMD58 (SDSC v1 and v2, SDHC, SDXC; no MMC); CMD16 512 for
 * SDSC; CRCs on (CMD59): from then on the card checks every command and every block written, and every block read is
 * checked here (CRC16), so a clock too fast or a poor contact shows as an error, never as wrong data. CMD9 gives the
 * size. Then the clock: the fastest of SD_BAUDS (LSB / 3 = 20 MHz at 360 MHz, the most a card takes at default
 * speed, then 15, 10, 5 MHz, then 400 kHz) at which sector 0 reads three times with good CRCs; m-card's series
 * resistors set a ceiling, and its README asks for exactly this. Then DMA: what SPI1 sends while it receives by DMA
 * is not established (the card's DI wants 0xFF there; m-card pulls it up), so reads go by DMA only once 4 reads of
 * two sectors that way came in with good CRCs; else the card is started again and reads go byte by byte (~1 MB/s).
 *
 * A read or write that fails is tried again, up to SD_TRIES times; after each second failure the clock steps down
 * one (sd.step). Errors: plat.h SD_E_*. */

enum { SD_E_NOCARD = -1,                               /* nothing answers */
       SD_E_INIT = -2,                                 /* a card, but it didn't start */
       SD_E_CARD = -3,                                 /* a card this doesn't take (an MMC, a voltage) */
       SD_E_TIMEOUT = -4, SD_E_CRC = -5,               /* the card stopped answering; data kept arriving damaged */
       SD_E_READ = -6, SD_E_WRITE = -7,                /* the card refused */
       SD_E_RANGE = -8,                                /* sectors past the card's end */
       SD_E_STATE = -9,                                /* not started (sd_start) */
       SD_E_NOFS = -10,                                /* started, but no FAT file system: sectors only */
       SD_E_BUSY = -11 };                              /* a stream's block not ready yet: call again */
#define plat_ms() fm1_ms
#define PLAT_POOL __attribute__((section(".pool")))
typedef struct {
    uint32_t sectors, khz;          /* the card's size (512-byte sectors, 0: none started); its clock */
    uint32_t crc_errors, retries, timeouts;   /* since power-on: blocks damaged, transfers tried again, waits given up */
    uint8_t hc, dma, ver;           /* SDHC / SDXC; reads by DMA (else byte by byte); the card's spec, 1 or 2 */
} sd_info_t;


#ifndef SD_TRIES
#define SD_TRIES 4
#endif
#define SD_LSB_KHZ 60000u                  /* SPI1's source: LSB, 60 MHz at 360 MHz (lcd.c: BAUD 4 = 12 MHz) */
#define SD_LSB_TOP 60000u
#define SD_BAUD_SLOW ((SD_LSB_TOP + 399u) / 400u - 1u)          /* 400 kHz at most: the start */
#ifndef SD_FINE
#define SD_FINE 1                                   /* m-card v1.1 reads at 12 MHz, v1.0 at ~9.6: between the four */
#endif
#if SD_FINE                                 /* (fm1-base sd_clock_fine: every step SPI1 has between 20 and 5 MHz (20 15 12
                                            * 10 8.57 7.5 6.67 6 5), for a board whose ceiling falls between the four */
static const uint16_t SD_BAUDS[] = {2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 11u, SD_BAUD_SLOW};
#else
static const uint16_t SD_BAUDS[] = {2u, 3u, 5u, 11u, SD_BAUD_SLOW};   /* LSB / (b + 1) */
#endif
#define SD_NBAUDS (sizeof SD_BAUDS / sizeof SD_BAUDS[0])
#define SD_ACMD 0x80u
#define SD_R1_IDLE 0x01u
#define SD_R1_ILLEGAL 0x04u

static struct {
    int8_t state;                          /* 1 started, 0 not, < 0 the last start's error */
    uint8_t hc, ver, dma, step, stepped;   /* block addressing (SDHC / SDXC); 1 / 2; reads by DMA; SD_BAUDS[step] */
    uint32_t sectors, crc_errors, retries;
} sd;
static uint8_t sd_blk[512] __attribute__((aligned(4))) PLAT_POOL;   /* a block when the caller's buffer can't take DMA */

/* A call's time budget: every wait and retry stops at its deadline, so a card that's gone or stuck busy (its DO held
 * low) costs a call SD_CALL_MS at most, not the sum of each step's own limit; with the card then taken for lost
 * (sd.state < 0, sd_start for it again), whatever comes next fails at once. The main loop's watchdog (8 s) is
 * far off either way */
#ifndef SD_CALL_MS
#define SD_CALL_MS 1500u                   /* a read or a write, its retries included */
#endif
#define SD_START_MS 4000u                  /* sd_start: every clock tried */
#define SD_CLOSE_MS 600u                   /* a stream's end */
#define SD_BUSY_MS 600u                    /* a card busy programming: up to 250 ms (SDHC), 500 (SDXC) */
static uint32_t sd_due;                    /* plat_ms deadline of the call running (0: none) */
static int sd_late(void) { return sd_due && (int32_t)(plat_ms() - sd_due) >= 0; }
static uint32_t sd_budget(uint32_t ms)     /* a deadline ms ahead, unless one sooner is set already: the old one */
{
    uint32_t old = sd_due, due = (plat_ms() + ms) | 1u;
    if (!old || (int32_t)(due - old) < 0)
        sd_due = due;
    return old;
}

/* streams (disk mode, lib/sd_fs.c): a multi-block read (CMD18) or write (CMD25) left open across calls, each block
 * moved by DMA while the caller feeds USB. The bus stays the card's meanwhile; the LCD's next transfer (lcd_sync) and
 * any other card call close it first (sd_bus_release) */
enum { SDS_NONE, SDS_READ, SDS_WRITE };
static struct {
    uint8_t mode, dma, busy;               /* busy: a written block being programmed */
    uint8_t wabort;                        /* a written block refused: the write ends by CMD12, not the stop token */
    uint8_t parked;                        /* an app's write between two blocks, its CMD25 left open, the bus lent to
                                            * the LCD (sd_bus_lend) */
    int8_t werr;                           /* a write stream closed by someone else, and how it ended */
    uint16_t crc;                          /* the write in flight's */
    uint32_t next, wnext, busy_t;          /* the read's next block; the write's (every block before it written) */
    uint8_t *p;
} sds;
static void sd_bus_release(void);

static const uint16_t SD_CRC16[256] = {     /* CRC-16/XMODEM (0x1021, 0): the data blocks' */
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF,
    0x1231, 0x0210, 0x3273, 0x2252, 0x52B5, 0x4294, 0x72F7, 0x62D6,
    0x9339, 0x8318, 0xB37B, 0xA35A, 0xD3BD, 0xC39C, 0xF3FF, 0xE3DE,
    0x2462, 0x3443, 0x0420, 0x1401, 0x64E6, 0x74C7, 0x44A4, 0x5485,
    0xA56A, 0xB54B, 0x8528, 0x9509, 0xE5EE, 0xF5CF, 0xC5AC, 0xD58D,
    0x3653, 0x2672, 0x1611, 0x0630, 0x76D7, 0x66F6, 0x5695, 0x46B4,
    0xB75B, 0xA77A, 0x9719, 0x8738, 0xF7DF, 0xE7FE, 0xD79D, 0xC7BC,
    0x48C4, 0x58E5, 0x6886, 0x78A7, 0x0840, 0x1861, 0x2802, 0x3823,
    0xC9CC, 0xD9ED, 0xE98E, 0xF9AF, 0x8948, 0x9969, 0xA90A, 0xB92B,
    0x5AF5, 0x4AD4, 0x7AB7, 0x6A96, 0x1A71, 0x0A50, 0x3A33, 0x2A12,
    0xDBFD, 0xCBDC, 0xFBBF, 0xEB9E, 0x9B79, 0x8B58, 0xBB3B, 0xAB1A,
    0x6CA6, 0x7C87, 0x4CE4, 0x5CC5, 0x2C22, 0x3C03, 0x0C60, 0x1C41,
    0xEDAE, 0xFD8F, 0xCDEC, 0xDDCD, 0xAD2A, 0xBD0B, 0x8D68, 0x9D49,
    0x7E97, 0x6EB6, 0x5ED5, 0x4EF4, 0x3E13, 0x2E32, 0x1E51, 0x0E70,
    0xFF9F, 0xEFBE, 0xDFDD, 0xCFFC, 0xBF1B, 0xAF3A, 0x9F59, 0x8F78,
    0x9188, 0x81A9, 0xB1CA, 0xA1EB, 0xD10C, 0xC12D, 0xF14E, 0xE16F,
    0x1080, 0x00A1, 0x30C2, 0x20E3, 0x5004, 0x4025, 0x7046, 0x6067,
    0x83B9, 0x9398, 0xA3FB, 0xB3DA, 0xC33D, 0xD31C, 0xE37F, 0xF35E,
    0x02B1, 0x1290, 0x22F3, 0x32D2, 0x4235, 0x5214, 0x6277, 0x7256,
    0xB5EA, 0xA5CB, 0x95A8, 0x8589, 0xF56E, 0xE54F, 0xD52C, 0xC50D,
    0x34E2, 0x24C3, 0x14A0, 0x0481, 0x7466, 0x6447, 0x5424, 0x4405,
    0xA7DB, 0xB7FA, 0x8799, 0x97B8, 0xE75F, 0xF77E, 0xC71D, 0xD73C,
    0x26D3, 0x36F2, 0x0691, 0x16B0, 0x6657, 0x7676, 0x4615, 0x5634,
    0xD94C, 0xC96D, 0xF90E, 0xE92F, 0x99C8, 0x89E9, 0xB98A, 0xA9AB,
    0x5844, 0x4865, 0x7806, 0x6827, 0x18C0, 0x08E1, 0x3882, 0x28A3,
    0xCB7D, 0xDB5C, 0xEB3F, 0xFB1E, 0x8BF9, 0x9BD8, 0xABBB, 0xBB9A,
    0x4A75, 0x5A54, 0x6A37, 0x7A16, 0x0AF1, 0x1AD0, 0x2AB3, 0x3A92,
    0xFD2E, 0xED0F, 0xDD6C, 0xCD4D, 0xBDAA, 0xAD8B, 0x9DE8, 0x8DC9,
    0x7C26, 0x6C07, 0x5C64, 0x4C45, 0x3CA2, 0x2C83, 0x1CE0, 0x0CC1,
    0xEF1F, 0xFF3E, 0xCF5D, 0xDF7C, 0xAF9B, 0xBFBA, 0x8FD9, 0x9FF8,
    0x6E17, 0x7E36, 0x4E55, 0x5E74, 0x2E93, 0x3EB2, 0x0ED1, 0x1EF0,
};

static uint16_t sd_crc16(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0;
    while (n--)
        c = (c << 8 ^ SD_CRC16[(c >> 8 ^ *p++) & 0xFFu]) & 0xFFFFu;
    return (uint16_t)c;
}

static uint8_t sd_crc7(const uint8_t *p, uint32_t n)   /* the commands' (x^7 + x^3 + 1), in bits 7..1 */
{
    uint32_t c = 0, i, b;
    for (i = 0; i < n; i++)
        for (b = 0x80u; b; b >>= 1) {
            c <<= 1;
            if ((c & 0x80u) ^ (p[i] & b ? 0x80u : 0u))
                c ^= 0x09u;
        }
    return (uint8_t)(c << 1 & 0xFEu);
}

static int sd_ready(uint32_t ms)           /* the card not busy (its DO high) within ms */
{
    uint32_t t0 = plat_ms();
    do {
        if (fm1_sd_xfer(0xFFu) == 0xFFu)
            return 1;
    } while (plat_ms() - t0 < ms && !sd_late());
    return 0;
}

/* a command, the card left selected for what follows: its R1 (0xFF: none). An ACMD sends CMD55 first (sd_cmd1 twice:
 * no recursion for the stack audit) */
static uint8_t sd_cmd1(uint32_t c, uint32_t arg)
{
    uint8_t f[6], r = 0xFFu;
    uint32_t i;
    if (c != 12u) {                        /* (CMD12 goes in while a multi-block read still streams) */
        fm1_sd_select(0);
        fm1_sd_xfer(0xFFu);
        fm1_sd_select(1);
        if (c && !sd_ready(500u))
            return 0xFFu;
    }
    f[0] = (uint8_t)(0x40u | c);
    f[1] = (uint8_t)(arg >> 24);
    f[2] = (uint8_t)(arg >> 16);
    f[3] = (uint8_t)(arg >> 8);
    f[4] = (uint8_t)arg;
    f[5] = (uint8_t)(sd_crc7(f, 5) | 1u);
    for (i = 0; i < 6; i++)
        fm1_sd_xfer(f[i]);
    if (c == 12u)
        fm1_sd_xfer(0xFFu);                /* CMD12's stuff byte */
    for (i = 0; i < 10 && (r = fm1_sd_xfer(0xFFu)) & 0x80u; i++)
        ;
    return r;
}

static uint8_t sd_cmd(uint32_t c, uint32_t arg)
{
    if (c & SD_ACMD) {
        uint8_t r = sd_cmd1(55u, 0);
        if (r > SD_R1_IDLE)
            return r;
        c &= ~SD_ACMD;
    }
    return sd_cmd1(c, arg);
}

/* a data block's n bytes after its start token, to p (by DMA if asked and p allows it, else byte by byte; through
 * sd_blk if DMA is asked for a buffer it can't use), its CRC16 checked */
static int sd_data_body(uint8_t *p, uint32_t n, int dma)
{
    uint32_t i;
    uint8_t *q = p;
    if (dma) {
        if (!fm1_sd_dma_ok(p))
            q = sd_blk;
        if (fm1_sd_rx(q, n))
            return SD_E_TIMEOUT;
    } else
        for (i = 0; i < n; i++)
            p[i] = fm1_sd_xfer(0xFFu);
    i = (uint32_t)fm1_sd_xfer(0xFFu) << 8;
    i |= fm1_sd_xfer(0xFFu);
    if (i != sd_crc16(q, n)) {
        sd.crc_errors++;
        return SD_E_CRC;
    }
    if (q != p)
        memcpy(p, q, n);
    return 0;
}

static int sd_data_in(uint8_t *p, uint32_t n, int dma)   /* one data block in: its start token, then sd_data_body */
{
    uint32_t t0 = plat_ms();
    uint8_t t;
    while ((t = fm1_sd_xfer(0xFFu)) == 0xFFu)
        if (plat_ms() - t0 > 250u || sd_late())   /* (a read takes 100 ms at most) */
            return SD_E_TIMEOUT;
    if (t != 0xFEu)
        return SD_E_READ;                  /* an error token */
    return sd_data_body(p, n, dma);
}

/* CMD12's answer: none, or an error bit, and the card can't be trusted to have stopped (it may stream on) */
static int sd_stop_bad(uint8_t r) { return r == 0xFFu || (r & 0x7Eu); }

static int sd_read_run(uint32_t lba, uint8_t *p, uint32_t n, int dma)
{
    int rc = 0;
    uint32_t a = sd.hc ? lba : lba << 9;
    if (n == 1)
        return sd_cmd(17u, a) ? SD_E_READ : sd_data_in(p, 512u, dma);
    if (sd_cmd(18u, a))
        return SD_E_READ;
    for (; n && !rc; n--, p += 512)
        rc = sd_data_in(p, 512u, dma);
    if (sd_stop_bad(sd_cmd(12u, 0)) && !rc)
        rc = SD_E_READ;                    /* (the caller's retry starts the card again) */
    if (!sd_ready(500u) && !rc)
        rc = SD_E_TIMEOUT;
    return rc;
}

/* one block out: token, 512 bytes (DMA when p allows it), CRC16, the card's data response, its busy time */
static int sd_data_out(const uint8_t *p, uint8_t token)
{
    uint32_t c = sd_crc16(p, 512u), i;
    uint8_t r;
    fm1_sd_xfer(0xFFu);
    fm1_sd_xfer(token);
    if (fm1_sd_dma_ok(p)) {
        if (fm1_sd_tx(p, 512u))
            return SD_E_TIMEOUT;
    } else
        for (i = 0; i < 512u; i++)
            fm1_sd_xfer(p[i]);
    fm1_sd_xfer((uint8_t)(c >> 8));
    fm1_sd_xfer((uint8_t)c);
    r = fm1_sd_xfer(0xFFu) & 0x1Fu;
    if (r != 0x05u)
        return r == 0x0Bu ? SD_E_CRC : SD_E_WRITE;
    return sd_ready(500u) ? 0 : SD_E_TIMEOUT;
}

static int sd_write_run(uint32_t lba, const uint8_t *p, uint32_t n)
{
    int rc = 0;
    uint32_t a = sd.hc ? lba : lba << 9;
    if (n == 1) {
        if (sd_cmd(24u, a))
            return SD_E_WRITE;
        rc = sd_data_out(p, 0xFEu);
    } else {
        sd_cmd(SD_ACMD | 23u, n);          /* the blocks to come, pre-erased (a hint: its answer doesn't matter) */
        if (sd_cmd(25u, a))
            return SD_E_WRITE;
        for (; n && !rc; n--, p += 512)
            rc = sd_data_out(p, 0xFCu);
        if (rc) {                          /* a block refused: the run ended by CMD12, not the stop token (the SD
                                            * spec's SPI mode, the data response token) */
            sd_cmd(12u, 0);
            sd_ready(500u);
        } else {
            fm1_sd_xfer(0xFFu);
            fm1_sd_xfer(0xFDu);            /* stop */
            fm1_sd_xfer(0xFFu);
            if (!sd_ready(500u))
                rc = SD_E_TIMEOUT;
        }
    }
    if (rc)
        return rc;
    if (sd_cmd(13u, 0) || fm1_sd_xfer(0xFFu))   /* the status (R2): the write's errors */
        return SD_E_WRITE;
    return 0;
}

static void sd_slower(void)                /* after a second failure in a row: the clock one step down */
{
    if (++sd.stepped < 2 || sd.step + 1u >= SD_NBAUDS)
        return;
    sd.stepped = 0;
    sd.step++;
}

static void sd_begin(void)
{
    sd_bus_release();                      /* a stream left open: closed */
    lcd_sync();                            /* the panel's DMA done, CS high: SPI1 is free */
    fm1_sd_open(SD_BAUDS[sd.step]);
}

static void sd_end(void) { fm1_sd_close(fm1_lcd_cur_baud); }   /* (the panel's clock: lcd.c) */

/* Before the panel's first command (lcd.c lcd_init). A card still in SD mode from power-on reads its CMD line, which
 * is the panel's data line, whatever its CS says, so the panel's traffic reaches it as SD-mode commands; some cards
 * are then left refusing ACMD41 (0x05) until they lose power (m-bootloader#44). CMD0 with the card selected puts it in
 * SPI mode, where it hears only what it is selected for. A few ms; with no card, no harm. Then SPI1 at the panel's
 * set-up clock again (lcd_baud). */
static void sd_wake(uint32_t lcd_baud) __attribute__((unused));   /* (unused in the SD tests) */
static void sd_wake(uint32_t lcd_baud)
{
    uint32_t i;
    fm1_sd_open(SD_BAUD_SLOW);
    for (i = 0; i < 10; i++)
        fm1_sd_xfer(0xFFu);                /* >= 74 clocks, deselected */
    for (i = 0; i < 4 && sd_cmd(0, 0) != SD_R1_IDLE; i++)
        ;
    fm1_sd_close(lcd_baud);
}

static int sd_init(void)                   /* the card from power-on (or any state) to ready, at 400 kHz */
{
    uint8_t r = 0xFFu, o[16];
    uint32_t i, t0;
    fm1_sd_baud(SD_BAUD_SLOW);
    fm1_sd_select(0);
    for (i = 0; i < 10; i++)
        fm1_sd_xfer(0xFFu);                /* >= 74 clocks, deselected */
    fm1_sd_select(1);                      /* a transfer still open, which a CMD0 doesn't end: the firmware before left
                                            * it so (a restart resets the chip, not the card; an update and
                                            * a restart end it first, a crash or a watchdog can't) or a stop was
                                            * refused. Ended here, each step heard only in its state:
                                            *  - a block of a multi-block write half sent: finished by 515 bytes (any
                                            *    bytes sent would be its tail). Its CRC then almost always wrong, so
                                            *    refused; else (1 in 65536) that one sector gets the 0xFF tail, as a
                                            *    write cut by a power loss would leave it. No card power switch here
                                            *    to do better
                                            *  - a multi-block read (heeding CMD12 only: a CMD0 gets its data, 0x00,
                                            *    "did not start") or a write block refused: CMD12, then its busy
                                            *  - between the blocks of a multi-block write: the stop token, then its
                                            *    busy (sent after CMD12's busy: a card programming hears nothing)
                                            * An idle card ignores all three (refuses CMD12); one still in SD mode
                                            * from power-on is ended a frame the 0xFD may start by the 0xFFs after.
                                            * No CMD0 to a card still busy (resetting a card that programs can
                                            * damage it): the start fails, to be tried again */
    for (i = 0; i < 515; i++)
        fm1_sd_xfer(0xFFu);
    sd_cmd(12u, 0);
    sd_ready(SD_BUSY_MS);
    fm1_sd_xfer(0xFDu);
    for (i = 0; i < 8; i++)
        fm1_sd_xfer(0xFFu);
    if (!sd_ready(SD_BUSY_MS))
        return SD_E_TIMEOUT;
    for (i = 0; i < 20 && (r = sd_cmd(0, 0)) != SD_R1_IDLE; i++)
        ;
    if (r != SD_R1_IDLE)
        return r == 0xFFu ? SD_E_NOCARD : SD_E_INIT;
    sd.ver = 1;
    r = sd_cmd(8u, 0x1AAu);                /* 2.7-3.6 V, check pattern AA */
    if (r == SD_R1_IDLE) {
        for (i = 0; i < 4; i++)
            o[i] = fm1_sd_xfer(0xFFu);
        if ((o[2] & 0x0Fu) != 1u || o[3] != 0xAAu)
            return SD_E_CARD;
        sd.ver = 2;
    } else if (!(r & SD_R1_ILLEGAL))
        return SD_E_INIT;
    t0 = plat_ms();
    do
        r = sd_cmd(SD_ACMD | 41u, sd.ver == 2 ? 1u << 30 : 0);
    while (r == SD_R1_IDLE && plat_ms() - t0 < 1000u && !sd_late());
    if (r)
        return r == SD_R1_IDLE ? SD_E_TIMEOUT : SD_E_CARD;   /* (an MMC refuses ACMD41) */
    sd.hc = 0;
    if (sd.ver == 2) {
        if (sd_cmd(58u, 0))
            return SD_E_INIT;
        for (i = 0; i < 4; i++)
            o[i] = fm1_sd_xfer(0xFFu);
        sd.hc = o[0] >> 6 & 1u;            /* CCS */
    }
    if (!sd.hc && sd_cmd(16u, 512u))
        return SD_E_INIT;
    if (sd_cmd(59u, 1u))                   /* CRCs on */
        return SD_E_INIT;
    if (sd_cmd(9u, 0) || sd_data_in(o, 16u, 0))
        return SD_E_INIT;
    if (o[0] >> 6 == 1u)                   /* CSD 2.0: (C_SIZE + 1) x 512 KiB */
        sd.sectors = (((uint32_t)(o[7] & 0x3Fu) << 16 | (uint32_t)o[8] << 8 | o[9]) + 1u) << 10;
    else {                                 /* CSD 1.0: (C_SIZE + 1) << (C_SIZE_MULT + 2 + READ_BL_LEN) bytes */
        uint32_t cs = ((uint32_t)(o[6] & 3u) << 10 | (uint32_t)o[7] << 2 | o[8] >> 6) + 1u;
        uint32_t sh = ((o[9] & 3u) << 1 | o[10] >> 7) + 2u + (o[5] & 0x0Fu);
        sd.sectors = sh >= 9u ? cs << (sh - 9u) : cs >> (9u - sh);
    }
    return sd.sectors ? 0 : SD_E_INIT;
}

static int sd_probe_read(uint32_t lba, int dma, uint32_t *data)   /* one sector read whole (and whether it held data) */
{
    uint32_t i;
    if (sd_read_run(lba, sd_blk, 1, dma))
        return 0;
    for (i = 0; i < 512u; i++)
        if (sd_blk[i] && sd_blk[i] != 0xFFu) {
            ++*data;
            break;
        }
    return 1;
}

static uint32_t sd_le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Reads that prove a clock (as m-apps' card.c): blank sectors prove nothing, as all zeros pass a CRC however they're
 * misread (a DO held low reads as zeros), and most of a card's first sectors are blank. So: the partition table, the
 * first partition's boot sector and 16 sectors from the start of its FAT. A card with no file system passes too (they
 * are then just more checked reads) */
static int sd_probe(int dma)
{
    uint32_t part = 0, rsv, i, data = 0;
    if (!sd_probe_read(0, dma, &data))
        return 0;
    if (sd_blk[510] == 0x55u && sd_blk[511] == 0xAAu && sd_blk[450])
        part = sd_le32(sd_blk + 454);
    if (part >= sd.sectors)
        part = 0;
    if (!sd_probe_read(part, dma, &data))
        return 0;
    rsv = sd_blk[14] | (uint32_t)sd_blk[15] << 8;
    for (i = 0; i < 16u && part + rsv + i < sd.sectors; i++)
        if (!sd_probe_read(part + rsv + i, dma, &data))
            return 0;
    return 1;
}

/* the fastest clock reads come in right at, from the top. A failed step may leave the card in the middle of a
 * transfer it was asked for (a command's answer misread), so it is started again before the next */
static int sd_tune(void)
{
    int rc;
    for (sd.step = 0; sd.step < SD_NBAUDS; sd.step++) {
        if (sd.step && (rc = sd_init()) != 0)
            return rc;
        fm1_sd_baud(SD_BAUDS[sd.step]);
        if (sd_probe(0))
            return 0;
    }
    sd.step = SD_NBAUDS - 1u;
    fm1_sd_baud(SD_BAUDS[sd.step]);
    return SD_E_CRC;
}

static int sd_card_start(void)
{
    int rc;
    uint32_t old = sd_budget(SD_START_MS);
    sd.state = 0;
    sd.dma = 0;
    sd.stepped = 0;
    sd.step = SD_NBAUDS - 1u;
    sd_begin();
    rc = sd_init();
    if (!rc)
        rc = sd_tune();
    if (!rc) {
        sd.dma = (uint8_t)(sd_probe(1) && sd_probe(1));
        if (!sd.dma) {                     /* DMA's reads are not to be trusted: the card again, from the start */
            sd.step = SD_NBAUDS - 1u;
            rc = sd_init();
            if (!rc)
                rc = sd_tune();
        }
    }
    sd_end();
    sd.state = (int8_t)(rc ? rc : 1);
    sd_due = old;
    return rc;
}

/* after a failed transfer: the card started again (it may still be sending or waiting for data it was asked for),
 * at the clock it ran at, one step down after a second failure in a row */
static void sd_recover(void)
{
    sd_slower();
    if (!sd_init())
        fm1_sd_baud(SD_BAUDS[sd.step]);
}

/* ---- streams (sd_fs.c's USB drive; an app's read: rec_card.c's card rings) ---- */
#define SD_TICKS() fm1_ticks()             /* the fine clock an app's read waits on (sd_app_next's wait_us) */
#define SD_TICKS_PER_US FM1_TICKS_PER_US
#define SD_SILENT_MS 250u                  /* an app's read with no block this long: SD_E_TIMEOUT (100 ms the spec) */
#ifndef SD_AHEAD_N
#define SD_AHEAD_N 4u                      /* blocks read ahead in SPI1's interrupt (2 KB): the card goes on while the
                                            * render and the screen hold the main loop */
#endif
static struct {                            /* an app's read: its run of sectors, open again after the screen's turns;
                                            * a second run chained after it (sd_app_chain), which the read-ahead's
                                            * interrupt starts itself at the first's end */
    uint8_t mode, waiting, nrun;
    uint8_t armed;                         /* chained runs that are the interrupt's already (one refused while
                                            * its queue is full: offered again at the next take) */
    uint32_t t0;                           /* a wait's start */
} sda;
#define SDA_RUNS 4u                        /* the run taken and SDX_Q chained (sd_ahead.h) */
static struct { uint32_t next, left, tag; } sda_r[SDA_RUNS] PLAT_POOL;   /* a run: the next sector the app takes, its
                                            * sectors left, its tag */
#if SD_AHEAD_N
#include "sd_ahead.h"
#else
#define sd_ahead_on() 0
static void sd_ahead_begin(uint32_t limit, uint32_t tag) { (void)limit; (void)tag; }
static int sd_ahead_end(void) { return 0; }
static int sd_ahead_take(uint8_t *p, uint32_t *tag, int keep) { (void)p; (void)tag; (void)keep; return SD_E_STATE; }
static int sd_ahead_stuck(void) { return 0; }
static uint32_t sd_ahead_kept(void) { return 0; }
static uint32_t sd_ahead_kept_of(uint32_t tag) { (void)tag; return 0; }
static void sd_ahead_drop(void) {}
static int sd_ahead_can(void) { return 0; }
static int sd_ahead_chain(uint32_t arg, uint32_t n, uint32_t tag) { (void)arg; (void)n; (void)tag; return -1; }
static int sd_ahead_more(uint32_t n) { (void)n; return -1; }
#endif
static int sd_stream_mode(void) { return sds.mode; }
static uint32_t sd_rs_next(void) { return sds.next; }
static uint32_t sd_ws_next(void) { return sds.wnext; }

/* the open stream ended: a read's block in flight dropped, CMD12; a write's block in flight finished, the stop token,
 * its status (CMD13). 0, or the write's error. The bus back to the panel */
static int sd_stream_close(void)
{
    int rc = 0, mode = sds.mode;
    uint8_t r;
    uint32_t old;
    if (mode == SDS_NONE)
        return 0;
    old = sd_budget(SD_CLOSE_MS);
    sds.mode = SDS_NONE;
    if (mode == SDS_READ) {
        const int stopped = sd_ahead_end();   /* (an app's read ahead stopped first: the bus the polled path's) */
        if (sds.dma) {
            fm1_sd_dma_end(512u);
            fm1_sd_xfer(0xFFu);
            fm1_sd_xfer(0xFFu);
        }
        sds.dma = 0;
        if (stopped) {                     /* (the interrupt's own CMD12 went in already, for a chained run) */
            if (!sd_ready(500u))
                rc = SD_E_TIMEOUT;
        } else if (sd_stop_bad(sd_cmd(12u, 0))) {  /* not stopped for sure: started again before the bus goes back */
            rc = SD_E_READ;
            sd_recover();
        } else if (!sd_ready(500u))
            rc = SD_E_TIMEOUT;
    } else {
        if (sds.dma) {                     /* the block in flight, finished */
            if (sds.dma == 1 && fm1_sd_dma_end(512u))
                rc = SD_E_TIMEOUT;
            sds.dma = 0;
            fm1_sd_xfer((uint8_t)(sds.crc >> 8));
            fm1_sd_xfer((uint8_t)sds.crc);
            r = fm1_sd_xfer(0xFFu) & 0x1Fu;
            if (!rc && r != 0x05u) {
                rc = r == 0x0Bu ? SD_E_CRC : SD_E_WRITE;
                sds.wabort = 1;
            }
            if (!rc) {
                sds.wnext++;
                sds.busy = 1;
            }
        }
        if (sds.wabort) {                  /* a block refused: CMD12, not the stop token */
            sds.busy = 0;
            sd_cmd(12u, 0);
            sd_ready(500u);
            if (!rc)
                rc = SD_E_WRITE;
        } else {
            if (sds.busy && !sd_ready(500u) && !rc)
                rc = SD_E_TIMEOUT;
            sds.busy = 0;
            fm1_sd_xfer(0xFFu);
            fm1_sd_xfer(0xFDu);            /* stop */
            fm1_sd_xfer(0xFFu);
            if (!sd_ready(500u) && !rc)
                rc = SD_E_TIMEOUT;
        }
        sds.wabort = 0;
        if (!rc && (sd_cmd(13u, 0) || fm1_sd_xfer(0xFFu)))
            rc = SD_E_WRITE;
    }
    sd_end();
    sd_due = old;
    return rc;
}

static int sd_stream_fail(int rc)
{
    sd_stream_close();
    return rc;
}

/* A stream's end for another user of the bus: sd_begin (sd_bus_release), the LCD's next transfer (lcd.c lcd_sync:
 * sd_bus_lend). Direct calls, no pointer (the stack audit follows them) */
static void sd_streams_end(int lend);
static void sd_bus_release(void)
{
    if (sds.mode)
        sd_streams_end(0);
}
static void sd_bus_lend(void)
{
    if (sds.mode)
        sd_streams_end(1);
}

static int sd_rs_open(uint32_t lba)        /* a read from lba on (only with DMA: else SD_E_STATE) */
{
    sd_bus_release();
    if (sd.state != 1 || !sd.dma)
        return SD_E_STATE;
    sd_begin();
    if (sd_cmd(18u, sd.hc ? lba : lba << 9)) {
        sd_end();
        return SD_E_READ;
    }
    sds.mode = SDS_READ;
    sds.next = lba;
    sds.dma = 0;
    return 0;
}

static int sd_rs_start(uint8_t *p)         /* the next block's start token, then its DMA to p (4-aligned main RAM) */
{
    uint32_t t0 = plat_ms();
    uint8_t t;
    while ((t = fm1_sd_xfer(0xFFu)) == 0xFFu)
        if (plat_ms() - t0 > 250u || sd_late())
            return sd_stream_fail(SD_E_TIMEOUT);
    if (t != 0xFEu)
        return sd_stream_fail(SD_E_READ);
    sds.p = p;
    fm1_sd_rx_start(p, 512u);
    sds.dma = 1;
    return 0;
}

static int sd_rs_poll(void) { return !sds.dma || fm1_sd_dma_done(); }

static int sd_rs_finish(void)              /* the block in flight: its DMA waited for, its CRC checked */
{
    uint32_t c;
    if (sds.mode != SDS_READ || !sds.dma)
        return SD_E_STATE;
    sds.dma = 0;
    if (fm1_sd_dma_end(512u))
        return sd_stream_fail(SD_E_TIMEOUT);
    c = (uint32_t)fm1_sd_xfer(0xFFu) << 8;
    c |= fm1_sd_xfer(0xFFu);
    if (c != sd_crc16(sds.p, 512u)) {
        sd.crc_errors++;
        return sd_stream_fail(SD_E_CRC);
    }
    sds.next++;
    return 0;
}

static int sd_ws_open(uint32_t lba)        /* a write from lba on */
{
    sd_bus_release();
    if (sd.state != 1)
        return SD_E_STATE;
    sd_begin();
    if (sd_cmd(25u, sd.hc ? lba : lba << 9)) {
        sd_end();
        return SD_E_WRITE;
    }
    sds.mode = SDS_WRITE;
    sds.wnext = lba;
    sds.dma = 0;
    sds.busy = 0;
    return 0;
}

static int sd_ws_ready(void)               /* 1: the next block may start; 0: not yet; < 0: the card stuck busy */
{
    if (sds.mode != SDS_WRITE)
        return SD_E_STATE;
    if (sds.dma)
        return 0;
    if (sds.busy) {
        if (fm1_sd_xfer(0xFFu) != 0xFFu)
            return plat_ms() - sds.busy_t > 500u || sd_late() ? sd_stream_fail(SD_E_TIMEOUT) : 0;
        sds.busy = 0;
    }
    return 1;
}

static void sd_ws_start(const uint8_t *p)  /* the next block: its token, its DMA (its CRC worked out meanwhile) */
{
    uint32_t i;
    fm1_sd_xfer(0xFFu);
    fm1_sd_xfer(0xFCu);
    if (fm1_sd_dma_ok(p)) {
        fm1_sd_tx_start(p, 512u);
        sds.dma = 1;
    } else {
        for (i = 0; i < 512u; i++)
            fm1_sd_xfer(p[i]);
        sds.dma = 2;                       /* (sent byte by byte: done) */
    }
    sds.crc = sd_crc16(p, 512u);
}

static int sd_ws_poll(void) { return sds.dma != 1 || fm1_sd_dma_done(); }

static int sd_ws_finish(void)              /* the block in flight: DMA, CRC, the card's answer; then it programs */
{
    uint8_t r;
    if (sds.mode != SDS_WRITE || !sds.dma)
        return SD_E_STATE;
    if (sds.dma == 1 && fm1_sd_dma_end(512u)) {
        sds.dma = 0;
        return sd_stream_fail(SD_E_TIMEOUT);
    }
    sds.dma = 0;
    fm1_sd_xfer((uint8_t)(sds.crc >> 8));
    fm1_sd_xfer((uint8_t)sds.crc);
    r = fm1_sd_xfer(0xFFu) & 0x1Fu;
    if (r != 0x05u) {
        sds.wabort = 1;                    /* (the close ends it by CMD12) */
        return sd_stream_fail(r == 0x0Bu ? SD_E_CRC : SD_E_WRITE);
    }
    sds.wnext++;
    sds.busy = 1;
    sds.busy_t = plat_ms();
    return 0;
}

static int sd_ws_err(void)                 /* a write stream someone else closed: how it ended (once) */
{
    int e = sds.werr;
    sds.werr = 0;
    return e;
}

/* a read or write that failed every try: the card taken for lost (gone, stuck, or past what retries and a slower
 * clock can mend), so that what comes next fails at once instead of each waiting out its own budget (disk mode asks
 * for hundreds of blocks): sd_start finds it again */
static void sd_lost(int rc)
{
    if (rc && rc != SD_E_RANGE && rc != SD_E_STATE) {
        sd_bus_release();
        sd.state = (int8_t)rc;
    }
}

static int sd_read(uint32_t lba, void *buf, uint32_t n)
{
    int rc = 0, t;
    uint32_t old;
    fm1_wdt_feed();                        /* (one FatFs call may be thousands of these: a big card's free space, a
                                            * long file's cluster map. Each is bounded by its budget) */
    if (sd.state != 1)
        return SD_E_STATE;
    if (lba >= sd.sectors || n > sd.sectors - lba)
        return SD_E_RANGE;
    if (!n)
        return 0;
    old = sd_budget(SD_CALL_MS);
    sd_begin();
    for (t = 0; t < SD_TRIES && !sd_late(); t++) {
        rc = sd_read_run(lba, (uint8_t *)buf, n, sd.dma);
        if (!rc) {
            sd.stepped = 0;
            break;
        }
        sd.retries++;
        sd_recover();
    }
    if (rc && !t)
        rc = SD_E_TIMEOUT;                 /* (no time left to try at all) */
    sd_end();
    sd_lost(rc);
    sd_due = old;
    return rc;
}

static int sd_write(uint32_t lba, const void *buf, uint32_t n)
{
    int rc = 0, t;
    uint32_t old;
    fm1_wdt_feed();
    if (sd.state != 1)
        return SD_E_STATE;
    if (lba >= sd.sectors || n > sd.sectors - lba)
        return SD_E_RANGE;
    if (!n)
        return 0;
    old = sd_budget(SD_CALL_MS);
    sd_begin();
    for (t = 0; t < SD_TRIES && !sd_late(); t++) {
        rc = sd_write_run(lba, (const uint8_t *)buf, n);
        if (!rc) {
            sd.stepped = 0;
            break;
        }
        sd.retries++;
        sd_recover();
    }
    if (rc && !t)
        rc = SD_E_TIMEOUT;                 /* (no time left to try at all) */
    sd_end();
    sd_lost(rc);
    sd_due = old;
    return rc;
}
/* a stream's end for another user of the bus (sd_bus_release: lend 0; sd_bus_lend, the LCD: 1): ended, a write's
 * error kept for its owner (sds.werr) */
static void sd_streams_end(int lend)
{
    int w, rc;
    (void)lend;
    if (sds.mode) {
        w = sds.mode == SDS_WRITE;
        rc = sd_stream_close();
        if (w && rc && !sds.werr)
            sds.werr = (int8_t)rc;
    }
}

/* ---- an app's read (fm1-base plat_sd_read_open / _next / plat_sd_close, the read side): a run of sectors taken a
 * block at a time; the screen's turns (sd_bus_lend) and any other card call (sd_bus_release) end the card's side, and
 * the next take opens it again after the blocks read ahead and kept ---- */
static void sd_app_shift(void)             /* the first run done: the chained one the first */
{
    for (uint32_t i = 1; i < sda.nrun; i++) sda_r[i - 1u] = sda_r[i];
    sda.nrun--;
    if (sda.armed) sda.armed--;
}
static void sd_app_arm(void)               /* the chained run given to the interrupt */
{
    while (sda.nrun > 1u + sda.armed && sds.mode == SDS_READ) {
        const uint32_t i = 1u + sda.armed;
        if (sd_ahead_chain(sd.hc ? sda_r[i].next : sda_r[i].next << 9, sda_r[i].left, sda_r[i].tag))
            break;
        sda.armed++;
    }
}
static int sd_app_open(void)               /* the app's read open (again) on the card: 0 or SD_E_*. At the first run
                                            * with blocks neither taken nor kept in the slots, the chained one after */
{
    uint32_t old = sd_budget(SD_CALL_MS), i, kept = 0, at;
    int rc = 0;
    for (i = 0; i < sda.nrun; i++) {
        kept = sd_ahead_kept_of(sda_r[i].tag);
        if (kept < sda_r[i].left)
            break;
    }
    if (i == sda.nrun || (at = sda_r[i].next + kept) >= sd.sectors) {
        sd_due = old;
        return 0;                          /* (all the runs' blocks in the slots: nothing more to read) */
    }
    sd_bus_release();
    sd_begin();
    if (sd_cmd(18u, sd.hc ? at : at << 9)) {
        sd_end();
        rc = SD_E_READ;
    } else {
        sds.mode = SDS_READ;
        sds.next = at;
        sds.dma = 0;
        sd_ahead_begin(sda_r[i].left - kept, sda_r[i].tag);
        sda.armed = (uint8_t)i;            /* (the runs after the one opened: chained again) */
        sd_app_arm();
    }
    sd_due = old;
    return rc;
}
static int sd_app_fail(int rc)             /* the app's read over (the card's side ended already): rc */
{
    sd_bus_release();
    sd_ahead_drop();
    sda.mode = SDS_NONE;
    return rc;
}
static int sd_app_close(void)
{
    int rc = 0;
    if (sda.mode == SDS_NONE)
        return 0;
    sda.mode = SDS_NONE;
    if (sds.mode == SDS_READ)
        rc = sd_stream_close();
    sd_ahead_drop();
    return rc;
}
/* the app's read is off the card with nothing read ahead (the screen's turn, another card call): its next take opens
 * it again and waits a stream's start for its block */
static int sd_app_cold(void) { return sda.mode == SDS_READ && sds.mode != SDS_READ && !sd_ahead_kept(); }
/* a run of n sectors from sector on, its blocks tagged tag */
static int sd_app_open_run(uint32_t sector, uint32_t n, uint32_t tag)
{
    int rc;
    sd_app_close();
    if (sd.state != 1 || !sd.dma)          /* (only where the start proved SPI1's DMA reads) */
        return SD_E_STATE;
    if (!n || sector >= sd.sectors || n > sd.sectors - sector)
        return SD_E_RANGE;
    sda.mode = SDS_READ;
    sd_ahead_drop();
    sda_r[0].next = sector;
    sda_r[0].left = n;
    sda_r[0].tag = tag;
    sda.nrun = 1;
    sda.waiting = 0;
    rc = sd_app_open();
    if (rc)
        sda.mode = SDS_NONE;
    return rc;
}
/* blocks of the run being taken that are still to take; whether a run is chained after it */
static uint32_t sd_app_left(void) { return sda.mode == SDS_READ ? sda_r[0].left : 0u; }
static int sd_app_chained(void) { return sda.mode == SDS_READ && sda.nrun > 1u; }
/* a run chained after the open one (another tag): the read-ahead's interrupt starts it at the first's end, no call
 * of the main loop's between. 0, SD_E_BUSY (one chained already), SD_E_STATE, SD_E_RANGE */
static int sd_app_chain(uint32_t sector, uint32_t n, uint32_t tag)
{
    if (sda.mode != SDS_READ || sd.state != 1 || !sd_ahead_can())
        return SD_E_STATE;
    if (sda.nrun >= SDA_RUNS)
        return SD_E_BUSY;
    if (!n || sector >= sd.sectors || n > sd.sectors - sector)
        return SD_E_RANGE;
    for (uint32_t i = 0; i < sda.nrun; i++)
        if (sda_r[i].tag == tag)
            return SD_E_RANGE;
    sda_r[sda.nrun].next = sector;
    sda_r[sda.nrun].left = n;
    sda_r[sda.nrun].tag = tag;
    sda.nrun++;
    sd_app_arm();                          /* (off the card for the screen's turn: sd_app_open chains it) */
    return 0;
}
/* the open run n sectors longer (nothing chained): the card's read goes on where it stood, no new start */
static int sd_app_more(uint32_t n)
{
    if (sda.mode != SDS_READ || sda.nrun != 1u || !sd_ahead_can())
        return SD_E_STATE;
    if (!n || n > sd.sectors - sda_r[0].next - sda_r[0].left)
        return SD_E_RANGE;
    sda_r[0].left += n;
    if (sds.mode == SDS_READ)
        (void)sd_ahead_more(n);
    return 0;
}
static int sd_app_got(void)                /* a block in */
{
    sda.waiting = 0;
    sd.stepped = 0;
    sds.next++;
    sda_r[0].next++;
    sda_r[0].left--;
    return 0;
}
/* the oldest block read ahead into p, no waiting: 0, SD_E_BUSY (none in), SD_E_RANGE (the runs read), else one for
 * sd_app_next to end the read on (a damaged block stays in its slot). SPI1's or TIMER5's interrupt, or with them
 * kept from it (rec_card.c rcd.lock) */
static int sd_app_take(uint8_t *p, uint32_t *tag)
{
    int rc;
    if (sda.mode != SDS_READ)
        return SD_E_STATE;
    if (!sda_r[0].left && sda.nrun > 1u)
        sd_app_shift();
    if (!sda_r[0].left)
        return SD_E_RANGE;
    if (sds.mode != SDS_READ && !sd_ahead_kept())
        return SD_E_BUSY;                  /* (off the card for the screen's turn: sd_app_resume's) */
    sd_app_arm();
    if ((rc = sd_ahead_take(p, tag, 1)) != 0)
        return rc;
    if (*tag != sda_r[0].tag && sda.nrun > 1u)
        sd_app_shift();
    return sd_app_got();
}
/* the app's read opened again on the card after the screen's turn: 1 opened, 0 open already or nothing more to
 * read, < 0 failed */
static int sd_app_resume(void)
{
    if (sda.mode != SDS_READ || sds.mode == SDS_READ)
        return 0;
    if (sd_app_open())
        return -1;
    return sds.mode == SDS_READ;           /* (0: every block owed is in the slots, nothing to start) */
}
static int sd_app_bad(int rc)              /* a block damaged or refused: the stream ended (the block read again at the
                                            * next call), a step slower after a second in a row */
{
    sda.waiting = 0;
    sd.retries++;
    sd_slower();
    sd_bus_release();
    return rc;
}
static int sd_app_ahead(uint8_t *p, uint32_t t0, uint32_t wait_us, uint32_t *tag)
{
    int rc;
    do {
        sd_app_arm();
        rc = sd_ahead_take(p, tag, 0);
        if ((!rc || rc == SD_E_CRC) && *tag != sda_r[0].tag && sda.nrun > 1u)
            sd_app_shift();                /* (the chained run's first block) */
        if (!rc)
            return sd_app_got();
        if (rc == SD_E_CRC)
            return sd_app_bad(rc);
        if (rc != SD_E_BUSY)               /* (an error token, or the card silent: the engine's own SD_SILENT_MS) */
            return plat_ms() - sda.t0 >= SD_SILENT_MS ? sd_app_fail(SD_E_TIMEOUT) : sd_app_bad(SD_E_READ);
    } while (SD_TICKS() - t0 < wait_us * SD_TICKS_PER_US);
    if (sd_ahead_stuck())
        return sd_app_fail(SD_E_TIMEOUT);
    return SD_E_BUSY;
}
/* the run's next block into buf (512 bytes, 4-aligned main RAM if the engine is off), waiting wait_us at most:
 * 0, SD_E_BUSY (not in yet), SD_E_RANGE (the run read), else the read is over */
static int sd_app_next(void *buf, uint32_t wait_us, uint32_t *tag)
{
    uint32_t t0 = SD_TICKS();
    uint8_t t;
    int rc;
    if (sda.mode != SDS_READ)
        return SD_E_STATE;
    if (sd.state != 1)
        return sd_app_fail(SD_E_STATE);
    if (!sda_r[0].left && sda.nrun > 1u)
        sd_app_shift();
    if (!sda_r[0].left)
        return SD_E_RANGE;
    *tag = sda_r[0].tag;
    if (sds.mode != SDS_READ && (rc = sd_app_open()) != 0)
        return sd_app_fail(rc);
    if (!sda.waiting) {
        sda.waiting = 1;
        sda.t0 = plat_ms();
    }
    if (sd_ahead_on())
        return sd_app_ahead((uint8_t *)buf, t0, wait_us, tag);
    do {
        t = fm1_sd_xfer(0xFFu);
        if (t == 0xFEu) {
            rc = sd_data_body((uint8_t *)buf, 512u, sd.dma);
            return rc ? sd_app_bad(rc) : sd_app_got();
        }
        if (t != 0xFFu)                    /* an error token */
            return sd_app_bad(SD_E_READ);
    } while (SD_TICKS() - t0 < wait_us * SD_TICKS_PER_US);
    if (plat_ms() - sda.t0 >= SD_SILENT_MS) {
        sda.waiting = 0;
        return sd_app_fail(SD_E_TIMEOUT);
    }
    return SD_E_BUSY;
}

/* is the card still there? There's no card-detect line: its status (CMD13), asked again after a restart. 1 yes; else
 * it's taken for lost (sd_lost). Main loop, between transfers: disk mode's poll asks every second while the computer
 * is quiet, so a card pulled then is noticed then, not at the next transfer */
static int sd_card_check(void)
{
    int ok;
    uint32_t old;
    if (sd.state != 1)
        return 0;
    old = sd_budget(SD_CALL_MS);
    sd_begin();
    ok = !sd_cmd(13u, 0) && !fm1_sd_xfer(0xFFu);
    if (!ok) {
        sd_recover();
        ok = !sd_cmd(13u, 0) && !fm1_sd_xfer(0xFFu);
    }
    sd_end();
    sd_due = old;
    if (!ok)
        sd_lost(SD_E_NOCARD);
    return ok;
}

static uint32_t sd_sectors(void) { return sd.state == 1 ? sd.sectors : 0; }

static void sd_info(sd_info_t *i)
{
    i->sectors = sd_sectors();
    i->khz = sd.state == 1 ? SD_LSB_KHZ / (SD_BAUDS[sd.step] + 1u) : 0;
    i->crc_errors = sd.crc_errors;
    i->retries = sd.retries;
    i->timeouts = fm1_sd_timeouts;
    i->hc = sd.hc;
    i->dma = sd.dma;
    i->ver = sd.ver;
}

static void sd_card_stop(void)
{
    sd_bus_release();
    sd.state = 0;
}

static int sd_state(void) { return sd.state; }

/* Melodee: does a card answer? The cheapest look there is, for a unit with no card (or no board) polled while it waits
 * for one: >= 74 clocks deselected, then CMD0 selected, at 400 kHz (~0.5 ms of the bus). A card that answers is left
 * idle in SPI mode, for sd_card_start. Only while no card is started (CMD0 resets one that is) */
static int sd_answers(void)
{
    uint32_t i, r = 0xFFu;
    if (sd.state == 1)
        return 1;
    sd_bus_release();
    lcd_sync();
    fm1_sd_open(SD_BAUD_SLOW);
    for (i = 0; i < 10; i++)
        fm1_sd_xfer(0xFFu);
    for (i = 0; i < 2 && (r = sd_cmd(0, 0)) != SD_R1_IDLE; i++)
        ;
    fm1_sd_close(fm1_lcd_cur_baud);
    return r == SD_R1_IDLE;
}
