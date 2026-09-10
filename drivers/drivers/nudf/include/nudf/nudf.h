#ifndef NUDF_H
#define NUDF_H
#include "nbdrv.h"
#define NUDF_IOCTL_BASE 0x81130000
#define NUDF_IOCTL_QUERY (2165506048)
#define NUDF_IOCTL_START (0x81130004)
#define NUDF_IOCTL_STOP (0x81130008)
#define NUDF_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NUDF_DEVICE_EXT;
#endif
