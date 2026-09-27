#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NTFS_SIGNATURE     "NTFS    "
#define NTFS_MFT_RECORD_SIZE 1024
#define NTFS_MAX_PATH      4096
#define NTFS_MAX_FILENAME  255

#define NTFS_ATTR_STANDARD       0x10
#define NTFS_ATTR_DATA           0x80
#define NTFS_ATTR_INDEX_ROOT     0x90
#define NTFS_ATTR_INDEX_ALLOCATION 0xA0
#define NTFS_ATTR_FILENAME       0x30

#define NTFS_ATTR_FLAG_COMPRESSED  0x0001
#define NTFS_ATTR_FLAG_ENCRYPTED   0x4000
#define NTFS_ATTR_FLAG_SPARSE      0x8000

#define NTFS_FILE_REF_INDEX       0x01
#define NTFS_FILE_REF_NOT_INDEX   0x02

typedef struct __attribute__((packed)) {
    uint8_t  jump_boot[3];
    char     fs_type[8];
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t  reserved1[3];
    uint16_t reserved2;
    uint8_t  media_type;
    uint16_t reserved3;
    uint16_t sectors_per_track;
    uint16_t num_heads;
    uint32_t hidden_sectors;
    uint32_t reserved4;
    uint32_t reserved5;
    int64_t  total_sectors;
    int64_t  mft_lcn;
    int64_t  mft_mirror_lcn;
    int32_t  clusters_per_mft;
    int32_t  clusters_per_index;
    int64_t  volume_serial;
    uint32_t checksum;
} NTFS_BPB;

typedef struct __attribute__((packed)) {
    uint32_t signature;
    uint16_t update_seq_offset;
    uint16_t update_seq_size;
    int64_t  logfile_sequence;
    uint16_t sequence_number;
    uint16_t hard_link_count;
    uint16_t attributes_offset;
    uint16_t flags;
    uint32_t bytes_used;
    uint32_t bytes_allocated;
    int64_t  base_mft_record;
    uint16_t next_attribute_id;
    uint16_t reserved;
    uint32_t mft_record_number;
} NTFS_MFT_RECORD;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t length;
    uint8_t  non_resident;
    uint8_t  name_length;
    uint16_t name_offset;
    uint16_t flags;
    uint16_t attribute_id;
    union {
        struct {
            uint32_t value_length;
            uint16_t value_offset;
            uint8_t  indexed_flag;
            uint8_t  reserved;
        } resident;
        struct {
            uint64_t lowest_vcn;
            uint64_t highest_vcn;
            uint16_t data_runs_offset;
            uint16_t compression_unit;
            uint32_t reserved;
            uint64_t allocated_size;
            uint64_t data_size;
            uint64_t initialized_size;
        } nr;
    };
} NTFS_ATTRIBUTE;

typedef struct __attribute__((packed)) {
    int64_t  parent_dir_ref;
    int64_t  creation_time;
    int64_t  modification_time;
    int64_t  mft_change_time;
    int64_t  access_time;
    int64_t  allocated_size;
    int64_t  data_size;
    uint32_t file_attributes;
    uint8_t  reserved[4];
    uint8_t  name_length;
    uint8_t  namespace;
    char     name[];
} NTFS_FILENAME_ATTR;

typedef struct {
    NB_KERNEL_IFACE *kernel;
    NTFS_BPB *bpb;
    uint32_t bytes_per_cluster;
    NB_DEVICE_OBJECT *block_device;
    NB_LOCK lock;
    void *current_handle;
} NNTFS_DEVICE;

typedef struct {
    int64_t  mft_ref;
    int64_t  data_size;
    uint64_t file_pos;
    uint32_t data_run_clusters[256];
    uint32_t data_run_count;
} NNTFS_FILE_HANDLE;

NB_STATUS nntfs_init(NB_DRIVER_OBJECT *driver);
