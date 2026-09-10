#ifndef NUSB_H
#define NUSB_H
#include "nbdrv.h"
#define NUSB_IOCTL_BASE 0x81150000
#define NUSB_IOCTL_QUERY (2165637120)
#define NUSB_IOCTL_START (0x81150004)
#define NUSB_IOCTL_STOP (0x81150008)
#define NUSB_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NUSB_DEVICE_EXT;
#endif
