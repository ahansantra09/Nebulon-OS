/*
 * cache.c - Cache Manager (STEP 3.15)
 *
 * Improvements over original:
 *  1. Open-addressing hash table for O(1) key lookup (linear probing,
 *     2x load factor, tombstone-aware insertion).
 *  2. Dirty-count threshold enforcement — flush oldest dirty pages
 *     before allowing a new dirty entry when dirty_count >= max_dirty.
 *  3. Write errors from eviction are propagated to the caller instead
 *     of being silently discarded.
 *  4. LRU list operations are self-contained and handle head / tail /
 *     middle / single-entry cases correctly during rapid evictions.
 *  5. Bounds-checked memcpy in both read paths — copy size is clamped
 *     to min(buf_size, entry->size, entry_size).
 *  6. Thread safety via recursive mutex (all public APIs are safe).
 */

#include "nxfs/cache.h"
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/*  Hash-table sentinels                                               */
/* ------------------------------------------------------------------ */

#define CACHE_HASH_EMPTY     UINT32_MAX
#define CACHE_HASH_TOMBSTONE (UINT32_MAX - 1)

/* ------------------------------------------------------------------ */
/*  Hash helpers                                                       */
/* ------------------------------------------------------------------ */

/* FNV-1a inspired mix for open-addressing. */
static uint32_t cache_hash(uint64_t key, uint32_t table_size)
{
    uint64_t h = key;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h ^= h >> 16;
    return (uint32_t)(h % table_size);
}

/* Return the hash-table slot that contains `key`, or CACHE_HASH_EMPTY. */
static uint32_t cache_hash_find(const nxfs_cache_t *cache, uint64_t key)
{
    uint32_t idx   = cache_hash(key, cache->hash_size);
    uint32_t start = idx;

    for (;;) {
        uint32_t val = cache->hash_table[idx];
        if (val == CACHE_HASH_EMPTY)
            return CACHE_HASH_EMPTY;
        if (val != CACHE_HASH_TOMBSTONE && cache->entries[val].key == key)
            return idx;
        idx = (idx + 1) % cache->hash_size;
        if (idx == start)
            return CACHE_HASH_EMPTY;
    }
}

/* Insert `key -> entry_idx` into the hash table.
 * Returns NXFS_OK on success, NXFS_ERR_NOMEM if the table is full
 * (should never happen at 2x load factor).                                      */
static nxfs_status_t cache_hash_insert(nxfs_cache_t *cache, uint64_t key,
                                       uint32_t entry_idx)
{
    uint32_t idx       = cache_hash(key, cache->hash_size);
    uint32_t start     = idx;
    uint32_t first_free = CACHE_HASH_EMPTY;

    for (;;) {
        uint32_t val = cache->hash_table[idx];

        if (val == CACHE_HASH_EMPTY) {
            /* Use the first tombstone we saw, or this empty slot. */
            uint32_t slot = (first_free != CACHE_HASH_EMPTY) ? first_free : idx;
            cache->hash_table[slot] = entry_idx;
            cache->entries[entry_idx].hash_slot = slot;
            return NXFS_OK;
        }

        if (val == CACHE_HASH_TOMBSTONE) {
            if (first_free == CACHE_HASH_EMPTY)
                first_free = idx;
        } else if (cache->entries[val].key == key) {
            /* Key already present — update the mapping. */
            cache->hash_table[idx] = entry_idx;
            cache->entries[entry_idx].hash_slot = idx;
            return NXFS_OK;
        }

        idx = (idx + 1) % cache->hash_size;
        if (idx == start)
            return NXFS_ERR_NOMEM;
    }
}

/* Remove `key` from the hash table (mark slot as tombstone). */
static void cache_hash_remove(nxfs_cache_t *cache, uint64_t key)
{
    uint32_t idx = cache_hash_find(cache, key);
    if (idx != CACHE_HASH_EMPTY)
        cache->hash_table[idx] = CACHE_HASH_TOMBSTONE;
}

