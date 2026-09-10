#ifndef NSERIAL_H
#define NSERIAL_H
#include "nbdrv.h"
#define NSERIAL_IOCTL_BASE 0x811a0000
#define NSERIAL_IOCTL_QUERY (2165964800)
#define NSERIAL_IOCTL_START (0x811a0004)
#define NSERIAL_IOCTL_STOP (0x811a0008)
#define NSERIAL_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NSERIAL_DEVICE_EXT;
#endif
