#ifndef NVOLMGR_H
#define NVOLMGR_H
#include "nbdrv.h"

#define NVOLMGR_MAX_VOLUMES   128
#define NVOLMGR_MAX_NAME      64

#define NVOLMGR_IOCTL_QUERY            0x810c0000
#define NVOLMGR_IOCTL_START            0x810c0004
#define NVOLMGR_IOCTL_STOP             0x810c0008
#define NVOLMGR_IOCTL_SCAN_VOLUMES     0x810c000C
#define NVOLMGR_IOCTL_GET_VOLUME_INFO  0x810c0010
#define NVOLMGR_IOCTL_MOUNT_VOLUME     0x810c0014
#define NVOLMGR_IOCTL_DISMOUNT_VOLUME  0x810c0018
#define NVOLMGR_IOCTL_READ_VOLUME      0x810c001C
#define NVOLMGR_IOCTL_WRITE_VOLUME     0x810c0020

#pragma pack(push, 1)

typedef enum _NVOLMGR_STATE {
    NVOLMGR_STATE_NONE = 0,
    NVOLMGR_STATE_OFFLINE,
    NVOLMGR_STATE_ONLINE,
    NVOLMGR_STATE_MOUNTED,
    NVOLMGR_STATE_ERROR
} NVOLMGR_STATE;

typedef struct _NVOLMGR_VOLUME_INFO {
    uint32_t               volume_id;
    uint32_t               disk_number;
    uint32_t               partition_index;
    NVOLMGR_STATE          state;
    uint64_t               start_lba;
    uint64_t               sector_count;
    uint32_t               sector_size;
    uint64_t               capacity_bytes;
    char                   fs_type[16];
    char                   mount_point[8];
    char                   volume_name[NVOLMGR_MAX_NAME];
    int                    read_only;
    int                    active;
} NVOLMGR_VOLUME_INFO;

typedef struct _NVOLMGR_VOLUME_IO {
    uint32_t               volume_id;
    uint64_t               offset;
    void                  *buffer;
    uint32_t               buffer_length;
} NVOLMGR_VOLUME_IO;

#pragma pack(pop)

typedef struct _NVOLMGR_VOLUME {
    uint32_t               volume_id;
    uint32_t               disk_number;
    uint32_t               partition_index;
    NVOLMGR_STATE          state;
    uint64_t               start_lba;
    uint64_t               sector_count;
    uint32_t               sector_size;
    uint64_t               capacity_bytes;
    char                   fs_type[16];
    char                   mount_point[8];
    char                   volume_name[NVOLMGR_MAX_NAME];
    int                    read_only;
    int                    active;
} NVOLMGR_VOLUME;

typedef struct _NVOLMGR_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    NVOLMGR_VOLUME         volumes[NVOLMGR_MAX_VOLUMES];
    uint32_t               volume_count;
    uint32_t               next_volume_id;
    uint32_t               mounted_count;
} NVOLMGR_DEVICE_EXT;

#endif
