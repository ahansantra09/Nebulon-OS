#ifndef NFSFLT_H
#define NFSFLT_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NFSFLT_DEVICE_EXT;
#endif
