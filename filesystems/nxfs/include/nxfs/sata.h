/*
 * sata.h - SATA Storage Support (STEP 3.2)
 *
 * AHCI/SATA block device driver.
 */

#ifndef NXFS_SATA_H
#define NXFS_SATA_H

#include "nxfs_types.h"
#include "block.h"

/* AHCI register offsets */
#define AHCI_CAP           0x00
#define AHCI_GHC           0x04
#define AHCI_IS            0x08
#define AHCI_PI            0x0C
#define AHCI_CMD           0x18
#define AHCI_CMD_LIST_BASE 0x28
#define AHCI_RFIS_BASE     0x30
#define AHCI_PORT_CMD      0x118
#define AHCI_PORT_TFD      0x120
#define AHCI_PORT_SIG      0x124
#define AHCI_PORT_SSTS     0x128
#define AHCI_PORT_SCTL     0x12C
#define AHCI_PORT_IS       0x130
#define AHCI_PORT_IE       0x134
#define AHCI_PORT_CMD_ADDR 0x138
#define AHCI_PORT_CMD_DATA 0x13C
#define AHCI_PORT_LST_ADDR 0x158

/* SATA device info */
typedef struct {
    uint8_t     port;
    uint8_t     port_multiplier;
    uint16_t    vendor_id;
    uint16_t    device_id;
    char        model[41];
    char        serial[21];
    uint64_t    sectors;
    uint32_t    sector_size;
    nxfs_bool_t online;
} nxfs_sata_device_t;

/* SATA operations */
nxfs_status_t nxfs_sata_init(void *ahci_base);
nxfs_status_t nxfs_sata_scan(nxfs_block_device_t *devices, uint32_t max_devices);
nxfs_status_t nxfs_sata_read_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                      uint32_t count, void *buf);
nxfs_status_t nxfs_sata_write_sectors(nxfs_block_device_t *dev, nxfs_lba_t lba,
                                       uint32_t count, const void *buf);

#endif /* NXFS_SATA_H */
