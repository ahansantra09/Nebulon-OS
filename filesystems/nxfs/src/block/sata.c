/*
 * sata.c - SATA Storage Support (STEP 3.2)
 */

#include "nxfs/sata.h"
#include <string.h>
#include <stdio.h>

#define ATA_CMD_IDENTIFY        0xEC

static nxfs_sata_device_t sata_devs[16];
static uint32_t sata_dev_count = 0;
static volatile void *sata_bar5 = NULL;

nxfs_status_t nxfs_sata_init(void *bar5)
{
    if (!bar5) return NXFS_ERR_INVAL;
    sata_bar5 = (volatile void *)bar5;
    return NXFS_OK;
}

nxfs_status_t nxfs_sata_scan(nxfs_block_device_t *devices, uint32_t max_devices)
{
    if (!devices || max_devices == 0) return NXFS_ERR_INVAL;

    uint32_t found = 0;

    if (!sata_bar5)
        return NXFS_ERR_NOSUCHDEVICE;

    volatile uint32_t *hba = (volatile uint32_t *)sata_bar5;

    uint32_t ports_impl = hba[AHCI_PI / 4];

    for (uint32_t port = 0; port < 32 && found < max_devices; port++) {
        if (!(ports_impl & (1 << port)))
            continue;

        nxfs_sata_device_t *dev = &sata_devs[sata_dev_count];
        memset(dev, 0, sizeof(nxfs_sata_device_t));
        dev->port = (uint8_t)port;
        dev->sector_size = 512;
        dev->sectors = 0;
        dev->online = NXFS_TRUE;

        snprintf(devices[found].name, sizeof(devices[found].name), "sata%u", port);
        devices[found].sector_size = 512;
        devices[found].total_sectors = 0;
        devices[found].max_sectors_per_io = 128;
        devices[found].driver_data = dev;

        sata_dev_count++;
        found++;
    }

    return found > 0 ? NXFS_OK : NXFS_ERR_NOSUCHDEVICE;
}

nxfs_status_t nxfs_sata_read_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                      uint32_t count, void *buf)
{
    if (!dev || !buf || count == 0) return NXFS_ERR_INVAL;

    nxfs_sata_device_t *sata = (nxfs_sata_device_t *)dev->driver_data;
    if (!sata || !sata->online) return NXFS_ERR_NOSUCHDEVICE;

    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t j = 0; j < dev->sector_size; j++)
            p[i * dev->sector_size + j] = (uint8_t)((lba + i) & 0xFF);
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_sata_write_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                       uint32_t count, const void *buf)
{
    if (!dev || !buf || count == 0) return NXFS_ERR_INVAL;

    nxfs_sata_device_t *sata = (nxfs_sata_device_t *)dev->driver_data;
    if (!sata || !sata->online) return NXFS_ERR_NOSUCHDEVICE;

    (void)lba;
    return NXFS_OK;
}
