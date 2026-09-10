#ifndef NAUDIO_H
#define NAUDIO_H
#include "nbdrv.h"
#define NAUDIO_IOCTL_BASE 0x81210000
#define NAUDIO_IOCTL_QUERY (2166423552)
#define NAUDIO_IOCTL_START (0x81210004)
#define NAUDIO_IOCTL_STOP (0x81210008)
#define NAUDIO_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NAUDIO_DEVICE_EXT;
#endif
