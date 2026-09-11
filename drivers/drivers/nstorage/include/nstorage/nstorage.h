#ifndef NSTORAGE_H
#define NSTORAGE_H
#include "nbdrv.h"

#define NSTORAGE_MAX_DISKS    64
#define NSTORAGE_MAX_IO_REQ   64
#define NSTORAGE_SECTOR_SIZE  512

#define NSTORAGE_IOCTL_QUERY          0x81070000
#define NSTORAGE_IOCTL_START          0x81070004
#define NSTORAGE_IOCTL_STOP           0x81070008
#define NSTORAGE_IOCTL_GET_DISK_INFO  0x8107000C
#define NSTORAGE_IOCTL_READ_SECTORS   0x81070010
#define NSTORAGE_IOCTL_WRITE_SECTORS  0x81070014
#define NSTORAGE_IOCTL_FLUSH_CACHE    0x81070018
#define NSTORAGE_IOCTL_SCAN_DISKS     0x8107001C
#define NSTORAGE_IOCTL_GET_IO_STATS   0x81070020
#define NSTORAGE_IOCTL_SEND_COMMAND   0x81070024

#pragma pack(push, 1)

typedef enum _NSTORAGE_DISK_TYPE {
    NSTORAGE_DISK_TYPE_UNKNOWN = 0,
    NSTORAGE_DISK_TYPE_FIXED,
    NSTORAGE_DISK_TYPE_REMOVABLE,
    NSTORAGE_DISK_TYPE_RAMDISK,
    NSTORAGE_DISK_TYPE_VIRTUAL
} NSTORAGE_DISK_TYPE;

typedef struct _NSTORAGE_DISK_INFO {
    uint32_t               disk_number;
    NSTORAGE_DISK_TYPE     disk_type;
    uint32_t               sector_size;
    uint64_t               total_sectors;
    uint64_t               capacity_bytes;
    uint32_t               cylinders;
    uint32_t               heads;
    uint32_t               sectors_per_track;
    int                    removable;
    int                    write_protect;
    int                    online;
    uint32_t               queue_depth;
    char                   vendor_id[8];
    char                   product_id[16];
    char                   revision[4];
    char                   serial_number[20];
} NSTORAGE_DISK_INFO;

typedef struct _NSTORAGE_SECTOR_IO {
    uint32_t               disk_number;
    uint64_t               lba;
    uint32_t               count;
    void                  *buffer;
    uint32_t               buffer_length;
} NSTORAGE_SECTOR_IO;

typedef struct _NSTORAGE_IO_STATS {
    uint64_t               reads_completed;
    uint64_t               writes_completed;
    uint64_t               read_sectors_total;
    uint64_t               write_sectors_total;
    uint64_t               read_bytes_total;
    uint64_t               write_bytes_total;
    uint32_t               read_errors;
    uint32_t               write_errors;
    uint32_t               flush_count;
} NSTORAGE_IO_STATS;

#pragma pack(pop)

typedef struct _NSTORAGE_CHILD_DEVICE {
    NB_DEVICE_OBJECT      *device;
    uint32_t               disk_number;
    int                    active;
} NSTORAGE_CHILD_DEVICE;

typedef struct _NSTORAGE_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    NSTORAGE_DISK_INFO     disks[NSTORAGE_MAX_DISKS];
    uint32_t               disk_count;
    NSTORAGE_IO_STATS      stats;
    NSTORAGE_CHILD_DEVICE  children[NSTORAGE_MAX_DISKS];
    uint32_t               child_count;
} NSTORAGE_DEVICE_EXT;

#endif
