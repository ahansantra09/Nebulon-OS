#ifndef PATA_H
#define PATA_H
#include "nbdrv.h"
#define PATA_PRIMARY_CMD    0x1F0
#define PATA_PRIMARY_CTRL   0x3F6
#define PATA_SECONDARY_CMD  0x170
#define PATA_SECONDARY_CTRL 0x376
#define PATA_REG_DATA       0
#define PATA_REG_ERROR      1
#define PATA_REG_SECCOUNT   2
#define PATA_REG_LBA_LO     3
#define PATA_REG_LBA_MID    4
#define PATA_REG_LBA_HI     5
#define PATA_REG_DRIVE_HEAD 6
#define PATA_REG_STATUS     7
#define PATA_REG_COMMAND    7
#define PATA_STATUS_ERR     0x01
#define PATA_STATUS_DRQ     0x08
#define PATA_STATUS_SRV     0x10
#define PATA_STATUS_DF      0x20
#define PATA_STATUS_RDY     0x40
#define PATA_STATUS_BSY     0x80
#define PATA_CMD_READ_PIO      0x20
#define PATA_CMD_READ_PIO_EXT  0x24
#define PATA_CMD_WRITE_PIO     0x30
#define PATA_CMD_WRITE_PIO_EXT 0x34
#define PATA_CMD_IDENTIFY      0xEC
#define PATA_CMD_FLUSH         0xE7
#define PATA_CMD_FLUSH_EXT     0xEA
#define PATA_TIMEOUT 1000000
#define PATA_IOCTL_IDENTIFY       0x81030000
#define PATA_IOCTL_READ_SECTORS   0x81030004
#define PATA_IOCTL_WRITE_SECTORS  0x81030008
#define PATA_IOCTL_FLUSH          0x8103000C
#define PATA_IOCTL_GET_GEOMETRY   0x81030010
typedef struct {
    uint16_t base;
    uint16_t ctrl;
    int      present;
    uint64_t sectors;
    uint16_t sector_size;
    uint16_t heads;
    uint16_t cylinders;
    uint16_t spt;
    int      lba48;
} PATA_CHANNEL;
typedef struct {
    PATA_CHANNEL    channels[2];
    NB_KERNEL_IFACE *kernel;
} PATA_DEVICE_EXT;
typedef struct {
    uint64_t total_sectors;
    uint32_t bytes_per_sector;
    uint16_t heads;
    uint16_t sectors_per_track;
    uint16_t cylinders;
} PATA_GEOMETRY;
typedef struct {
    uint64_t lba;
    uint32_t count;
    void    *buffer;
} PATA_RW_INPUT;
#endif
