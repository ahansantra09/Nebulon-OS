#pragma once

#include <nbdrv.h>
#include <stdint.h>

typedef struct __attribute__((packed)) {
    uint8_t status;
    uint8_t chs_first[3];
    uint8_t type;
    uint8_t chs_last[3];
    uint32_t lba_first;
    uint32_t sector_count;
} MBR_PARTITION_ENTRY;

typedef struct __attribute__((packed)) {
    uint8_t code[446];
    MBR_PARTITION_ENTRY partitions[4];
    uint16_t signature;
} MBR_TABLE;

#define MBR_SIGNATURE 0xAA55

NB_STATUS nmbr_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel);
void nmbr_fini(void);
