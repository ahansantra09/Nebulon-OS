#ifndef NVOLSNAP_H
#define NVOLSNAP_H
#include "nbdrv.h"
#define NVOLSNAP_IOCTL_BASE 0x810e0000
#define NVOLSNAP_IOCTL_QUERY (2165178368)
#define NVOLSNAP_IOCTL_START (0x810e0004)
#define NVOLSNAP_IOCTL_STOP (0x810e0008)
#define NVOLSNAP_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NVOLSNAP_DEVICE_EXT;
#endif