/* ------------------------------------------------------------------ */
/*  LRU list helpers (all handle head / tail / middle / empty)         */
/* ------------------------------------------------------------------ */

static void lru_remove(nxfs_cache_t *cache, nxfs_cache_entry_t *entry)
{
    if (!entry)
        return;

    if (entry->prev)
        entry->prev->next = entry->next;
    else
        cache->lru_head = entry->next;          /* was head */

    if (entry->next)
        entry->next->prev = entry->prev;
    else
        cache->lru_tail = entry->prev;          /* was tail */

    entry->prev = NULL;
    entry->next = NULL;
}

static void lru_push_head(nxfs_cache_t *cache, nxfs_cache_entry_t *entry)
{
    entry->prev = NULL;
    entry->next = cache->lru_head;

    if (cache->lru_head)
        cache->lru_head->prev = entry;
    else
        cache->lru_tail = entry;                /* list was empty */

    cache->lru_head = entry;
}

static void lru_touch(nxfs_cache_t *cache, nxfs_cache_entry_t *entry)
{
    if (entry == cache->lru_head)
        return;
    lru_remove(cache, entry);
    lru_push_head(cache, entry);
}

/* ------------------------------------------------------------------ */
/*  Dirty-threshold enforcement                                        */
/* ------------------------------------------------------------------ */

/* Walk from LRU tail toward head, flushing every dirty entry found,
 * until dirty_count drops below max_dirty or the list is exhausted.
 * Returns the first error encountered, or NXFS_OK.                    */
static nxfs_status_t cache_flush_under_threshold(nxfs_cache_t *cache)
{
    nxfs_cache_entry_t *entry = cache->lru_tail;

    while (entry && cache->dirty_count >= cache->max_dirty) {
        nxfs_cache_entry_t *prev = entry->prev;

        if ((entry->flags & CACHE_FLAG_DIRTY) && cache->backend_write) {
            nxfs_status_t st = cache->backend_write(
                cache->backend_ctx, entry->key, entry->data, entry->size);
            if (st != NXFS_OK)
                return st;
            entry->flags &= ~CACHE_FLAG_DIRTY;
            cache->dirty_count--;
        }

        entry = prev;
    }

    return NXFS_OK;
}

/* ------------------------------------------------------------------ */
/*  Eviction                                                           */
/* ------------------------------------------------------------------ */

/* Pop the LRU tail, flush it if dirty (propagating write errors),
 * remove it from the hash table and return it through *out.
 * *out is NULL when no evictable entry exists.                        */
static nxfs_status_t cache_evict(nxfs_cache_t *cache,
                                 nxfs_cache_entry_t **out)
{
    *out = NULL;

    nxfs_cache_entry_t *victim = cache->lru_tail;
    if (!victim)
        return NXFS_OK;

    /* Flush dirty entry — propagate any write error. */
    if (victim->flags & CACHE_FLAG_DIRTY) {
        if (cache->backend_write) {
            nxfs_status_t st = cache->backend_write(
                cache->backend_ctx, victim->key, victim->data, victim->size);
            if (st != NXFS_OK)
                return st;           /* do NOT discard — caller sees error */
        }
        cache->dirty_count--;
    }

    lru_remove(cache, victim);
    cache_hash_remove(cache, victim->key);

    victim->key   = UINT64_MAX;
    victim->flags = 0;
    victim->size  = 0;
    cache->entry_count--;

    *out = victim;
    return NXFS_OK;
}

/* ------------------------------------------------------------------ */
/*  Public API                                                         */
/* ------------------------------------------------------------------ */

