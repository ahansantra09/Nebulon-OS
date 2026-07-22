#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Validation Implementation
 *
 * Version:
 * 1.0
 */





/*
 * Validate NBT header
 */
NBT_ERROR_CODE
nbt_validate_header(
    NBT_HEADER *header
)
{

    if(header == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    /*
     * Check magic
     */
    if(header->magic != NBT_MAGIC)
    {
        return NBT_ERROR_INVALID_MAGIC;
    }



    /*
     * Check major version
     */
    if(header->version_major !=
       NBT_VERSION_MAJOR)
    {
        return NBT_ERROR_UNSUPPORTED_VERSION;
    }



    /*
     * Check header size
     */
    if(header->header_size <
       sizeof(NBT_HEADER))
    {
        return NBT_ERROR_INVALID_HEADER;
    }



    /*
     * Check entry count
     */
    if(header->entry_count >
       NBT_MAX_ENTRIES)
    {
        return NBT_ERROR_INVALID_ENTRY_TABLE;
    }



    return NBT_SUCCESS;
}





/*
 * Validate individual boot entry
 */
static NBT_ERROR_CODE
nbt_validate_entry(
    NBT_ENTRY *entry
)
{

    if(entry == NULL)
    {
        return NBT_ERROR_INVALID_ENTRY;
    }



    /*
     * Entry name required
     */
    if(entry->name[0] == '\0')
    {
        return NBT_ERROR_INVALID_ENTRY;
    }



    /*
     * Kernel path required
     */
    if(entry->kernel_path[0] == '\0')
    {
        return NBT_ERROR_INVALID_PATH;
    }



    return NBT_SUCCESS;
}





/*
 * Validate all entries
 */
NBT_ERROR_CODE
nbt_validate_entries(
    NBT_TABLE *table
)
{

    if(table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    for(uint32_t i = 0;
        i < table->header.entry_count;
        i++)
    {

        NBT_ERROR_CODE result;



        result =
            nbt_validate_entry(
                &table->entries[i]
            );



        if(result != NBT_SUCCESS)
        {
            return result;
        }

    }



    return NBT_SUCCESS;
}





/*
 * Complete NBT validation
 */
NBT_ERROR_CODE
nbt_validate(
    NBT_HANDLE *handle
)
{

    if(handle == NULL ||
       handle->table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    result =
        nbt_validate_header(
            &handle->table->header
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Verify serialized size
     */
    size_t expected;



    expected =
        sizeof(NBT_HEADER) +
        (sizeof(NBT_ENTRY) *
        handle->table->header.entry_count);



    if(handle->table->header.table_size != 0 &&
       handle->table->header.table_size != expected)
    {
        return NBT_ERROR_CORRUPTED;
    }



    /*
     * Validate entries
     */
    result =
        nbt_validate_entries(
            handle->table
        );



    return result;
}
