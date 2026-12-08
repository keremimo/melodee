/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* SAMPLER's kits (KIT 1..8, values 9..16): its data records (mod_abi3.h host 6: the firmware keeps them in the pool,
 * rec_store.c). A kit is up to sixteen pad records, one take each, of any length the free store allows (a take never
 * copies the other pads, so one take may fill the whole store), and the kit's name in a record of the host's (none:
 * "KIT n"). SAMPLER writes a pad record while its take is recorded (kit_take_core.c, drum_enc.c through the host's take
 * calls), checks one (kit_store.c drk_pad_check: rec_check) and plays it (drum_real.c), reading the host's list of its
 * sectors in place. Outside the device a kit travels whole (the editor's backup objects 92..99, a .mel file, the web's
 * kit maker): drk_box_t, then its pad records in pad order. */
#pragma once
/* A pad record: this header at the start of its first sector's payload, then the take's slices, two little-endian
 * 32-bit words each, the high one first. Slice k of the payload is at payload byte 8 k (the header's bytes are its
 * first slices): a sector's 4,056 payload bytes hold 507 slices, so none straddles; in flash they sit in two runs, 476
 * from byte 32, then the 8-byte guard at 0xF00 (storage.c: erased), then 31. */
#define DRK_PAD_MAGIC 0x32444150u               /* PAD2 */
#define DRK_NPAD 16u                             /* a kit's pads (the 808's sixteen: drum_map.c) */
#define DRK_NAMELEN 5u                           /* the card's value: a name never cut short */
#define DRK_SECBYTES 4056u                       /* a list record's payload per sector (storage.c ST_LIN_PAYLOAD_MAX) */
#define DRK_SECOFF 32u                           /* where it starts (ST_POOL_PAYLOAD_OFF) */
#define DRK_SECSLICES (DRK_SECBYTES / 8u)        /* 507 */
#define DRK_RUN0 476u                            /* the slices before the guard (storage.c ST_RUN0 / 8) */
#define DRK_SLOTS (DRK_SECSLICES + 1u)           /* 8-byte places from byte 32 to the sector's end, the guard's one too */
/* slice j of a sector: its words from the sector's payload start (the guard's place skipped) */
#define DRK_SLOT(j) (2u * ((j) + ((j) >= DRK_RUN0)))
#define DRK_CODEC_LMS 0u                         /* drk_pad_t.codec: drum_enc.c's slices (the only one so far) */
typedef struct {
    uint32_t magic;                              /* DRK_PAD_MAGIC */
    uint16_t bytes;                              /* this header's bytes: the take's slices begin there (DRK_PAD_BYTES) */
    uint8_t pad, codec;                          /* the pad it was recorded for (0..15); DRK_CODEC_* */
    uint32_t n;                                  /* the take's samples */
    uint32_t loop_at, loop_slice;                /* the sample its tail loops back to (0: one shot), that sample's slice
                                                  * (from the take's first) */
    uint16_t inc;                                /* samples per output sample, Q15 (32768: 44.1 kHz, 16384: 22.05) */
    uint16_t gain;                               /* the take's level to full scale, Q10 (Record kit: its peak's) */
    uint16_t out, ms, pivot;                     /* the pad's level (Q12); -40 dB time (ms; 0: held to its end); TONE's Hz */
    int8_t st, tone;                             /* semitones; TONE's offset, as a knob's */
    uint8_t dark, rsv[7];                        /* a looped tail's darkening per block (Q12) */
    int32_t loop[8];                             /* the predictor at the loop (h, w) */
} drk_pad_t;
_Static_assert(sizeof(drk_pad_t) == 72u && __builtin_offsetof(drk_pad_t, loop) == 40u, "a pad record's header");
#define DRK_PAD_BYTES ((uint32_t)sizeof(drk_pad_t))
#define DRK_FIRST (DRK_PAD_BYTES / 8u)           /* a PAD2 take's first slice */
/* A PAD3 record (SAMPLER 3: Keys, loops, trims, edits): the PAD2 header, then drk_padx_t, then the slices (its first:
 * DRK_FIRST3). A PAD2 record reads as a Drums pad with no trim and no loop of its own (its looped tail, loop_at, as
 * ever). In a PAD3 record loop_at / loop_slice / loop[] are the sustain loop's start (any slice's first sample, the
 * predictor there), lend its end (a sample past it, at most tend), and it loops only with lmode on: while the key is
 * held on a Keys pad (then on to tend), as a tail on a Drums pad. The take plays from tstart (a slice's first sample,
 * tslice, the predictor there: th, tw) to tend (exclusive). Written by Record kit's sound sheet (kit_take.c rec_par:
 * the host's rec_edit) and by the on-device edits (trim, gain) */
