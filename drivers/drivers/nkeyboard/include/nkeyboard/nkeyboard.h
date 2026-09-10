#ifndef NKEYBOARD_H
#define NKEYBOARD_H
#include "nbdrv.h"
#define NKEYBOARD_IOCTL_BASE 0x81170000
#define NKEYBOARD_IOCTL_QUERY (2165768192)
#define NKEYBOARD_IOCTL_START (0x81170004)
#define NKEYBOARD_IOCTL_STOP (0x81170008)
#define NKEYBOARD_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NKEYBOARD_DEVICE_EXT;
#endif