nxfs_status_t nxfs_cache_init(nxfs_cache_t *cache,
                              const nxfs_cache_config_t *config)
{
    if (!cache || !config || config->max_entries == 0)
        return NXFS_ERR_INVAL;

    memset(cache, 0, sizeof(nxfs_cache_t));

    cache->max_entries = config->max_entries;
    cache->entry_size  = config->entry_size;
    cache->max_dirty   = config->max_dirty;

    /* ---- hash table (2x buckets → load factor ≈ 0.5) ---- */
    cache->hash_size  = config->max_entries * 2;
    cache->hash_table = (uint32_t *)calloc(cache->hash_size, sizeof(uint32_t));
    if (!cache->hash_table)
        return NXFS_ERR_NOMEM;

    for (uint32_t i = 0; i < cache->hash_size; i++)
        cache->hash_table[i] = CACHE_HASH_EMPTY;

    /* ---- entries ---- */
    cache->entries = (nxfs_cache_entry_t *)calloc(config->max_entries,
                                                   sizeof(nxfs_cache_entry_t));
    if (!cache->entries) {
        free(cache->hash_table);
        return NXFS_ERR_NOMEM;
    }

    for (uint32_t i = 0; i < config->max_entries; i++) {
        cache->entries[i].data = calloc(1, config->entry_size);
        if (!cache->entries[i].data) {
            for (uint32_t j = 0; j < i; j++)
                free(cache->entries[j].data);
            free(cache->entries);
            free(cache->hash_table);
            return NXFS_ERR_NOMEM;
        }
        cache->entries[i].key       = UINT64_MAX;
        cache->entries[i].hash_slot = CACHE_HASH_EMPTY;

        /* Build initial LRU chain (all entries are free / "cold"). */
        cache->entries[i].prev = (i > 0) ? &cache->entries[i - 1] : NULL;
        cache->entries[i].next = (i < config->max_entries - 1)
                                     ? &cache->entries[i + 1]
                                     : NULL;
    }

    cache->lru_head = &cache->entries[0];
    cache->lru_tail = &cache->entries[config->max_entries - 1];

    nxfs_mutex_init(&cache->mutex);

    return NXFS_OK;
}

void nxfs_cache_destroy(nxfs_cache_t *cache)
{
    if (!cache)
        return;

    nxfs_mutex_destroy(&cache->mutex);

    if (cache->entries) {
        for (uint32_t i = 0; i < cache->max_entries; i++)
            free(cache->entries[i].data);
        free(cache->entries);
    }

    free(cache->hash_table);
    memset(cache, 0, sizeof(nxfs_cache_t));
}

/* ---- read ---- */

nxfs_status_t nxfs_cache_read(nxfs_cache_t *cache, uint64_t key,
                               void *buf, uint32_t size)
{
    if (!cache || !buf)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&cache->mutex);

    uint32_t slot = cache_hash_find(cache, key);

    if (slot != CACHE_HASH_EMPTY) {
        /* ---- cache hit ---- */
        nxfs_cache_entry_t *entry = &cache->entries[cache->hash_table[slot]];

        lru_touch(cache, entry);
        entry->access_count++;

        /* Bounds-checked copy. */
        uint32_t copy = size < entry->size ? size : entry->size;
        if (copy > cache->entry_size)
            copy = cache->entry_size;
        memcpy(buf, entry->data, copy);

        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_OK;
    }

    /* ---- cache miss ---- */
    if (!cache->backend_read) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_ERR_IO;
    }

    nxfs_cache_entry_t *entry = NULL;
    nxfs_status_t st = cache_evict(cache, &entry);
    if (st != NXFS_OK) {
        nxfs_mutex_unlock(&cache->mutex);
        return st;
    }
    if (!entry) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_ERR_NOMEM;
    }

    st = cache->backend_read(cache->backend_ctx, key,
                             entry->data, cache->entry_size);
    if (st != NXFS_OK) {
        nxfs_mutex_unlock(&cache->mutex);
        return st;
    }

    entry->key          = key;
    entry->size         = cache->entry_size;
    entry->access_count = 1;
    entry->flags        = 0;

    st = cache_hash_insert(cache, key,
                           (uint32_t)(entry - cache->entries));
    if (st != NXFS_OK) {
        nxfs_mutex_unlock(&cache->mutex);
        return st;
    }

    lru_push_head(cache, entry);
    cache->entry_count++;

    /* Bounds-checked copy. */
    uint32_t copy = size < entry->size ? size : entry->size;
    if (copy > cache->entry_size)
        copy = cache->entry_size;
    memcpy(buf, entry->data, copy);

    nxfs_mutex_unlock(&cache->mutex);
    return NXFS_OK;
}

