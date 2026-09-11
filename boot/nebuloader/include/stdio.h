/*
 * stdio.h - Minimal stdio stub for UEFI freestanding build
 *
 * Provides minimal type definitions needed by NCFG library headers.
 * No actual stdio functions are implemented in UEFI environment.
 */

#ifndef UEFI_STDIO_H
#define UEFI_STDIO_H

#include <stddef.h>
#include <stdint.h>

/* Minimal FILE stub - not used in UEFI, satisfies type references */
typedef struct {
    int dummy;
} FILE;

/* NULL is usually in stddef.h, ensure it's available */
#ifndef NULL
#define NULL ((void *)0)
#endif

#endif /* UEFI_STDIO_H */
