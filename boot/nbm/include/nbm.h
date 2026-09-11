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


/*
 * ------------------------------------------------------------
 * Import Resolution
 * ------------------------------------------------------------
 *
 * Resolve imports against a symbol table.
 * The caller provides a lookup function that
 * maps (library, symbol) -> address.
 */

typedef uint64_t (*NBM_RESOLVE_FN)(
    const char *library,
    const char *symbol,
    void *context
);

NBM_ERROR_CODE
nbm_resolve_imports(
    NBM_HANDLE *Handle,
    NBM_RESOLVE_FN resolver,
    void *context
);


/*
 * ------------------------------------------------------------
 * Export Lookup
 * ------------------------------------------------------------
 *
 * Find an exported symbol by name.
 * Returns the symbol address or 0 if not found.
 */

uint64_t
nbm_find_export(
    NBM_HANDLE *Handle,
    const char *symbol
);


/*
 * ------------------------------------------------------------
 * Module Info
 * ------------------------------------------------------------
 *
 * Retrieve module metadata.
 */

typedef struct
{
    char module_name[64];
    char module_version[32];
    char compiler[64];
    char build_date[32];
    char build_time[32];
    char target_os[32];
    uint32_t section_count;
    uint32_t relocation_count;
    uint32_t import_count;
    uint32_t export_count;
    uint64_t entry_point;
    uint64_t preferred_base;
    uint32_t flags;
    uint8_t  module_id[16];

} NBM_MODULE_INFO;

NBM_ERROR_CODE
nbm_get_module_info(
    NBM_HANDLE *Handle,
    NBM_MODULE_INFO *Info
);


/*
 * ------------------------------------------------------------
 * Section Lookup
 * ------------------------------------------------------------
 *
 * Find a section by name.
 * Returns pointer to section or NULL.
 */

NBM_SECTION *
nbm_find_section(
    NBM_HANDLE *Handle,
    const char *name
);

#endif
