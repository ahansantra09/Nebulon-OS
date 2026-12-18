#ifndef NEBULON_MKNKRN_INTERNAL_H
#define NEBULON_MKNKRN_INTERNAL_H

/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * internal.h
 *
 * Purpose:
 * Internal definitions used by mknkrn.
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

#include "../include/nkrn.h"

/*
 * ------------------------------------------------------------
 * Maximum path length
 * ------------------------------------------------------------
 */

#define MKNKRN_MAX_PATH_LENGTH    512



/*
 * ------------------------------------------------------------
 * Error codes
 * ------------------------------------------------------------
 */

typedef enum
{

    MKNKRN_SUCCESS = 0,

    MKNKRN_ERROR_INVALID_PARAMETER,

    MKNKRN_ERROR_OUT_OF_MEMORY,

    MKNKRN_ERROR_FILE_OPEN,

    MKNKRN_ERROR_FILE_READ,

    MKNKRN_ERROR_FILE_WRITE,

    MKNKRN_ERROR_INVALID_ELF,

    MKNKRN_ERROR_INVALID_NKRN,

    MKNKRN_ERROR_UNSUPPORTED,

    MKNKRN_ERROR_INTERNAL

} MKNKRN_ERROR;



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
    char path[MKNKRN_MAX_PATH_LENGTH];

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
    NKRN_RELOCATION *relocations;

    uint32_t relocation_count;



    /*
     * Imports
     */
    NKRN_IMPORT *imports;

    uint32_t import_count;



    /*
     * Exports
     */
    NKRN_EXPORT *exports;

    uint32_t export_count;


} MKNKRN_ELF;



/*
 * ------------------------------------------------------------
 * Output image
 * ------------------------------------------------------------
 */

typedef struct
{
    uint8_t *buffer;

    uint64_t size;

    NKRN_SECTION *sections;

    uint32_t section_count;

    uint32_t *elf_section_indices;

    uint64_t section_table_offset;

    uint64_t section_offset;

    uint64_t entry_offset;

    uint64_t preferred_base;

    uint64_t relocation_offset;

    uint64_t import_offset;

    uint64_t export_offset;

} NKRN_IMAGE;

const char *
elf_symbol_name(
    MKNKRN_ELF *image,
    Elf64_Sym *symbol,
    int demangle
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
    char input_file[MKNKRN_MAX_PATH_LENGTH];



    /*
     * Output NKRN
     */
    char output_file[MKNKRN_MAX_PATH_LENGTH];



    /*
     * ELF image
     */
    MKNKRN_ELF elf;



    /*
     * Generated image
     */
    NKRN_IMAGE image;

} MKNKRN_CONTEXT;



/*
 * ============================================================
 * Lifecycle
 * ============================================================
 */

MKNKRN_ERROR
mknkrn_initialize(
    MKNKRN_CONTEXT *Context
 );

void
mknkrn_destroy(
    MKNKRN_CONTEXT *Context
 );



/*
 * ============================================================
 * CLI
 * ============================================================
 */

MKNKRN_ERROR
mknkrn_parse_arguments(
    MKNKRN_CONTEXT *Context,
    int argc,
    char **argv
 );



/*
 * ============================================================
 * ELF
 * ============================================================
 */

MKNKRN_ERROR
mknkrn_load_elf(
    MKNKRN_CONTEXT *Context
 );



/*
 * ============================================================
 * Build
 * ============================================================
 */

MKNKRN_ERROR
mknkrn_build_image(
    MKNKRN_CONTEXT *Context
 );

MKNKRN_ERROR
mknkrn_finalize(
    MKNKRN_CONTEXT *Context
 );



/*
 * ============================================================
 * Output
 * ============================================================
 */

MKNKRN_ERROR
mknkrn_write_output(
    MKNKRN_CONTEXT *Context
 );

/*
 ============================================================
 ELF
 ============================================================
 */

MKNKRN_ERROR
elf_load(
    const char *path,
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_read_sections(
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_read_symbols(
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_read_strings(
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_read_relocations(
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_build_imports(
    MKNKRN_ELF *image
 );


MKNKRN_ERROR
elf_build_exports(
    MKNKRN_ELF *image
 );


const char *
elf_symbol_name(
    MKNKRN_ELF *image,
    Elf64_Sym *symbol,
    int dynamic
 );

MKNKRN_ERROR
mknkrn_layout_image(
    MKNKRN_CONTEXT *Context
 );


MKNKRN_ERROR
mknkrn_write_output(
    MKNKRN_CONTEXT *Context
 );
#endif
