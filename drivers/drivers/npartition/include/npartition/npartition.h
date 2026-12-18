#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NPARTITION_MAX_PARTITIONS 128

typedef struct NB_PARTITION_ENTRY {
    uint32_t index;
    uint64_t start_lba;
    uint64_t end_lba;
    uint32_t type;
    NB_DEVICE_OBJECT *device;
} NB_PARTITION_ENTRY;

typedef struct NB_PARTITION_TABLE {
    NB_DEVICE_OBJECT *parent_device;
    NB_DEVICE_OBJECT *parent_block;
    uint32_t sector_size;
    uint64_t total_sectors;
    uint32_t partition_count;
    NB_PARTITION_ENTRY partitions[NPARTITION_MAX_PARTITIONS];
} NB_PARTITION_TABLE;

NB_STATUS npartition_add_partition(NB_DEVICE_OBJECT *parent_device,
                                   uint32_t index, uint64_t start_lba,
                                   uint64_t end_lba, uint32_t type);

NB_STATUS npartition_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel);
void npartition_fini(void);
