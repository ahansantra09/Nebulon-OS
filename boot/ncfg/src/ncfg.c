/*
 * ncfg.c - Nebulon Configuration Format Core Implementation
 *
 * Handles creation, parsing, lifecycle management, and utility functions.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "../include/ncfg.h"


/* ================================================================
 * INTERNAL HELPERS
 * ================================================================ */

static void
ncfg_free_section(
    NCFG_SECTION_DATA *section
)
{
    uint32_t i = 0;

    if(section == NULL)
    {
        return;
    }

    if(section->name != NULL)
    {
        free(section->name);
        section->name = NULL;
    }

    for(i = 0; i < section->entry_count; i++)
    {
        if(section->entries[i].key != NULL)
        {
            free(section->entries[i].key);
        }

        if(section->entries[i].value != NULL)
        {
            free(section->entries[i].value);
        }
    }

    if(section->entries != NULL)
    {
        free(section->entries);
        section->entries = NULL;
    }

    section->name_length = 0;
    section->entry_count = 0;
}


/* ================================================================
 * LIFECYCLE
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_create(
    NCFG_HANDLE **handle
)
{
    NCFG_HANDLE *h = NULL;
    NCFG_TABLE *table = NULL;

    if(handle == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    h = (NCFG_HANDLE *)calloc(1, sizeof(NCFG_HANDLE));
    if(h == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    table = (NCFG_TABLE *)calloc(1, sizeof(NCFG_TABLE));
    if(table == NULL)
    {
        free(h);
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    /* Initialize header */
    table->header.magic = NCFG_MAGIC;
    table->header.version_major = NCFG_VERSION_MAJOR;
    table->header.version_minor = NCFG_VERSION_MINOR;
    table->header.section_count = 0;
    table->header.key_count = 0;

    h->table = table;
    h->size = sizeof(NCFG_TABLE);
    h->readonly = 0;

    *handle = h;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_open(
    NCFG_HANDLE **handle,
    void *buffer,
    size_t size
)
{
    NCFG_HANDLE *h = NULL;
    NCFG_TABLE *table = NULL;
    NCFG_HEADER *header = NULL;
    uint8_t *base = NULL;
    uint32_t i = 0;
    uint32_t j = 0;

    if(handle == NULL || buffer == NULL || size < sizeof(NCFG_HEADER))
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    header = (NCFG_HEADER *)buffer;
    base = (uint8_t *)buffer;

    /* Validate magic */
    if(header->magic != NCFG_MAGIC)
    {
        return NCFG_ERROR_INVALID_MAGIC;
    }

    /* Validate version */
    if(header->version_major != NCFG_VERSION_MAJOR)
    {
        return NCFG_ERROR_INVALID_VERSION;
    }

    /* Validate size */
    if(header->file_size > size)
    {
        return NCFG_ERROR_BUFFER_TOO_SMALL;
    }

    h = (NCFG_HANDLE *)calloc(1, sizeof(NCFG_HANDLE));
    if(h == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    table = (NCFG_TABLE *)calloc(1, sizeof(NCFG_TABLE));
    if(table == NULL)
    {
        free(h);
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    /* Copy header */
    memcpy(&table->header, header, sizeof(NCFG_HEADER));

    /* Validate region offsets are within buffer */
    {
        uint64_t sec_end = (uint64_t)header->section_offset +
            (uint64_t)header->section_count * NCFG_SECTION_SIZE;
        uint64_t key_end = (uint64_t)header->key_offset +
            (uint64_t)header->key_count * NCFG_KEY_SIZE;
        uint64_t str_end = (uint64_t)header->string_offset +
            (uint64_t)header->string_size;
        uint64_t sec_blk = (uint64_t)header->security_offset +
            NCFG_SECURITY_SIZE;

        if(sec_end > size || key_end > size || str_end > size || sec_blk > size)
        {
            free(table);
            free(h);
            return NCFG_ERROR_BUFFER_TOO_SMALL;
        }

        if(header->section_offset < NCFG_HEADER_SIZE ||
           header->key_offset < header->section_offset ||
           header->string_offset < header->key_offset ||
           header->security_offset < header->string_offset)
        {
            free(table);
            free(h);
            return NCFG_ERROR_INVALID_FORMAT;
        }

        if(header->mutable_offset != 0 &&
           (header->mutable_offset < header->string_offset ||
            header->mutable_offset > header->security_offset))
        {
            free(table);
            free(h);
            return NCFG_ERROR_INVALID_FORMAT;
        }
    }

    /* Set table counts from header */
    table->section_count = header->section_count;
    table->key_count = header->key_count;

    /* Parse sections from binary data */
    {
        NCFG_SECTION *bin_sections = (NCFG_SECTION *)(base + header->section_offset);
        NCFG_KEY *bin_keys = (NCFG_KEY *)(base + header->key_offset);
        char *strings = (char *)(base + header->string_offset);

        for(i = 0; i < header->section_count; i++)
        {
            NCFG_SECTION *sec = &bin_sections[i];
            NCFG_SECTION_DATA *data = &table->sections[i];

            /* Validate section name string reference */
            if((uint64_t)sec->name_offset + sec->name_length > header->string_size)
            {
                ncfg_close(h);
                return NCFG_ERROR_INVALID_FORMAT;
            }

            /* Extract section name from string blob */
            data->name_length = sec->name_length;
            data->name = (char *)malloc(sec->name_length + 1);
            if(data->name == NULL)
            {
                ncfg_close(h);
                return NCFG_ERROR_OUT_OF_MEMORY;
            }
            memcpy(data->name, strings + sec->name_offset, sec->name_length);
            data->name[sec->name_length] = '\0';

            /* Extract keys */
            data->entry_count = sec->key_count;
            data->key_start_index = sec->key_start_index;

            if(sec->key_count > 0)
            {
                data->entries = (NCFG_ENTRY *)calloc(
                    sec->key_count, sizeof(NCFG_ENTRY)
                );
                if(data->entries == NULL)
                {
                    ncfg_close(h);
                    return NCFG_ERROR_OUT_OF_MEMORY;
                }

                for(j = 0; j < sec->key_count; j++)
                {
                    uint32_t key_idx = sec->key_start_index + j;
                    NCFG_KEY *bin_key = NULL;
                    NCFG_ENTRY *entry = &data->entries[j];

                    /* Validate key index bounds */
                    if(key_idx >= header->key_count)
                    {
                        ncfg_close(h);
                        return NCFG_ERROR_INVALID_FORMAT;
                    }

                    bin_key = &bin_keys[key_idx];

                    /* Validate key name string reference */
                    if((uint64_t)bin_key->key_offset + bin_key->key_length >
                       header->string_size)
                    {
                        ncfg_close(h);
                        return NCFG_ERROR_INVALID_FORMAT;
                    }

                    /* Validate value string reference */
                    if((uint64_t)bin_key->value_offset + bin_key->value_length >
                       header->string_size)
                    {
                        ncfg_close(h);
                        return NCFG_ERROR_INVALID_FORMAT;
                    }

                    /* Extract key name */
                    entry->key_length = bin_key->key_length;
                    entry->key = (char *)malloc(bin_key->key_length + 1);
                    if(entry->key == NULL)
                    {
                        ncfg_close(h);
                        return NCFG_ERROR_OUT_OF_MEMORY;
                    }
                    memcpy(entry->key, strings + bin_key->key_offset, bin_key->key_length);
                    entry->key[bin_key->key_length] = '\0';

                    /* Extract value */
                    entry->value_length = bin_key->value_length;
                    entry->value = (char *)malloc(bin_key->value_length + 1);
                    if(entry->value == NULL)
                    {
                        ncfg_close(h);
                        return NCFG_ERROR_OUT_OF_MEMORY;
                    }
                    memcpy(entry->value, strings + bin_key->value_offset, bin_key->value_length);
                    entry->value[bin_key->value_length] = '\0';

                    entry->value_type = bin_key->value_type;
                    entry->flags = bin_key->flags;
                }
            }
        }
    }

    h->table = table;
    h->size = size;
    h->readonly = 1;

    *handle = h;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_close(
    NCFG_HANDLE *handle
)
{
    uint32_t i = 0;

    if(handle == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(handle->table != NULL)
    {
        for(i = 0; i < handle->table->section_count; i++)
        {
            ncfg_free_section(&handle->table->sections[i]);
        }

        free(handle->table);
    }

    free(handle);

    return NCFG_SUCCESS;
}


/* ================================================================
 * PARSING AND VALIDATION
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_parse(
    NCFG_HANDLE *handle
)
{
    if(handle == NULL || handle->table == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    /* Basic validation */
    if(handle->table->header.magic != NCFG_MAGIC)
    {
        return NCFG_ERROR_INVALID_MAGIC;
    }

    if(handle->table->header.version_major != NCFG_VERSION_MAJOR)
    {
        return NCFG_ERROR_INVALID_VERSION;
    }

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_validate(
    NCFG_HANDLE *handle
)
{
    uint32_t i = 0;
    uint32_t j = 0;
    uint32_t total_keys = 0;

    if(handle == NULL || handle->table == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    /* Validate header */
    if(handle->table->header.magic != NCFG_MAGIC)
    {
        return NCFG_ERROR_INVALID_MAGIC;
    }

    if(handle->table->header.version_major != NCFG_VERSION_MAJOR)
    {
        return NCFG_ERROR_INVALID_VERSION;
    }

    /* Validate section count */
    if(handle->table->section_count > NCFG_MAX_SECTIONS)
    {
        return NCFG_ERROR_TABLE_FULL;
    }

    /* Validate header offsets */
    if(handle->table->header.section_offset < NCFG_HEADER_SIZE ||
       handle->table->header.key_offset < handle->table->header.section_offset ||
       handle->table->header.string_offset < handle->table->header.key_offset ||
       handle->table->header.security_offset < handle->table->header.string_offset)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    /* Validate each section */
    total_keys = 0;
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        if(section->name == NULL || section->name_length == 0)
        {
            return NCFG_ERROR_INVALID_FORMAT;
        }

        if(section->entry_count > NCFG_MAX_KEYS_PER_SECTION)
        {
            return NCFG_ERROR_INVALID_FORMAT;
        }

        /* Validate each key */
        for(j = 0; j < section->entry_count; j++)
        {
            if(section->entries[j].key == NULL ||
               section->entries[j].key_length == 0)
            {
                return NCFG_ERROR_INVALID_KEY;
            }

            if(section->entries[j].value == NULL)
            {
                return NCFG_ERROR_INVALID_VALUE;
            }
        }

        total_keys += section->entry_count;
    }

    /* Validate total key count — return error if mismatch */
    if(total_keys != handle->table->key_count)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    return NCFG_SUCCESS;
}


/* ================================================================
 * SECTION OPERATIONS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_add_section(
    NCFG_HANDLE *handle,
    const char *name
)
{
    NCFG_SECTION_DATA *section = NULL;
    uint32_t index = 0;
    uint16_t name_len = 0;

    if(handle == NULL || handle->table == NULL || name == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(handle->readonly)
    {
        return NCFG_ERROR_READ_ONLY;
    }

    if(handle->table->section_count >= NCFG_MAX_SECTIONS)
    {
        return NCFG_ERROR_TABLE_FULL;
    }

    /* Check if section already exists */
    if(ncfg_find_section(handle, name, &index) == NCFG_SUCCESS)
    {
        return NCFG_ERROR_ALREADY_EXISTS;
    }

    name_len = (uint16_t)strlen(name);
    if(name_len == 0 || name_len >= NCFG_MAX_STRING_LENGTH)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    section = &handle->table->sections[handle->table->section_count];

    section->name = (char *)malloc(name_len + 1);
    if(section->name == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(section->name, name, name_len);
    section->name[name_len] = '\0';
    section->name_length = name_len;
    section->entry_count = 0;
    section->entries = NULL;

    handle->table->section_count++;
    handle->table->header.section_count = handle->table->section_count;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_remove_section(
    NCFG_HANDLE *handle,
    uint32_t index
)
{
    uint32_t i = 0;

    if(handle == NULL || handle->table == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(handle->readonly)
    {
        return NCFG_ERROR_READ_ONLY;
    }

    if(index >= handle->table->section_count)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    /* Update key count */
    handle->table->key_count -= handle->table->sections[index].entry_count;

    /* Free section resources */
    ncfg_free_section(&handle->table->sections[index]);

    /* Shift remaining sections */
    for(i = index; i < handle->table->section_count - 1; i++)
    {
        memcpy(
            &handle->table->sections[i],
            &handle->table->sections[i + 1],
            sizeof(NCFG_SECTION_DATA)
        );

        /* Adjust key_start_index for shifted section */
        if(handle->table->sections[i].key_start_index >=
           handle->table->sections[index].entry_count)
        {
            handle->table->sections[i].key_start_index -=
                handle->table->sections[index].entry_count;
        }
        else
        {
            handle->table->sections[i].key_start_index = 0;
        }
    }

    /* Clear last section */
    memset(
        &handle->table->sections[handle->table->section_count - 1],
        0,
        sizeof(NCFG_SECTION_DATA)
    );

    handle->table->section_count--;
    handle->table->header.section_count = handle->table->section_count;
    handle->table->header.key_count = handle->table->key_count;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_section(
    NCFG_HANDLE *handle,
    uint32_t index,
    const NCFG_SECTION_DATA **section
)
{
    if(handle == NULL || handle->table == NULL || section == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(index >= handle->table->section_count)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    *section = &handle->table->sections[index];

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_find_section(
    NCFG_HANDLE *handle,
    const char *name,
    uint32_t *index
)
{
    uint32_t i = 0;
    size_t name_len = 0;

    if(handle == NULL || handle->table == NULL || name == NULL || index == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    name_len = strlen(name);

    for(i = 0; i < handle->table->section_count; i++)
    {
        if(handle->table->sections[i].name_length == name_len &&
           strcmp(handle->table->sections[i].name, name) == 0)
        {
            *index = i;
            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


/* ================================================================
 * KEY-VALUE OPERATIONS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_set_value(
    NCFG_HANDLE *handle,
    const char *section_name,
    const char *key,
    const char *value
)
{
    uint32_t section_index = 0;
    uint32_t key_index = 0;
    NCFG_SECTION_DATA *section = NULL;
    NCFG_ENTRY *new_entries = NULL;
    uint16_t key_len = 0;
    uint16_t val_len = 0;

    if(handle == NULL || handle->table == NULL ||
       section_name == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(handle->readonly)
    {
        return NCFG_ERROR_READ_ONLY;
    }

    key_len = (uint16_t)strlen(key);
    val_len = (uint16_t)strlen(value);

    if(key_len == 0 || key_len >= NCFG_MAX_STRING_LENGTH)
    {
        return NCFG_ERROR_KEY_TOO_LONG;
    }

    if(val_len >= NCFG_MAX_STRING_LENGTH)
    {
        return NCFG_ERROR_VALUE_TOO_LONG;
    }

    /* Find or create section */
    if(ncfg_find_section(handle, section_name, &section_index) != NCFG_SUCCESS)
    {
        NCFG_ERROR_CODE result = ncfg_add_section(handle, section_name);
        if(result != NCFG_SUCCESS)
        {
            return result;
        }
        section_index = handle->table->section_count - 1;
    }

    section = &handle->table->sections[section_index];

    /* Find existing key */
    for(key_index = 0; key_index < section->entry_count; key_index++)
    {
        if(section->entries[key_index].key_length == key_len &&
           strcmp(section->entries[key_index].key, key) == 0)
        {
            /* Update existing value */
            char *new_value = (char *)malloc(val_len + 1);
            if(new_value == NULL)
            {
                return NCFG_ERROR_OUT_OF_MEMORY;
            }

            memcpy(new_value, value, val_len);
            new_value[val_len] = '\0';

            free(section->entries[key_index].value);
            section->entries[key_index].value = new_value;
            section->entries[key_index].value_length = val_len;
            section->entries[key_index].value_type = NCFG_VALUE_STRING;

            return NCFG_SUCCESS;
        }
    }

    /* Enforce per-section key limit */
    if(section->entry_count >= NCFG_MAX_KEYS_PER_SECTION)
    {
        return NCFG_ERROR_SECTION_FULL;
    }

    /* Add new key */
    new_entries = (NCFG_ENTRY *)realloc(
        section->entries,
        (section->entry_count + 1) * sizeof(NCFG_ENTRY)
    );

    if(new_entries == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    section->entries = new_entries;

    section->entries[section->entry_count].key = (char *)malloc(key_len + 1);
    if(section->entries[section->entry_count].key == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    section->entries[section->entry_count].value = (char *)malloc(val_len + 1);
    if(section->entries[section->entry_count].value == NULL)
    {
        free(section->entries[section->entry_count].key);
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(section->entries[section->entry_count].key, key, key_len);
    section->entries[section->entry_count].key[key_len] = '\0';
    section->entries[section->entry_count].key_length = key_len;

    memcpy(section->entries[section->entry_count].value, value, val_len);
    section->entries[section->entry_count].value[val_len] = '\0';
    section->entries[section->entry_count].value_length = val_len;
    section->entries[section->entry_count].value_type = NCFG_VALUE_STRING;

    /* New keys are immutable unless explicitly marked later; the
     * realloc'd slot may hold stale bytes from a removed key. */
    section->entries[section->entry_count].flags = 0;

    section->entry_count++;
    handle->table->key_count++;
    handle->table->header.key_count = handle->table->key_count;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_value(
    NCFG_HANDLE *handle,
    const char *section_name,
    const char *key,
    const char **value
)
{
    uint32_t section_index = 0;
    uint32_t key_index = 0;
    NCFG_SECTION_DATA *section = NULL;
    size_t key_len = 0;

    if(handle == NULL || handle->table == NULL ||
       section_name == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(ncfg_find_section(handle, section_name, &section_index) != NCFG_SUCCESS)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    section = &handle->table->sections[section_index];
    key_len = strlen(key);

    for(key_index = 0; key_index < section->entry_count; key_index++)
    {
        if(section->entries[key_index].key_length == key_len &&
           strcmp(section->entries[key_index].key, key) == 0)
        {
            *value = section->entries[key_index].value;
            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


NCFG_ERROR_CODE
ncfg_remove_key(
    NCFG_HANDLE *handle,
    const char *section_name,
    const char *key
)
{
    uint32_t section_index = 0;
    uint32_t key_index = 0;
    uint32_t j = 0;
    NCFG_SECTION_DATA *section = NULL;
    size_t key_len = 0;

    if(handle == NULL || handle->table == NULL ||
       section_name == NULL || key == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(handle->readonly)
    {
        return NCFG_ERROR_READ_ONLY;
    }

    if(ncfg_find_section(handle, section_name, &section_index) != NCFG_SUCCESS)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    section = &handle->table->sections[section_index];
    key_len = strlen(key);

    for(key_index = 0; key_index < section->entry_count; key_index++)
    {
        if(section->entries[key_index].key_length == key_len &&
           strcmp(section->entries[key_index].key, key) == 0)
        {
            /* Free the key and value */
            free(section->entries[key_index].key);
            free(section->entries[key_index].value);

            /* Shift remaining entries */
            for(j = key_index; j < section->entry_count - 1; j++)
            {
                memcpy(
                    &section->entries[j],
                    &section->entries[j + 1],
                    sizeof(NCFG_ENTRY)
                );
            }

            /* Clear last entry */
            memset(
                &section->entries[section->entry_count - 1],
                0,
                sizeof(NCFG_ENTRY)
            );

            section->entry_count--;
            handle->table->key_count--;
            handle->table->header.key_count = handle->table->key_count;

            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


NCFG_ERROR_CODE
ncfg_find_key(
    NCFG_HANDLE *handle,
    const char *section_name,
    const char *key,
    uint32_t *section_index,
    uint32_t *key_index
)
{
    uint32_t si = 0;
    uint32_t ki = 0;
    NCFG_SECTION_DATA *section = NULL;
    size_t key_len = 0;

    if(handle == NULL || handle->table == NULL ||
       section_name == NULL || key == NULL ||
       section_index == NULL || key_index == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(ncfg_find_section(handle, section_name, &si) != NCFG_SUCCESS)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    section = &handle->table->sections[si];
    key_len = strlen(key);

    for(ki = 0; ki < section->entry_count; ki++)
    {
        if(section->entries[ki].key_length == key_len &&
           strcmp(section->entries[ki].key, key) == 0)
        {
            *section_index = si;
            *key_index = ki;
            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


/* ================================================================
 * UTILITY
 * ================================================================ */

const char *
ncfg_error_string(
    NCFG_ERROR_CODE code
)
{
    switch(code)
    {
        case NCFG_SUCCESS:                    return "Success";
        case NCFG_ERROR_INVALID_PARAMETER:    return "Invalid parameter";
        case NCFG_ERROR_OUT_OF_MEMORY:        return "Out of memory";
        case NCFG_ERROR_BUFFER_TOO_SMALL:     return "Buffer too small";
        case NCFG_ERROR_FILE_NOT_FOUND:       return "File not found";
        case NCFG_ERROR_FILE_READ_FAILED:     return "File read failed";
        case NCFG_ERROR_FILE_WRITE_FAILED:    return "File write failed";
        case NCFG_ERROR_INVALID_MAGIC:        return "Invalid magic number";
        case NCFG_ERROR_INVALID_VERSION:      return "Invalid version";
        case NCFG_ERROR_INVALID_CHECKSUM:     return "Invalid checksum";
        case NCFG_ERROR_TABLE_FULL:           return "Table full";
        case NCFG_ERROR_NOT_FOUND:            return "Not found";
        case NCFG_ERROR_ALREADY_EXISTS:       return "Already exists";
        case NCFG_ERROR_INVALID_FORMAT:       return "Invalid format";
        case NCFG_ERROR_SECTION_FULL:         return "Section full";
        case NCFG_ERROR_KEY_TOO_LONG:         return "Key too long";
        case NCFG_ERROR_VALUE_TOO_LONG:       return "Value too long";
        case NCFG_ERROR_STRING_TABLE_FULL:    return "String table full";
        case NCFG_ERROR_READ_ONLY:            return "Read only";
        case NCFG_ERROR_INVALID_KEY:          return "Invalid key";
        case NCFG_ERROR_INVALID_VALUE:        return "Invalid value";
        default:                              return "Unknown error";
    }
}


NCFG_ERROR_CODE
ncfg_get_value_type(
    const char *value,
    uint16_t *type
)
{
    const char *p = NULL;

    if(value == NULL || type == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    *type = NCFG_VALUE_STRING;

    if(strlen(value) == 0)
    {
        return NCFG_SUCCESS;
    }

    /* Check for boolean */
    if(strcmp(value, "true") == 0 || strcmp(value, "false") == 0 ||
       strcmp(value, "yes") == 0 || strcmp(value, "no") == 0 ||
       strcmp(value, "1") == 0 || strcmp(value, "0") == 0)
    {
        *type = NCFG_VALUE_BOOLEAN;
        return NCFG_SUCCESS;
    }

    /* Check for hex */
    if(value[0] == '0' && (value[1] == 'x' || value[1] == 'X'))
    {
        const char *hp = value + 2;
        if(*hp == '\0')
        {
            return NCFG_SUCCESS;
        }
        while(*hp != '\0')
        {
            if(!((*hp >= '0' && *hp <= '9') ||
                 (*hp >= 'a' && *hp <= 'f') ||
                 (*hp >= 'A' && *hp <= 'F')))
            {
                return NCFG_SUCCESS;
            }
            hp++;
        }
        *type = NCFG_VALUE_HEX;
        return NCFG_SUCCESS;
    }

    /* Check for integer */
    p = value;
    if(*p == '-' || *p == '+')
    {
        p++;
    }

    if(*p >= '0' && *p <= '9')
    {
        uint8_t has_dot = 0;

        while(*p != '\0')
        {
            if(*p == '.')
            {
                has_dot = 1;
            }
            else if(*p < '0' || *p > '9')
            {
                break;
            }
            p++;
        }

        if(*p == '\0')
        {
            if(has_dot)
            {
                *type = NCFG_VALUE_FLOAT;
            }
            else
            {
                *type = NCFG_VALUE_INTEGER;
            }
            return NCFG_SUCCESS;
        }
    }

    /* Check for path */
    if(value[0] == '/' || value[0] == '\\' ||
       (value[0] >= 'A' && value[0] <= 'Z' && value[1] == ':'))
    {
        *type = NCFG_VALUE_PATH;
        return NCFG_SUCCESS;
    }

    return NCFG_SUCCESS;
}


/* ================================================================
 * TYPED VALUE GETTERS
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_get_int(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    int64_t *value
)
{
    const char *str = NULL;
    char *end = NULL;

    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    NCFG_ERROR_CODE result = ncfg_get_value(handle, section, key, &str);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    *value = 0;
    long long v = strtoll(str, &end, 10);

    if(end == str || *end != '\0')
    {
        return NCFG_ERROR_INVALID_VALUE;
    }

    *value = (int64_t)v;
    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_bool(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    int *value
)
{
    const char *str = NULL;

    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    NCFG_ERROR_CODE result = ncfg_get_value(handle, section, key, &str);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    *value = 0;

    if(strcmp(str, "true") == 0 || strcmp(str, "yes") == 0 ||
       strcmp(str, "1") == 0 || strcmp(str, "on") == 0)
    {
        *value = 1;
    }
    else if(strcmp(str, "false") == 0 || strcmp(str, "no") == 0 ||
            strcmp(str, "0") == 0 || strcmp(str, "off") == 0)
    {
        *value = 0;
    }
    else
    {
        return NCFG_ERROR_INVALID_VALUE;
    }

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_float(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    double *value
)
{
    const char *str = NULL;
    char *end = NULL;

    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    NCFG_ERROR_CODE result = ncfg_get_value(handle, section, key, &str);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    *value = 0.0;
    double v = strtod(str, &end);

    if(end == str || *end != '\0')
    {
        return NCFG_ERROR_INVALID_VALUE;
    }

    *value = v;
    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_hex(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    uint64_t *value
)
{
    const char *str = NULL;
    char *end = NULL;

    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    NCFG_ERROR_CODE result = ncfg_get_value(handle, section, key, &str);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    *value = 0;
    unsigned long long v = strtoull(str, &end, 16);

    if(end == str || *end != '\0')
    {
        return NCFG_ERROR_INVALID_VALUE;
    }

    *value = (uint64_t)v;
    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_get_path(
    NCFG_HANDLE *handle,
    const char *section,
    const char *key,
    const char **value
)
{
    if(handle == NULL || section == NULL || key == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    NCFG_ERROR_CODE result = ncfg_get_value(handle, section, key, value);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    if(*value == NULL || (*value)[0] == '\0')
    {
        return NCFG_ERROR_INVALID_VALUE;
    }

    return NCFG_SUCCESS;
}
