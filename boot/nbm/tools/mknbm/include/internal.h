#ifndef NEBULON_MKNBM_INTERNAL_H
#define NEBULON_MKNBM_INTERNAL_H

/*
 * ============================================================
 * Nebulon Module Builder
 *
 * File:
 * internal.h
 *
 * Purpose:
 * Internal definitions used by mknbm.
 *
 * This header is NOT part of the public API.
 * ============================================================
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <elf.h>

#include "../include/nbm.h"

/*
 * ------------------------------------------------------------
 * Maximum path length
 * ------------------------------------------------------------
 */

#define MKNBM_MAX_PATH_LENGTH    512



/*
 * ------------------------------------------------------------
 * Error codes
 * ------------------------------------------------------------
 */

typedef enum
{

    MKNBM_SUCCESS = 0,

    MKNBM_ERROR_INVALID_PARAMETER,

    MKNBM_ERROR_OUT_OF_MEMORY,

    MKNBM_ERROR_FILE_OPEN,

    MKNBM_ERROR_FILE_READ,

    MKNBM_ERROR_FILE_WRITE,

    MKNBM_ERROR_INVALID_ELF,

    MKNBM_ERROR_INVALID_NBM,

    MKNBM_ERROR_UNSUPPORTED,

    MKNBM_ERROR_INTERNAL

} MKNBM_ERROR;


/*
 * Human-readable name for a builder error code.
 */
static inline const char *
mknbm_error_string(
    MKNBM_ERROR Code
)
{
    switch(Code)
    {
        case MKNBM_SUCCESS:              return "success";
        case MKNBM_ERROR_INVALID_PARAMETER:return "invalid parameter";
        case MKNBM_ERROR_OUT_OF_MEMORY:  return "out of memory";
        case MKNBM_ERROR_FILE_OPEN:      return "cannot open file";
        case MKNBM_ERROR_FILE_READ:      return "file read failed";
        case MKNBM_ERROR_FILE_WRITE:     return "file write failed";
        case MKNBM_ERROR_INVALID_ELF:    return "invalid or unsupported ELF";
        case MKNBM_ERROR_INVALID_NBM:    return "invalid NBM image";
        case MKNBM_ERROR_UNSUPPORTED:    return "unsupported request";
        case MKNBM_ERROR_INTERNAL:       return "internal error";
        default:                         return "unknown error";
    }
}



/*
 * ------------------------------------------------------------
 * ELF image
 * ------------------------------------------------------------
 */

typedef struct
{

    /*
     * Complete ELF file
     */
    char path[MKNBM_MAX_PATH_LENGTH];

    void *buffer;

    size_t size;



    /*
     * ELF header
     */
    Elf64_Ehdr header;



    /*
     * Section table
     */
    Elf64_Shdr *sections;

    uint32_t section_count;



    /*
     * Symbols
     */
    Elf64_Sym *symbols;

    uint32_t symbol_count;



    /*
     * Dynamic symbols
     */
    Elf64_Sym *dynamic_symbols;

    uint32_t dynamic_symbol_count;



    /*
     * String tables
     */
    char *string_table;

    uint32_t string_table_size;


    char *dynamic_string_table;

    uint32_t dynamic_string_table_size;



    /*
     * Relocations
     */
    NBM_RELOCATION *relocations;

    uint32_t relocation_count;

    /*
     * ELF symbol index that each relocation references
     * (parallel to `relocations`). Lets the import builder find
     * the patch site for an undefined symbol.
     */
    uint32_t *reloc_symbols;



    /*
     * Imports
     */
    NBM_IMPORT *imports;

    uint32_t import_count;

    /*
     * Virtual address of each import's patch site
     * (parallel to `imports`). Converted to an image file offset
     * by fixup_address_based_tables() once the layout is known.
     */
    uint64_t *import_patch_vas;



    /*
     * Exports
     */
    NBM_EXPORT *exports;

    uint32_t export_count;


} MKNBM_ELF;



