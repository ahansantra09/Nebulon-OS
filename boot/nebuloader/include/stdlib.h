/*
 * stdlib.h - UEFI freestanding malloc/free shim
 *
 * Maps standard C heap functions to UEFI Pool allocation
 * so the ncfg library code compiles for the UEFI environment.
 */

#ifndef UEFI_STDLIB_H
#define UEFI_STDLIB_H

#include <efi.h>
#include <efilib.h>

static inline void *malloc(size_t size)
{
    return AllocatePool((UINTN)size);
}

static inline void free(void *ptr)
{
    if(ptr) FreePool(ptr);
}

static inline void *calloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    void *ptr = AllocatePool((UINTN)total);
    if(ptr)
    {
        SetMem(ptr, total, 0);
    }
    return ptr;
}

static inline void *realloc(void *ptr, size_t size)
{
    void *new_ptr = NULL;

    if(size == 0)
    {
        if(ptr) FreePool(ptr);
        return NULL;
    }

    new_ptr = AllocatePool((UINTN)size);
    if(new_ptr && ptr)
    {
        CopyMem(new_ptr, ptr, size);
        FreePool(ptr);
    }

    return new_ptr;
}

#endif /* UEFI_STDLIB_H */
