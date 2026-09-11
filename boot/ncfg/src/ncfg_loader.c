/*
 * ncfg_loader.c - NCFG Loader Implementation
 *
 * Minimal parser for reading .ncfg files in a freestanding environment.
 * Zero-copy: sets up pointers directly into the loaded buffer.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <string.h>

#include "../include/ncfg_loader.h"


/* ================================================================
 * CRC32
 * ================================================================ */

static uint32_t ncfg_loader_crc_table[256];
static uint8_t ncfg_loader_crc_computed = 0;

static void
ncfg_loader_make_crc_table(void)
{
    uint32_t c = 0;
    uint32_t i = 0;
    uint32_t j = 0;

    for(i = 0; i < 256; i++)
    {
        c = i;

        for(j = 0; j < 8; j++)
        {
            if(c & 1)
            {
                c = 0xEDB88320 ^ (c >> 1);
            }
            else
            {
                c = c >> 1;
            }
        }

        ncfg_loader_crc_table[i] = c;
    }

    ncfg_loader_crc_computed = 1;
}


static uint32_t
ncfg_loader_compute_crc32(
    const uint8_t *data,
    uint32_t length
)
{
    uint32_t crc = 0xFFFFFFFF;
    uint32_t i = 0;

    if(!ncfg_loader_crc_computed)
    {
        ncfg_loader_make_crc_table();
    }

    for(i = 0; i < length; i++)
    {
        crc = ncfg_loader_crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFF;
}


/* ================================================================
 * LOADER API
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_loader_open(
    NCFG_LOADER_HANDLE *handle,
    void *buffer,
    uint32_t size
)
{
    uint8_t *base = NULL;

    if(handle == NULL || buffer == NULL || size < NCFG_HEADER_SIZE)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    base = (uint8_t *)buffer;

    /* Validate magic */
    handle->header = (NCFG_HEADER *)base;

    if(handle->header->magic != NCFG_MAGIC)
    {
        return NCFG_ERROR_INVALID_MAGIC;
    }

    /* Validate version */
    if(handle->header->version_major != NCFG_VERSION_MAJOR)
    {
        return NCFG_ERROR_INVALID_VERSION;
    }

    /* Validate size */
    if(handle->header->file_size > size)
    {
        return NCFG_ERROR_BUFFER_TOO_SMALL;
    }

    /* Validate offsets are within buffer (use uint64_t to prevent overflow) */
    uint64_t sec_end = (uint64_t)handle->header->section_offset +
        (uint64_t)handle->header->section_count * NCFG_SECTION_SIZE;
    uint64_t key_end = (uint64_t)handle->header->key_offset +
        (uint64_t)handle->header->key_count * NCFG_KEY_SIZE;
    uint64_t str_end = (uint64_t)handle->header->string_offset +
        (uint64_t)handle->header->string_size;
    uint64_t sec_blk = (uint64_t)handle->header->security_offset +
        NCFG_SECURITY_SIZE;

    if(sec_end > size || key_end > size || str_end > size || sec_blk > size)
    {
        return NCFG_ERROR_BUFFER_TOO_SMALL;
    }

    if(handle->header->section_offset < NCFG_HEADER_SIZE ||
       handle->header->key_offset < handle->header->section_offset ||
       handle->header->string_offset < handle->header->key_offset ||
       handle->header->security_offset < handle->header->string_offset)
    {
        return NCFG_ERROR_BUFFER_TOO_SMALL;
    }

    /* Set up pointers */
    handle->data = buffer;
    handle->size = size;

    handle->sections = (NCFG_SECTION *)(base + handle->header->section_offset);
    handle->keys = (NCFG_KEY *)(base + handle->header->key_offset);
    handle->strings = (char *)(base + handle->header->string_offset);
    handle->security = (NCFG_SECURITY *)(base + handle->header->security_offset);

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_loader_close(
    NCFG_LOADER_HANDLE *handle
)
{
    if(handle == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    handle->data = NULL;
    handle->size = 0;
    handle->header = NULL;
    handle->sections = NULL;
    handle->keys = NULL;
    handle->strings = NULL;
    handle->security = NULL;

    return NCFG_SUCCESS;
}


NCFG_ERROR_CODE
ncfg_loader_get_section(
    NCFG_LOADER_HANDLE *handle,
    uint32_t index,
    const NCFG_SECTION **section
)
{
    if(handle == NULL || section == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    if(index >= handle->header->section_count)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    *section = &handle->sections[index];

    return NCFG_SUCCESS;
}


static uint32_t safe_strlen(const char *s)
{
    uint32_t len = 0;
    if(s == NULL) return 0;
    while(s[len] != '\0') len++;
    return len;
}

static int safe_strcmp(const char *a, const char *b)
{
    if(a == NULL && b == NULL) return 0;
    if(a == NULL) return -1;
    if(b == NULL) return 1;
    while(*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

NCFG_ERROR_CODE
ncfg_loader_find_section(
    NCFG_LOADER_HANDLE *handle,
    const char *name,
    uint32_t *index
)
{
    uint32_t i = 0;

    if(handle == NULL || name == NULL || index == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    for(i = 0; i < handle->header->section_count; i++)
    {
        const char *sec_name = ncfg_loader_get_string(
            handle,
            handle->sections[i].name_offset,
            handle->sections[i].name_length
        );

        if(sec_name != NULL &&
           safe_strlen(sec_name) == safe_strlen(name) &&
           safe_strcmp(sec_name, name) == 0)
        {
            *index = i;
            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


NCFG_ERROR_CODE
ncfg_loader_get_key(
    NCFG_LOADER_HANDLE *handle,
    const char *section_name,
    const char *key_name,
    const char **value
)
{
    uint32_t section_index = 0;
    uint32_t i = 0;
    uint32_t key_idx = 0;

    if(handle == NULL || section_name == NULL ||
       key_name == NULL || value == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    /* Find section */
    if(ncfg_loader_find_section(handle, section_name, &section_index) != NCFG_SUCCESS)
    {
        return NCFG_ERROR_NOT_FOUND;
    }

    /* Search keys in this section */
    key_idx = handle->sections[section_index].key_start_index;
    uint16_t key_count_in_section = handle->sections[section_index].key_count;

    for(i = 0; i < key_count_in_section; i++)
    {
        uint32_t ko = handle->keys[key_idx + i].key_offset;
        uint16_t kl = handle->keys[key_idx + i].key_length;

        const char *kname = ncfg_loader_get_string(handle, ko, kl);

        if(kname != NULL &&
           safe_strlen(kname) == safe_strlen(key_name) &&
           safe_strcmp(kname, key_name) == 0)
        {
            uint32_t vo = handle->keys[key_idx + i].value_offset;
            uint16_t vl = handle->keys[key_idx + i].value_length;

            *value = ncfg_loader_get_string(handle, vo, vl);

            return NCFG_SUCCESS;
        }
    }

    return NCFG_ERROR_NOT_FOUND;
}


const char *
ncfg_loader_get_string(
    NCFG_LOADER_HANDLE *handle,
    uint32_t offset,
    uint16_t length
)
{
    if(handle == NULL || handle->strings == NULL)
    {
        return NULL;
    }

    if((uint64_t)offset + length > handle->header->string_size)
    {
        return NULL;
    }

    const char *result = &handle->strings[offset];

    /* Ensure result is within the loaded buffer */
    uintptr_t addr = (uintptr_t)result;
    uintptr_t buf_start = (uintptr_t)handle->data;
    uintptr_t buf_end = buf_start + handle->size;

    if(addr < buf_start || addr >= buf_end)
    {
        return NULL;
    }

    return result;
}


NCFG_ERROR_CODE
ncfg_loader_verify_checksum(
    NCFG_LOADER_HANDLE *handle
)
{
    uint32_t computed = 0;

    if(handle == NULL || handle->security == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    computed = ncfg_loader_compute_crc32(
        (const uint8_t *)handle->data,
        handle->header->security_offset
    );

    if(computed != handle->security->checksum)
    {
        return NCFG_ERROR_INVALID_CHECKSUM;
    }

    return NCFG_SUCCESS;
}
