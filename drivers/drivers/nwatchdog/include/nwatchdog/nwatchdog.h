#ifndef NWATCHDOG_H
#define NWATCHDOG_H
#include "nbdrv.h"
#define NWATCHDOG_IOCTL_BASE 0x81200000
#define NWATCHDOG_IOCTL_QUERY (2166358016)
#define NWATCHDOG_IOCTL_START (0x81200004)
#define NWATCHDOG_IOCTL_STOP (0x81200008)
#define NWATCHDOG_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NWATCHDOG_DEVICE_EXT;
#endif
