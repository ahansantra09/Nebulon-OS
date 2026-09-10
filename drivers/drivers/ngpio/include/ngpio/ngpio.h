#ifndef NGPIO_H
#define NGPIO_H
#include "nbdrv.h"
#define NGPIO_IOCTL_BASE 0x811c0000
#define NGPIO_IOCTL_QUERY (2166095872)
#define NGPIO_IOCTL_START (0x811c0004)
#define NGPIO_IOCTL_STOP (0x811c0008)
#define NGPIO_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NGPIO_DEVICE_EXT;
#endif
