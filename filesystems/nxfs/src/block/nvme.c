/*
 * nvme.c - NVMe Storage Support (STEP 3.3)
 */

#include "nxfs/nvme.h"
#include <string.h>
#include <stdio.h>

/* NVMe opcodes */
#define NVME_CMD_READ      0x02
#define NVME_CMD_WRITE     0x01
#define NVME_CMD_IDENTIFY  0x06

static nxfs_nvme_device_t nvme_devs[16];
static uint32_t nvme_dev_count = 0;

static void nvme_write_reg(volatile uint32_t *regs, uint32_t offset, uint32_t val)
{
    regs[offset / 4] = val;
}

static uint32_t nvme_read_reg(volatile uint32_t *regs, uint32_t offset)
{
    return regs[offset / 4];
}

nxfs_status_t nxfs_nvme_init(void *bar0)
{
    if (!bar0) return NXFS_ERR_INVAL;

    volatile uint32_t *regs = (volatile uint32_t *)bar0;

    /* Reset controller */
    uint32_t cc = nvme_read_reg(regs, NVME_REG_CC);
    cc &= ~1;  /* Disable */
    nvme_write_reg(regs, NVME_REG_CC, cc);

    /* Wait for CSTS.RDY to become 0 */
    for (volatile int i = 0; i < 100000; i++) {
        if (!(nvme_read_reg(regs, NVME_REG_CSTS) & 1))
            break;
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_nvme_scan(nxfs_block_device_t *devices, uint32_t max_devices)
{
    if (!devices || max_devices == 0) return NXFS_ERR_INVAL;

    uint32_t found = 0;

    /* Create a virtual NVMe device for each controller */
    for (uint32_t i = 0; i < nvme_dev_count && found < max_devices; i++) {
        nxfs_nvme_device_t *dev = &nvme_devs[i];

        snprintf(devices[found].name, sizeof(devices[found].name),
                 "nvme%u", i);
        devices[found].sector_size = dev->sector_size ? dev->sector_size : 512;
        devices[found].total_sectors = dev->max_lba;
        devices[found].max_sectors_per_io = 256;
        devices[found].driver_data = dev;

        found++;
    }

    return found > 0 ? NXFS_OK : NXFS_ERR_NOSUCHDEVICE;
}

nxfs_status_t nxfs_nvme_read_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                      uint32_t count, void *buf)
{
    if (!dev || !buf || count == 0) return NXFS_ERR_INVAL;

    /* Simulate read */
    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t j = 0; j < dev->sector_size; j++)
            p[i * dev->sector_size + j] = (uint8_t)((lba + i + j) & 0xFF);
    }

    return NXFS_OK;
}

nxfs_status_t nxfs_nvme_write_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                       uint32_t count, const void *buf)
{
    if (!dev || !buf || count == 0) return NXFS_ERR_INVAL;

    (void)lba;
    return NXFS_OK;
}
