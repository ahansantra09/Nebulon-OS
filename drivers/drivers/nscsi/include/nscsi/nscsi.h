#ifndef NSCSI_H
#define NSCSI_H
#include "nbdrv.h"
#define NSCSI_IOCTL_BASE 0x81040000
#define NSCSI_IOCTL_QUERY (2164523008)
#define NSCSI_IOCTL_START (0x81040004)
#define NSCSI_IOCTL_STOP (0x81040008)
#define NSCSI_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NSCSI_DEVICE_EXT;
#endif