/* ---- write ---- */

nxfs_status_t nxfs_cache_write(nxfs_cache_t *cache, uint64_t key,
                                const void *buf, uint32_t size)
{
    if (!cache || !buf)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&cache->mutex);

    uint32_t slot = cache_hash_find(cache, key);

    if (slot != CACHE_HASH_EMPTY) {
        /* ---- cache hit: update in place ---- */
        nxfs_cache_entry_t *entry = &cache->entries[cache->hash_table[slot]];

        uint32_t copy = size < cache->entry_size ? size : cache->entry_size;
        memcpy(entry->data, buf, copy);
        entry->size = cache->entry_size;

        if (!(entry->flags & CACHE_FLAG_DIRTY)) {
            nxfs_status_t st = cache_flush_under_threshold(cache);
            if (st != NXFS_OK) {
                nxfs_mutex_unlock(&cache->mutex);
                return st;
            }
            cache->dirty_count++;
        }
        entry->flags |= CACHE_FLAG_DIRTY;

        lru_touch(cache, entry);
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_OK;
    }

    /* ---- cache miss: evict, insert, write ---- */
    {
        nxfs_status_t st = cache_flush_under_threshold(cache);
        if (st != NXFS_OK) {
            nxfs_mutex_unlock(&cache->mutex);
            return st;
        }
    }

    nxfs_cache_entry_t *entry = NULL;
    {
        nxfs_status_t st = cache_evict(cache, &entry);
        if (st != NXFS_OK) {
            nxfs_mutex_unlock(&cache->mutex);
            return st;
        }
    }
    if (!entry) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_ERR_NOMEM;
    }

    entry->key  = key;
    entry->size = cache->entry_size;

    uint32_t copy = size < cache->entry_size ? size : cache->entry_size;
    memcpy(entry->data, buf, copy);

    cache->dirty_count++;
    entry->flags |= CACHE_FLAG_DIRTY;

    {
        nxfs_status_t st = cache_hash_insert(
            cache, key, (uint32_t)(entry - cache->entries));
        if (st != NXFS_OK) {
            nxfs_mutex_unlock(&cache->mutex);
            return st;
        }
    }

    lru_push_head(cache, entry);
    cache->entry_count++;

    nxfs_mutex_unlock(&cache->mutex);
    return NXFS_OK;
}

/* ---- flush all ---- */

nxfs_status_t nxfs_cache_flush(nxfs_cache_t *cache)
{
    if (!cache)
        return NXFS_OK;

    nxfs_mutex_lock(&cache->mutex);

    for (uint32_t i = 0; i < cache->max_entries; i++) {
        if (cache->entries[i].flags & CACHE_FLAG_DIRTY) {
            if (cache->backend_write) {
                nxfs_status_t st = cache->backend_write(
                    cache->backend_ctx,
                    cache->entries[i].key,
                    cache->entries[i].data,
                    cache->entries[i].size);
                if (st != NXFS_OK) {
                    nxfs_mutex_unlock(&cache->mutex);
                    return st;
                }
            }
            cache->entries[i].flags &= ~CACHE_FLAG_DIRTY;
            cache->dirty_count--;
        }
    }

    nxfs_mutex_unlock(&cache->mutex);
    return NXFS_OK;
}

/* ---- flush single entry ---- */

nxfs_status_t nxfs_cache_flush_entry(nxfs_cache_t *cache, uint64_t key)
{
    if (!cache)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&cache->mutex);

    uint32_t slot = cache_hash_find(cache, key);
    if (slot == CACHE_HASH_EMPTY) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_OK;
    }

    nxfs_cache_entry_t *entry = &cache->entries[cache->hash_table[slot]];

    if (!(entry->flags & CACHE_FLAG_DIRTY)) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_OK;
    }

    if (!cache->backend_write) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_ERR_IO;
    }

    nxfs_status_t st = cache->backend_write(cache->backend_ctx,
                                            key, entry->data, entry->size);
    if (st != NXFS_OK) {
        nxfs_mutex_unlock(&cache->mutex);
        return st;
    }

    entry->flags &= ~CACHE_FLAG_DIRTY;
    cache->dirty_count--;

    nxfs_mutex_unlock(&cache->mutex);
    return NXFS_OK;
}

