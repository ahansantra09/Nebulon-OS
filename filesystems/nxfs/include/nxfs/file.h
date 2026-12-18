/*
 * file.h - File Operations (STEP 3.7)
 */

#ifndef NXFS_FILE_H
#define NXFS_FILE_H

#include "nxfs.h"

/* File handle */
typedef struct {
    nxfs_volume_t  *volume;
    nxfs_inode_t    inode;
    uint64_t        position;
    uint32_t        flags;
    int             ref_count;
    nxfs_inode_t    owner;
} nxfs_file_handle_t;

/* File open flags */
#define NXFS_O_RDONLY    0x0000
#define NXFS_O_WRONLY    0x0001
#define NXFS_O_RDWR      0x0002
#define NXFS_O_CREATE    0x0100
#define NXFS_O_TRUNCATE  0x0200
#define NXFS_O_APPEND    0x0400
#define NXFS_O_EXCLUSIVE 0x0800

/* File operations */
nxfs_status_t nxfs_file_open(nxfs_volume_t *vol, const char *path,
                              uint32_t flags, nxfs_file_handle_t **handle);
nxfs_status_t nxfs_file_close(nxfs_file_handle_t *handle);
nxfs_ssize_t  nxfs_file_read(nxfs_file_handle_t *handle, void *buf, nxfs_size_t count);
nxfs_ssize_t  nxfs_file_write(nxfs_file_handle_t *handle, const void *buf, nxfs_size_t count);
nxfs_status_t nxfs_file_seek(nxfs_file_handle_t *handle, int64_t offset, int whence);
nxfs_status_t nxfs_file_truncate(nxfs_file_handle_t *handle, nxfs_size_t size);
nxfs_status_t nxfs_file_stat(nxfs_volume_t *vol, const char *path, nxfs_inode_t *inode);
nxfs_status_t nxfs_file_delete(nxfs_volume_t *vol, const char *path);
nxfs_status_t nxfs_file_rename(nxfs_volume_t *vol, const char *old_path, const char *new_path);

/* Hard link operations */
nxfs_status_t nxfs_link(nxfs_volume_t *vol, const char *existing_path, const char *new_path);
nxfs_status_t nxfs_unlink(nxfs_volume_t *vol, const char *path);

/* Extended attribute operations */
typedef struct {
    char        name[64];
    uint32_t    name_len;
    void       *value;
    uint32_t    value_len;
    uint32_t    flags;
} nxfs_ea_t;

#define NXFS_EA_FLAG_NEED_EA  0x80

nxfs_status_t nxfs_set_ea(nxfs_volume_t *vol, const char *path, const nxfs_ea_t *ea);
nxfs_status_t nxfs_get_ea(nxfs_volume_t *vol, const char *path, const char *name, nxfs_ea_t *ea);
nxfs_status_t nxfs_delete_ea(nxfs_volume_t *vol, const char *path, const char *name);
nxfs_status_t nxfs_list_ea(nxfs_volume_t *vol, const char *path, char *buf, uint32_t *buf_size);

/* Alternate Data Stream operations */
nxfs_status_t nxfs_stream_open(nxfs_volume_t *vol, const char *path, const char *stream_name,
                                uint32_t flags, nxfs_file_handle_t **handle);
nxfs_status_t nxfs_stream_delete(nxfs_volume_t *vol, const char *path, const char *stream_name);
nxfs_status_t nxfs_stream_list(nxfs_volume_t *vol, const char *path, char *buf, uint32_t *buf_size);

/* Reparse point operations (symlinks, mount points) */
#define NXFS_REPARSE_TAG_SYMLINK     0xA000000C
#define NXFS_REPARSE_TAG_MOUNT_POINT 0xA0000003

typedef struct {
    uint32_t    reparse_tag;
    uint16_t    reparse_data_length;
    uint16_t    reserved;
    uint8_t     reparse_data[1];    /* Variable length */
} nxfs_reparse_point_t;

nxfs_status_t nxfs_set_reparse_point(nxfs_volume_t *vol, const char *path,
                                       uint32_t tag, const void *data, uint32_t data_len);
nxfs_status_t nxfs_get_reparse_point(nxfs_volume_t *vol, const char *path,
                                       uint32_t *tag, void *data, uint32_t *data_len);
nxfs_status_t nxfs_delete_reparse_point(nxfs_volume_t *vol, const char *path);
nxfs_status_t nxfs_readlink(nxfs_volume_t *vol, const char *path, char *buf, uint32_t buf_size);

/* Object ID operations */
nxfs_status_t nxfs_set_object_id(nxfs_volume_t *vol, const char *path, const nxfs_uuid_t *oid);
nxfs_status_t nxfs_get_object_id(nxfs_volume_t *vol, const char *path, nxfs_uuid_t *oid);

/* Sparse file operations */
nxfs_status_t nxfs_set_sparse(nxfs_volume_t *vol, const char *path, nxfs_bool_t sparse);
nxfs_status_t nxfs_fsctl_query_sparse(nxfs_volume_t *vol, const char *path, nxfs_bool_t *sparse);

nxfs_inode_t nxfs_find_file(nxfs_volume_t *vol, const char *path);
#endif /* NXFS_FILE_H */
