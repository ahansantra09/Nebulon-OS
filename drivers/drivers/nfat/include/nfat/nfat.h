#ifndef NFAT_H
#define NFAT_H
#include "nbdrv.h"
#define NFAT_IOCTL_BASE 0x81100000
#define NFAT_IOCTL_QUERY (2165309440)
#define NFAT_IOCTL_START (0x81100004)
#define NFAT_IOCTL_STOP (0x81100008)
#define NFAT_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NFAT_DEVICE_EXT;
#endif
