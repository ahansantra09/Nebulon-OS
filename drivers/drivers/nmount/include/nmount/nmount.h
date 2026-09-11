#ifndef NMOUNT_H
#define NMOUNT_H
#include "nbdrv.h"

#define NMOUNT_MAX_MOUNTS    64
#define NMOUNT_MAX_PATH      256

#define NMOUNT_IOCTL_QUERY           0x810d0000
#define NMOUNT_IOCTL_START           0x810d0004
#define NMOUNT_IOCTL_STOP            0x810d0008
#define NMOUNT_IOCTL_MOUNT           0x810d000C
#define NMOUNT_IOCTL_DISMOUNT        0x810d0010
#define NMOUNT_IOCTL_GET_MOUNT_INFO  0x810d0014
#define NMOUNT_IOCTL_LIST_MOUNTS     0x810d0018
#define NMOUNT_IOCTL_RESOLVE_PATH    0x810d001C

#pragma pack(push, 1)

typedef enum _NMOUNT_STATE {
    NMOUNT_STATE_NONE = 0,
    NMOUNT_STATE_MOUNTED,
    NMOUNT_STATE_DISMOUNTED,
    NMOUNT_STATE_ERROR
} NMOUNT_STATE;

typedef struct _NMOUNT_ENTRY {
    uint32_t               mount_id;
    uint32_t               volume_id;
    NMOUNT_STATE           state;
    char                   mount_point[8];
    char                   fs_type[16];
    char                   device_path[32];
    uint64_t               capacity;
    int                    read_only;
} NMOUNT_ENTRY;

typedef struct _NMOUNT_MOUNT_INPUT {
    uint32_t               volume_id;
    char                   mount_point[8];
    char                   fs_type[16];
    int                    read_only;
} NMOUNT_MOUNT_INPUT;

typedef struct _NMOUNT_PATH_RESOLVE {
    char                   input_path[NMOUNT_MAX_PATH];
    char                   resolved_path[NMOUNT_MAX_PATH];
    uint32_t               volume_id;
    uint32_t               mount_id;
} NMOUNT_PATH_RESOLVE;

#pragma pack(pop)

typedef struct _NMOUNT_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    NMOUNT_ENTRY           mounts[NMOUNT_MAX_MOUNTS];
    uint32_t               mount_count;
    uint32_t               next_mount_id;
} NMOUNT_DEVICE_EXT;

#endif
