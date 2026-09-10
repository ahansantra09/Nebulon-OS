#ifndef NACPI_H
#define NACPI_H
#include "nbdrv.h"
#define NACPI_IOCTL_BASE 0x81140000
#define NACPI_IOCTL_QUERY (2165571584)
#define NACPI_IOCTL_START (0x81140004)
#define NACPI_IOCTL_STOP (0x81140008)
#define NACPI_MAX_DEVICES 16
typedef struct {
    NB_KERNEL_IFACE *kernel;
    NB_DEVICE_OBJECT *device;
    NB_LOCK lock;
    int initialized;
    uint32_t device_count;
} NACPI_DEVICE_EXT;
#endif
