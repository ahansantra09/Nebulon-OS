#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NCLASSPNP_CLASS_STORAGE   0
#define NCLASSPNP_CLASS_NETWORK   1
#define NCLASSPNP_CLASS_DISPLAY   2
#define NCLASSPNP_CLASS_MULTIMEDIA 3
#define NCLASSPNP_CLASS_INPUT     4
#define NCLASSPNP_CLASS_COMPORT   5

#define NCLASSPNP_CAP_DMA          (1u << 0)
#define NCLASSPNP_CAP_BUS_MASTER   (1u << 1)
#define NCLASSPNP_CAP_IO_PORT      (1u << 2)
#define NCLASSPNP_CAP_INTERRUPT    (1u << 3)
#define NCLASSPNP_CAP_MEMORY_MAPPED (1u << 4)

#define NCLASSPNP_IOCTL_GET_DEVICE_CLASS    0x400
#define NCLASSPNP_IOCTL_GET_CAPABILITIES    0x401
#define NCLASSPNP_IOCTL_GET_HARDWARE_ID     0x402
#define NCLASSPNP_IOCTL_GET_COMPATIBLE_ID   0x403
#define NCLASSPNP_IOCTL_GET_INSTANCE_ID     0x404

typedef struct {
    uint32_t device_class;
    uint32_t device_subclass;
    uint32_t device_revision;
    uint32_t capabilities;
    char     hardware_id[128];
    char     compatible_id[128];
    char     instance_id[64];
    NB_LOCK  lock;
} NCLASSPNP_DEVICE;

void nclasspnp_init(NB_KERNEL_IFACE *kernel);
