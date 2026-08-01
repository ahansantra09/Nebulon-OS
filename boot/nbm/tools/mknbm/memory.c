/*
==============================================================
Nebulon Module Builder

File:
memory.c

Purpose:
Memory allocation, tracking and debugging.
==============================================================
*/

#include "memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
==============================================================
Globals
==============================================================
*/

static MEMORY_HEADER *MemoryHead = NULL;
static MEMORY_HEADER *MemoryTail = NULL;

static MEMORY_STATS MemoryStats;

static uint64_t NextAllocationId = 1;

/*
==============================================================
Helpers
==============================================================
*/

static MEMORY_HEADER *
memory_header_from_pointer(
    void *Pointer
)
{
    if(Pointer == NULL)
    {
        return NULL;
    }

    return
        (MEMORY_HEADER *)
        (
            (uint8_t *)Pointer -
            sizeof(MEMORY_HEADER)
        );
}

static MEMORY_FOOTER *
memory_footer_from_header(
    MEMORY_HEADER *Header
)
{
    return
        (MEMORY_FOOTER *)
        (
            (uint8_t *)Header +
            sizeof(MEMORY_HEADER) +
            Header->size
        );
}

/*
==============================================================
Linked List
==============================================================
*/

static void
memory_insert(
    MEMORY_HEADER *Header
)
{
    Header->prev =
        MemoryTail;

    Header->next =
        NULL;

    if(MemoryTail)
    {
        MemoryTail->next =
            Header;
    }
    else
    {
        MemoryHead =
            Header;
    }

    MemoryTail =
        Header;
}

static void
memory_remove(
    MEMORY_HEADER *Header
)
{
    if(Header->prev)
    {
        Header->prev->next =
            Header->next;
    }
    else
    {
        MemoryHead =
            Header->next;
    }

    if(Header->next)
    {
        Header->next->prev =
            Header->prev;
    }
    else
    {
        MemoryTail =
            Header->prev;
    }

    Header->prev = NULL;
    Header->next = NULL;
}

/*
==============================================================
Initialization
==============================================================
*/

void
nbm_memory_initialize(
    void
)
{
    memset(
        &MemoryStats,
        0,
        sizeof(MemoryStats)
    );

    MemoryHead = NULL;
    MemoryTail = NULL;

    NextAllocationId = 1;
}

/*
==============================================================
Validation
==============================================================
*/

bool
nbm_memory_validate(
    void *Pointer
)
{
    MEMORY_HEADER *Header;
    MEMORY_FOOTER *Footer;

    if(Pointer == NULL)
    {
        return false;
    }

    Header =
        memory_header_from_pointer(
            Pointer
        );

    if(Header->magic !=
       NBM_MEMORY_HEADER_MAGIC)
    {
        fprintf(
            stderr,
            "NBM: invalid memory header (%p)\n",
            Pointer
        );

        return false;
    }

    Footer =
        memory_footer_from_header(
            Header
        );

    if(Footer->magic !=
       NBM_MEMORY_FOOTER_MAGIC)
    {
        fprintf(
            stderr,
            "NBM: buffer overrun detected (%p)\n",
            Pointer
        );

        return false;
    }

    return true;
}

/*
==============================================================
Malloc
==============================================================
*/

void *
nbm_malloc(
    size_t Size,
    const char *File,
    const char *Function,
    int Line
)
{
    MEMORY_HEADER *Header;
    MEMORY_FOOTER *Footer;
    void *UserPointer;

    if(Size == 0)
    {
        return NULL;
    }

    Header =
        (MEMORY_HEADER *)malloc(
            sizeof(MEMORY_HEADER) +
            Size +
            sizeof(MEMORY_FOOTER)
        );

    if(Header == NULL)
    {
        return NULL;
    }

    Header->magic =
        NBM_MEMORY_HEADER_MAGIC;

    Header->allocation_id =
        NextAllocationId++;

    Header->size =
        Size;

    Header->file =
        File;

    Header->function =
        Function;

    Header->line =
        Line;

    Header->prev = NULL;
    Header->next = NULL;

    UserPointer =
        (uint8_t *)Header +
        sizeof(MEMORY_HEADER);

    Footer =
        (MEMORY_FOOTER *)
        (
            (uint8_t *)UserPointer +
            Size
        );

    Footer->magic =
        NBM_MEMORY_FOOTER_MAGIC;

    memory_insert(
        Header
    );

    MemoryStats.allocations++;

    MemoryStats.bytes_allocated +=
        Size;

    MemoryStats.current_bytes +=
        Size;

    if(MemoryStats.current_bytes >
       MemoryStats.peak_bytes)
    {
        MemoryStats.peak_bytes =
            MemoryStats.current_bytes;
    }

#if NBM_MEMORY_DEBUG

    printf(
        "[ALLOC #%llu] %p (%zu bytes) %s:%d (%s)\n",
        (unsigned long long)
        Header->allocation_id,
        UserPointer,
        Size,
        File,
        Line,
        Function
    );

#endif

    return UserPointer;
}

