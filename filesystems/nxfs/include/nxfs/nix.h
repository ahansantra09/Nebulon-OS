/*
 * nix.h - NIX Search Index Database (STEP 3.16)
 */

#ifndef NXFS_NIX_H
#define NXFS_NIX_H

#include "nxfs_types.h"

/* NIX header */
typedef struct {
    uint32_t        magic;          /* NIX_MAGIC */
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        index_count;
    uint32_t        max_indices;
    uint64_t        total_size;
    uint32_t        checksum;
    uint8_t         reserved[480];
} nix_header_t;

/* Index types */
typedef enum {
    NIX_INDEX_FILENAME    = 0,
    NIX_INDEX_CONTENT     = 1,
    NIX_INDEX_METADATA    = 2,
    NIX_INDEX_PATH        = 3,
    NIX_INDEX_CUSTOM      = 0x80
} nix_index_type_t;

/* Index entry */
typedef struct {
    char            name[64];
    uint32_t        type;           /* nix_index_type_t */
    uint32_t        flags;
    uint64_t        entry_count;
    uint64_t        data_offset;
    uint64_t        data_size;
    uint32_t        checksum;
    uint8_t         reserved[32];
} nix_index_entry_t;

/* NIX handle */
typedef struct {
    nix_header_t    *header;
    nix_index_entry_t *indices;
    uint32_t         index_count;
    void            *index_data;
    uint64_t         index_data_size;
    nxfs_bool_t      dirty;
} nix_handle_t;

/* NIX operations */
nxfs_status_t nix_open(nix_handle_t *nix, void *data, uint32_t size);
nxfs_status_t nix_close(nix_handle_t *nix);
nxfs_status_t nix_create_index(nix_handle_t *nix, const char *name, nix_index_type_t type);
nxfs_status_t nix_delete_index(nix_handle_t *nix, const char *name);
nxfs_status_t nix_add_entry(nix_handle_t *nix, const char *index_name,
                             const char *key, uint64_t inode);
nxfs_status_t nix_remove_entry(nix_handle_t *nix, const char *index_name, const char *key);
nxfs_status_t nix_lookup(nix_handle_t *nix, const char *index_name,
                          const char *key, uint64_t *inode);
nxfs_status_t nix_search(nix_handle_t *nix, const char *index_name,
                          const char *pattern, uint64_t *results, uint32_t *count);
nxfs_status_t nix_serialize(nix_handle_t *nix, void *buf, uint32_t *size);

#endif /* NXFS_NIX_H */
