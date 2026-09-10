#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Parser Implementation
 *
 * Version:
 * 2.0
 */




/*
 * Parse NBT header
 *
 * Reads the header from
 * the supplied table.
 */
NBT_ERROR_CODE
nbt_parse_header(
    NBT_HEADER *header
)
{

    if(header == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    return nbt_validate_header(header);
}




/*
 * Locate NBT entry table
 */
NBT_ERROR_CODE
nbt_parse_entries(
    NBT_TABLE *table,
    size_t size
)
{

    if(table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    if(size < sizeof(NBT_HEADER))
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }


    if(table->header.entry_count >
       NBT_MAX_ENTRIES)
    {
        return NBT_ERROR_INVALID_ENTRY_TABLE;
    }



    size_t required_size;



    required_size =
        sizeof(NBT_HEADER) +
        sizeof(NBT_METADATA) +
        (sizeof(NBT_ENTRY) *
        table->header.entry_count);



    if(size < required_size)
    {
        return NBT_ERROR_CORRUPTED;
    }



    return NBT_SUCCESS;
}



/*
 * Parse string table from buffer
 */
NBT_ERROR_CODE
nbt_parse_string_table(
    NBT_HANDLE *handle,
    void *buffer,
    size_t size
)
{

    if(handle == NULL ||
       buffer == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_HEADER *header =
        &handle->table->header;



    if(header->string_table_size == 0)
    {
        return NBT_SUCCESS;
    }



    if(header->string_table_offset +
       header->string_table_size > size)
    {
        return NBT_ERROR_CORRUPTED;
    }



    uint8_t *str_data =
        (uint8_t *)buffer +
        header->string_table_offset;



    NBT_ERROR_CODE result;



    result =
        string_table_load(
            &handle->strings,
            str_data,
            header->string_table_size
        );



    return result;
}




/*
 * Complete parser entry point
 */
NBT_ERROR_CODE
nbt_parse(
    NBT_HANDLE *handle
)
{

    if(handle == NULL ||
       handle->table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    /*
     * Parse header
     */
    result =
        nbt_parse_header(
            &handle->table->header
        );


    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Parse entries
     */
    result =
        nbt_parse_entries(
            handle->table,
            handle->size
        );


    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Allocate string table buffer
     * if not already allocated
     */
    if(handle->strings.data == NULL &&
       handle->table->header.string_table_size > 0)
    {

        handle->strings.data =
            (char *)
            ((uint8_t *)handle->table +
             handle->table->header.string_table_offset);


        handle->strings.size =
            handle->table->header.string_table_size;


        handle->strings.capacity =
            handle->table->header.string_table_size;

    }



    return NBT_SUCCESS;
}
