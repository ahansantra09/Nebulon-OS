#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Core Management
 *
 * Version:
 * 2.0
 */





/*
 * Create empty NBT instance
 */
NBT_ERROR_CODE
nbt_create(
    NBT_HANDLE *handle
)
{

    if(handle == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    handle->table = NULL;

    handle->size = 0;

    handle->readonly = 0;



    handle->strings.data = NULL;

    handle->strings.size = 0;

    handle->strings.capacity = 0;



    return NBT_SUCCESS;
}





/*
 * Open existing NBT table
 * for read/write access.
 */
NBT_ERROR_CODE
nbt_open_rw(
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



    if(size < sizeof(NBT_TABLE))
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    handle->table =
        (NBT_TABLE *)buffer;



    handle->size =
        size;



    /*
     * Writable instance
     */
    handle->readonly = 0;



    handle->strings.data = NULL;

    handle->strings.size = 0;

    handle->strings.capacity = 0;



    return NBT_SUCCESS;

}

/*
 * Open existing NBT table
 */
NBT_ERROR_CODE
nbt_open(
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



    if(size < sizeof(NBT_TABLE))
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    handle->table =
        (NBT_TABLE *)buffer;



    handle->size =
        size;



    handle->readonly = 1;



    handle->strings.data = NULL;

    handle->strings.size = 0;

    handle->strings.capacity = 0;



    return NBT_SUCCESS;
}





/*
 * Check if table can be modified
 */
NBT_ERROR_CODE
nbt_check_writable(
    NBT_HANDLE *handle
)
{

    if(handle == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(handle->readonly)
    {
        return NBT_ERROR_READ_ONLY;
    }



    return NBT_SUCCESS;
}





/*
 * Check entry index
 */
NBT_ERROR_CODE
nbt_check_index(
    NBT_HANDLE *handle,
    uint32_t index
)
{

    if(handle == NULL ||
       handle->table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(index >=
       handle->table->header.entry_count)
    {
        return NBT_ERROR_INDEX_OUT_OF_RANGE;
    }



    return NBT_SUCCESS;
}





/*
 * Retrieve boot entry
 */
NBT_ERROR_CODE
nbt_get_entry(
    NBT_HANDLE *handle,
    uint32_t index,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       entry == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    result =
        nbt_check_index(
            handle,
            index
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    nbt_memory_copy(
        entry,
        &handle->table->entries[index],
        sizeof(NBT_ENTRY)
    );



    return NBT_SUCCESS;
}





/*
 * Add boot entry
 */
NBT_ERROR_CODE
nbt_add_entry(
    NBT_HANDLE *handle,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       entry == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    result =
        nbt_check_writable(
            handle
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    if(handle->table->header.entry_count >=
       NBT_MAX_ENTRIES)
    {
        return NBT_ERROR_INVALID_ENTRY_TABLE;
    }



    uint32_t index =
        handle->table->header.entry_count;



    nbt_memory_copy(
        &handle->table->entries[index],
        entry,
        sizeof(NBT_ENTRY)
    );



    handle->table->header.entry_count++;



    handle->table->header.table_size =
        nbt_calculate_size(
            handle->table->header.entry_count
        );



    return NBT_SUCCESS;
}





/*
 * Remove boot entry
 */
NBT_ERROR_CODE
nbt_remove_entry(
    NBT_HANDLE *handle,
    uint32_t index
)
{

    if(handle == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    result =
        nbt_check_writable(
            handle
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    result =
        nbt_check_index(
            handle,
            index
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    for(uint32_t i = index;
        i <
        handle->table->header.entry_count - 1;
        i++)
    {

        nbt_memory_copy(
            &handle->table->entries[i],
            &handle->table->entries[i + 1],
            sizeof(NBT_ENTRY)
        );

    }



    nbt_memory_zero(
        &handle->table->entries[
            handle->table->header.entry_count - 1
        ],
        sizeof(NBT_ENTRY)
    );



    handle->table->header.entry_count--;



    handle->table->header.table_size =
        nbt_calculate_size(
            handle->table->header.entry_count
        );



    return NBT_SUCCESS;
}





/*
 * Close NBT instance
 */
void
nbt_close(
    NBT_HANDLE *handle
)
{

    if(handle == NULL)
    {
        return;
    }



    handle->table = NULL;

    handle->size = 0;

    handle->readonly = 0;



    string_table_free(
        &handle->strings
    );

}

/*
 * Update boot entry
 */
NBT_ERROR_CODE
nbt_update_entry(
    NBT_HANDLE *handle,
    uint32_t index,
    const NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       entry == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_ERROR_CODE result;



    result =
        nbt_check_writable(
            handle
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    result =
        nbt_check_index(
            handle,
            index
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    nbt_memory_copy(
        &handle->table->entries[index],
        entry,
        sizeof(NBT_ENTRY)
    );



    return NBT_SUCCESS;

}
