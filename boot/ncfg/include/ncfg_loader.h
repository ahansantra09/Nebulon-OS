/*
 * ncfg_loader.h - NCFG Loader API for Boot Environment
 *
 * Minimal loader for reading .ncfg files from EFI System Partition.
 * Designed for freestanding/UEFI environment.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#ifndef NEBULON_NCFG_LOADER_H
#define NEBULON_NCFG_LOADER_H

#include "ncfg_types.h"
#include "ncfg_error.h"


/* ================================================================
 * NCFG_LOADER_HANDLE
 *
 * Handle for loaded NCFG files in memory.
 * ================================================================ */

typedef struct NCFG_LOADER_HANDLE
{
    /* Pointer to loaded file data */
    void *data;

    /* Size of loaded data */
    uint32_t size;

    /* Pointer to parsed header */
    NCFG_HEADER *header;

    /* Pointer to sections (within loaded data) */
    NCFG_SECTION *sections;

    /* Pointer to keys (within loaded data) */
    NCFG_KEY *keys;

    /* Pointer to string blob (within loaded data) */
    char *strings;

    /* Pointer to security block (within loaded data) */
    NCFG_SECURITY *security;

} NCFG_LOADER_HANDLE;


/* ================================================================
 * LOADER API
 * ================================================================ */

/*
 * ncfg_loader_open - Parse loaded NCFG data
 *
 * Takes a buffer containing the raw .ncfg file and sets up
 * pointers into it. Does NOT copy data - the buffer must
 * remain valid while the handle is in use.
 */
NCFG_ERROR_CODE
ncfg_loader_open(
    NCFG_LOADER_HANDLE *handle,
    void *buffer,
    uint32_t size
);

/*
 * ncfg_loader_close - Release handle
 *
 * Does NOT free the buffer (caller owns it).
 */
NCFG_ERROR_CODE
ncfg_loader_close(
    NCFG_LOADER_HANDLE *handle
);

/*
 * ncfg_loader_get_section - Get section by index
 */
NCFG_ERROR_CODE
ncfg_loader_get_section(
    NCFG_LOADER_HANDLE *handle,
    uint32_t index,
    const NCFG_SECTION **section
);

/*
 * ncfg_loader_find_section - Find section by name
 */
NCFG_ERROR_CODE
ncfg_loader_find_section(
    NCFG_LOADER_HANDLE *handle,
    const char *name,
    uint32_t *index
);

/*
 * ncfg_loader_get_key - Get key-value by section and key name
 */
NCFG_ERROR_CODE
ncfg_loader_get_key(
    NCFG_LOADER_HANDLE *handle,
    const char *section_name,
    const char *key_name,
    const char **value
);

/*
 * ncfg_loader_get_string - Get string from string blob
 */
const char *
ncfg_loader_get_string(
    NCFG_LOADER_HANDLE *handle,
    uint32_t offset,
    uint16_t length
);

/*
 * ncfg_loader_verify_checksum - Verify CRC32 integrity
 */
NCFG_ERROR_CODE
ncfg_loader_verify_checksum(
    NCFG_LOADER_HANDLE *handle
);


/* ================================================================
 * Shared CRC32 (used by both loader and writer)
 * ================================================================ */

uint32_t
ncfg_compute_crc32(
    const uint8_t *data,
    uint32_t length
);


#endif /* NEBULON_NCFG_LOADER_H */
