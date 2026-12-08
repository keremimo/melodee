/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Henri David
 * Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* A card read stream read ahead in SPI1's interrupt (included by sd.c), from fm1-base device/sd_ahead.h (card-samples
 * f65d3f0). Melodee's changes: SD_AHEAD_N slots (sd.c), the counters here (sd has no why[]), the interrupts saved
 * with icfg. Without it a stream's blocks move only while the main loop calls sd_app_next: held up by the render and
 * the screen, the card waits, its clock stopped. With it the card streams on: after the CMD18, SPI1's interrupt (above
 * the render) looks for each block's start token and takes the block by DMA into a free slot; sd_app_next copies the
 * oldest slot out and checks its CRC16 there. It stops with the slots full, at the run's planned end, at an error
 * token or a silence (SD_SILENT_MS); sd_stream_close stops it before any other byte goes out. fm1-base measured
 * 8-block runs at 366 KB/s polled, 702 KB/s this way.
 *
 * Every transfer is a multiple of 4 bytes into 4-byte aligned main RAM (the DMA's rule: the slots in .pool, never the
 * cache's RAM):
 *   HUNT  SDA_HUNT bytes, scanned for the token (0xFE; another byte not 0xFF: an error token, the end). The bytes
 *         after it are the block's head (copied by the CPU); the rest of the block and its CRC16 come by one DMA
 *         into the slot's tail. No token: another hunt.
 *   DATA  the slot full. The DMA's rounding bytes past the CRC16 (0 to 3) are the next hunt's first bytes. */
#define SDA_PRIO 4u                        /* above the audio (ALNK0 3), the input scan's own (TIMER5 4): never inside
                                            * usb_poll. At 5 (inside it, every ~7 us while the card waits) the USB MIDI
                                            * IN endpoint went silent on one FM-1 within minutes of a start, 3 starts of
                                            * 3, until a power cycle; at 4: none in 2 starts (2026-11-19). Why the
                                            * preemption does it is not known */
#define SDA_HUNT 64u                       /* bytes a hunt: ~43 us at 12 MHz between interrupts while the card waits */
#define SDA_STEP (2000u * SD_TICKS_PER_US)   /* the most one hunt's step counts as the card's silence */
#define SDA_TAIL 520u                      /* 514 + rounding, a multiple of 4 */
enum { SDA_OFF, SDA_HUNTING, SDA_DATA, SDA_FULL, SDA_ERR,
       SDA_STOP1, SDA_STOP2 };             /* a chained run's start (sdx_switch): the read stopped, the card busy; the
                                            * card selected again, busy still */

typedef struct {
    uint8_t tail[SDA_TAIL] __attribute__((aligned(4)));   /* the block's rest, its CRC16, the rounding */
    uint8_t head[SDA_HUNT];                /* its first k bytes, from the hunt that found the token */
    uint32_t k, len;                       /* head bytes; the tail DMA's length */
    uint32_t tag;                          /* its run's (sd_ahead_begin, sd_ahead_chain) */
} sda_slot_t;
static sda_slot_t sda_slot[SD_AHEAD_N] __attribute__((section(".pool")));
static uint8_t sda_hunt[SDA_HUNT] __attribute__((aligned(4))) __attribute__((section(".pool")));

static struct {
    volatile uint8_t state;
    uint8_t attached;                      /* the vector set (sd_ahead_attach, at the start) */
    volatile uint32_t wr, rd;              /* slots filled, taken */
    uint32_t limit;                        /* blocks this run may read (0: no limit) */
    uint32_t tl, quiet;                    /* the hunt's last interrupt (SD_TICKS); its time waiting so far, each step
                                            * at most SDA_STEP (a CPU held up, by a flash write with the interrupts off,
                                            * is not the card silent) */
    uint32_t carry_n;
    uint8_t carry[4];
    uint32_t seen, seen_ms;                /* sd_ahead_stuck's: the interrupts counted, when they last moved */
    uint32_t irqs, blocks, runs, errs, stale;   /* for a console (stale: interrupts with no transfer done) */
    uint32_t unwritten;                    /* slots taken with the CRC16's mark still there */
    uint32_t silent, tokens;               /* runs ended by a silence, by an error token */
    uint8_t token;                         /* the last error token */
    /* A run chained after the one read: at its planned end the interrupt itself stops the read (CMD12), waits the
     * card ready and starts the next (CMD18), so a ring's stream follows another's with none of the main loop's
     * steps between. Beside heavy synths (the audio 60-75 % of the processor) each of those steps waited an audio
     * burst out: a switch 3.3-4.3 ms where the card needs 1.6, and the rings ran dry (2026-12-08) */
    uint8_t tag;                           /* the run read now */
    volatile uint8_t stopped;              /* the interrupt sent CMD12: no read open on the card (sd_stream_close) */
    volatile uint8_t pend;                 /* runs chained (sdx_q, from ph on) */
    uint8_t ph;
    uint32_t chains;                       /* runs started by the interrupt */
} sdx;

#define SDX_Q 3u                           /* runs chained at most: the card goes ring to ring by itself while the main
                                            * loop is held up. One only, the card sat idle 57 % of the time beside heavy
                                            * synths, each hop waiting for the main loop to see the last (2026-12-08) */
static struct { uint8_t f[6], tag; uint32_t n; } sdx_q[SDX_Q] __attribute__((section(".pool")));   /* (its CMD18, tag, blocks) */
static void (*sdx_pump)(void);             /* a block landed: its owner takes it here, in the interrupt (rec_card.c) */
void isr_spi1(void);                       /* hal/fm1_isr.S: FM1_ISR isr_spi1, fm1_spi1_irq */
void fm1_spi1_irq(void);

static void sdx_stop_hw(void)
{
    fm1_sd_rx_irq_stop();
    fm1_irq_mask(FM1_IRQ_SPI1);
}

static void sdx_fail(uint8_t t)            /* the run ended: t the error token, or 0xFF the card silent */
{
    if (t == 0xFFu)
        sdx.silent++;
    else {
        sdx.tokens++;
        sdx.token = t;
    }
    sdx.state = SDA_ERR;
    sdx.errs++;
    sdx_stop_hw();
}

/* a command sent byte by byte, as sd.c sd_cmd1 sends it to a card selected and ready: its R1 (0xFF none). ~15 us at
 * 12 MHz: inside the interrupt */
static uint8_t sdx_cmd(const uint8_t *f, int stop)
{
    uint8_t r = 0xFFu;
    uint32_t i;
    for (i = 0; i < 6u; i++)
        fm1_sd_xfer(f[i]);
    if (stop)
        fm1_sd_xfer(0xFFu);                /* CMD12's stuff byte */
    for (i = 0; i < 10u && (r = fm1_sd_xfer(0xFFu)) & 0x80u; i++)
        ;
    return r;
}
static void sdx_wait(uint8_t state)        /* the card's busy waited out by hunts (sdx_ready) */
{
    sdx.tl = SD_TICKS();
    sdx.quiet = 0;
    sdx.state = state;
    fm1_sd_rx_irq_start(sda_hunt, SDA_HUNT);
}
/* the run read is at its planned end and one is chained: the read stopped. The interrupts off, or in SPI1's */
static void sdx_switch(void)
{
    static const uint8_t STOP[6] = {0x4Cu, 0, 0, 0, 0, 0x61u};   /* CMD12 */
    uint8_t r;
    fm1_sd_rx_irq_stop();
    r = sdx_cmd(STOP, 1);
    if (r == 0xFFu || (r & 0x7Eu)) {       /* (sd.c sd_stop_bad: the card can't be trusted to have stopped) */
        sdx_fail(r);
        return;
    }
    sdx.stopped = 1;
    sdx_wait(SDA_STOP1);
}
static void sdx_hunt(void);
/* a hunt while the card is busy: ready (DO high at its end), the card is selected again (STOP1), then given the
 * chained run's CMD18, and its first block hunted for */
static void sdx_ready(const uint8_t *b, uint32_t n)
{
    if (b[n - 1u] != 0xFFu) {
        const uint32_t now = SD_TICKS(), dt = now - sdx.tl;
        sdx.tl = now;
        sdx.quiet += dt < SDA_STEP ? dt : SDA_STEP;
        if (sdx.quiet >= SD_SILENT_MS * 1000u * SD_TICKS_PER_US)
            sdx_fail(0xFFu);
        else
            fm1_sd_rx_irq_start(sda_hunt, SDA_HUNT);
        return;
    }
    fm1_sd_rx_irq_stop();
    if (sdx.state == SDA_STOP1) {
        fm1_sd_select(0);
        fm1_sd_xfer(0xFFu);
        fm1_sd_select(1);
        if (fm1_sd_xfer(0xFFu) != 0xFFu) {
            sdx_wait(SDA_STOP2);
            return;
        }
    }
    if (sdx_cmd(sdx_q[sdx.ph].f, 0)) {
        sdx_fail(0xFFu);
        return;
    }
    sdx.stopped = 0;
    sdx.limit = sdx.wr + sdx_q[sdx.ph].n;
    sdx.tag = sdx_q[sdx.ph].tag;
    sdx.ph = (uint8_t)((sdx.ph + 1u) % SDX_Q);
    sdx.pend--;
    sdx.carry_n = 0;
    sdx.runs++;
    sdx.chains++;
    if (sdx.wr - sdx.rd < SD_AHEAD_N)
        sdx_hunt();
    else
        sdx.state = SDA_FULL;              /* (sd_ahead_take starts the hunt once a slot is free) */
}

/* b[0..n) of the hunt: a token starts the block's tail DMA, an error token ends the run, nothing: another hunt */
static void sdx_feed(const uint8_t *b, uint32_t n)
{
    sda_slot_t *s = &sda_slot[sdx.wr % SD_AHEAD_N];
    uint32_t i, k;
    for (i = 0; i < n; i++) {
        if (b[i] == 0xFEu) {
            k = n - i - 1u;
            for (i++; i < n; i++)
                s->head[i - (n - k)] = b[i];
            s->k = k;
            s->tag = sdx.tag;
            s->len = (514u - k + 3u) & ~3u;
            s->tail[512u - k] = 0xA5u;     /* (the CRC16's place marked: a slot the DMA did not write anew, or
                                            * whose old bytes the CPU still sees, fails its CRC and is read again,
                                            * never taken for the block before's, whose CRC it would pass) */
            s->tail[513u - k] = 0x5Au;
            sdx.state = SDA_DATA;
            fm1_sd_rx_irq_start(s->tail, s->len);
            return;
        }
        if (b[i] != 0xFFu) {
            sdx_fail(b[i]);
            return;
        }
    }
    const uint32_t now = SD_TICKS(), dt = now - sdx.tl;
    sdx.tl = now;
    sdx.quiet += dt < SDA_STEP ? dt : SDA_STEP;
    if (sdx.quiet >= SD_SILENT_MS * 1000u * SD_TICKS_PER_US) {
        sdx_fail(0xFFu);
        return;
    }
    fm1_sd_rx_irq_start(sda_hunt, SDA_HUNT);
}

static void sdx_hunt(void)                 /* the next block's hunt, from the bytes carried over */
{
    uint32_t n = sdx.carry_n;
    sdx.carry_n = 0;
    sdx.tl = SD_TICKS();
    sdx.quiet = 0;
    sdx.state = SDA_HUNTING;
    sdx_feed(sdx.carry, n);
}

void fm1_spi1_irq(void)
{
    sda_slot_t *s;
    uint32_t i;
    if (!fm1_sd_dma_done()) {              /* left pending by a run's stop (its last transfer done with the interrupts
                                            * off) and taken at the next run's start, its hunt still filling: read, its
                                            * old bytes were error tokens and misplaced blocks. Not ours: dropped */
        sdx.stale++;
        return;
    }
    fm1_sd_rx_irq_ack();
    sdx.irqs++;
    if (sdx.state == SDA_HUNTING) {
        sdx_feed(sda_hunt, SDA_HUNT);
    } else if (sdx.state == SDA_DATA) {
        s = &sda_slot[sdx.wr % SD_AHEAD_N];
        for (i = 514u - s->k; i < s->len; i++)
            sdx.carry[sdx.carry_n++] = s->tail[i];
        sdx.wr++;
        sdx.blocks++;
        if (sdx.limit && sdx.wr == sdx.limit) {
            sdx.state = SDA_FULL;
            if (sdx.pend)
                sdx_switch();
        } else if (sdx.wr - sdx.rd < SD_AHEAD_N)
            sdx_hunt();
        else
            sdx.state = SDA_FULL;
        if (sdx_pump)
            sdx_pump();
    } else if (sdx.state == SDA_STOP1 || sdx.state == SDA_STOP2) {
        sdx_ready(sda_hunt, SDA_HUNT);
    }
}

/* the vector, once, at the start (main.c timer5_start); the source stays masked until a run */
static void sd_ahead_attach(void)
{
    uint32_t f = fm1_icfg();
    fm1_irq_off();
    fm1_irq_attach(FM1_IRQ_SPI1, isr_spi1, SDA_PRIO);
    fm1_irq_mask(FM1_IRQ_SPI1);
    sdx.attached = 1;
    fm1_icfg_set(f);
}

static void sd_ahead_begin(uint32_t limit, uint32_t tag)   /* after a CMD18 answered (at the block after the slots
                                            * kept): its first block's hunt; limit: blocks it may read (0: no limit) */
{
    uint32_t f;
    if (!sdx.attached || !sd.dma)          /* (only where the start proved SPI1's DMA reads) */
        return;
    f = fm1_icfg();
    fm1_irq_off();
    sdx.limit = limit ? sdx.wr + limit : 0u;
    sdx.tag = (uint8_t)tag;
    sdx.stopped = 0;
    sdx.pend = 0;
    sdx.carry_n = 0;
    sdx.runs++;
    sdx.seen = sdx.irqs;
    sdx.seen_ms = plat_ms();
    fm1_irq_unmask(FM1_IRQ_SPI1);
    if (sdx.wr - sdx.rd < SD_AHEAD_N)
        sdx_hunt();
    else                                   /* (every slot kept and not taken yet, a stream opened again after the
                                            * screen's turn: no hunt, or its block lands in the oldest slot, taken
                                            * next as the block four before it, its CRC16 right; sd_ahead_take starts
                                            * the hunt once a slot is free. 2026-12-08: a long pad's decoder run away) */
        sdx.state = SDA_FULL;
    fm1_icfg_set(f);
}

/* the slots read and not taken: kept when the stream stops for another user of the bus (the screen, every frame), so
 * a stream opened again goes on after them, nothing read twice */
static uint32_t sd_ahead_kept(void) { return sdx.wr - sdx.rd; }
static void sd_ahead_drop(void)            /* the slots kept thrown away (a new stream, a damaged block, the end) */
{
    sdx.wr = sdx.rd = 0;
}
static int sd_ahead_end(void)              /* stopped, a transfer in flight waited out (the slots filled kept): the bus
                                            * the polled path's. 1: no read is open on the card, the interrupt had
                                            * stopped it for a chained run not begun yet (sd_stream_close: no CMD12
                                            * then, the card would refuse it) */
{
    uint32_t f, n;
    int stopped;
    if (sdx.state == SDA_OFF) {            /* (ended already, by a damaged block's take: what it found) */
        stopped = sdx.stopped;
        sdx.stopped = 0;
        return stopped;
    }
    f = fm1_icfg();
    fm1_irq_off();
    if (sdx.state == SDA_HUNTING || sdx.state == SDA_DATA || sdx.state == SDA_STOP1 || sdx.state == SDA_STOP2)
        for (n = 0; n < 1000000u && !fm1_sd_dma_done(); n++)
            ;
    sdx_stop_hw();
    sdx.state = SDA_OFF;
    sdx.pend = 0;                          /* (a run chained and not begun: its owner opens it, sd.c sd_app_open) */
    stopped = sdx.stopped;
    sdx.stopped = 0;
    fm1_icfg_set(f);
    return stopped;
}
static int sd_ahead_can(void) { return sdx.attached && sd.dma; }
/* a run of n blocks chained after the one read, its CMD18's argument arg: 0, or -1 (one chained already, no run
 * planned, the engine off or ended). Begun here if the run read is at its end already */
static int sd_ahead_chain(uint32_t arg, uint32_t n, uint32_t tag)
{
    uint32_t f;
    int rc = -1;
    uint8_t c[6];
    c[0] = 0x40u | 18u;
    c[1] = (uint8_t)(arg >> 24);
    c[2] = (uint8_t)(arg >> 16);
    c[3] = (uint8_t)(arg >> 8);
    c[4] = (uint8_t)arg;
    c[5] = (uint8_t)(sd_crc7(c, 5) | 1u);
    f = fm1_icfg();
    fm1_irq_off();
    if (sdx.pend < SDX_Q && sdx.limit && n &&
        (sdx.state == SDA_HUNTING || sdx.state == SDA_DATA || sdx.state == SDA_FULL ||
         ((sdx.state == SDA_STOP1 || sdx.state == SDA_STOP2) && sdx.pend))) {
        const uint32_t at = (sdx.ph + sdx.pend) % SDX_Q;
        for (uint32_t i = 0; i < 6u; i++) sdx_q[at].f[i] = c[i];
        sdx_q[at].n = n;
        sdx_q[at].tag = (uint8_t)tag;
        sdx.pend++;
        if (sdx.state == SDA_FULL && sdx.wr == sdx.limit)
            sdx_switch();
        rc = 0;
    }
    fm1_icfg_set(f);
    return rc;
}
/* the run read may go on n blocks further (its ring has the room again, nothing chained): 0, or -1 */
static int sd_ahead_more(uint32_t n)
{
    uint32_t f = fm1_icfg();
    int rc = -1;
    fm1_irq_off();
    if (!sdx.pend && sdx.limit && n &&
        (sdx.state == SDA_HUNTING || sdx.state == SDA_DATA || sdx.state == SDA_FULL)) {
        const int ended = sdx.state == SDA_FULL && sdx.wr == sdx.limit;
        sdx.limit += n;
        if (ended && sdx.wr - sdx.rd < SD_AHEAD_N)
            sdx_hunt();
        rc = 0;
    }
    fm1_icfg_set(f);
    return rc;
}
/* slots kept that are tag's; the oldest slot's tag (only with one kept) */
static uint32_t sd_ahead_kept_of(uint32_t tag)
{
    uint32_t n = 0;
    for (uint32_t i = sdx.rd; i != sdx.wr; i++) n += sda_slot[i % SD_AHEAD_N].tag == tag;
    return n;
}
static uint32_t sd_ahead_tag(void) { return sda_slot[sdx.rd % SD_AHEAD_N].tag; }

/* the oldest slot into p: 0, SD_E_CRC (damaged), SD_E_BUSY (none yet), SD_E_READ (the run ended: an error token or
 * a silence, every slot taken) */
static int sd_ahead_take(uint8_t *p, uint32_t *tag, int keep)   /* (keep: a damaged block left in its slot, for a
                                            * take outside the interrupt to end the run on) */
{
    sda_slot_t *s;
    uint32_t i, k, f;
    uint16_t got;
    if (sdx.rd == sdx.wr)
        return sdx.state == SDA_ERR || sdx.state == SDA_OFF ? SD_E_READ : SD_E_BUSY;
    s = &sda_slot[sdx.rd % SD_AHEAD_N];
    k = s->k;
    *tag = s->tag;
    for (i = 0; i < k; i++)
        p[i] = s->head[i];
    for (i = k; i < 512u; i++)
        p[i] = s->tail[i - k];
    got = (uint16_t)(s->tail[512u - k] << 8 | s->tail[513u - k]);
    const int bad = got != sd_crc16(p, 512u);
    if (bad && keep)
        return SD_E_CRC;
    f = fm1_icfg();
    fm1_irq_off();
    sdx.rd++;
    if (sdx.state == SDA_FULL && (!sdx.limit || sdx.wr != sdx.limit))
        sdx_hunt();                        /* (a slot free again) */
    fm1_icfg_set(f);
    if (bad) {
        if (got == 0xA55Au)
            sdx.unwritten++;
        sd.crc_errors++;
        sdx.stopped = (uint8_t)sd_ahead_end();   /* (kept for sd_stream_close) */
        /* (the block read again: the slots after it with it) */
        sd_ahead_drop();
        return SD_E_CRC;
    }
    return 0;
}

#define sd_ahead_on() (sdx.state != SDA_OFF || sdx.wr != sdx.rd)

static int sd_ahead_stuck(void)            /* the engine's interrupts stopped while it should be reading: SD_SILENT_MS
                                            * + 20 with no interrupt (waits while its slots are full, or a CPU held
                                            * up, are not) */
{
    const uint32_t n = sdx.irqs, now = plat_ms();
    if (n != sdx.seen || sdx.state == SDA_FULL) {
        sdx.seen = n;
        sdx.seen_ms = now;
        return 0;
    }
    return now - sdx.seen_ms >= SD_SILENT_MS + 20u;
}

static void sd_ahead_counts(uint32_t *c)            /* c[5]: interrupts, blocks, runs, runs ended by an error or a silence,
                                            * stale interrupts dropped */
{
    c[4] = (sdx.stale & 0xFFFFu) | sdx.unwritten << 16;
    c[0] = sdx.irqs;
    c[1] = sdx.blocks;
    c[2] = sdx.runs;
    c[3] = sdx.errs;
}
static uint32_t sd_ahead_chains(void) { return sdx.chains; }
