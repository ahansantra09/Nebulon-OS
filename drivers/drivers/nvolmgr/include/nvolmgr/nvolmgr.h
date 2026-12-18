#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NVOLMGR_IOCTL_GET_VOLUME_INFO    0x600
#define NVOLMGR_IOCTL_GET_VOLUME_NUMBER  0x601
#define NVOLMGR_IOCTL_GET_VOLUME_SIZE    0x602
#define NVOLMGR_IOCTL_GET_OFFSET_LBA     0x603
#define NVOLMGR_IOCTL_GET_SECTOR_SIZE    0x604

typedef struct {
    uint32_t volume_number;
    uint64_t offset_lba;
    uint64_t size_lba;
    uint32_t sector_size;
    NB_DEVICE_OBJECT *parent_partition;
    NB_LOCK  lock;
} NVOLMGR_VOLUME;

typedef struct {
    uint32_t volume_count;
    NB_LOCK  lock;
} NVOLMGR_DEVICE;

void nvolmgr_init(NB_KERNEL_IFACE *kernel);
