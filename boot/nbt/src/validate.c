#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * Validation Implementation
 *
 * Version:
 * 2.0
 */




/*
 * CRC32 calculation
 */
static uint32_t
nbt_crc32(
    const void *data,
    size_t length
)
{

    const uint8_t *bytes =
        (const uint8_t *)data;


    uint32_t crc = 0xFFFFFFFF;


    for(size_t i = 0;
        i < length;
        i++)
    {

        crc ^= bytes[i];

        for(int j = 0;
            j < 8;
            j++)
        {

            if(crc & 1)
            {
                crc = (crc >> 1) ^
                      0xEDB88320;
            }
            else
            {
                crc = crc >> 1;
            }

        }

    }


    return crc ^ 0xFFFFFFFF;

}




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
     * Priority must be -1 or >= 1
     */
    if(entry->priority != -1 &&
       entry->priority < 1)
    {
        return NBT_ERROR_INVALID_PRIORITY;
    }



    /*
     * Priority -1 cannot be active
     */
    if(entry->priority == -1 &&
       (entry->flags & NBT_ENTRY_ACTIVE))
    {
        return NBT_ERROR_INVALID_PRIORITY;
    }



    /*
     * Validate flags bitmask
     */
    if(entry->flags & ~(NBT_ENTRY_ACTIVE |
                         NBT_ENTRY_DEFAULT |
                         NBT_ENTRY_RECOVERY))
    {
        return NBT_ERROR_INVALID_ENTRY;
    }



    /*
     * Name must have valid reference
     */
    if(entry->name_length == 0)
    {
        return NBT_ERROR_INVALID_ENTRY;
    }



    /*
     * Path must have valid reference
     */
    if(entry->path_length == 0)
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



    /*
     * Priority >= 1 must be unique
     * and consecutive (no gaps)
     */
    uint32_t max_priority = 0;
    uint32_t seen = 0;

    for(uint32_t i = 0;
        i < table->header.entry_count;
        i++)
    {

        int32_t p =
            table->entries[i].priority;

        if(p < 1)
        {
            continue;
        }

        seen++;

        if((uint32_t)p > max_priority)
        {
            max_priority = (uint32_t)p;
        }

        for(uint32_t j = i + 1;
            j < table->header.entry_count;
            j++)
        {
            if(table->entries[j].priority == p)
            {
                return NBT_ERROR_INVALID_PRIORITY;
            }
        }

    }

    if(max_priority > 0 &&
       seen != max_priority)
    {
        return NBT_ERROR_INVALID_PRIORITY;
    }



    /*
     * At most one entry can have DEFAULT flag
     */
    uint32_t default_count = 0;
    uint32_t active_with_priority_count = 0;

    for(uint32_t i = 0;
        i < table->header.entry_count;
        i++)
    {
        if(table->entries[i].flags & NBT_ENTRY_DEFAULT)
        {
            default_count++;
        }

        if((table->entries[i].flags & NBT_ENTRY_ACTIVE) &&
           table->entries[i].priority >= 1)
        {
            active_with_priority_count++;
        }
    }

    if(default_count > 1)
    {
        return NBT_ERROR_INVALID_ENTRY;
    }

    if(table->header.entry_count > 0 &&
       active_with_priority_count == 0)
    {
        return NBT_ERROR_INVALID_ENTRY;
    }



    return NBT_SUCCESS;
}




/*
 * Validate metadata block
 */
static NBT_ERROR_CODE
nbt_validate_metadata(
    NBT_METADATA *metadata,
    uint32_t entry_count
)
{

    if(metadata == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }

    /* Skip metadata validation for empty tables */
    if(entry_count == 0)
    {
        return NBT_SUCCESS;
    }

    /* Validate timestamps are non-zero for tables with entries */
    if(metadata->creation_time == 0 ||
       metadata->modification_time == 0)
    {
        return NBT_ERROR_CORRUPTED;
    }

    /* Validate version fields are non-zero */
    if(metadata->nbm_version_major == 0 &&
       metadata->nbm_version_minor == 0)
    {
        return NBT_ERROR_CORRUPTED;
    }

    return NBT_SUCCESS;
}




/*
 * Validate string table offsets
 */
static NBT_ERROR_CODE
nbt_validate_string_refs(
    NBT_TABLE *table,
    STRING_TABLE *strings
)
{

    if(table == NULL ||
       strings == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(strings->data == NULL ||
       strings->size == 0)
    {
        return NBT_SUCCESS;
    }



    for(uint32_t i = 0;
        i < table->header.entry_count;
        i++)
    {

        NBT_ENTRY *entry =
            &table->entries[i];



        if(entry->name_length > strings->size ||
           entry->name_offset > strings->size - entry->name_length)
        {
            return NBT_ERROR_CORRUPTED;
        }



        if(entry->path_length > strings->size ||
           entry->path_offset > strings->size - entry->path_length)
        {
            return NBT_ERROR_CORRUPTED;
        }

    }



    return NBT_SUCCESS;
}




/*
 * Validate security checksum
 */
static NBT_ERROR_CODE
nbt_validate_security(
    NBT_HANDLE *handle,
    void *buffer
)
{

    if(handle == NULL ||
       buffer == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    NBT_HEADER *header =
        &handle->table->header;



    size_t checksum_end = 0;

    if(header->string_table_offset != 0)
    {
        checksum_end =
            header->string_table_offset +
            header->string_table_size;
    }
    else
    {
        checksum_end =
            sizeof(NBT_HEADER) +
            sizeof(NBT_METADATA) +
            (sizeof(NBT_ENTRY) *
             header->entry_count);
    }



    if(checksum_end >
       handle->size)
    {
        return NBT_ERROR_CORRUPTED;
    }



    uint32_t computed;



    computed =
        nbt_crc32(
            buffer,
            checksum_end
        );



    size_t sec_offset =
        checksum_end;


    if(sec_offset +
       sizeof(NBT_SECURITY) >
       handle->size)
    {
        return NBT_ERROR_CORRUPTED;
    }



    NBT_SECURITY *security =
        (NBT_SECURITY *)
        ((uint8_t *)buffer +
         sec_offset);



    /* Only verify if a valid security block is present */
    if(sec_offset + sizeof(NBT_SECURITY) > handle->size)
    {
        /* No security block present — skip check */
        return NBT_SUCCESS;
    }

    if(security->checksum != 0 &&
       security->checksum != computed)
    {
        return NBT_ERROR_CORRUPTED;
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
        sizeof(NBT_METADATA) +
        (sizeof(NBT_ENTRY) *
        handle->table->header.entry_count) +
        handle->table->header.string_table_size +
        sizeof(NBT_SECURITY);



    if(handle->table->header.table_size != 0 &&
       handle->table->header.table_size != expected)
    {
        return NBT_ERROR_CORRUPTED;
    }



    /*
     * Validate metadata
     */
    result =
        nbt_validate_metadata(
            &handle->table->metadata,
            handle->table->header.entry_count
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Validate entries
     */
    result =
        nbt_validate_entries(
            handle->table
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Validate string references
     */
    result =
        nbt_validate_string_refs(
            handle->table,
            &handle->strings
        );



    if(result != NBT_SUCCESS)
    {
        return result;
    }



    /*
     * Validate security checksum
     */
    result =
        nbt_validate_security(
            handle,
            handle->table
        );



    return result;
}
