#ifndef NEBULON_NBM_H
#define NEBULON_NBM_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Public API
 *
 * File:
 * nbm.h
 *
 * Specification:
 * NBM v1.0
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>

#include "nbm_error.h"
#include "nbm_types.h"
#include "nbm_format.h"
#include "nbm_context.h"


/*
 * ------------------------------------------------------------
 * NBM Handle
 * ------------------------------------------------------------
 *
 * Represents one loaded NBM image.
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
    NBM_HEADER *header;

    /*
     * Section table.
     */
    NBM_SECTION *sections;

    /*
     * Relocation table.
     */
    NBM_RELOCATION *relocations;

    /*
     * Import table.
     */
    NBM_IMPORT *imports;

    /*
     * Export table.
     */
    NBM_EXPORT *exports;

    /*
     * Module entry point.
     */
    NBM_ENTRY_POINT entry;

    /*
     * Loader state.
     */
    uint32_t flags;

} NBM_HANDLE;


/*
 * ------------------------------------------------------------
 * Loader API
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_open(
    NBM_HANDLE *Handle,
    void *Image,
    size_t Size
);


NBM_ERROR_CODE
nbm_close(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Parser
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_parse(
    NBM_HANDLE *Handle
);


NBM_ERROR_CODE
nbm_validate(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Relocation
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_apply_relocations(
    NBM_HANDLE *Handle,
    uint64_t LoadAddress
);


/*
 * ------------------------------------------------------------
 * Loader
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_load(
    NBM_HANDLE *Handle
);


NBM_ERROR_CODE
nbm_execute(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
);


/*
 * ------------------------------------------------------------
 * Builder
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_build(
    const char *InputFile,
    const char *OutputFile
);


/*
 * ------------------------------------------------------------
 * Writer
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_write(
    NBM_HANDLE *Handle,
    void *Buffer,
    size_t Size
);


/*
 * ------------------------------------------------------------
 * Checksum
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_checksum(
    NBM_HANDLE *Handle
);


/*
 * ------------------------------------------------------------
 * Security
 * ------------------------------------------------------------
 */

NBM_ERROR_CODE
nbm_verify_signature(
    NBM_HANDLE *Handle
);

#endif
