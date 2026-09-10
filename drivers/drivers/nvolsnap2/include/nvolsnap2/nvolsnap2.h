#ifndef NVOLSNAP2_H
#define NVOLSNAP2_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NVOLSNAP2_DEVICE_EXT;
#endif
