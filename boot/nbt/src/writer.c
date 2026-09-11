#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Writer Implementation
 *
 * Version:
 * 2.0
 */




/*
 * Calculate serialized NBT size
 */
size_t
nbt_calculate_size(
    uint32_t entries
)
{

    return sizeof(NBT_HEADER) +
           sizeof(NBT_METADATA) +
           (sizeof(NBT_ENTRY) * entries);

}



/*
 * Serialize NBT table
 *
 * Writes:
 * Header + Metadata + Entries + String Table + Security
 */
NBT_ERROR_CODE
nbt_write(
    NBT_HANDLE *handle,
    void *buffer,
    size_t size
)
{

    if(handle == NULL ||
       handle->table == NULL ||
       buffer == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    uint32_t entries;



    entries =
        handle->table->header.entry_count;



    if(entries > NBT_MAX_ENTRIES)
    {
        return NBT_ERROR_INVALID_ENTRY_TABLE;
    }



    uint32_t str_size =
        string_table_size(
            &handle->strings
        );



    size_t required;



    required =
        nbt_calculate_size(entries) +
        str_size +
        sizeof(NBT_SECURITY);



    if(size < required)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    uint8_t *cursor =
        (uint8_t *)buffer;



    /*
     * Update header fields
     */
    handle->table->header.header_size =
        sizeof(NBT_HEADER);


    handle->table->header.string_table_offset =
        sizeof(NBT_HEADER) +
        sizeof(NBT_METADATA) +
        (sizeof(NBT_ENTRY) * entries);


    handle->table->header.string_table_size =
        str_size;


    handle->table->header.table_size =
        required;



    /*
     * Copy header
     */
    nbt_memory_copy(
        cursor,
        &handle->table->header,
        sizeof(NBT_HEADER)
    );

    cursor += sizeof(NBT_HEADER);



    /*
     * Copy metadata
     */
    nbt_memory_copy(
        cursor,
        &handle->table->metadata,
        sizeof(NBT_METADATA)
    );

    cursor += sizeof(NBT_METADATA);



    /*
     * Copy active entries
     */
    if(entries > 0)
    {

        nbt_memory_copy(
            cursor,
            handle->table->entries,
            sizeof(NBT_ENTRY) *
            entries
        );

    }

    cursor +=
        sizeof(NBT_ENTRY) * entries;



    /*
     * Write string table
     */
    if(str_size > 0)
    {

        NBT_ERROR_CODE result;



        result =
            string_table_write(
                &handle->strings,
                cursor,
                str_size
            );


        if(result != NBT_SUCCESS)
        {
            return result;
        }

    }

    cursor += str_size;



    /*
     * Calculate checksum over
     * header + metadata + entries + string table
     */
    uint32_t checksum;



    checksum =
        nbt_crc32(
            buffer,
            (size_t)(cursor -
            (uint8_t *)buffer)
        );



    /*
     * Write security block
     */
    NBT_SECURITY security;

    nbt_memory_zero(
        &security,
        sizeof(NBT_SECURITY)
    );

    security.checksum = checksum;



    nbt_memory_copy(
        cursor,
        &security,
        sizeof(NBT_SECURITY)
    );



    return NBT_SUCCESS;
}
