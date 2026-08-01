#ifndef NEBULON_NKRN_H
#define NEBULON_NKRN_H

/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * Public API
 *
 * File:
 * nkrn.h
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>

#include "nkrn_error.h"
#include "nkrn_types.h"
#include "nkrn_format.h"
#include "nkrn_context.h"


/*
 * ------------------------------------------------------------
 * NKRN Handle
 * ------------------------------------------------------------
 *
 * Represents one loaded NKRN image.
 *
 */

typedef struct
{
    /*
     * Base of loaded image.
     */
    void *image;

    /*
     * Size of loaded image.
     */
    size_t image_size;

    /*
     * Parsed header.
     */
    NKRN_HEADER *header;

    /*
     * Section table.
     */
    NKRN_SECTION *sections;

    /*
     * Relocation table.
     */
    NKRN_RELOCATION *relocations;

    /*
     * Import table.
     */
    NKRN_IMPORT *imports;

    /*
     * Export table.
     */
    NKRN_EXPORT *exports;

    /*
     * Module entry point.
     */
    NKRN_ENTRY_POINT entry;

    /*
     * Loader state.
     */
    uint32_t flags;

} NKRN_HANDLE;


/*
 * ------------------------------------------------------------
 * Loader API
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_open(
    NKRN_HANDLE *Handle,
    void *Image,
    size_t Size
 );


NKRN_ERROR_CODE
nkrn_close(
    NKRN_HANDLE *Handle
 );


/*
 * ------------------------------------------------------------
 * Parser
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_parse(
    NKRN_HANDLE *Handle
 );


NKRN_ERROR_CODE
nkrn_validate(
    NKRN_HANDLE *Handle
 );


/*
 * ------------------------------------------------------------
 * Relocation
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_apply_relocations(
    NKRN_HANDLE *Handle,
    uint64_t LoadAddress
 );


/*
 * ------------------------------------------------------------
 * Loader
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_load(
    NKRN_HANDLE *Handle
 );


NKRN_ERROR_CODE
nkrn_execute(
    NKRN_HANDLE *Handle,
    NKRN_BOOT_CONTEXT *Context
 );


/*
 * ------------------------------------------------------------
 * Builder
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_build(
    const char *InputFile,
    const char *OutputFile
 );


/*
 * ------------------------------------------------------------
 * Writer
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_write(
    NKRN_HANDLE *Handle,
    void *Buffer,
    size_t Size
 );


/*
 * ------------------------------------------------------------
 * Checksum
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_checksum(
    NKRN_HANDLE *Handle
 );


/*
 * ------------------------------------------------------------
 * Security
 * ------------------------------------------------------------
 */

NKRN_ERROR_CODE
nkrn_verify_signature(
    NKRN_HANDLE *Handle
 );

#endif
