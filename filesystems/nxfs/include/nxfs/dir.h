/*
 * dir.h - Directory Operations (STEP 3.8)
 */

#ifndef NXFS_DIR_H
#define NXFS_DIR_H

#include "nxfs.h"
#include "file.h"

/* Directory entry */
typedef struct {
    nxfs_inode_t    inode;
    char            name[NXFS_MAX_NAME];
    nxfs_file_type_t type;
    uint64_t        size;
    uint32_t        attributes;
} nxfs_dirent_t;

/* Directory handle */
typedef struct {
    nxfs_volume_t  *volume;
    nxfs_inode_t    inode;
    uint64_t        position;
    int             ref_count;
} nxfs_dir_handle_t;

/* Directory operations */
nxfs_status_t nxfs_dir_open(nxfs_volume_t *vol, const char *path,
                             nxfs_dir_handle_t **handle);
nxfs_status_t nxfs_dir_close(nxfs_dir_handle_t *handle);
nxfs_status_t nxfs_dir_read(nxfs_dir_handle_t *handle, nxfs_dirent_t *entry);
nxfs_status_t nxfs_dir_seek(nxfs_dir_handle_t *handle, uint64_t position);
nxfs_status_t nxfs_dir_create(nxfs_volume_t *vol, const char *path, uint32_t attrs);
nxfs_status_t nxfs_dir_delete(nxfs_volume_t *vol, const char *path);
nxfs_status_t nxfs_dir_rename(nxfs_volume_t *vol, const char *old_path, const char *new_path);
nxfs_bool_t   nxfs_dir_is_empty(nxfs_volume_t *vol, const char *path);

#endif /* NXFS_DIR_H */
