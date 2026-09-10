#ifndef NSPI_H
#define NSPI_H
#include "nbdrv.h"
#define NSPI_IOCTL_BASE 0x811e0000
#define NSPI_IOCTL_QUERY (2166226944)
#define NSPI_IOCTL_START (0x811e0004)
#define NSPI_IOCTL_STOP (0x811e0008)
#define NSPI_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NSPI_DEVICE_EXT;
#endif
