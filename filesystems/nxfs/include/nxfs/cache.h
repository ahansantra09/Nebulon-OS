/*
 * cache.h - Cache Manager (STEP 3.15)
 */

#ifndef NXFS_CACHE_H
#define NXFS_CACHE_H

#include "nxfs_types.h"
#include "nxfs/mutex.h"

/* Cache entry flags */
#define CACHE_FLAG_DIRTY     0x01
#define CACHE_FLAG_LOCKED    0x02
#define CACHE_FLAG_PINNED    0x04

/* Cache entry */
typedef struct nxfs_cache_entry {
    uint64_t                key;        /* Sector/cluster number */
    void                   *data;
    uint32_t                size;
    uint32_t                flags;
    uint32_t                access_count;
    uint64_t                last_access;
    uint32_t                hash_slot;  /* Index into hash table for O(1) removal */
    struct nxfs_cache_entry *prev;      /* LRU list */
    struct nxfs_cache_entry *next;
} nxfs_cache_entry_t;

/* Cache configuration */
typedef struct {
    uint32_t    max_entries;        /* Max cache entries */
    uint32_t    entry_size;         /* Size of each cache entry */
    uint32_t    max_dirty;          /* Max dirty entries before flush */
} nxfs_cache_config_t;

/* Cache handle */
typedef struct {
    nxfs_cache_entry_t  *entries;
    uint32_t             entry_count;
    uint32_t             max_entries;
    uint32_t             entry_size;
    uint32_t             dirty_count;
    uint32_t             max_dirty;
    uint32_t            *hash_table;
    uint32_t             hash_size;
    nxfs_cache_entry_t  *lru_head;
    nxfs_cache_entry_t  *lru_tail;
    void                *backend_ctx;
    nxfs_status_t      (*backend_read)(void *ctx, uint64_t key, void *buf, uint32_t size);
    nxfs_status_t      (*backend_write)(void *ctx, uint64_t key, const void *buf, uint32_t size);
    nxfs_mutex_t         mutex;
} nxfs_cache_t;

/* Cache operations */
nxfs_status_t nxfs_cache_init(nxfs_cache_t *cache, const nxfs_cache_config_t *config);
void          nxfs_cache_destroy(nxfs_cache_t *cache);
nxfs_status_t nxfs_cache_read(nxfs_cache_t *cache, uint64_t key, void *buf, uint32_t size);
nxfs_status_t nxfs_cache_write(nxfs_cache_t *cache, uint64_t key, const void *buf, uint32_t size);
nxfs_status_t nxfs_cache_flush(nxfs_cache_t *cache);
nxfs_status_t nxfs_cache_flush_entry(nxfs_cache_t *cache, uint64_t key);
void          nxfs_cache_invalidate(nxfs_cache_t *cache, uint64_t key);
void          nxfs_cache_set_backend(nxfs_cache_t *cache, void *ctx,
                                      nxfs_status_t (*read)(void*, uint64_t, void*, uint32_t),
                                      nxfs_status_t (*write)(void*, uint64_t, const void*, uint32_t));

/* Write coalescing: write multiple contiguous clusters in one backend call */
nxfs_status_t nxfs_cache_write_coalesced(nxfs_cache_t *cache, uint64_t start_key,
                                          const void *buf, uint32_t cluster_count);

#endif /* NXFS_CACHE_H */
