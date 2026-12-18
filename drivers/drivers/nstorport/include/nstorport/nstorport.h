#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NSTORPORT_MAX_TRANSFER_SIZE  (128 * 1024)
#define NSTORPORT_MAX_SEGMENTS       16
#define NSTORPORT_DEFAULT_ALIGNMENT  4

#define NSTORPORT_IOCTL_GET_PORT_INFO      0x500
#define NSTORPORT_IOCTL_GET_MAX_TRANSFER   0x501
#define NSTORPORT_IOCTL_GET_MAX_SEGMENTS   0x502
#define NSTORPORT_IOCTL_GET_ALIGNMENT      0x503
#define NSTORPORT_IOCTL_RESET_BUS          0x504

typedef struct {
    NB_DEVICE_OBJECT *miniport;
    uint32_t port_number;
    uint32_t max_transfer_size;
    uint32_t max_segments;
    uint32_t alignment;
    uint8_t  scatter_gather;
    uint8_t  cache_line_size;
    NB_LOCK  lock;
} NSTORPORT_DEVICE;

void nstorport_init(NB_KERNEL_IFACE *kernel);
