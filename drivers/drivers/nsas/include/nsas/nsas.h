#ifndef NSAS_H
#define NSAS_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NSAS_DEVICE_EXT;
#endif
