#ifndef NTIMER_H
#define NTIMER_H
#include "nbdrv.h"
#define NTIMER_IOCTL_BASE 0x811b0000
#define NTIMER_IOCTL_QUERY (2166030336)
#define NTIMER_IOCTL_START (0x811b0004)
#define NTIMER_IOCTL_STOP (0x811b0008)
#define NTIMER_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NTIMER_DEVICE_EXT;
#endif
