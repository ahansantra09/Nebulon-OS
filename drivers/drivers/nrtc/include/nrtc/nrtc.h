#ifndef NRTC_H
#define NRTC_H
#include "nbdrv.h"
#define NRTC_IOCTL_BASE 0x811f0000
#define NRTC_IOCTL_QUERY (2166292480)
#define NRTC_IOCTL_START (0x811f0004)
#define NRTC_IOCTL_STOP (0x811f0008)
#define NRTC_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NRTC_DEVICE_EXT;
#endif
