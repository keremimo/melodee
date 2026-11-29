/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Julius Vitkauskas
 * Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* The card as GLO > CARD's USB drive (msc.c the computer's side): from fm1-base lib/sd_fs.c's disk mode (94bfb85).
 * The drive asks for a block at a time and waits on USB between them; meanwhile (sdk_work) the card's next blocks
 * move by DMA in a stream left open (sd.c: CMD18 into a ring ahead of the computer's reads, CMD25 out of a queue of
 * its writes), so the card and USB work at once, as m-apps' usbdisk does. A WRITE's blocks are on the card before the
 * computer hears it succeeded (sdk_sync). No streams near the card's end (reading ahead up to it upsets some cards:
 * m-apps), without DMA, or after an error: plain sd_read / sd_write there, with their retries. Here the panel draws
 * between main-loop passes, so each pass ends what it opened (sdk_poll). Main loop only. */
enum { MSC_OFF, MSC_WAITING, MSC_MOUNTED, MSC_EJECTED };   /* msc_poll: off, no computer yet, in use, ejected */
#define SDK_CHUNK 8u                       /* blocks a plain read-ahead reads */
#define SDK_NEAR_END 256u
static uint8_t (*sdk_ra)[512], (*sdk_wb)[512];   /* the read ring, block b in slot b % sdk_nra; the write queue, block b
                                                  * in slot b % sdk_nwb: the audio arena's while the drive is on */
static uint32_t sdk_nra, sdk_nwb;
static struct {
    uint32_t ra_lba, ra_n;                 /* the ring holds [ra_lba, ra_lba + ra_n); ra_lba: the block last given,
                                            * kept while USB may still be sending it */
    uint8_t r_dma;                         /* block ra_lba + ra_n on its way into its slot (the read stream) */
    uint8_t w_stream;                      /* the write stream (open or closed by the LCD) is the queue's */
    uint32_t wq_lba, wq_n;                 /* the writes not yet on the card: [wq_lba, wq_lba + wq_n) */
    int w_err;                             /* a write failed since the last sync (the WRITE fails) */
    uint8_t w_plain;                       /* a stream's trouble: the rest written plainly (they decide) */
    uint32_t near;                         /* no streams from here on */
    uint32_t r_bad;                        /* plat_ms of a read stream's failure: plain reads (their retries, the
                                            * clock's steps) for a second after */
    uint32_t w_touch;                      /* plat_ms of the last block the computer wrote */
    uint32_t r_touch;                      /* plat_ms of the last block the computer read (read-ahead stops 50 ms
                                            * after: not the command's age, as plat_disk_idle_ms is, since a long
                                            * READ runs well past 50 ms) */
} sdk;

#define SD_W_INFLIGHT() (sds.mode == SDS_WRITE && sds.dma)

static int sdk_fill(uint32_t want)         /* plain read-ahead: up to want blocks more into the ring; the blocks, -1 */
{
    uint32_t at = sdk.ra_lba + sdk.ra_n, slot = at % sdk_nra, n = want, end = sd_sectors();
    if (n > sdk_nra - sdk.ra_n)
        n = sdk_nra - sdk.ra_n;
    if (n > sdk_nra - slot)
        n = sdk_nra - slot;         /* (the ring's end: the rest next time) */
    if (at >= end)
        return 0;
    if (n > end - at)
        n = end - at;
    if (at + n > sdk.near)                 /* near the end: one block, asked for, at a time */
        n = at < sdk.near ? sdk.near - at : !sdk.ra_n;
    if (!n)
        return 0;
    if (sd_read(at, sdk_ra[slot], n))
        return -1;
    sdk.ra_n += n;
    return (int)n;
}

/* ---- writes: a queue, out by the write stream ---- */
/* Errors: a stream's trouble that leaves the blocks not written in the queue (a block refused, the stream not
 * opened, a stream gone too long) only turns the rest to plain writes (w_plain), which decide: a plain write that
 * fails every try fails the WRITE (w_err). Trouble after blocks were counted written (the card stuck busy after one,
 * a clean run's end refused, a stream ended under the LCD with an error) fails it at once: they may not be there */
