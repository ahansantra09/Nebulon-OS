#ifndef NMMC_H
#define NMMC_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NMMC_DEVICE_EXT;
#endif
