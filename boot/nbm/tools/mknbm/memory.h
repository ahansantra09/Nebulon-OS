/*
==============================================================
Nebulon Module Builder

File:
memory.h

Purpose:
Memory allocation, tracking, leak detection and debugging.

==============================================================
*/

#ifndef NBM_MEMORY_H
#define NBM_MEMORY_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/*
==============================================================
Configuration
==============================================================
*/

#define NBM_MEMORY_DEBUG 0

#define NBM_MEMORY_HEADER_MAGIC 0x4E424D48u
#define NBM_MEMORY_FOOTER_MAGIC 0x484D424Eu

/*
==============================================================
Allocation Header
==============================================================
*/

typedef struct MEMORY_HEADER
{
    uint32_t magic;

    uint64_t allocation_id;

    size_t size;

    const char *file;
    const char *function;
    int line;

    struct MEMORY_HEADER *prev;
    struct MEMORY_HEADER *next;

} MEMORY_HEADER;

/*
==============================================================
Allocation Footer
==============================================================
*/

typedef struct MEMORY_FOOTER
{
    uint32_t magic;

} MEMORY_FOOTER;

/*
==============================================================
Statistics
==============================================================
*/

typedef struct MEMORY_STATS
{
    uint64_t allocations;

    uint64_t frees;

    uint64_t bytes_allocated;

    uint64_t bytes_freed;

    uint64_t current_bytes;

    uint64_t peak_bytes;

} MEMORY_STATS;

/*
==============================================================
API
==============================================================
*/

void
nbm_memory_initialize(
    void
);

void
nbm_memory_shutdown(
    void
);

void *
nbm_malloc(
    size_t size,
    const char *file,
    const char *function,
    int line
);

void *
nbm_calloc(
    size_t count,
    size_t size,
    const char *file,
    const char *function,
    int line
);

void *
nbm_realloc(
    void *pointer,
    size_t new_size,
    const char *file,
    const char *function,
    int line
);

void
nbm_free(
    void *pointer
);

void
nbm_memory_dump_leaks(
    void
);

void
nbm_memory_dump_statistics(
    void
);

bool
nbm_memory_validate(
    void *pointer
);

/*
==============================================================
Macros
==============================================================
*/

#define NBM_MALLOC(size) \
    nbm_malloc( \
        (size), \
        __FILE__, \
        __func__, \
        __LINE__)

#define NBM_CALLOC(count,size) \
    nbm_calloc( \
        (count), \
        (size), \
        __FILE__, \
        __func__, \
        __LINE__)

#define NBM_REALLOC(ptr,size) \
    nbm_realloc( \
        (ptr), \
        (size), \
        __FILE__, \
        __func__, \
        __LINE__)

#define NBM_FREE(ptr) \
    nbm_free(ptr)

#endif
