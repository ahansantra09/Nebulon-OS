#ifndef NEXFAT_H
#define NEXFAT_H
#include "nbdrv.h"
#define NEXFAT_IOCTL_BASE 0x81110000
#define NEXFAT_IOCTL_QUERY (2165374976)
#define NEXFAT_IOCTL_START (0x81110004)
#define NEXFAT_IOCTL_STOP (0x81110008)
#define NEXFAT_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NEXFAT_DEVICE_EXT;
#endif
