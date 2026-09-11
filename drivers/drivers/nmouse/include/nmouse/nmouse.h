#ifndef NMOUSE_H
#define NMOUSE_H
#include "nbdrv.h"
#define NMOUSE_IOCTL_BASE 0x81180000
#define NMOUSE_IOCTL_QUERY (2165833728)
#define NMOUSE_IOCTL_START (0x81180004)
#define NMOUSE_IOCTL_STOP (0x81180008)
#define NMOUSE_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NMOUSE_DEVICE_EXT;
#endif
