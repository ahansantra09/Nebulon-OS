#ifndef NEMMC_H
#define NEMMC_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NEMMC_DEVICE_EXT;
#endif
