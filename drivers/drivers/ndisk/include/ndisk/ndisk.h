#ifndef NDISK_H
#define NDISK_H
#include "nbdrv.h"

#define NDISK_MAX_DISKS     64
#define NDISK_MAX_PARTS     16
#define NDISK_SECTOR_SIZE   512
#define NDISK_TAG_SIGNATURE 0x4449534B

#define NDISK_IOCTL_QUERY           0x810a0000
#define NDISK_IOCTL_START           0x810a0004
#define NDISK_IOCTL_STOP            0x810a0008
#define NDISK_IOCTL_GET_GEOMETRY    0x810a000C
#define NDISK_IOCTL_READ_SECTORS    0x810a0010
#define NDISK_IOCTL_WRITE_SECTORS   0x810a0014
#define NDISK_IOCTL_SCAN_PARTITIONS 0x810a0018
#define NDISK_IOCTL_GET_PARTITION   0x810a001C
#define NDISK_IOCTL_FLUSH           0x810a0020
#define NDISK_IOCTL_GET_DISK_ID     0x810a0024
#define NDISK_IOCTL_VERIFY_SECTORS  0x810a0028

#pragma pack(push, 1)

typedef struct _NDISK_GEOMETRY {
    uint64_t               total_sectors;
    uint32_t               sector_size;
    uint32_t               cylinders;
    uint32_t               heads;
    uint32_t               sectors_per_track;
    uint64_t               capacity_bytes;
    int                    removable;
    int                    write_protect;
} NDISK_GEOMETRY;

typedef struct _NDISK_PARTITION_ENTRY {
    uint32_t               entry_index;
    uint8_t                type;
    int                    active;
    uint64_t               start_lba;
    uint64_t               end_lba;
    uint64_t               sector_count;
    uint32_t               attributes;
    char                   name[72];
} NDISK_PARTITION_ENTRY;

typedef struct _NDISK_PARTITION_TABLE {
    uint32_t               disk_number;
    uint32_t               entry_count;
    int                    is_gpt;
    uint8_t                signature[16];
    NDISK_PARTITION_ENTRY  entries[NDISK_MAX_PARTS];
} NDISK_PARTITION_TABLE;

typedef struct _NDISK_SECTOR_IO {
    uint64_t               lba;
    uint32_t               count;
    void                  *buffer;
    uint32_t               buffer_length;
} NDISK_SECTOR_IO;

#pragma pack(pop)

typedef struct _NDISK_PARTITION {
    uint64_t               start_lba;
    uint64_t               end_lba;
    uint64_t               sector_count;
    uint8_t                type;
    int                    active;
    uint32_t               attributes;
    char                   name[72];
} NDISK_PARTITION;

typedef struct _NDISK_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    uint32_t               disk_number;
    uint64_t               total_sectors;
    uint32_t               sector_size;
    uint64_t               capacity_bytes;
    int                    write_protect;
    NDISK_PARTITION        partitions[NDISK_MAX_PARTS];
    uint32_t               partition_count;
    int                    is_gpt;
    uint8_t                disk_id[16];
    uint64_t               read_sectors_total;
    uint64_t               write_sectors_total;
    uint32_t               errors;
} NDISK_DEVICE_EXT;

#endif
