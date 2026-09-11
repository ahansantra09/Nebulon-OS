/*
 * mknrm - Internal header for the NRM builder tool
 */

#ifndef MKNRM_INTERNAL_H
#define MKNRM_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nrm.h"

/* ELF headers (system) */
#include <elf.h>

#define MKNRM_MAX_PATH_LENGTH   512

/*
 * Builder error codes
 */
typedef enum {
    MKNRM_SUCCESS = 0,
    MKNRM_ERROR_INVALID_PARAMETER,
    MKNRM_ERROR_OUT_OF_MEMORY,
    MKNRM_ERROR_FILE_OPEN,
    MKNRM_ERROR_FILE_READ,
    MKNRM_ERROR_FILE_WRITE,
    MKNRM_ERROR_INVALID_ELF,
    MKNRM_ERROR_INVALID_NRM,
    MKNRM_ERROR_UNSUPPORTED,
    MKNRM_ERROR_INTERNAL
} MKNRM_ERROR;

/*
 * Parsed ELF data
 */
typedef struct {
    char                path[MKNRM_MAX_PATH_LENGTH];
    uint8_t            *buffer;
    size_t              size;

    Elf64_Ehdr          header;
    Elf64_Shdr         *sections;
    uint32_t            section_count;

    Elf64_Sym          *symbols;
    uint32_t            symbol_count;

    Elf64_Sym          *dynamic_symbols;
    uint32_t            dynamic_symbol_count;

    char               *string_table;
    uint32_t            string_table_size;

    char               *dynamic_string_table;
    uint32_t            dynamic_string_table_size;

    /* Converted NRM data */
    NRM_RELOCATION     *relocations;
    uint32_t            relocation_count;

    NRM_IMPORT         *imports;
    uint32_t            import_count;

    NRM_EXPORT         *exports;
    uint32_t            export_count;
} MKNRM_ELF;

/*
 * NRM image layout info
 */
typedef struct {
    uint8_t            *buffer;
    uint64_t            size;

    NRM_SECTION        *sections;
    uint32_t            section_count;

    uint64_t            section_table_offset;
    uint64_t            relocation_offset;
    uint64_t            import_offset;
    uint64_t            export_offset;
    uint64_t            section_data_offset;

    uint64_t            preferred_base;
} NRM_IMAGE;

/*
 * Builder context
 */
typedef struct {
    char                input_file[MKNRM_MAX_PATH_LENGTH];
    char                output_file[MKNRM_MAX_PATH_LENGTH];
    MKNRM_ELF           elf;
    NRM_IMAGE           image;
} MKNRM_CONTEXT;

/*
 * Function prototypes
 */
MKNRM_ERROR mknrm_initialize(MKNRM_CONTEXT *ctx);
void        mknrm_destroy(MKNRM_CONTEXT *ctx);

/* ELF functions */
MKNRM_ERROR elf_load(const char *path, MKNRM_ELF *elf);
MKNRM_ERROR elf_read_sections(MKNRM_ELF *elf);
MKNRM_ERROR elf_read_strings(MKNRM_ELF *elf);
MKNRM_ERROR elf_read_symbols(MKNRM_ELF *elf);
MKNRM_ERROR elf_read_relocations(MKNRM_ELF *elf);
MKNRM_ERROR elf_build_exports(MKNRM_ELF *elf);
MKNRM_ERROR elf_build_imports(MKNRM_ELF *elf);
const char *elf_symbol_name(MKNRM_ELF *elf, Elf64_Sym *sym, int dynamic);

/* Layout and write */
MKNRM_ERROR mknrm_layout(MKNRM_CONTEXT *ctx);
MKNRM_ERROR mknrm_write_output(MKNRM_CONTEXT *ctx);

/* Validation */
MKNRM_ERROR mknrm_validate_image(MKNRM_CONTEXT *ctx);

/* Build pipeline */
MKNRM_ERROR mknrm_build(MKNRM_CONTEXT *ctx);

#endif /* MKNRM_INTERNAL_H */
