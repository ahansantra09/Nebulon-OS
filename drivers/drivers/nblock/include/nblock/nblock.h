#pragma once

#include <nbdrv.h>
#include <stdint.h>

typedef struct NB_BLOCK_DEVICE {
    NB_DEVICE_OBJECT *device;
    uint32_t sector_size;
    uint64_t total_sectors;
    NB_STATUS (*read_sectors)(struct NB_BLOCK_DEVICE *dev, uint64_t lba, uint32_t count, void *buf);
    NB_STATUS (*write_sectors)(struct NB_BLOCK_DEVICE *dev, uint64_t lba, uint32_t count, const void *buf);
    void *driver_data;
} NB_BLOCK_DEVICE;

NB_STATUS nblock_create(NB_DRIVER_OBJECT *driver, NB_DEVICE_OBJECT **out_device,
                        uint32_t sector_size, uint64_t total_sectors);

NB_STATUS nblock_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel);
void nblock_fini(void);
