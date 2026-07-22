#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Writer Implementation
 *
 * Version:
 * 1.0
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
           (sizeof(NBT_ENTRY) * entries);

}





/*
 * Serialize NBT table
 *
 * Writes:
 *
 * Header
 * Used entries only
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



    size_t required;



    required =
        nbt_calculate_size(
            entries
        );



    if(size < required)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    /*
     * Update table size
     */
    handle->table->header.table_size =
        required;



    /*
     * Copy header
     */
    nbt_memory_copy(
        buffer,
        &handle->table->header,
        sizeof(NBT_HEADER)
    );



    /*
     * Copy active entries
     */
    if(entries > 0)
    {

        nbt_memory_copy(
            (uint8_t *)buffer +
            sizeof(NBT_HEADER),

            handle->table->entries,

            sizeof(NBT_ENTRY) *
            entries
        );

    }



    return NBT_SUCCESS;
}
