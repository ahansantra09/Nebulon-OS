#ifndef NEBULON_MKNKRN_MEMORY_H
#define NEBULON_MKNKRN_MEMORY_H

/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * memory.h
 *
 * Purpose:
 * Host memory management for mknkrn.
 * ============================================================
 */

#include <stdlib.h>
#include <string.h>

#define MKNKRN_MALLOC(size)      malloc(size)
#define MKNKRN_FREE(ptr)         free(ptr)
#define MKNKRN_MEMSET(ptr, val, size)  memset(ptr, val, size)

#endif
