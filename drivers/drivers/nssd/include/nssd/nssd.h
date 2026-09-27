#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NSSD_IOCTL_GET_DISK_INFO     0x300
#define NSSD_IOCTL_GET_MAX_TRIM      0x301
#define NSSD_IOCTL_IS_TRIM_SUPPORTED 0x302
#define NSSD_IOCTL_SEND_TRIM         0x303

typedef struct {
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t max_trim_size;
    uint8_t trim_supported;
    NB_LOCK lock;
} NSSD_DEVICE;

void nssd_init(NB_KERNEL_IFACE *kernel);
