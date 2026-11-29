/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Julius Vitkauskas — disk mode at the host's pace (usb_msc_pump)
 * Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* GLO > CARD's USB drive (msc.c, after this file): the FM-1 as the card's reader, nothing else on the bus meanwhile:
 * one interface, mass storage (SCSI transparent, bulk-only) on EP1 bulk both ways, its own bcdDevice (a changed device to
 * the computer) and a serial number (the bulk-only transport asks for one). From felucca-bsp usb.c's disk mode
 * (FELUCCA_MSC, 7a9d4da: EP3 there; here EP1, MIDI's, whose buffers and set-up it borrows). EP1's packets move in the
 * TIMER5 poll and, while a transfer waits on them, from the main loop (usb_msc_pump) */
#define MSI_N 1024u                                     /* the host's bytes not yet taken (two blocks) */
static uint8_t *msc_in;                                 /* (the drive's arena block's tail: card.c card_drive_on) */
static volatile uint32_t msi_w, msi_r;
static const uint8_t *volatile msc_tx_p;
static volatile uint32_t msc_tx_n;                      /* bytes of the segment still to send */
static volatile uint8_t msc_rx_pend, msc_resets;
static volatile uint8_t usb_msc_on;                     /* presented as a drive (read by the TIMER5 ISR) */
static const uint8_t DEV_DESC_MSC[18] = {18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x09, 0x12, 0x01, 0x00, 0x00, 0x0D, 1, 2, 3, 1};
static const uint8_t CFG_DESC_MSC[32] = {9, 2, 32, 0, 1, 1, 0, 0x80, 50,
                                         9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,   /* mass storage, SCSI, bulk-only */
                                         7, 5, 0x01, 2, 64, 0, 0,              /* EP1 OUT bulk */
                                         7, 5, 0x81, 2, 64, 0, 0};             /* EP1 IN bulk */
static const uint8_t STR3_MSC[] = {26, 3, '0', 0, '0', 0, '0', 0, '0', 0, 'M', 0, 'E', 0, 'L', 0, 'C', 0, 'A', 0, 'R', 0,
                                   'D', 0, '1', 0};
static void sie_wr(uint32_t r, uint32_t v);            /* usb.c */
static uint32_t sie_rd(uint32_t r);
#if MELODEE_USB_AUDIO
static void ua_hw_stop(void);                          /* usb_audio.c */
#endif
static void msc_ep1_rx(void)                            /* leaves the packet (NAK) while the ring is too full */
{
    uint32_t csr, n, i;
    sie_wr(S_INDEX, 1);
    csr = sie_rd(S_RXCSR1);                             /* (RxPktRdy first: the rest only with a packet there) */
    if (!(csr & 1u)) {
        msc_rx_pend = 0;
        return;
    }
    csr |= sie_rd(S_RXCSR2) << 8;
    n = sie_rd(S_RXCOUNT1);                             /* (64 at most: RXCOUNT2 is 0) */
    if (n > 64u)
        n = 64u;
    if (MSI_N - (msi_w - msi_r) < n)
        return;                                         /* rx_pend stays: retried next poll */
    msc_rx_pend = 0;
    fm1_usb_rx_sync();
    for (i = 0; i < n; i++)
        msc_in[(msi_w + i) % MSI_N] = ep1rx[i];
    RING_PUBLISH();
    msi_w += n;
    csr = (csr & ~0x164u) | 0x10u;
    sie_wr(S_RXCSR1, csr & 0xFFu);
    sie_wr(S_RXCSR2, csr >> 8);
}
static void msc_ep1_tx(void)                            /* the segment's next packet, once the last one is gone */
{
    uint32_t csr, n, i;
    const uint8_t *p = msc_tx_p;
    if (!msc_tx_n)
        return;
    sie_wr(S_INDEX, 1);
    csr = sie_rd(S_TXCSR1);
    if (csr & 0x01u)
        return;
    if (csr & 0x80u)
        sie_wr(S_TXCSR1, csr & ~0x80u);
    n = msc_tx_n > 64u ? 64u : msc_tx_n;
    for (i = 0; i < n; i++)
        ep1tx[i] = p[i];
    fm1_usb_ep_send(1, ep1tx, n);
    sie_wr(S_TXCSR1, (csr & ~0x80u) | 0x01u);
    msc_tx_p = p + n;
    RING_PUBLISH();
    msc_tx_n -= n;
}
/* the main loop's side of the drive (msc.c) */
static int usb_msc_ready(void) { return usb_msc_on && usb.up && usb.config == 1u; }
static uint32_t usb_msc_avail(void) { return msi_w - msi_r; }
static uint32_t usb_msc_read(uint8_t *d, uint32_t max)  /* bytes from the host (bulk OUT), at most max */
{
    uint32_t n = msi_w - msi_r, i;
    if (n > max)
        n = max;
    for (i = 0; i < n; i++)
        d[i] = msc_in[(msi_r + i) % MSI_N];
    RING_PUBLISH();
    msi_r += n;
    return n;
}
static int usb_msc_busy(void) { return msc_tx_n != 0; }
static int usb_msc_send(const uint8_t *p, uint32_t n)   /* a segment to the host (p kept until !usb_msc_busy) */
{
    if (msc_tx_n || !n)
        return -1;
    msc_tx_p = p;
    RING_PUBLISH();
    msc_tx_n = n;
    return 0;
}
static uint32_t usb_msc_resets(void) { return msc_resets; }
/* EP1's packets moved now from the main loop, in or out, as the endpoint takes them: the 2 kHz poll alone moves one
 * 64-byte packet each way a tick (128 KB/s at most). The interrupts off around it: the poll uses the same SIE index */
static void usb_msc_pump(uint32_t out)                  /* out: the host's packets taken, else ours sent */
{
    if (!usb_msc_ready())
        return;
    fm1_irq_off();
    if (out)
        msc_ep1_rx();
    else
        msc_ep1_tx();
    fm1_irq_on();
}
/* present the FM-1 as the card's drive (on) or as itself (off): main loop. A change while attached drops off the bus;
 * usb_retry attaches again within a second with the other descriptors */
static void usb_msc_switch(uint32_t on)
{
    on = on != 0;
    if (on == usb_msc_on)
        return;
    if (usb.up) {
        usb.up = 0;                                     /* usb_poll (TIMER5) stops before the SIE goes */
        RING_PUBLISH();
        fm1_usb_off();
        usb.retry_ms = fm1_ms;
    }
#if MELODEE_USB_AUDIO
    ua_hw_stop();
#endif
    usb.config = 0;
    msi_r = msi_w;
    msc_tx_n = 0;
    msc_rx_pend = 0;
    usb_msc_on = (uint8_t)on;
}