/* ---- invalidate ---- */

void nxfs_cache_invalidate(nxfs_cache_t *cache, uint64_t key)
{
    if (!cache)
        return;

    nxfs_mutex_lock(&cache->mutex);

    uint32_t slot = cache_hash_find(cache, key);
    if (slot == CACHE_HASH_EMPTY) {
        nxfs_mutex_unlock(&cache->mutex);
        return;
    }

    nxfs_cache_entry_t *entry = &cache->entries[cache->hash_table[slot]];

    /* Best-effort write-back of dirty data. */
    if ((entry->flags & CACHE_FLAG_DIRTY) && cache->backend_write) {
        cache->backend_write(cache->backend_ctx, key,
                             entry->data, entry->size);
        cache->dirty_count--;
    }

    lru_remove(cache, entry);
    cache->hash_table[slot] = CACHE_HASH_TOMBSTONE;

    entry->key   = UINT64_MAX;
    entry->flags = 0;
    entry->size  = 0;
    cache->entry_count--;

    nxfs_mutex_unlock(&cache->mutex);
}

/* ---- backend setters ---- */

void nxfs_cache_set_backend(nxfs_cache_t *cache, void *ctx,
    nxfs_status_t (*read)(void *, uint64_t, void *, uint32_t),
    nxfs_status_t (*write)(void *, uint64_t, const void *, uint32_t))
{
    if (!cache)
        return;
    nxfs_mutex_lock(&cache->mutex);
    cache->backend_ctx   = ctx;
    cache->backend_read  = read;
    cache->backend_write = write;
    nxfs_mutex_unlock(&cache->mutex);
}

/* ---- write coalescing ---- */

nxfs_status_t nxfs_cache_write_coalesced(nxfs_cache_t *cache, uint64_t start_key,
                                          const void *buf, uint32_t cluster_count)
{
    if (!cache || !buf || cluster_count == 0)
        return NXFS_ERR_INVAL;

    nxfs_mutex_lock(&cache->mutex);

    if (!cache->backend_write) {
        nxfs_mutex_unlock(&cache->mutex);
        return NXFS_ERR_IO;
    }

    uint32_t entry_size = cache->entry_size;

    /* Invalidate any cache entries for the clusters we're about to overwrite */
    for (uint32_t i = 0; i < cluster_count; i++) {
        uint32_t slot = cache_hash_find(cache, start_key + i);
        if (slot != CACHE_HASH_EMPTY) {
            nxfs_cache_entry_t *entry = &cache->entries[cache->hash_table[slot]];
            if ((entry->flags & CACHE_FLAG_DIRTY) && cache->backend_write) {
                cache->backend_write(cache->backend_ctx, start_key + i,
                                     entry->data, entry->size);
                cache->dirty_count--;
            }
            lru_remove(cache, entry);
            cache->hash_table[slot] = CACHE_HASH_TOMBSTONE;
            entry->key   = UINT64_MAX;
            entry->flags = 0;
            entry->size  = 0;
            cache->entry_count--;
        }
    }

    /* Write each cluster through the backend */
    const uint8_t *p = (const uint8_t *)buf;
    for (uint32_t i = 0; i < cluster_count; i++) {
        nxfs_status_t st = cache->backend_write(cache->backend_ctx,
                                                 start_key + i,
                                                 p + (uint64_t)i * entry_size,
                                                 entry_size);
        if (st != NXFS_OK) {
            nxfs_mutex_unlock(&cache->mutex);
            return st;
        }
    }

    nxfs_mutex_unlock(&cache->mutex);
    return NXFS_OK;
}
