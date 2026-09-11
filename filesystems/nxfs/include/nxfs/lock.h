/*
 * lock.h - File Locking (STEP 3.10)
 */

#ifndef NXFS_LOCK_H
#define NXFS_LOCK_H

#include "nxfs_types.h"
#include "nxfs/mutex.h"

/* Lock types */
#define NXFS_LOCK_SHARED     0x01
#define NXFS_LOCK_EXCLUSIVE  0x02

/* Lock flags */
#define NXFS_LOCK_WAIT       0x10

/* Lock record */
typedef struct nxfs_lock {
    nxfs_inode_t        inode;
    uint64_t            offset;
    uint64_t            length;     /* 0 = to EOF */
    uint32_t            type;       /* NXFS_LOCK_SHARED / EXCLUSIVE */
    nxfs_inode_t        owner;      /* Lock owner (process/file handle ID) */
    struct nxfs_lock   *next;
} nxfs_lock_t;

/* Lock table */
typedef struct {
    nxfs_lock_t *locks;
    uint32_t     count;
    uint32_t     max_locks;
    nxfs_mutex_t mutex;
} nxfs_lock_table_t;

/* Lock operations */
nxfs_status_t nxfs_lock_init(nxfs_lock_table_t *table, uint32_t max_locks);
void          nxfs_lock_destroy(nxfs_lock_table_t *table);
nxfs_status_t nxfs_lock_acquire(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                 uint64_t offset, uint64_t length,
                                 uint32_t type, nxfs_inode_t owner);
nxfs_status_t nxfs_lock_release(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                 uint64_t offset, uint64_t length, nxfs_inode_t owner);
nxfs_status_t nxfs_lock_check(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                uint64_t offset, uint64_t length, uint32_t type);
void          nxfs_lock_release_all(nxfs_lock_table_t *table, nxfs_inode_t owner);

#endif /* NXFS_LOCK_H */
