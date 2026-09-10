#ifndef NFLTMGR_H
#define NFLTMGR_H
#include "nbdrv.h"
#define NFLTMGR_IOCTL_BASE 0x810f0000
#define NFLTMGR_IOCTL_QUERY (2165243904)
#define NFLTMGR_IOCTL_START (0x810f0004)
#define NFLTMGR_IOCTL_STOP (0x810f0008)
#define NFLTMGR_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NFLTMGR_DEVICE_EXT;
#endif
