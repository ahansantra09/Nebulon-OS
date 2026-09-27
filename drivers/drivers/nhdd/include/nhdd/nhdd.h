#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NHDD_IOCTL_GET_DISK_INFO     0x200
#define NHDD_IOCTL_GET_RPM           0x201
#define NHDD_IOCTL_GET_CACHE_SIZE    0x202
#define NHDD_IOCTL_GET_NCQ_DEPTH     0x203
#define NHDD_IOCTL_SPIN_DOWN         0x204
#define NHDD_IOCTL_SPIN_UP           0x205

typedef struct {
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t rpm;
    uint32_t cache_size_mb;
    uint8_t ncq_depth;
    uint8_t spun_down;
    NB_LOCK lock;
} NHDD_DEVICE;

void nhdd_init(NB_KERNEL_IFACE *kernel);