static void sdk_w_settle(void)             /* the blocks the stream has written, off the queue */
{
    uint32_t done;
    int e;
    if (!sdk.w_stream)
        return;
    done = sd_ws_next() - sdk.wq_lba;
    if (done <= sdk.wq_n) {
        sdk.wq_lba += done;
        sdk.wq_n -= done;
    }
    e = sd_ws_err();
    if (e && !sdk.w_err)
        sdk.w_err = e;
    if (sd_stream_mode() != SDS_WRITE)
        sdk.w_stream = 0;
}

static void sdk_w_close(void)              /* the write stream ended on purpose: an error then is a real one */
{
    int r;
    if (sd_stream_mode() != SDS_WRITE)
        return;
    if ((r = sd_stream_close()) != 0 && !sdk.w_err)
        sdk.w_err = r;
    sdk_w_settle();
}

static int sdk_w_plain(void)               /* the queue written plainly, a block at a time (with retries) */
{
    while (sdk.wq_n) {
        if (sd_write(sdk.wq_lba, sdk_wb[sdk.wq_lba % sdk_nwb], 1)) {
            if (!sdk.w_err)
                sdk.w_err = SD_E_WRITE;
            return -1;
        }
        sdk.wq_lba++;
        sdk.wq_n--;
    }
    return 0;
}

static int sdk_w_step(void)                /* one step of the queue's writing: 1 did something, 0 nothing, < 0 error */
{
    int r;
    sdk_w_settle();
    if (sdk.w_err)
        return -1;
    if (!sdk.wq_n)
        return 0;
    if (sdk.wq_lba >= sdk.near || sdk.w_plain) {   /* the card's end, or after a stream's trouble: plainly */
        sdk_w_close();
        if (sdk.w_err)
            return -1;
        return sdk_w_plain() ? -1 : 1;
    }
    if (sd_stream_mode() != SDS_WRITE || sd_ws_next() != sdk.wq_lba) {   /* (a block in flight is still the head) */
        sdk_w_close();
        if (sdk.w_err)
            return -1;
        if (sd_ws_open(sdk.wq_lba)) {
            sdk.w_plain = 1;
            return 1;
        }
        sdk.w_stream = 1;
        return 1;
    }
    if (SD_W_INFLIGHT()) {
        if (!sd_ws_poll())
            return 0;
        if (sd_ws_finish()) {              /* refused: the stream ended by CMD12, the block still queued */
            sd_ws_err();                   /* (that close's error is this refusal's) */
            sdk.w_plain = 1;
        }
        sdk_w_settle();
        return 1;
    }
    r = sd_ws_ready();
    if (r < 0) {                           /* stuck busy after a block counted written */
        sdk.w_err = r;
        sdk_w_settle();
        return -1;
    }
    if (!r)
        return 0;
    sd_ws_start(sdk_wb[sdk.wq_lba % sdk_nwb]);
    return 1;
}

static int sdk_w_drain(void)               /* every write on the card, the stream ended: 0, or -1 a write failed */
{
    int r;
    uint32_t t0 = fm1_ms;
    while (sdk.wq_n && sdk_w_step() >= 0)
        if (fm1_ms - t0 > 1500u) {      /* (a DMA that never ends: the stream given up, the rest plainly) */
            sdk.w_plain = 1;
            break;
        }
    sdk_w_close();
    sdk.w_stream = 0;
    if (sdk.wq_n && !sdk.w_err)            /* (what the stream left: plainly) */
        sdk_w_plain();
    r = sdk.w_err || sdk.wq_n ? -1 : 0;
    sdk.w_err = 0;
    sdk.w_plain = 0;
    sdk.wq_n = 0;
    return r;
}

