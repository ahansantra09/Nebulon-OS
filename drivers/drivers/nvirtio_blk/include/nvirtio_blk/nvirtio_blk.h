#ifndef NVIRTIO_BLK_H
#define NVIRTIO_BLK_H
#include "nbdrv.h"
#define NVIRTIO_BLK_IOCTL_BASE 0x81060000
#define NVIRTIO_BLK_IOCTL_QUERY (2164654080)
#define NVIRTIO_BLK_IOCTL_START (0x81060004)
#define NVIRTIO_BLK_IOCTL_STOP (0x81060008)
#define NVIRTIO_BLK_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NVIRTIO_BLK_DEVICE_EXT;
#endif
