#ifndef NPARTMGR_H
#define NPARTMGR_H
#include "nbdrv.h"

#define NPARTMGR_MAX_PARTITIONS 128
#define NPARTMGR_MAX_DISKS      64
#define NPARTMGR_SECTOR_SIZE    512

#define NPARTMGR_IOCTL_QUERY             0x810b0000
#define NPARTMGR_IOCTL_START             0x810b0004
#define NPARTMGR_IOCTL_STOP              0x810b0008
#define NPARTMGR_IOCTL_SCAN_DISKS        0x810b000C
#define NPARTMGR_IOCTL_GET_PARTITION_INFO 0x810b0010
#define NPARTMGR_IOCTL_READ_PARTITION    0x810b0014
#define NPARTMGR_IOCTL_WRITE_PARTITION   0x810b0018
#define NPARTMGR_IOCTL_GET_TABLE         0x810b001C

#pragma pack(push, 1)

typedef enum _NPARTMGR_TABLE_TYPE {
    NPARTMGR_TABLE_NONE = 0,
    NPARTMGR_TABLE_MBR,
    NPARTMGR_TABLE_GPT
} NPARTMGR_TABLE_TYPE;

typedef struct _NPARTMGR_PARTITION_INFO {
    uint32_t                disk_number;
    uint32_t                partition_index;
    uint32_t                partition_number;
    NPARTMGR_TABLE_TYPE     table_type;
    uint8_t                 type_guid[16];
    uint8_t                 unique_guid[16];
    uint64_t                start_lba;
    uint64_t                end_lba;
    uint64_t                sector_count;
    uint32_t                attributes;
    int                     active;
    int                     hidden;
    int                     read_only;
    char                    name[72];
    char                    device_name[32];
} NPARTMGR_PARTITION_INFO;

typedef struct _NPARTMGR_SECTOR_IO {
    uint32_t                disk_number;
    uint32_t                partition_index;
    uint64_t                offset;
    void                   *buffer;
    uint32_t                buffer_length;
} NPARTMGR_SECTOR_IO;

typedef struct _NPARTMGR_DISK_TABLE {
    uint32_t                disk_number;
    NPARTMGR_TABLE_TYPE     table_type;
    uint32_t                partition_count;
    uint8_t                 disk_guid[16];
} NPARTMGR_DISK_TABLE;

#pragma pack(pop)

typedef struct _NPARTMGR_PARTITION {
    uint64_t                start_lba;
    uint64_t                end_lba;
    uint64_t                sector_count;
    uint32_t                attributes;
    int                     active;
    int                     hidden;
    int                     read_only;
    NPARTMGR_TABLE_TYPE     table_type;
    uint8_t                 type_guid[16];
    uint8_t                 unique_guid[16];
    char                    name[72];
    char                    device_name[32];
} NPARTMGR_PARTITION;

typedef struct _NPARTMGR_DISK {
    uint32_t                disk_number;
    NPARTMGR_TABLE_TYPE     table_type;
    NPARTMGR_PARTITION      partitions[NPARTMGR_MAX_PARTITIONS];
    uint32_t                partition_count;
    uint8_t                 disk_guid[16];
    uint64_t                total_sectors;
    uint32_t                sector_size;
} NPARTMGR_DISK;

typedef struct _NPARTMGR_DEVICE_EXT {
    NB_KERNEL_IFACE        *kernel;
    NB_DEVICE_OBJECT       *device;
    NB_LOCK                 lock;
    int                     initialized;
    NPARTMGR_DISK           disks[NPARTMGR_MAX_DISKS];
    uint32_t                disk_count;
    uint32_t                total_partitions;
} NPARTMGR_DEVICE_EXT;

#endif