/* ---- reads: a ring, fed by the read stream ---- */
static void sdk_r_stop(void)
{
    if (sd_stream_mode() == SDS_READ)
        sd_stream_close();
    sdk.r_dma = 0;
    sdk.ra_n = 0;
}

static void sdk_r_failed(void) { sdk.r_bad = fm1_ms | 1u; }   /* (0: none) */
static int sdk_r_plain(void)               /* a stream failed lately: plain reads, which retry and slow the clock */
{
    if (sdk.r_bad && fm1_ms - sdk.r_bad >= 1000u)
        sdk.r_bad = 0;
    return sdk.r_bad != 0;
}

static int sdk_r_step(void)                /* one step of read-ahead: 1 did something */
{
    uint32_t at = sdk.ra_lba + sdk.ra_n;
    if (sdk.r_dma) {
        if (sd_stream_mode() != SDS_READ) {   /* ended for the LCD: the block in flight dropped */
            sdk.r_dma = 0;
            return 1;
        }
        if (!sd_rs_poll())
            return 0;
        sdk.r_dma = 0;
        if (!sd_rs_finish())
            sdk.ra_n++;
        else
            sdk_r_failed();
        return 1;
    }
    if (!sdk.ra_n || sdk.ra_n >= sdk_nra || at >= sdk.near || fm1_ms - sdk.r_touch >= 50u)
        return 0;                          /* (none while the computer is quiet) */
    if (sdk_r_plain() || ((sd_stream_mode() != SDS_READ || sd_rs_next() != at) && sd_rs_open(at)))
        return sdk.ra_n + SDK_CHUNK <= sdk_nra && sdk_fill(SDK_CHUNK) > 0;   /* no stream: plainly */
    if (sd_rs_start(sdk_ra[at % sdk_nra])) {
        sdk_r_failed();
        return 1;
    }
    sdk.r_dma = 1;
    return 1;
}

static const uint8_t *sdk_read(uint32_t lba)
{
    sdk.r_touch = fm1_ms;
    if (sdk.wq_n || sd_stream_mode() == SDS_WRITE)
        sdk_w_drain();                     /* (its error is the WRITE's: already answered or to be) */
    if (lba - sdk.ra_lba < sdk.ra_n) {     /* in the ring: the blocks before it let go */
        sdk.ra_n -= lba - sdk.ra_lba;
        sdk.ra_lba = lba;
        return sdk_ra[lba % sdk_nra];
    }
    if (sdk.r_dma && lba == sdk.ra_lba + sdk.ra_n && sd_stream_mode() == SDS_READ) {   /* on its way: waited for */
        sdk.r_dma = 0;
        if (!sd_rs_finish()) {
            sdk.ra_n++;
            sdk.ra_n -= lba - sdk.ra_lba;
            sdk.ra_lba = lba;
            return sdk_ra[lba % sdk_nra];
        }
        sdk_r_failed();
    }
    sdk_r_stop();                          /* a miss: from here */
    sdk.ra_lba = lba;
    if (lba < sdk.near && !sdk_r_plain() && !sd_rs_open(lba)) {
        if (!sd_rs_start(sdk_ra[lba % sdk_nra]) && !sd_rs_finish()) {
            sdk.ra_n = 1;
            return sdk_ra[lba % sdk_nra];
        }
        sdk_r_failed();
    }
    if (sdk_fill(lba < sdk.near ? SDK_CHUNK : 1) <= 0)   /* no stream: plainly, with retries */
        return 0;                          /* (disk mode sends zeros: sd_read has tried 4 times) */
    return sdk_ra[lba % sdk_nra];
}

