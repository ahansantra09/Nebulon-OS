#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define EXFAT_SIGNATURE     0x45584641
#define EXFAT_EOC           0xFFFFFFF8
#define EXFAT_BAD_CLUSTER   0xFFFFFFF7
#define EXFAT_FREE_CLUSTER  0x00000000
#define EXFAT_MAX_PATH      4096
#define EXFAT_MAX_FILENAME  255

#define EXFAT_ENTRY_EOF         0x00
#define EXFAT_ENTRY_BITMAP      0x01
#define EXFAT_ENTRY_UPCASE      0x02
#define EXFAT_ENTRY_LABEL       0x03
#define EXFAT_ENTRY_FILE        0x05
#define EXFAT_ENTRY_STREAM      0x40
#define EXFAT_ENTRY_FILENAME    0xC1

#define EXFAT_ATTR_READ_ONLY    0x0001
#define EXFAT_ATTR_HIDDEN       0x0002
#define EXFAT_ATTR_SYSTEM       0x0004
#define EXFAT_ATTR_DIRECTORY    0x0010
#define EXFAT_ATTR_ARCHIVE      0x0020

typedef struct __attribute__((packed)) {
    uint8_t  jump_boot[3];
    char     fs_name[8];
    uint8_t  must_be_zero[53];
    uint64_t partition_offset;
    uint64_t volume_length;
    uint32_t fat_offset;
    uint32_t fat_length;
    uint32_t cluster_heap_offset;
    uint32_t cluster_count;
    uint32_t first_cluster;
    uint32_t volume_flags;
    uint8_t  bytes_per_sector_shift;
    uint8_t  sectors_per_cluster_shift;
    uint8_t  num_fats;
    uint8_t  drive_select;
    uint8_t  percent_in_use;
    uint8_t  reserved[7];
    uint8_t  boot_code[390];
    uint16_t boot_signature;
    uint32_t crc32;
} EXFAT_BOOT_SECTOR;

typedef struct __attribute__((packed)) {
    uint8_t  entry_type;
    uint8_t  secondary_count;
    uint16_t set_checksum;
    uint16_t file_attributes;
    uint16_t reserved1;
    uint32_t create_timestamp;
    uint32_t modify_timestamp;
    uint32_t access_timestamp;
    uint8_t  create_tenth;
    uint8_t  modify_tenth;
    uint8_t  access_tenth;
    uint8_t  reserved2[7];
} EXFAT_FILE_ENTRY;

typedef struct __attribute__((packed)) {
    uint8_t  entry_type;
    uint8_t  general_secondary_flags;
    uint8_t  reserved1;
    uint8_t  name_length;
    uint16_t name_hash;
    uint16_t reserved2;
    uint64_t valid_data_length;
    uint32_t reserved3;
    uint32_t first_cluster;
    uint32_t data_length;
} EXFAT_STREAM_ENTRY;

typedef struct {
    NB_KERNEL_IFACE *kernel;
    EXFAT_BOOT_SECTOR *boot;
    uint32_t cluster_heap_lba;
    uint32_t *fat;
    NB_DEVICE_OBJECT *block_device;
    NB_LOCK lock;
    void *current_handle;
} NEXFAT_DEVICE;

typedef struct {
    uint32_t first_cluster;
    uint32_t current_cluster;
    uint64_t file_pos;
    uint64_t valid_data_length;
    uint16_t attributes;
} NEXFAT_FILE_HANDLE;

NB_STATUS nexfat_init(NB_DRIVER_OBJECT *driver);
