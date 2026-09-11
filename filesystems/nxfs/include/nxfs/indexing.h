/*
 * indexing.h - Indexing Engine (STEP 3.17)
 */

#ifndef NXFS_INDEXING_H
#define NXFS_INDEXING_H

#include "nix.h"
#include "nxfs.h"

/* Indexing engine handle */
typedef struct {
    nxfs_volume_t  *volume;
    nix_handle_t   *nix;
    nxfs_bool_t     enabled;
} nxfs_indexing_engine_t;

/* Indexing operations */
nxfs_status_t nxfs_indexing_init(nxfs_indexing_engine_t *engine, nxfs_volume_t *vol);
nxfs_status_t nxfs_indexing_enable(nxfs_indexing_engine_t *engine);
nxfs_status_t nxfs_indexing_disable(nxfs_indexing_engine_t *engine);
nxfs_status_t nxfs_indexing_index_file(nxfs_indexing_engine_t *engine, nxfs_inode_t inode);
nxfs_status_t nxfs_indexing_remove_file(nxfs_indexing_engine_t *engine, nxfs_inode_t inode);
nxfs_status_t nxfs_indexing_search(nxfs_indexing_engine_t *engine, const char *pattern,
                                    uint64_t *results, uint32_t *count);
nxfs_status_t nxfs_indexing_rebuild(nxfs_indexing_engine_t *engine);

#endif /* NXFS_INDEXING_H */