/*
 * ------------------------------------------------------------
 * Output image
 * ------------------------------------------------------------
 */

typedef struct
{
    uint8_t *buffer;

    uint64_t size;

    NBM_SECTION *sections;

    uint32_t section_count;

    /*
     * Number of sections derived from ELF SHF_ALLOC sections.
     * The synthetic METADATA and SIGNATURE sections that follow
     * them have no ELF counterpart, so writers that copy ELF
     * payload bytes must stop at this index.
     */
    uint32_t elf_section_count;

    uint32_t *elf_section_indices;

    uint64_t section_table_offset;

    uint64_t section_offset;

    uint64_t entry_offset;

    uint64_t preferred_base;

    uint64_t relocation_offset;

    uint64_t import_offset;

    uint64_t export_offset;

    /*
     * Fixed-size descriptor blocks described by section-table
     * entries (boot/spec.md §3.11, §3.12).
     */
    uint64_t metadata_offset;

    uint64_t signature_offset;

} NBM_IMAGE;

const char *
elf_symbol_name(
    MKNBM_ELF *image,
    Elf64_Sym *symbol,
    int dynamic
);


/*
 * ------------------------------------------------------------
 * Builder context
 * ------------------------------------------------------------
 */

typedef struct
{

    /*
     * Input ELF
     */
    char input_file[MKNBM_MAX_PATH_LENGTH];



    /*
     * Output NBM
     */
    char output_file[MKNBM_MAX_PATH_LENGTH];



    /*
     * ELF image
     */
    MKNBM_ELF elf;



    /*
     * Generated image
     */
    NBM_IMAGE image;



    /*
     * --------------------------------------------------------
     * Build options (populated by the CLI)
     * --------------------------------------------------------
     */

    /*
     * NBM_MODULE_TYPE written into the header.
     */
    uint16_t module_type;

    /*
     * NBM_METADATA block contents.
     */
    char module_name[64];
    char module_version[32];
    char compiler[64];
    char build_date[32];
    char build_time[32];
    char target_os[32];

    /*
     * Library name stamped into every import descriptor.
     */
    char import_library[64];

    /*
     * Internal Ed25519 signing. `sign_enabled` is set when a key
     * was supplied; the seed is the raw RFC 8032 private key.
     */
    int sign_enabled;
    uint8_t sign_seed[32];

} MKNBM_CONTEXT;



/*
 * ============================================================
 * Lifecycle
 * ============================================================
 */

MKNBM_ERROR
mknbm_initialize(
    MKNBM_CONTEXT *Context
);

void
mknbm_destroy(
    MKNBM_CONTEXT *Context
);



/*
 * ============================================================
 * CLI
 * ============================================================
 */



/*
 * ============================================================
 * ELF
 * ============================================================
 */

MKNBM_ERROR
mknbm_load_elf(
    MKNBM_CONTEXT *Context
);



/*
 * ============================================================
 * Build
 * ============================================================
 */

MKNBM_ERROR
mknbm_build_image(
    MKNBM_CONTEXT *Context
);

MKNBM_ERROR
mknbm_finalize(
    MKNBM_CONTEXT *Context
);



/*
 * ============================================================
 * Output
 * ============================================================
 */

MKNBM_ERROR
mknbm_write_output(
    MKNBM_CONTEXT *Context
);

/*
============================================================
ELF
============================================================
*/

MKNBM_ERROR
elf_load(
    const char *path,
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_read_sections(
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_read_symbols(
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_read_strings(
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_read_relocations(
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_build_imports(
    MKNBM_ELF *image
);


MKNBM_ERROR
elf_build_exports(
    MKNBM_ELF *image
);


MKNBM_ERROR
mknbm_layout_image(
    MKNBM_CONTEXT *Context
);

MKNBM_ERROR
mknbm_validate_image(
    MKNBM_CONTEXT *Context
);
#endif
