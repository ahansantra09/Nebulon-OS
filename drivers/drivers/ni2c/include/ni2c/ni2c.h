#ifndef NI2C_H
#define NI2C_H
#include "nbdrv.h"
#define NI2C_IOCTL_BASE 0x811d0000
#define NI2C_IOCTL_QUERY (2166161408)
#define NI2C_IOCTL_START (0x811d0004)
#define NI2C_IOCTL_STOP (0x811d0008)
#define NI2C_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NI2C_DEVICE_EXT;
#endif
