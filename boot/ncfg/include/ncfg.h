/*
 * ncfg.h - Nebulon Configuration Format Public API
 *
 * Provides functions to create, open, manipulate, and serialize
 * .ncfg binary configuration files.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#ifndef NEBULON_NCFG_H
#define NEBULON_NCFG_H

#include <stddef.h>
#include "ncfg_types.h"
#include "ncfg_error.h"


/* ================================================================
 * NCFG_HANDLE
 *
 * Opaque handle for working with NCFG files.
 * ================================================================ */

typedef struct NCFG_HANDLE
{
    /* Configuration table (in-memory) */
    NCFG_TABLE *table;

    /* Size of the loaded buffer */
    size_t size;

    /* Read-only flag */
    uint8_t readonly;

} NCFG_HANDLE;


/* ================================================================
 * LIFECYCLE
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_create(
    NCFG_HANDLE **handle
);

NCFG_ERROR_CODE
ncfg_open(
    NCFG_HANDLE **handle,
    void *buffer,
    size_t size
);

NCFG_ERROR_CODE
ncfg_close(
    NCFG_HANDLE *handle
);


/* ================================================================
 * PARSING AND VALIDATION
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_parse(
    NCFG_HANDLE *handle
);

NCFG_ERROR_CODE
ncfg_validate(
    NCFG_HANDLE *handle
);


/* ================================================================
 * SECTION OPERATIONS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_add_section(
    NCFG_HANDLE *handle,
    const char *name
);

NCFG_ERROR_CODE
ncfg_remove_section(
    NCFG_HANDLE *handle,
    uint32_t index
);

NCFG_ERROR_CODE
ncfg_get_section(
    NCFG_HANDLE *handle,
    uint32_t index,
    const NCFG_SECTION_DATA **section
);

NCFG_ERROR_CODE
ncfg_find_section(
    NCFG_HANDLE *handle,
    const char *name,
    uint32_t *index
);


/* ================================================================
 * KEY-VALUE OPERATIONS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_set_value(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    const char *value
);

NCFG_ERROR_CODE
ncfg_get_value(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    const char **value
);

NCFG_ERROR_CODE
ncfg_remove_key(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key
);

NCFG_ERROR_CODE
ncfg_find_key(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    uint32_t *section_index,
    uint32_t *key_index
);


/* ================================================================
 * SERIALIZATION
 * ================================================================ */

uint32_t
ncfg_calculate_size(
    NCFG_HANDLE *handle
);

NCFG_ERROR_CODE
ncfg_write(
    NCFG_HANDLE *handle,
    void *buffer,
    size_t buffer_size,
    size_t *bytes_written
);


/* ================================================================
 * INI CONVERSION
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_from_ini(
    NCFG_HANDLE **handle,
    const char *ini_content,
    size_t ini_length
);

NCFG_ERROR_CODE
ncfg_to_ini(
    NCFG_HANDLE *handle,
    char *buffer,
    size_t buffer_size,
    size_t *bytes_written
);


/* ================================================================
 * UTILITY
 * ================================================================ */

const char *
ncfg_error_string(
    NCFG_ERROR_CODE code
);

NCFG_ERROR_CODE
ncfg_get_value_type(
    const char *value,
    uint16_t *type
);


/* ================================================================
 * TYPED VALUE GETTERS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_get_int(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    int64_t *value
);

NCFG_ERROR_CODE
ncfg_get_bool(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    int *value
);

NCFG_ERROR_CODE
ncfg_get_float(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    double *value
);

NCFG_ERROR_CODE
ncfg_get_hex(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    uint64_t *value
);

NCFG_ERROR_CODE
ncfg_get_path(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    const char **value
);


#endif /* NEBULON_NCFG_H */
