/*
 * ncfg_writer.c - NCFG Binary Serialization
 *
 * Serializes in-memory NCFG_TABLE to binary .ncfg file format.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <stdlib.h>
#include <string.h>

#include "../include/ncfg.h"


/* ================================================================
 * CRC32
 * ================================================================ */

static uint32_t ncfg_crc_table[256];
static uint8_t ncfg_crc_table_computed = 0;

static void
ncfg_make_crc_table(void)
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

        ncfg_crc_table[i] = c;
    }

    ncfg_crc_table_computed = 1;
}


static uint32_t
ncfg_compute_crc32(
    const uint8_t *data,
    size_t length
)
{
    uint32_t crc = 0xFFFFFFFF;
    size_t i = 0;

    if(!ncfg_crc_table_computed)
    {
        ncfg_make_crc_table();
    }

    for(i = 0; i < length; i++)
    {
        crc = ncfg_crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFF;
}


/* ================================================================
 * SIZE CALCULATION
 * ================================================================ */

uint32_t
ncfg_calculate_size(
    NCFG_HANDLE *handle
)
{
    uint32_t total = 0;
    uint32_t i = 0;
    uint32_t j = 0;
    uint32_t string_size = 0;

    if(handle == NULL || handle->table == NULL)
    {
        return 0;
    }

    /* Header */
    total += NCFG_HEADER_SIZE;

    /* Sections */
    total += handle->table->section_count * NCFG_SECTION_SIZE;

    /* Keys */
    total += handle->table->key_count * NCFG_KEY_SIZE;

    /* String blob: section names + key names + values */
    string_size = 0;
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        /* Section name + null terminator */
        string_size += section->name_length + 1;

        for(j = 0; j < section->entry_count; j++)
        {
            /* Key name + null terminator */
            string_size += section->entries[j].key_length + 1;

            /* Value + null terminator */
            string_size += section->entries[j].value_length + 1;
        }
    }

    /* Align string size to 4 bytes */
    string_size = (string_size + 3) & ~3;

    total += string_size;

    /* Security block */
    total += NCFG_SECURITY_SIZE;

    /* Update header fields */
    handle->table->header.file_size = total;
    handle->table->header.section_offset = NCFG_HEADER_SIZE;
    handle->table->header.key_offset = NCFG_HEADER_SIZE +
        handle->table->section_count * NCFG_SECTION_SIZE;
    handle->table->header.string_offset = handle->table->header.key_offset +
        handle->table->key_count * NCFG_KEY_SIZE;
    handle->table->header.string_size = string_size;
    handle->table->header.security_offset = handle->table->header.string_offset +
        string_size;

    return total;
}


/* ================================================================
 * SERIALIZATION
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_write(
    NCFG_HANDLE *handle,
    void *buffer,
    size_t buffer_size,
    size_t *bytes_written
)
{
    uint8_t *ptr = NULL;
    uint32_t i = 0;
    uint32_t j = 0;
    uint32_t key_index = 0;
    uint32_t string_offset = 0;
    uint32_t total_size = 0;

    if(handle == NULL || handle->table == NULL ||
       buffer == NULL || buffer_size == 0 || bytes_written == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    /* Calculate total size and update offsets */
    total_size = ncfg_calculate_size(handle);

    if(buffer_size < total_size)
    {
        return NCFG_ERROR_BUFFER_TOO_SMALL;
    }

    ptr = (uint8_t *)buffer;
    key_index = 0;
    string_offset = 0;

    /* ---- Write Header ---- */
    handle->table->header.magic = NCFG_MAGIC;
    handle->table->header.version_major = NCFG_VERSION_MAJOR;
    handle->table->header.version_minor = NCFG_VERSION_MINOR;

    memcpy(ptr, &handle->table->header, NCFG_HEADER_SIZE);
    ptr += NCFG_HEADER_SIZE;

    /* ---- Write Sections ---- */
    string_offset = 0;
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];
        NCFG_SECTION sec;

        memset(&sec, 0, sizeof(NCFG_SECTION));

        sec.name_offset = string_offset;
        sec.name_length = section->name_length;
        sec.key_count = (uint16_t)section->entry_count;
        sec.key_start_index = key_index;

        memcpy(ptr, &sec, NCFG_SECTION_SIZE);
        ptr += NCFG_SECTION_SIZE;

        /* Advance string offset for this section name */
        string_offset += section->name_length + 1;

        key_index += section->entry_count;
    }

    /* ---- Write Keys ---- */
    key_index = 0;
    string_offset = 0;

    /* Precompute offset past all section names */
    for(i = 0; i < handle->table->section_count; i++)
    {
        string_offset += handle->table->sections[i].name_length + 1;
    }

    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        for(j = 0; j < section->entry_count; j++)
        {
            NCFG_ENTRY *entry = &section->entries[j];
            NCFG_KEY key;

            memset(&key, 0, sizeof(NCFG_KEY));

            key.key_offset = string_offset;
            key.key_length = entry->key_length;
            key.value_type = entry->value_type;
            key.value_offset = string_offset + entry->key_length + 1;
            key.value_length = entry->value_length;

            memcpy(ptr, &key, NCFG_KEY_SIZE);
            ptr += NCFG_KEY_SIZE;

            /* Advance string offset for key + value */
            string_offset += entry->key_length + 1 + entry->value_length + 1;

            key_index++;
        }
    }

    /* ---- Write String Blob ---- */
    string_offset = 0;

    /* Write section names */
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        memcpy(ptr + string_offset, section->name, section->name_length);
        string_offset += section->name_length;
        ptr[string_offset] = '\0';
        string_offset++;
    }

    /* Write key names and values */
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        for(j = 0; j < section->entry_count; j++)
        {
            NCFG_ENTRY *entry = &section->entries[j];

            /* Key name */
            memcpy(ptr + string_offset, entry->key, entry->key_length);
            string_offset += entry->key_length;
            ptr[string_offset] = '\0';
            string_offset++;

            /* Value */
            memcpy(ptr + string_offset, entry->value, entry->value_length);
            string_offset += entry->value_length;
            ptr[string_offset] = '\0';
            string_offset++;
        }
    }

    /* Advance pointer past string blob */
    ptr += handle->table->header.string_size;

    /* ---- Write Security Block ---- */
    {
        NCFG_SECURITY security;
        uint32_t checksum = 0;

        memset(&security, 0, sizeof(NCFG_SECURITY));

        /* Calculate CRC32 of everything before security block */
        checksum = ncfg_compute_crc32(
            (const uint8_t *)buffer,
            handle->table->header.security_offset
        );

        security.checksum = checksum;
        security.signature_algorithm = 0;

        memcpy(ptr, &security, NCFG_SECURITY_SIZE);
        ptr += NCFG_SECURITY_SIZE;
    }

    *bytes_written = (size_t)(ptr - (uint8_t *)buffer);

    return NCFG_SUCCESS;
}
