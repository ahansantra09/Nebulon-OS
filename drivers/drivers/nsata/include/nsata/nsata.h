#ifndef NSATA_H
#define NSATA_H
#include "nbdrv.h"
#define NSATA_IOCTL_BASE 0x81230000
#define NSATA_IOCTL_QUERY (2166554624)
#define NSATA_IOCTL_START (0x81230004)
#define NSATA_IOCTL_STOP (0x81230008)
#define NSATA_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NSATA_DEVICE_EXT;
#endif
