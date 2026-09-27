#pragma once

#include <nbdrv.h>
#include <stdint.h>

typedef struct {
    uint32_t phy_id;
    uint8_t attached_device_type;
    uint8_t negotiated_speed;
    uint8_t min_speed;
    uint8_t max_speed;
    uint8_t link_rate;
} SAS_PHY;

typedef struct {
    uint32_t port_count;
    uint32_t phy_count;
    SAS_PHY phys[32];
    uint64_t total_sectors;
    uint32_t sector_size;
    NB_LOCK lock;
    NB_DEVICE_OBJECT *scsi_device;
} SAS_CONTROLLER;

#define SAS_IOCTL_GET_PHY_INFO    0x100
#define SAS_IOCTL_GET_LINK_STATUS 0x101

void nsas_init(NB_KERNEL_IFACE *kernel);