#define DRK_PAD3_MAGIC 0x33444150u              /* PAD3 */
enum { DRK_MODE_DRUMS, DRK_MODE_KEYS };          /* drk_padx_t.mode: a Keys pad is a key zone; a kit with one plays Keys */
enum { DRK_LOOP_OFF, DRK_LOOP_FWD };
typedef struct {
    uint8_t mode, root, lo, hi;                  /* DRK_MODE_*; the key the take sounds at its own pitch; the zone's keys
                                                  * (lo..hi: the keys it may play; of the zones a key is in, the nearest
                                                  * root plays it; in none: the nearest root of all) */
    uint8_t lmode, rsv0;                         /* DRK_LOOP_* */
    uint16_t att, dec;                           /* Keys: attack (ms, linear), decay to sustain (ms to -60 dB) */
    uint16_t sus, rel;                           /* sustain (0..1000: its level, x 0.001), release (ms to -60 dB) */
    uint16_t rsv1;
    uint32_t lend;                               /* the loop's end (sample, exclusive) */
    uint32_t tstart, tslice, tend;               /* the trim: its first sample (a slice's first), that slice (from the
                                                  * take's first), its end (exclusive, <= n) */
    int16_t th[4];                               /* the predictor at tstart (h, then w) */
    int32_t tw[4];
} drk_padx_t;
typedef struct {
    drk_pad_t b;
    drk_padx_t x;
} drk_pad3_t;
_Static_assert(sizeof(drk_padx_t) == 56u && sizeof(drk_pad3_t) == 128u && !(sizeof(drk_pad3_t) & 7u), "a PAD3 header");
#define DRK_PAD3_BYTES ((uint32_t)sizeof(drk_pad3_t))
#define DRK_FIRST3 (DRK_PAD3_BYTES / 8u)
#define DRK_ATT_MAX 10000u
#define DRK_ENV_MAX 30000u
static inline int drk_v3(const drk_pad_t *H) { return H->magic == DRK_PAD3_MAGIC; }
static inline const drk_padx_t *drk_x(const drk_pad_t *H) { return &((const drk_pad3_t *)(const void *)H)->x; }
/* the take's first slice in the record (its header's) */
static inline uint32_t drk_first(const drk_pad_t *H) { return (uint32_t)H->bytes / 8u; }
/* the PAD2 defaults of a PAD3 header's own fields: Drums, root C4, every key, no loop, the whole take, a plain ADSR */
static inline void drk_x_init(drk_padx_t *x, uint32_t n)
{
    __typeof__(&memset) volatile clear = memset;
    clear(x, 0, sizeof *x);
    x->root = 60; x->hi = 127;
    x->att = 2; x->dec = 0; x->sus = 1000; x->rel = 300;
    x->lend = n; x->tend = n;
    x->tw[2] = -(1 << 13); x->tw[3] = 1 << 14;   /* (the predictor as a take starts) */
}
/* a record's header as the player trusts it: 0, else 2 (not a pad record) or 4 (a field out of range) */
static inline int drk_pad_head(const drk_pad_t *H)
{
    uint32_t v3 = drk_v3(H);
    if ((H->magic != DRK_PAD_MAGIC && !v3) || H->bytes != (v3 ? DRK_PAD3_BYTES : DRK_PAD_BYTES) ||
        H->pad >= DRK_NPAD || H->codec != DRK_CODEC_LMS)
        return 2;
    if (!H->n || H->inc < 4096u || H->inc > 32768u || !H->gain || H->st < -24 || H->st > 24 ||
        H->tone < -64 || H->tone > 63 || H->out > 16384u || H->ms > 30000u || H->pivot < 20u || H->pivot > 20000u)
        return 4;
    if (!v3)
        return (H->loop_at ? H->loop_at >= H->n : H->loop_slice != 0) ? 4 : 0;
    const drk_padx_t *x = drk_x(H);
    if (x->mode > DRK_MODE_KEYS || x->root > 127u || x->lo > x->hi || x->hi > 127u || x->lmode > DRK_LOOP_FWD ||
        x->att > DRK_ATT_MAX || x->dec > DRK_ENV_MAX || x->sus > 1000u || x->rel > DRK_ENV_MAX ||
        x->tend > H->n || x->tstart >= x->tend || (!x->tstart && x->tslice) ||
        (x->lmode && (H->loop_at < x->tstart || H->loop_at >= x->lend || x->lend > x->tend)))
        return 4;
    return 0;
}
/* A kit's name: the host's record (rec_store.c, mod_schema.h rname / rnlen: DRK_NAMELEN characters at byte 8) */
#define DRK_NAME_MAGIC 0x4E54494Bu               /* KITN */
typedef struct {
    uint32_t magic, rsv;
    char name[12];                               /* DRK_NAMELEN characters at most, zeros after */
} drk_name_t;
/* A kit as one blob (KIT2): this head, then each pad's record in pad order, len[] bytes each (0: an empty pad) */
#define DRK_BOX_MAGIC 0x3254494Bu                /* KIT2 */
typedef struct {
    uint32_t magic;                              /* DRK_BOX_MAGIC */
    uint16_t bytes;                              /* this head's (DRK_BOX_BYTES) */
    uint8_t npad, rsv;                           /* DRK_NPAD */
    char name[12];                               /* as drk_name_t's (zeros: no name, "KIT n") */
    uint32_t len[DRK_NPAD];
    uint32_t rsv2;
} drk_box_t;
_Static_assert(sizeof(drk_box_t) == 88u && __builtin_offsetof(drk_box_t, name) == 8u &&
               __builtin_offsetof(drk_name_t, name) == 8u, "a kit's blob, its name where the name record has it");
