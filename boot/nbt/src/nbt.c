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



    if(size < sizeof(NBT_HEADER) + sizeof(NBT_METADATA))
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



    if(size < sizeof(NBT_HEADER) + sizeof(NBT_METADATA))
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


/*
 * Get number of entries
 */
uint32_t
nbt_get_entry_count(
    NBT_HANDLE *handle
)
{

    if(handle == NULL ||
       handle->table == NULL)
    {
        return 0;
    }

    return handle->table->header.entry_count;
}


/*
 * Lookup entry by display name
 */
NBT_ERROR_CODE
nbt_find_entry_by_name(
    NBT_HANDLE *handle,
    const char *name,
    uint32_t *index,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       handle->table == NULL ||
       name == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    uint32_t count =
        handle->table->header.entry_count;


    for(uint32_t i = 0; i < count; i++)
    {

        NBT_ENTRY *e =
            &handle->table->entries[i];


        if(e->name_length == 0)
        {
            continue;
        }


        const char *str = NULL;

        NBT_ERROR_CODE result =
            string_table_get(
                &handle->strings,
                e->name_offset,
                e->name_length,
                &str
            );


        if(result != NBT_SUCCESS ||
           str == NULL)
        {
            continue;
        }


        uint32_t len = e->name_length;
        uint32_t name_len = 0;

        while(name_len < len &&
              name[name_len] != '\0')
        {
            name_len++;
        }


        if(len != name_len)
        {
            continue;
        }


        int match = 1;

        for(uint32_t j = 0; j < len; j++)
        {
            if(str[j] != name[j])
            {
                match = 0;
                break;
            }
        }


        if(match)
        {
            if(index != NULL)
            {
                *index = i;
            }

            if(entry != NULL)
            {
                nbt_memory_copy(
                    entry,
                    e,
                    sizeof(NBT_ENTRY)
                );
            }

            return NBT_SUCCESS;
        }

    }


    return NBT_ERROR_ENTRY_NOT_FOUND;
}


/*
 * Lookup entry by NBM path
 */
NBT_ERROR_CODE
nbt_find_entry_by_path(
    NBT_HANDLE *handle,
    const char *path,
    uint32_t *index,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       handle->table == NULL ||
       path == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    uint32_t count =
        handle->table->header.entry_count;


    for(uint32_t i = 0; i < count; i++)
    {

        NBT_ENTRY *e =
            &handle->table->entries[i];


        if(e->path_length == 0)
        {
            continue;
        }


        const char *str = NULL;

        NBT_ERROR_CODE result =
            string_table_get(
                &handle->strings,
                e->path_offset,
                e->path_length,
                &str
            );


        if(result != NBT_SUCCESS ||
           str == NULL)
        {
            continue;
        }


        uint32_t len = e->path_length;
        uint32_t path_len = 0;

        while(path_len < len &&
              path[path_len] != '\0')
        {
            path_len++;
        }


        if(len != path_len)
        {
            continue;
        }


        int match = 1;

        for(uint32_t j = 0; j < len; j++)
        {
            if(str[j] != path[j])
            {
                match = 0;
                break;
            }
        }


        if(match)
        {
            if(index != NULL)
            {
                *index = i;
            }

            if(entry != NULL)
            {
                nbt_memory_copy(
                    entry,
                    e,
                    sizeof(NBT_ENTRY)
                );
            }

            return NBT_SUCCESS;
        }

    }


    return NBT_ERROR_ENTRY_NOT_FOUND;
}


/*
 * Lookup entry by GUID
 */
NBT_ERROR_CODE
nbt_find_entry_by_guid(
    NBT_HANDLE *handle,
    const NBT_GUID *guid,
    uint32_t *index,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       handle->table == NULL ||
       guid == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    uint32_t count =
        handle->table->header.entry_count;


    for(uint32_t i = 0; i < count; i++)
    {

        NBT_ENTRY *e =
            &handle->table->entries[i];


        if(nbt_memory_compare(
               e->id.data,
               guid->data,
               16) == 0)
        {
            if(index != NULL)
            {
                *index = i;
            }

            if(entry != NULL)
            {
                nbt_memory_copy(
                    entry,
                    e,
                    sizeof(NBT_ENTRY)
                );
            }

            return NBT_SUCCESS;
        }

    }


    return NBT_ERROR_ENTRY_NOT_FOUND;
}


/*
 * Get default boot entry
 */
NBT_ERROR_CODE
nbt_get_default_entry(
    NBT_HANDLE *handle,
    uint32_t *index,
    NBT_ENTRY *entry
)
{

    if(handle == NULL ||
       handle->table == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }


    uint32_t count =
        handle->table->header.entry_count;


    for(uint32_t i = 0; i < count; i++)
    {

        NBT_ENTRY *e =
            &handle->table->entries[i];


        if(e->flags & NBT_ENTRY_DEFAULT)
        {
            if(index != NULL)
            {
                *index = i;
            }

            if(entry != NULL)
            {
                nbt_memory_copy(
                    entry,
                    e,
                    sizeof(NBT_ENTRY)
                );
            }

            return NBT_SUCCESS;
        }

    }


    return NBT_ERROR_ENTRY_NOT_FOUND;
}
