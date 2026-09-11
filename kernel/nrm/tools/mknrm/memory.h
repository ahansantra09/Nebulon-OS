/*
 * memory.h - Memory allocation macros for mknrm tool
 */

#ifndef MKNRM_MEMORY_H
#define MKNRM_MEMORY_H

#include <stdlib.h>
#include <string.h>

#define MKNRM_MALLOC(size)              malloc(size)
#define MKNRM_CALLOC(count, size)       calloc(count, size)
#define MKNRM_REALLOC(ptr, size)        realloc(ptr, size)
#define MKNRM_FREE(ptr)                 free(ptr)
#define MKNRM_MEMSET(ptr, val, size)    memset(ptr, val, size)

#endif /* MKNRM_MEMORY_H */
