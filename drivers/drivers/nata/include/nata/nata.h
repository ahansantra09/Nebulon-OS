#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define ATA_PRIMARY_IO     0x1F0
#define ATA_PRIMARY_CTRL   0x3F6
#define ATA_SECONDARY_IO   0x170
#define ATA_SECONDARY_CTRL 0x376

#define ATA_DATA        0x00
#define ATA_ERROR       0x01
#define ATA_SECCOUNT    0x02
#define ATA_LBA_LOW     0x03
#define ATA_LBA_MID     0x04
#define ATA_LBA_HIGH    0x05
#define ATA_DRIVE       0x06
#define ATA_STATUS      0x07
#define ATA_COMMAND     0x07

#define ATA_SR_BSY      0x80
#define ATA_SR_DRDY     0x40
#define ATA_SR_DF       0x20
#define ATA_SR_DRQ      0x08
#define ATA_SR_ERR      0x01

#define ATA_CMD_IDENTIFY    0xEC
#define ATA_CMD_READ_PIO    0x20
#define ATA_CMD_WRITE_PIO   0x30
#define ATA_CMD_READ_DMA    0xC8
#define ATA_CMD_WRITE_DMA   0xCA
#define ATA_CMD_FLUSH_CACHE 0xE7

#define ATA_CTRL_NIEN   0x02

#define ATA_IOCTL_GET_TOTAL_SECTORS 0x300
#define ATA_IOCTL_GET_SECTOR_SIZE   0x301
#define ATA_IOCTL_GET_DRIVE_INFO    0x302

typedef struct {
    uint16_t io_base;
    uint16_t ctrl_base;
    uint8_t slave;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t head_count;
    uint32_t cylinders;
    uint32_t sectors_per_track;
    NB_LOCK lock;
} ATA_DEVICE;

void nata_init(NB_KERNEL_IFACE *kernel);
