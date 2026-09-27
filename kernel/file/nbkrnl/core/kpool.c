#include "kpool.h"
#include "kprint.h"
#include <stddef.h>

typedef struct blk {
    uint32_t size;
    int      free;
    struct blk *next;
} blk_t;

static blk_t *pool_head = NULL;
static uint64_t pool_base = 0;
static uint64_t pool_end  = 0;

void kpool_init(uint64_t base, uint64_t size)
{
    pool_base = base;
    pool_end  = base + size;
    pool_head = (blk_t *)base;
    pool_head->size = (uint32_t)(size - sizeof(blk_t));
    pool_head->free = 1;
    pool_head->next = NULL;
    kprint_str("[KPOOL] init base=");
    kprint_hex64(base);
    kprint_str(" size=");
    kprint_hex64(size);
    kprint_str("\r\n");
}

static blk_t *find_free(uint32_t size)
{
    blk_t *cur = pool_head;
    while (cur) {
        if (cur->free && cur->size >= size)
            return cur;
        cur = cur->next;
    }
    return NULL;
}

void *kpool_alloc(uint32_t size)
{
    if (size == 0) return NULL;
    size = (size + 15) & ~15u;

    blk_t *blk = find_free(size);
    if (!blk) return NULL;

    if (blk->size >= size + sizeof(blk_t) + 16) {
        blk_t *nxt = (blk_t *)((uint8_t *)blk + sizeof(blk_t) + size);
        nxt->size  = blk->size - size - sizeof(blk_t);
        nxt->free  = 1;
        nxt->next  = blk->next;
        blk->next  = nxt;
        blk->size  = size;
    }
    blk->free = 0;
    return (void *)((uint8_t *)blk + sizeof(blk_t));
}

void *kpool_zalloc(uint32_t size)
{
    void *p = kpool_alloc(size);
    if (p) {
        uint8_t *b = (uint8_t *)p;
        for (uint32_t i = 0; i < size; i++) b[i] = 0;
    }
    return p;
}

void kpool_free(void *ptr)
{
    if (!ptr) return;
    blk_t *blk = (blk_t *)((uint8_t *)ptr - sizeof(blk_t));
    blk->free = 1;
    blk_t *cur = pool_head;
    while (cur && cur->next) {
        if (cur->free && cur->next->free) {
            cur->size += sizeof(blk_t) + cur->next->size;
            cur->next  = cur->next->next;
            continue;
        }
        cur = cur->next;
    }
}
