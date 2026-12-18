#ifndef NEBULON_NBT_INTERNAL_H
#define NEBULON_NBT_INTERNAL_H


#include "../include/nbt.h"



/*
 * Nebulon Boot Table
 *
 * Internal Implementation Header
 *
 * Not part of public API.
 *
 * Version:
 * 1.0.0
 */



/*
 * Internal limits
 */

#define NBT_MIN_HEADER_SIZE sizeof(NBT_HEADER)

#define NBT_INTERNAL_VERSION_MAJOR 1
#define NBT_INTERNAL_VERSION_MINOR 0



/*
 * Internal state flags
 */

#define NBT_STATE_EMPTY       0x00

#define NBT_STATE_LOADED      0x01

#define NBT_STATE_VALIDATED   0x02

#define NBT_STATE_MODIFIED    0x04



/*
 * Extended internal handle
 *
 * Used internally by the
 * implementation layer.
 */

typedef struct
{

    NBT_HANDLE public_handle;

    uint32_t state;

} NBT_INTERNAL_HANDLE;



/*
 * Parser functions
 */


NBT_ERROR_CODE
nbt_parse_header(
    NBT_HEADER *header
);



NBT_ERROR_CODE
nbt_parse_entries(
    NBT_TABLE *table,
    size_t size
);



/*
 * Validation functions
 */


NBT_ERROR_CODE
nbt_validate_header(
    NBT_HEADER *header
);



NBT_ERROR_CODE
nbt_validate_entries(
    NBT_TABLE *table
);



/*
 * Memory abstraction
 *
 * Freestanding compatible.
 */


void
nbt_memory_copy(
    void *destination,
    const void *source,
    size_t size
);



void
nbt_memory_zero(
    void *buffer,
    size_t size
);



int
nbt_memory_compare(
    const void *left,
    const void *right,
    size_t size
);



/*
 * Internal helpers
 */


NBT_ERROR_CODE
nbt_check_writable(
    NBT_HANDLE *handle
);



NBT_ERROR_CODE
nbt_check_index(
    NBT_HANDLE *handle,
    uint32_t index
);



/*
 * Shared CRC32 (IEEE 802.3)
 * with lookup table.
 * Used by validate.c and writer.c.
 */

uint32_t
nbt_crc32(
    const void *data,
    size_t length
);



#endif
