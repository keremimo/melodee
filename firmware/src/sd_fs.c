/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Julius Vitkauskas
 * Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio) */
/* The SD card's files (MELODEE_SD), from fm1-base's lib/sd_fs.c (94bfb85): FatFs (firmware/lib/fatfs: ChaN's, its own
 * licence, LICENSE.txt there; ffconf.h the settings: long names in UTF-8, fast seek, one shared sector window, no
 * clock) on the card layer (sd.c). One volume, drive "", mounted by sd_mount. Main loop only (sd.c). */
#define FF_BUF_ATTR __attribute__((section(".pool")))
#include "../lib/fatfs/ff.h"
#include "../lib/fatfs/diskio.h"

static FATFS sd_fs PLAT_POOL;              /* the volume, with its sector window (FF_FS_TINY: the files share it) */
static uint8_t sd_mounted;

DSTATUS disk_status(BYTE pdrv) { return pdrv || sd_sectors() == 0 ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE pdrv) { return disk_status(pdrv); }   /* the card is sd_mount's */

DRESULT disk_read(BYTE pdrv, BYTE *buf, LBA_t sector, UINT n)
{
    if (disk_status(pdrv))
        return RES_NOTRDY;
    return sd_read((uint32_t)sector, buf, n) ? RES_ERROR : RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buf, LBA_t sector, UINT n)
{
    if (disk_status(pdrv))
        return RES_NOTRDY;
    return sd_write((uint32_t)sector, buf, n) ? RES_ERROR : RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buf)
{
    if (disk_status(pdrv))
        return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:                        /* nothing held: every write is on the card when it returns */
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buf = sd_sectors();
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buf = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buf = 1;
        return RES_OK;
    }
    return RES_PARERR;
}

/* the card found, started and its FAT mounted: 0; SD_E_NOFS when the card works but has no FAT; another SD_E_* */
static int sd_mount(void)
{
    int rc;
    if (sd_mounted) {
        f_mount(0, "", 0);
        sd_mounted = 0;
    }
    rc = sd_card_start();
    if (rc)
        return rc;
    if (f_mount(&sd_fs, "", 1) != FR_OK)
        return SD_E_NOFS;
    sd_mounted = 1;
    return 0;
}

static void sd_unmount(void)
{
    if (sd_mounted)
        f_mount(0, "", 0);
    sd_mounted = 0;
    sd_card_stop();
}

#include "../lib/fatfs/ff.c"
#include "../lib/fatfs/ffunicode.c"
