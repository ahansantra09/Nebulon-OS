#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define FAT32_SIGNATURE     0x41615252
#define FAT32_EOC           0x0FFFFFF8
#define FAT32_BAD_CLUSTER   0x0FFFFFF7
#define FAT32_FREE_CLUSTER  0x00000000
#define FAT32_MAX_PATH      4096
#define FAT32_MAX_FILENAME  255
#define FAT32_LFN_MAX       20

#define FAT32_ATTR_READ_ONLY 0x01
#define FAT32_ATTR_HIDDEN    0x02
#define FAT32_ATTR_SYSTEM    0x04
#define FAT32_ATTR_VOLUME_ID 0x08
#define FAT32_ATTR_DIRECTORY 0x10
#define FAT32_ATTR_ARCHIVE   0x20
#define FAT32_ATTR_LONG_NAME 0x0F

typedef struct __attribute__((packed)) {
    uint8_t  jmp_boot[3];
    char     oem_name[8];
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t  num_fats;
    uint16_t root_entry_count;
    uint16_t total_sectors_16;
    uint8_t  media_type;
    uint16_t fat_size_16;
    uint16_t sectors_per_track;
    uint16_t num_heads;
    uint32_t hidden_sectors;
    uint32_t total_sectors_32;
    uint32_t fat_size_32;
    uint16_t ext_flags;
    uint16_t fs_version;
    uint32_t root_cluster;
    uint16_t fs_info;
    uint16_t backup_boot;
    uint8_t  reserved[12];
    uint8_t  drive_number;
    uint8_t  reserved1;
    uint8_t  boot_signature;
    uint32_t volume_id;
    char     volume_label[11];
    char     fs_type[8];
} FAT32_BPB;

typedef struct __attribute__((packed)) {
    uint8_t  name[11];
    uint8_t  attr;
    uint8_t  nt_reserved;
    uint8_t  create_time_tenth;
    uint16_t create_time;
    uint16_t create_date;
    uint16_t access_date;
    uint16_t first_cluster_high;
    uint16_t modify_time;
    uint16_t modify_date;
    uint16_t first_cluster_low;
    uint32_t file_size;
} FAT32_DIR_ENTRY;

typedef struct __attribute__((packed)) {
    uint8_t  order;
    uint16_t name1[5];
    uint8_t  attr;
    uint8_t  type;
    uint8_t  checksum;
    uint16_t name2[6];
    uint16_t zero;
    uint16_t name3[2];
} FAT32_LFN_ENTRY;

typedef struct {
    NB_KERNEL_IFACE *kernel;
    FAT32_BPB *bpb;
    uint32_t fat_start_lba;
    uint32_t data_start_lba;
    uint32_t *fat_cache;
    uint32_t fat_cached_lba;
    NB_DEVICE_OBJECT *block_device;
    NB_LOCK lock;
    void *current_handle;
} NFAT32_DEVICE;

typedef struct {
    uint32_t first_cluster;
    uint32_t current_cluster;
    uint64_t file_pos;
    uint32_t file_size;
    uint8_t  is_directory;
} NFAT32_FILE_HANDLE;

NB_STATUS nfat32_init(NB_DRIVER_OBJECT *driver);
