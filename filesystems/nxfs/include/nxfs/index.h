/*
 * index.h - B+ Tree Directory Indexing
 *
 * Provides O(log n) directory operations using a B+ tree
 * with INDEX_ALLOCATION support for large directories.
 */

#ifndef NXFS_INDEX_H
#define NXFS_INDEX_H

#include "nxfs.h"

#define INDEX_BLOCK_MAGIC   0x44584E49  /* "INDX" */
#define INDEX_BLOCK_FLAG_LEAF   0x01
#define INDEX_BLOCK_HDR_SIZE    sizeof(nxfs_index_block_header_t)

#define INDEX_ENTRY_INTERIOR    0x0001

nxfs_status_t nxfs_btree_lookup(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name, nxfs_inode_t *result);

nxfs_status_t nxfs_btree_insert(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name, nxfs_inode_t file_inode);

nxfs_status_t nxfs_btree_remove(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                 const char *name);

nxfs_status_t nxfs_btree_read_entries(nxfs_volume_t *vol, nxfs_inode_t dir_inode,
                                       uint32_t start_pos, nxfs_inode_t *inodes,
                                       uint32_t max_count, uint32_t *actual_count);

#endif /* NXFS_INDEX_H */