/*
==============================================================
Calloc
==============================================================
*/

void *
nbm_calloc(
    size_t Count,
    size_t Size,
    const char *File,
    const char *Function,
    int Line
)
{
    size_t Total;
    void *Pointer;

    if(Count == 0 ||
       Size == 0)
    {
        return NULL;
    }

    Total =
        Count * Size;

    Pointer =
        nbm_malloc(
            Total,
            File,
            Function,
            Line
        );

    if(Pointer != NULL)
    {
        memset(
            Pointer,
            0,
            Total
        );
    }

    return Pointer;
}

/*
==============================================================
Reallocate Memory
==============================================================
*/

void *
nbm_realloc(
    void *Pointer,
    size_t NewSize,
    const char *File,
    const char *Function,
    int Line
)
{
    MEMORY_HEADER *Header;
    void *NewPointer;
    size_t CopySize;

    if(Pointer == NULL)
    {
        return
            nbm_malloc(
                NewSize,
                File,
                Function,
                Line
            );
    }

    if(NewSize == 0)
    {
        nbm_free(
            Pointer
        );

        return NULL;
    }

    if(!nbm_memory_validate(
            Pointer))
    {
        return NULL;
    }

    Header =
        (MEMORY_HEADER *)
        ((uint8_t *)Pointer -
         sizeof(MEMORY_HEADER));

    CopySize =
        Header->size;

    if(NewSize < CopySize)
    {
        CopySize =
            NewSize;
    }

    NewPointer =
        nbm_malloc(
            NewSize,
            File,
            Function,
            Line
        );

    if(NewPointer == NULL)
    {
        return NULL;
    }

    memcpy(
        NewPointer,
        Pointer,
        CopySize
    );

    nbm_free(
        Pointer
    );

    return NewPointer;
}

/*
==============================================================
Statistics
==============================================================
*/

void
nbm_memory_dump_statistics(
    void
)
{
    printf("\n");
    printf("========================================\n");
    printf("Nebulon Memory Statistics\n");
    printf("========================================\n");

    printf(
        "Allocations     : %llu\n",
        (unsigned long long)
        MemoryStats.allocations
    );

    printf(
        "Frees           : %llu\n",
        (unsigned long long)
        MemoryStats.frees
    );

    printf(
        "Bytes Allocated : %llu\n",
        (unsigned long long)
        MemoryStats.bytes_allocated
    );

    printf(
        "Bytes Freed     : %llu\n",
        (unsigned long long)
        MemoryStats.bytes_freed
    );

    printf(
        "Current Bytes   : %llu\n",
        (unsigned long long)
        MemoryStats.current_bytes
    );

    printf(
        "Peak Bytes      : %llu\n",
        (unsigned long long)
        MemoryStats.peak_bytes
    );

    printf(
        "Outstanding     : %llu\n",
        (unsigned long long)
        (MemoryStats.allocations -
         MemoryStats.frees)
    );

    printf("========================================\n");
}

void
nbm_free(
    void *Pointer
)
{
    MEMORY_HEADER *Header;
    MEMORY_FOOTER *Footer;

    if(Pointer == NULL)
    {
        return;
    }

    if(!nbm_memory_validate(Pointer))
    {
        return;
    }

    Header =
        memory_header_from_pointer(
            Pointer
        );

    Footer =
        memory_footer_from_header(
            Header
        );

#if NBM_MEMORY_DEBUG

    printf(
        "[FREE  #%llu] %p (%zu bytes)\n",
        (unsigned long long)
        Header->allocation_id,
        Pointer,
        Header->size
    );

#endif

    MemoryStats.frees++;

    MemoryStats.bytes_freed +=
        Header->size;

    if(MemoryStats.current_bytes >=
       Header->size)
    {
        MemoryStats.current_bytes -=
            Header->size;
    }
    else
    {
        MemoryStats.current_bytes = 0;
    }

    memory_remove(
        Header
    );

    Header->magic = 0;
    Footer->magic = 0;

    free(
        Header
    );
}

void
nbm_memory_dump_leaks(
    void
)
{
    MEMORY_HEADER *Header;

    size_t Count = 0;

    Header =
        MemoryHead;

    printf("\n");
    printf("========== Memory Leaks ==========\n");

    while(Header)
    {
        printf(
            "#%llu  %p  %zu bytes\n",
            (unsigned long long)
            Header->allocation_id,
            (uint8_t *)Header +
            sizeof(MEMORY_HEADER),
            Header->size
        );

        printf(
            "  %s:%d (%s)\n",
            Header->file,
            Header->line,
            Header->function
        );

        Header =
            Header->next;

        Count++;
    }

    if(Count == 0)
    {
        printf(
            "No memory leaks detected.\n"
        );
    }
    else
    {
        printf(
            "%zu leak(s) detected.\n",
            Count
        );
    }

    printf("===============================\n");
}

void
nbm_memory_shutdown(
    void
)
{
#if NBM_MEMORY_DEBUG
    nbm_memory_dump_statistics();

    nbm_memory_dump_leaks();
#endif
}
