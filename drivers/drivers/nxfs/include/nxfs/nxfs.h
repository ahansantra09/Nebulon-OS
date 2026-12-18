#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NXFS_MAGIC          0x4E454258
#define NXFS_BLOCK_SIZE     4096
#define NXFS_MAX_FILENAME   255
#define NXFS_MAX_PATH       4096
#define NXFS_INODES_PER_BLOCK 128
#define NXFS_DIRECT_BLOCKS  12
#define NXFS_INODE_SIZE     128

#define NXFS_FT_UNKNOWN  0
#define NXFS_FT_REG_FILE 1
#define NXFS_FT_DIR      2
#define NXFS_FT_SYMLINK  7

#define NXFS_S_IFREG  0x8000
#define NXFS_S_IFDIR  0x4000

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint64_t root_inode;
    uint64_t journal_inode;
    uint32_t block_size;
    uint32_t inode_size;
    uint64_t inode_count;
    uint64_t free_inodes;
    uint32_t flags;
    uint8_t  uuid[16];
    char     volume_name[16];
    uint32_t crc32;
} NXFS_SUPERBLOCK;

typedef struct __attribute__((packed)) {
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint64_t size;
    uint64_t atime;
    uint64_t mtime;
    uint64_t ctime;
    uint32_t links_count;
    uint32_t blocks;
    uint32_t block_pointers[15];
    uint32_t flags;
    uint32_t crc32;
} NXFS_INODE;

typedef struct __attribute__((packed)) {
    uint64_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[];
} NXFS_DIR_ENTRY;

typedef struct {
    NB_KERNEL_IFACE *kernel;
    NXFS_SUPERBLOCK *sb;
    NXFS_INODE *root_inode;
    NB_DEVICE_OBJECT *block_device;
    NB_LOCK lock;
    void *current_handle;
} NXFS_DEVICE;

typedef struct {
    NXFS_INODE inode;
    uint64_t file_pos;
} NXFS_FILE_HANDLE;

NB_STATUS nxfs_init(NB_DRIVER_OBJECT *driver);
