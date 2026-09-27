#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define GPT_SIGNATURE 0x5452415020494645ULL

typedef struct __attribute__((packed)) {
    uint64_t signature;
    uint32_t revision;
    uint32_t header_size;
    uint32_t crc32;
    uint32_t reserved;
    uint64_t my_lba;
    uint64_t alternate_lba;
    uint64_t first_usable_lba;
    uint64_t last_usable_lba;
    uint8_t disk_guid[16];
    uint64_t partition_entry_lba;
    uint32_t partition_entry_count;
    uint32_t partition_entry_size;
    uint32_t partition_entry_crc32;
} GPT_HEADER;

typedef struct __attribute__((packed)) {
    uint8_t type_guid[16];
    uint8_t unique_guid[16];
    uint64_t start_lba;
    uint64_t end_lba;
    uint64_t attributes;
    uint16_t name[36];
} GPT_PARTITION_ENTRY;

NB_STATUS ngpt_init(NB_DRIVER_OBJECT *driver, NB_KERNEL_IFACE *kernel);
void ngpt_fini(void);
