#ifndef NFLOPPY_H
#define NFLOPPY_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NFLOPPY_DEVICE_EXT;
#endif
