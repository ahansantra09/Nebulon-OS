/**
 * nxfs.h - NXFS Filesystem Driver
 *
 * Provides NXFS filesystem services through the nbdrv framework.
 * Handles volume mounting, file I/O, directory operations, and
 * filesystem metadata management.
 */

#ifndef NBDRV_NXFS_H
#define NBDRV_NXFS_H

#include "nbdrv.h"

#define NXFS_DRIVER_NAME    "nxfs"
#define NXFS_VERSION_MAJOR  1
#define NXFS_VERSION_MINOR  0

#define NXFS_MAX_VOLUMES    16
#define NXFS_MAX_FILES      1024
#define NXFS_BLOCK_SIZE     4096
#define NXFS_MAX_PATH       260

/* Volume flags */
#define NXFS_VOL_MOUNTED    0x0001
#define NXFS_VOL_READONLY   0x0002
#define NXFS_VOL_ENCRYPTED  0x0004

/* File modes */
#define NXFS_MODE_READ      0x0001
#define NXFS_MODE_WRITE     0x0002
#define NXFS_MODE_CREATE    0x0004
#define NXFS_MODE_TRUNCATE  0x0008
#define NXFS_MODE_APPEND    0x0010

/* IOCTL codes */
#define NXFS_IOCTL_MOUNT_VOLUME     0x80010000
#define NXFS_IOCTL_UNMOUNT_VOLUME   0x80010004
#define NXFS_IOCTL_GET_FS_INFO      0x80010008
#define NXFS_IOCTL_SYNC             0x8001000C
#define NXFS_IOCTL_GET_FREE_SPACE   0x80010010
#define NXFS_IOCTL_FORMAT_VOLUME    0x80010014
#define NXFS_IOCTL_SNAPSHOT_CREATE  0x80010018
#define NXFS_IOCTL_SNAPSHOT_RESTORE 0x8001001C

/* File attribute flags */
#define NXFS_ATTR_NORMAL    0x00000080
#define NXFS_ATTR_READONLY  0x00000001
#define NXFS_ATTR_HIDDEN    0x00000002
#define NXFS_ATTR_SYSTEM    0x00000004
#define NXFS_ATTR_DIRECTORY 0x00000010
#define NXFS_ATTR_ARCHIVE   0x00000020
#define NXFS_ATTR_ENCRYPTED 0x00000400
#define NXFS_ATTR_COMPRESSED 0x00000800

#pragma pack(push, 1)

/* On-disk superblock */
typedef struct _NXFS_SUPERBLOCK {
    uint32_t magic;             /* 0x4E584653 = 'NXFS' */
    uint32_t version;
    uint32_t block_size;
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint64_t root_inode;
    uint64_t journal_inode;
    uint32_t inode_size;
    uint32_t inodes_per_block;
    uint64_t creation_time;
    uint32_t features;
    uint32_t flags;
    uint8_t  volume_guid[16];
    uint8_t  reserved[256];
} NXFS_SUPERBLOCK;

/* On-disk inode */
typedef struct _NXFS_INODE {
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint32_t size_low;
    uint32_t size_high;
    uint64_t atime;
    uint64_t mtime;
    uint64_t ctime;
    uint32_t links;
    uint32_t blocks;
    uint32_t direct[12];
    uint32_t indirect;
    uint32_t double_indirect;
    uint32_t triple_indirect;
    uint32_t flags;
    uint8_t  extended[64];
} NXFS_INODE;

/* Directory entry */
typedef struct _NXFS_DIRENTRY {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[256];
} NXFS_DIRENTRY;

#pragma pack(pop)

/* In-memory volume context */
typedef struct _NXFS_VOLUME {
    NB_DEVICE_OBJECT    *device;
    NXFS_SUPERBLOCK      superblock;
    uint32_t             flags;
    int                  mounted;
    NB_LOCK              lock;
    void                *cache;
    uint32_t             cache_size;
} NXFS_VOLUME;

/* In-memory file handle */
typedef struct _NXFS_FILE {
    NXFS_VOLUME         *volume;
    uint32_t             inode_num;
    NXFS_INODE           inode;
    uint32_t             mode;
    uint64_t             position;
    uint32_t             flags;
    NB_LOCK              lock;
} NXFS_FILE;

/* Driver extension (per-driver private data) */
typedef struct _NXFS_DRIVER_EXT {
    NXFS_VOLUME          volumes[NXFS_MAX_VOLUMES];
    uint32_t             volume_count;
    NB_LOCK              volume_lock;
    NB_KERNEL_IFACE     *kernel;
} NXFS_DRIVER_EXT;

/* Device extension (per-device private data) */
typedef struct _NXFS_DEVICE_EXT {
    NXFS_VOLUME         *volume;
    NXFS_DRIVER_EXT     *driver_ext;
} NXFS_DEVICE_EXT;

/* IOCTL input/output structures */
typedef struct _NXFS_MOUNT_INPUT {
    uint32_t device_id;
    uint32_t flags;
} NXFS_MOUNT_INPUT;

typedef struct _NXFS_FS_INFO_OUTPUT {
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint64_t block_size;
    uint32_t inode_count;
    uint32_t flags;
    uint8_t  volume_guid[16];
    char     label[32];
} NXFS_FS_INFO_OUTPUT;

typedef struct _NXFS_FREE_SPACE_OUTPUT {
    uint64_t free_bytes;
    uint64_t total_bytes;
    uint32_t free_inodes;
    uint32_t total_inodes;
} NXFS_FREE_SPACE_OUTPUT;

NB_STATUS nxfs_superblock_read(NXFS_VOLUME *vol, void *block_dev);
NB_STATUS nxfs_superblock_write(NXFS_VOLUME *vol, void *block_dev);
int       nxfs_superblock_validate(NXFS_SUPERBLOCK *sb);
NB_STATUS nxfs_volume_mount(NXFS_VOLUME *vol, NB_DEVICE_OBJECT *dev,
                            uint32_t flags, NB_KERNEL_IFACE *kernel);
NB_STATUS nxfs_volume_unmount(NXFS_VOLUME *vol, NB_KERNEL_IFACE *kernel);
NB_STATUS nxfs_volume_sync(NXFS_VOLUME *vol);
NB_STATUS nxfs_inode_read(NXFS_VOLUME *vol, uint32_t inode_num, NXFS_INODE *out);
NB_STATUS nxfs_inode_write(NXFS_VOLUME *vol, uint32_t inode_num, const NXFS_INODE *inode);
NB_STATUS nxfs_inode_alloc(NXFS_VOLUME *vol, uint32_t *out_num, const NXFS_INODE *inode);
NB_STATUS nxfs_inode_free(NXFS_VOLUME *vol, uint32_t inode_num);
uint32_t  nxfs_inode_size(const NXFS_INODE *inode);
void      nxfs_inode_set_size(NXFS_INODE *inode, uint32_t size);

#endif /* NBDRV_NXFS_H */
