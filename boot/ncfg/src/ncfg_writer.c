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
#include "../include/ncfg_loader.h"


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
    uint8_t *base = NULL;
    uint32_t i = 0;
    uint32_t j = 0;
    uint32_t key_index = 0;
    uint32_t string_offset = 0;
    uint32_t total_size = 0;
    uint32_t mutable_start = 0;
    uint32_t mutable_count = 0;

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

    base = (uint8_t *)buffer;

    /*
     * ---- String layout + descriptors ----
     *
     * Blob order: section names, then the strings of immutable
     * keys, then - at the tail - the strings of keys flagged
     * NCFG_KEY_MUTABLE.  The tail is exactly the mutable region
     * [mutable_offset..security_offset): the loader rewrites
     * mutable values (Boot.fail) in place and recomputes the CRC
     * without breaking the signature over [0..mutable_offset).
     *
     * Every record lives at a fixed position in the file, so each
     * descriptor and string is emitted the moment its offset is
     * known; the header goes in last because mutable_offset is only
     * settled once the walk finishes.
     */

    /* ---- Section descriptors (section names precede the cut) ---- */
    string_offset = 0;
    key_index = 0;
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];
        NCFG_SECTION sec;

        memset(&sec, 0, sizeof(NCFG_SECTION));

        sec.name_offset = string_offset;
        sec.name_length = section->name_length;
        sec.key_count = (uint16_t)section->entry_count;
        sec.key_start_index = key_index;

        memcpy(base + handle->table->header.section_offset +
               i * NCFG_SECTION_SIZE, &sec, NCFG_SECTION_SIZE);

        /* Section name strings follow, in order */
        memcpy(base + handle->table->header.string_offset + string_offset,
               section->name, section->name_length);
        base[handle->table->header.string_offset + string_offset +
             section->name_length] = '\0';

        string_offset += section->name_length + 1;

        key_index += section->entry_count;
    }

    /* ---- Key descriptors, pass 1: immutable keys ----
     *
     * key_index is the GLOBAL table index (slots keep section
     * order), so it advances for every entry - immutable and
     * mutable alike - while the strings of mutable keys are left
     * for pass 2 to place at the tail.
     */
    key_index = 0;
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        for(j = 0; j < section->entry_count; j++)
        {
            NCFG_ENTRY *entry = &section->entries[j];
            NCFG_KEY key;

            if(!(entry->flags & NCFG_KEY_MUTABLE))
            {
                memset(&key, 0, sizeof(NCFG_KEY));

                key.key_offset = string_offset;
                key.key_length = entry->key_length;
                key.value_type = entry->value_type;
                key.value_offset = string_offset + entry->key_length + 1;
                key.value_length = entry->value_length;
                key.flags = entry->flags;

                memcpy(base + handle->table->header.key_offset +
                       key_index * NCFG_KEY_SIZE, &key, NCFG_KEY_SIZE);

                memcpy(base + handle->table->header.string_offset + string_offset,
                       entry->key, entry->key_length);
                memcpy(base + handle->table->header.string_offset +
                       string_offset + entry->key_length + 1,
                       entry->value, entry->value_length);
                base[handle->table->header.string_offset + string_offset +
                     entry->key_length] = '\0';
                base[handle->table->header.string_offset + string_offset +
                     entry->key_length + 1 + entry->value_length] = '\0';

                string_offset += entry->key_length + 1 + entry->value_length + 1;
            }

            key_index++;
        }
    }

    /* The cut: everything from here on is mutable, CRC32-only */
    mutable_start = string_offset;
    key_index = 0;

    /* ---- Key descriptors, pass 2: mutable keys (string tail) ---- */
    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];

        for(j = 0; j < section->entry_count; j++)
        {
            NCFG_ENTRY *entry = &section->entries[j];
            NCFG_KEY key;

            if(!(entry->flags & NCFG_KEY_MUTABLE))
            {
                key_index++;
                continue;
            }

            memset(&key, 0, sizeof(NCFG_KEY));

            key.key_offset = string_offset;
            key.key_length = entry->key_length;
            key.value_type = entry->value_type;
            key.value_offset = string_offset + entry->key_length + 1;
            key.value_length = entry->value_length;
            key.flags = entry->flags;

            memcpy(base + handle->table->header.key_offset +
                   key_index * NCFG_KEY_SIZE, &key, NCFG_KEY_SIZE);

            memcpy(base + handle->table->header.string_offset + string_offset,
                   entry->key, entry->key_length);
            memcpy(base + handle->table->header.string_offset +
                   string_offset + entry->key_length + 1,
                   entry->value, entry->value_length);
            base[handle->table->header.string_offset + string_offset +
                 entry->key_length] = '\0';
            base[handle->table->header.string_offset + string_offset +
                 entry->key_length + 1 + entry->value_length] = '\0';

            string_offset += entry->key_length + 1 + entry->value_length + 1;

            mutable_count++;
            key_index++;
        }
    }

    /* Zero the alignment padding at the end of the string blob */
    memset(base + handle->table->header.string_offset + string_offset, 0,
           handle->table->header.string_size - string_offset);

    /* ---- Write Header (last: mutable_offset is now known) ---- */
    handle->table->header.magic = NCFG_MAGIC;
    handle->table->header.version_major = NCFG_VERSION_MAJOR;
    handle->table->header.version_minor = NCFG_VERSION_MINOR;
    handle->table->header.mutable_offset = (mutable_count > 0)
        ? handle->table->header.string_offset + mutable_start
        : 0;

    /* A fresh write is never signed - ncfg-sign sets the flag when
     * it appends the trailer. */
    handle->table->header.flags &= ~NCFG_FLAG_SIGNED;

    memcpy(base, &handle->table->header, NCFG_HEADER_SIZE);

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

        memcpy(base + handle->table->header.security_offset,
               &security, NCFG_SECURITY_SIZE);
    }

    *bytes_written = total_size;

    return NCFG_SUCCESS;
}
