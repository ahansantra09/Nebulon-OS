#ifndef NSDHCI_H
#define NSDHCI_H
#include "nbdrv.h"
typedef struct { NB_KERNEL_IFACE *kernel; NB_DEVICE_OBJECT *device; NB_LOCK lock; int initialized; } NSDHCI_DEVICE_EXT;
#endif
