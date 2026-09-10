#ifndef NRAID_H
#define NRAID_H
#include "nbdrv.h"
#define NRAID_IOCTL_BASE 0x81220000
#define NRAID_IOCTL_QUERY (2166489088)
#define NRAID_IOCTL_START (0x81220004)
#define NRAID_IOCTL_STOP (0x81220008)
#define NRAID_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NRAID_DEVICE_EXT;
#endif
