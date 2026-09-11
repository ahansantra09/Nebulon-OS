#ifndef NDISPLAY_H
#define NDISPLAY_H
#include "nbdrv.h"
#define NDISPLAY_IOCTL_BASE 0x81190000
#define NDISPLAY_IOCTL_QUERY (2165899264)
#define NDISPLAY_IOCTL_START (0x81190004)
#define NDISPLAY_IOCTL_STOP (0x81190008)
#define NDISPLAY_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NDISPLAY_DEVICE_EXT;
#endif
