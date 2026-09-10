#ifndef NEBULON_STRING_TABLE_H
#define NEBULON_STRING_TABLE_H


#include "../include/nbt_types.h"
#include "../include/nbt_error.h"



/*
 * Nebulon String Table
 *
 * Manages strings used by
 * boot entries. Entries
 * reference strings by offset.
 */


/*
 * Initialize string table
 * with external buffer
 */
NBT_ERROR_CODE
string_table_init(
    STRING_TABLE *table,
    char *buffer,
    uint32_t capacity
);


/*
 * Free string table memory
 */
void
string_table_free(
    STRING_TABLE *table
);


/*
 * Add string to table
 *
 * Returns offset of the
 * added string.
 */
NBT_ERROR_CODE
string_table_add(
    STRING_TABLE *table,
    const char *string,
    uint32_t *offset,
    uint32_t *length
);


/*
 * Get string by offset
 */
NBT_ERROR_CODE
string_table_get(
    STRING_TABLE *table,
    uint32_t offset,
    uint32_t length,
    const char **string
);


/*
 * Get total serialized size
 */
uint32_t
string_table_size(
    STRING_TABLE *table
);


/*
 * Serialize string table
 * to buffer
 */
NBT_ERROR_CODE
string_table_write(
    STRING_TABLE *table,
    void *buffer,
    uint32_t size
);


/*
 * Load string table
 * from buffer
 */
NBT_ERROR_CODE
string_table_load(
    STRING_TABLE *table,
    const void *buffer,
    uint32_t size
);


#endif
