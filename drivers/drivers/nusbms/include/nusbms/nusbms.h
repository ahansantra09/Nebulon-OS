#ifndef NUSBMS_H
#define NUSBMS_H
#include "nbdrv.h"
#define NUSBMS_IOCTL_BASE 0x81050000
#define NUSBMS_IOCTL_QUERY (2164588544)
#define NUSBMS_IOCTL_START (0x81050004)
#define NUSBMS_IOCTL_STOP (0x81050008)
#define NUSBMS_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NUSBMS_DEVICE_EXT;
#endif