static int sdk_write(uint32_t lba, const uint8_t *b)
{
    uint32_t i, t0;
    sdk.w_touch = fm1_ms;
    if (sdk.ra_n || sdk.r_dma)
        sdk_r_stop();                      /* read ahead before this write: stale */
    if (sdk.wq_n && lba != sdk.wq_lba + sdk.wq_n && sdk_w_drain())
        return -1;
    for (t0 = fm1_ms; sdk.wq_n == sdk_nwb; )   /* full: the oldest out first (1.5 s at most) */
        if (sdk_w_step() < 0 || fm1_ms - t0 > 1500u)
            break;
    if (sdk.wq_n == sdk_nwb)
        return -1;
    if (!sdk.wq_n)
        sdk.wq_lba = lba;
    for (i = 0; i < 512u; i++)
        sdk_wb[lba % sdk_nwb][i] = b[i];
    sdk.wq_n++;
    sdk_w_step();                          /* moving */
    return 0;
}

static void sdk_work(void)                 /* while disk mode waits on USB: a step of the writes, else the reads */
{
    if (sdk.wq_n || sd_stream_mode() == SDS_WRITE)
        sdk_w_step();
    else
        sdk_r_step();
}

static int sdk_sync(void) { return sdk_w_drain(); }
static void sdk_flush(void) { sdk_w_drain(); }

static uint32_t sdk_gen;                   /* the card's number as the drive's medium: another each card found */
static int sdk_present(void) { return sd_state() == 1 ? (int)sdk_gen : 0; }
static uint32_t sdk_blocks;                /* the card's 512-byte blocks */
static uint32_t sdk_probe_t;               /* fm1_ms of the last look for a card, while it's lost */

static void sdk_reset(void)                /* a card (started), as the drive's medium: nothing held, its size */
{
    uint32_t end = sd_sectors();
    if (++sdk_gen > 0x7FFFFFFFu)
        sdk_gen = 1;
    memset(&sdk, 0, sizeof sdk);
    sdk.near = end > SDK_NEAR_END ? end - SDK_NEAR_END : 0;
    sdk_blocks = end;
}

/* the drive's medium ready (the card started, nothing of FatFs's open: card.c unmounts first), its buffers given
 * (n blocks each way, in RAM SPI1's DMA reaches): 0, or -1 no card */
static int sdk_begin(uint8_t *ra, uint8_t *wb, uint32_t n)
{
    sdk_ra = (uint8_t (*)[512])(void *)ra;
    sdk_wb = (uint8_t (*)[512])(void *)wb;
    sdk_nra = sdk_nwb = n;
    if (!sd_sectors() && sd_card_start())
        return -1;
    sdk_reset();
    return 0;
}

/* the main loop, while the drive is on (card.c): the computer's commands (msc.c), the card looked after between them.
 * A stream left open ends here: the panel draws next (lcd.c's transfers never meet one) */
static int msc_poll(void);
static int sdk_poll(void)
{
    int r = msc_poll(), k;
    if (sd_state() != 1) {                 /* the card lost (pulled): looked for every 2 s; the computer hears "no
                                            * medium" meanwhile, then "medium changed" (sdk_present) */
        if (fm1_ms - sdk_probe_t >= 2000u) {
            sdk_probe_t = fm1_ms;
            if (!sd_card_start())
                sdk_reset();
        }
        return r;
    }
    if (!sdk.wq_n && fm1_ms - sdk.r_touch >= 1000u && fm1_ms - sdk.w_touch >= 1000u &&
        fm1_ms - sdk_probe_t >= 1000u) {   /* quiet a second: the card still there? (no card-detect line) */
        sdk_probe_t = fm1_ms;
        if (!sd_card_check())
            return r;                      /* lost: "no medium" from now (sdk_present) */
    }
    if (r == MSC_MOUNTED)                  /* between transfers: the streams moved on, a few steps */
        for (k = 0; k < 64; k++) {
            if (sdk.wq_n || sd_stream_mode() == SDS_WRITE) {
                if (sdk_w_step() <= 0)
                    break;
            } else if (sdk_r_step() <= 0)
                break;
        }
    if (sdk.wq_n || sd_stream_mode() == SDS_WRITE)
        (void)sdk_w_drain();               /* (the writes on the card before the panel takes the bus) */
    sdk_r_stop();
    return r;
}
