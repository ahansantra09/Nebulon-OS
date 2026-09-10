/*
 * nvme.h - NVMe Storage Support (STEP 3.3)
 *
 * NVMe block device driver.
 */

#ifndef NXFS_NVME_H
#define NXFS_NVME_H

#include "nxfs_types.h"
#include "block.h"

/* NVMe register offsets */
#define NVME_REG_CAP       0x00
#define NVME_REG_VS        0x08
#define NVME_REG_INTMS     0x0C
#define NVME_REG_INTMC     0x10
#define NVME_REG_CC        0x14
#define NVME_REG_CSTS      0x1C
#define NVME_REG_AQA       0x24
#define NVME_REG_ASQ       0x28
#define NVME_REG_ACQ       0x30

/* NVMe submission queue entry */
typedef struct {
    uint8_t  opcode;
    uint8_t  flags;
    uint16_t cid;
    uint32_t nsid;
    uint64_t reserved;
    uint64_t mptr;
    uint16_t prp1;
    uint16_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} nvme_cmd_t;

/* NVMe completion queue entry */
typedef struct {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
} nvme_completion_t;

/* NVMe device info */
typedef struct {
    volatile uint32_t  *regs;
    uint32_t            ns_count;
    char                model[41];
    char                serial[21];
    uint64_t            max_lba;
    uint32_t            sector_size;
    nxfs_bool_t         online;
} nxfs_nvme_device_t;

/* NVMe operations */
nxfs_status_t nxfs_nvme_init(void *bar0);
nxfs_status_t nxfs_nvme_scan(nxfs_block_device_t *devices, uint32_t max_devices);
nxfs_status_t nxfs_nvme_read_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                      uint32_t count, void *buf);
nxfs_status_t nxfs_nvme_write_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                       uint32_t count, const void *buf);

#endif /* NXFS_NVME_H */
