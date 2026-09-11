#ifndef NISO9660_H
#define NISO9660_H
#include "nbdrv.h"
#define NISO9660_IOCTL_BASE 0x81120000
#define NISO9660_IOCTL_QUERY (2165440512)
#define NISO9660_IOCTL_START (0x81120004)
#define NISO9660_IOCTL_STOP (0x81120008)
#define NISO9660_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NISO9660_DEVICE_EXT;
#endif
