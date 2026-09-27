#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NDISK_TYPE_HDD     0
#define NDISK_TYPE_SSD     1
#define NDISK_TYPE_NVME    2
#define NDISK_TYPE_USB     3
#define NDISK_TYPE_VIRTIO  4

#define NDISK_IOCTL_GET_DISK_INFO     0x100
#define NDISK_IOCTL_GET_MODEL         0x101
#define NDISK_IOCTL_GET_SERIAL        0x102
#define NDISK_IOCTL_GET_FIRMWARE      0x103
#define NDISK_IOCTL_GET_DISK_TYPE     0x104

typedef struct {
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t disk_type;
    char model[41];
    char serial[21];
    char firmware[9];
    NB_LOCK lock;
} NDISK_DEVICE;

void ndisk_init(NB_KERNEL_IFACE *kernel);
