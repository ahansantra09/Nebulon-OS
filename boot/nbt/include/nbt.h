#ifndef NEBULON_NBT_H
#define NEBULON_NBT_H


#include <stdint.h>
#include <stddef.h>


#include "nbt_types.h"
#include "nbt_error.h"
#include "string_table.h"



/*
 * Nebulon Boot Table API
 *
 * File:
 * .nbt
 *
 * Specification:
 * Phase 1.58 Boot Architecture
 *
 * API Version:
 * 1.0
 */



/*
 * NBT Handle
 *
 * Represents an opened
 * NBT instance.
 */
typedef struct
{

    /*
     * Loaded table
     */
    NBT_TABLE *table;



    /*
     * Buffer size
     */
    size_t size;



    /*
     * Read-only state
     */
    uint8_t readonly;



    /*
     * String table
     */
    STRING_TABLE strings;



} NBT_HANDLE;




/*
 * NBT Security Context
 *
 * Passed to security subsystem.
 */
typedef struct
{

    uint8_t signature_required;


    uint8_t verified;


    uint8_t reserved[6];


} NBT_SECURITY_CONTEXT;




/*
 * Create empty NBT instance
 */
NBT_ERROR_CODE
nbt_create(
    NBT_HANDLE *handle
);




/*
 * Open existing NBT data
 */
NBT_ERROR_CODE
nbt_open(
    NBT_HANDLE *handle,
    void *buffer,
    size_t size
);




/*
 * Parse NBT structure
 */
NBT_ERROR_CODE
nbt_parse(
    NBT_HANDLE *handle
);




/*
 * Validate complete NBT table
 */
NBT_ERROR_CODE
nbt_validate(
    NBT_HANDLE *handle
);




/*
 * Retrieve boot entry
 */
NBT_ERROR_CODE
nbt_get_entry(
    NBT_HANDLE *handle,
    uint32_t index,
    NBT_ENTRY *entry
);




/*
 * Add boot entry
 */
NBT_ERROR_CODE
nbt_add_entry(
    NBT_HANDLE *handle,
    NBT_ENTRY *entry
);




/*
 * Remove boot entry
 */
NBT_ERROR_CODE
nbt_remove_entry(
    NBT_HANDLE *handle,
    uint32_t index
);




/*
 * Calculate serialized size
 */
size_t
nbt_calculate_size(
    uint32_t entries
);




/*
 * Serialize NBT table
 */
NBT_ERROR_CODE
nbt_write(
    NBT_HANDLE *handle,
    void *buffer,
    size_t size
);




/*
 * Close NBT instance
 *
 * Does not release memory.
 */
void
nbt_close(
    NBT_HANDLE *handle);




/*
 * Security initialization
 */
NBT_ERROR_CODE
nbt_security_initialize(
    NBT_SECURITY_CONTEXT *context
);




/*
 * Security verification
 */
NBT_ERROR_CODE
nbt_security_verify(
    NBT_HANDLE *handle,
    NBT_SECURITY_CONTEXT *context
);

/*
 * Change Edit
 */
NBT_ERROR_CODE
nbt_update_entry(
    NBT_HANDLE *handle,
    uint32_t index,
    const NBT_ENTRY *entry
);

/*
 * Open existing NBT data
 * for read/write access.
 */
NBT_ERROR_CODE
nbt_open_rw(
    NBT_HANDLE *handle,
    void *buffer,
    size_t size
);


/*
 * Lookup entry by display name.
 *
 * Returns NBT_ERROR_ENTRY_NOT_FOUND
 * if no entry matches.
 */
NBT_ERROR_CODE
nbt_find_entry_by_name(
    NBT_HANDLE *handle,
    const char *name,
    uint32_t *index,
    NBT_ENTRY *entry
);


/*
 * Lookup entry by NBM path.
 *
 * Returns NBT_ERROR_ENTRY_NOT_FOUND
 * if no entry matches.
 */
NBT_ERROR_CODE
nbt_find_entry_by_path(
    NBT_HANDLE *handle,
    const char *path,
    uint32_t *index,
    NBT_ENTRY *entry
);


/*
 * Lookup entry by GUID.
 *
 * Returns NBT_ERROR_ENTRY_NOT_FOUND
 * if no entry matches.
 */
NBT_ERROR_CODE
nbt_find_entry_by_guid(
    NBT_HANDLE *handle,
    const NBT_GUID *guid,
    uint32_t *index,
    NBT_ENTRY *entry
);


/*
 * Get number of entries.
 */
uint32_t
nbt_get_entry_count(
    NBT_HANDLE *handle
);


/*
 * Get default boot entry.
 *
 * Returns the entry with the DEFAULT flag,
 * or NBT_ERROR_ENTRY_NOT_FOUND.
 */
NBT_ERROR_CODE
nbt_get_default_entry(
    NBT_HANDLE *handle,
    uint32_t *index,
    NBT_ENTRY *entry
);


#endif
