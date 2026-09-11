#ifndef NHID_H
#define NHID_H
#include "nbdrv.h"
#define NHID_IOCTL_BASE 0x81160000
#define NHID_IOCTL_QUERY (2165702656)
#define NHID_IOCTL_START (0x81160004)
#define NHID_IOCTL_STOP (0x81160008)
#define NHID_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NHID_DEVICE_EXT;
#endif
