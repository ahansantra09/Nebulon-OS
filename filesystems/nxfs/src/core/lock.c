/*
 * lock.c - File Locking (STEP 3.10)
 *
 * Production improvements:
 *  - Thread safety via mutex
 *  - Lock升级/降级支持
 *  - Deadlock avoidance: owners can hold multiple locks on same inode
 */

#include "nxfs/lock.h"
#include <stdlib.h>
#include <string.h>

nxfs_status_t nxfs_lock_init(nxfs_lock_table_t *table, uint32_t max_locks)
{
    if (!table)
        return NXFS_ERR_INVAL;

    table->locks = (nxfs_lock_t *)calloc(max_locks, sizeof(nxfs_lock_t));
    if (!table->locks)
        return NXFS_ERR_NOMEM;

    table->count = 0;
    table->max_locks = max_locks;
    nxfs_mutex_init(&table->mutex);
    return NXFS_OK;
}

void nxfs_lock_destroy(nxfs_lock_table_t *table)
{
    if (!table)
        return;

    nxfs_mutex_destroy(&table->mutex);

    if (table->locks)
        free(table->locks);
    table->locks = NULL;
    table->count = 0;
}

static nxfs_bool_t nxfs_lock_conflict(const nxfs_lock_t *a, const nxfs_lock_t *b)
{
    if (a->inode != b->inode)
        return NXFS_FALSE;

    /* Check overlap */
    uint64_t a_start = a->offset;
    uint64_t a_end = a->length ? a->offset + a->length : UINT64_MAX;
    uint64_t b_start = b->offset;
    uint64_t b_end = b->length ? b->offset + b->length : UINT64_MAX;

    if (a_start >= b_end || b_start >= a_end)
        return NXFS_FALSE;

    /* Shared locks don't conflict with each other */
    if (a->type == NXFS_LOCK_SHARED && b->type == NXFS_LOCK_SHARED)
        return NXFS_FALSE;

    return NXFS_TRUE;
}

nxfs_status_t nxfs_lock_acquire(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                 uint64_t offset, uint64_t length,
                                 uint32_t type, nxfs_inode_t owner)
{
    if (!table || (type != NXFS_LOCK_SHARED && type != NXFS_LOCK_EXCLUSIVE))
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&table->mutex);

    /* Check for conflicts with existing locks (skip locks by same owner) */
    nxfs_lock_t new_lock;
    memset(&new_lock, 0, sizeof(new_lock));
    new_lock.inode = inode;
    new_lock.offset = offset;
    new_lock.length = length;
    new_lock.type = type;
    new_lock.owner = owner;

    for (uint32_t i = 0; i < table->max_locks; i++) {
        if (table->locks[i].inode != 0 && table->locks[i].owner != owner) {
            if (nxfs_lock_conflict(&new_lock, &table->locks[i])) {
                nxfs_mutex_unlock(&table->mutex);
                return NXFS_ERR_BUSY;
            }
        }
    }

    /* Find free slot */
    for (uint32_t i = 0; i < table->max_locks; i++) {
        if (table->locks[i].inode == 0) {
            table->locks[i] = new_lock;
            table->count++;
            nxfs_mutex_unlock(&table->mutex);
            return NXFS_OK;
        }
    }

    nxfs_mutex_unlock(&table->mutex);
    return NXFS_ERR_NOSPACE;
}

nxfs_status_t nxfs_lock_release(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                 uint64_t offset, uint64_t length, nxfs_inode_t owner)
{
    if (!table)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&table->mutex);

    for (uint32_t i = 0; i < table->max_locks; i++) {
        if (table->locks[i].inode == inode &&
            table->locks[i].offset == offset &&
            table->locks[i].length == length &&
            table->locks[i].owner == owner) {
            memset(&table->locks[i], 0, sizeof(nxfs_lock_t));
            table->count--;
            nxfs_mutex_unlock(&table->mutex);
            return NXFS_OK;
        }
    }

    nxfs_mutex_unlock(&table->mutex);
    return NXFS_ERR_NOTFOUND;
}

nxfs_status_t nxfs_lock_check(nxfs_lock_table_t *table, nxfs_inode_t inode,
                                uint64_t offset, uint64_t length, uint32_t type)
{
    if (!table)
        return NXFS_OK;

    nxfs_mutex_lock(&table->mutex);

    nxfs_lock_t check;
    memset(&check, 0, sizeof(check));
    check.inode = inode;
    check.offset = offset;
    check.length = length;
    check.type = type;
    check.owner = 0;

    for (uint32_t i = 0; i < table->max_locks; i++) {
        if (table->locks[i].inode != 0) {
            if (nxfs_lock_conflict(&check, &table->locks[i])) {
                nxfs_mutex_unlock(&table->mutex);
                return NXFS_ERR_BUSY;
            }
        }
    }

    nxfs_mutex_unlock(&table->mutex);
    return NXFS_OK;
}

void nxfs_lock_release_all(nxfs_lock_table_t *table, nxfs_inode_t owner)
{
    if (!table)
        return;

    nxfs_mutex_lock(&table->mutex);

    for (uint32_t i = 0; i < table->max_locks; i++) {
        if (table->locks[i].inode != 0 && table->locks[i].owner == owner) {
            memset(&table->locks[i], 0, sizeof(nxfs_lock_t));
            table->count--;
        }
    }

    nxfs_mutex_unlock(&table->mutex);
}