#define DRK_BOX_BYTES ((uint32_t)sizeof(drk_box_t))

#ifndef DRK_CODEC_ONLY                           /* (web/kit builds the record's format and its decoder alone) */
/* The pad records' places (the host's data records, mod_rec_v3: pad record kit * 16 + pad, its sectors at
 * rec_list[at..at + n)), which the firmware sets in the main loop. drk_user_gen is odd while it changes them: the
 * audio side then plays nothing, and a part that took its pads under an older number stops reading their sectors
 * before a later save can erase them (the host waits two blocks). A host build's built-in engine reads the firmware's
 * own table (pads.h) */
_Static_assert(DK_NUSER <= MOD3_NREC && DRK_NPAD == MOD3_RPAD && DK_NCARD <= MOD3_NCKIT, "a user kit's pads are data records");
#if MOD_SIDE
#define drk_user mod_imp_rec
#define drk_list mod_imp_rec_list
#define drk_user_gen (*mod_imp_rec_gen)
#if DRK_CARD
#define drk_rings mod_imp_rings                  /* (host 7: 0, no card) */
#define drk_cpad mod_imp_cpad                    /* (host 7: card kits' heads, 0 no card) */
#else                                            /* (a build without the card: none, so its code folds away) */
#define drk_rings ((mod_rings_v3 *)0)
#define drk_cpad ((const mod_cpad_v3 *)0)
#endif
#define DRK_XIP(off) (mod_imp_rec_base + (off))
#else
#define drk_user rec_tab
#define drk_list rec_list
#define drk_user_gen rec_gen
#define drk_rings rec_rings
#define drk_cpad rec_cpad
#define DRK_XIP(off) (REC_BASE + (off))
#endif
#endif
/* a sector's payload by its 4 KB number */
#define DRK_SEC(s) ((const uint32_t *)(const void *)DRK_XIP((uint32_t)(s) * 4096u + DRK_SECOFF))

/* the codec (drum_enc.c encodes, drum_real.c decodes): samples per slice of each depth, the 16 scales, the levels */
static const uint8_t DRK_NS[4] = {58, 29, 19, 14};
static const uint16_t DRK_SF[16] = {1, 2, 3, 6, 11, 20, 36, 66, 120, 218, 398, 724, 1319, 2400, 4370, 7960};
static const int8_t DRK_LV[4][16] = {
    {5, -5},
    {3, -3, 10, -10},
    {3, -3, 10, -10, 18, -18, 28, -28},
    {2, -2, 6, -6, 10, -10, 14, -14, 18, -18, 22, -22, 26, -26, 30, -30},
};
