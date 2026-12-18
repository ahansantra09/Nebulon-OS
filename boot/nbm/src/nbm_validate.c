#include "nbm.h"
#include <stddef.h>

NBM_ERROR_CODE
nbm_validate(
    NBM_HANDLE *Handle
)
{
    uint8_t *Base;
    NBM_HEADER *Header;
    NBM_SECTION *Sections;
    uint32_t i;

    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    Base     = (uint8_t *)Handle->image;
    Header   = Handle->header;
    Sections = NULL;

    /*
     * Magic
     */
    if(Header->magic != NBM_MAGIC)
    {
        return NBM_ERROR_INVALID_MAGIC;
    }

    if(Header->version_major != NBM_VERSION_MAJOR)
    {
        return NBM_ERROR_UNSUPPORTED_VERSION;
    }

    if(Header->version_minor > NBM_VERSION_MINOR)
    {
        return NBM_ERROR_UNSUPPORTED_VERSION;
    }

    /*
     * Architecture
     */
    if(Header->architecture != NBM_ARCH_X86_64)
    {
        return NBM_ERROR_UNSUPPORTED_FORMAT;
    }

    /*
     * Image size
     *
     * Header->image_size must never exceed the buffer actually
     * handed to us. nbm_image_region_size() applies the same rule,
     * so the checksum and signature cover the same region here.
     */
    if(Header->image_size < (uint64_t)sizeof(NBM_HEADER) ||
       Header->image_size > (uint64_t)Handle->image_size)
    {
        return NBM_ERROR_CORRUPTED;
    }

    /*
     * Section table
     */
    if(Header->section_count > NBM_MAX_SECTIONS)
    {
        return NBM_ERROR_INVALID_SECTION;
    }

    if(Header->section_count != 0)
    {
        if(!nbm_range_ok(Header->section_table_offset,
                         Header->section_count,
                         sizeof(NBM_SECTION),
                         Header->image_size))
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        Sections = (NBM_SECTION *)(Base + Header->section_table_offset);
    }

    /*
     * Relocation table
     */
    if(Header->relocation_count > NBM_MAX_RELOCATIONS)
    {
        return NBM_ERROR_INVALID_RELOCATION;
    }

    if(Header->relocation_count != 0)
    {
        if(!nbm_range_ok(Header->relocation_table_offset,
                         Header->relocation_count,
                         sizeof(NBM_RELOCATION),
                         Header->image_size))
        {
            return NBM_ERROR_INVALID_RELOCATION;
        }
    }

    /*
     * Import table
     */
    if(Header->import_count != 0)
    {
        if(!nbm_range_ok(Header->import_table_offset,
                         Header->import_count,
                         sizeof(NBM_IMPORT),
                         Header->image_size))
        {
            return NBM_ERROR_CORRUPTED;
        }
    }

    /*
     * Export table
     */
    if(Header->export_count != 0)
    {
        if(!nbm_range_ok(Header->export_table_offset,
                         Header->export_count,
                         sizeof(NBM_EXPORT),
                         Header->image_size))
        {
            return NBM_ERROR_CORRUPTED;
        }
    }

    /*
     * Entry point
     */
    if(Header->entry_point >= Header->image_size)
    {
        return NBM_ERROR_INVALID_ENTRY_POINT;
    }

    /*
     * Every section must fit inside the image.
     */
    for(i = 0; i < Header->section_count; i++)
    {
        NBM_SECTION *Section = &Sections[i];
        uint64_t Limit = Header->image_size;
        uint32_t n;

        /*
         * file_size bytes of payload must be present. (file_size
         * may legitimately be 0 for a pure-BSS section.)
         */
        if(!nbm_fits(Section->file_offset, Section->file_size, Limit))
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        /*
         * memory_size >= file_size, and the in-memory footprint
         * must also stay inside the image. This is what makes the
         * BSS zeroing in nbm_load() safe to perform in place.
         */
        if(Section->file_size > Section->memory_size)
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        if(!nbm_fits(Section->file_offset, Section->memory_size, Limit))
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        /* Validate section type */
        if(Section->type > NBM_SECTION_SIGNATURE)
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        /* Validate section alignment is power of 2 and non-zero */
        if(Section->alignment == 0 ||
           (Section->alignment & (Section->alignment - 1)) != 0)
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        /*
         * Names must be NUL-terminated so consumers can use them
         * as C strings. Rejecting is safer than silently mutating
         * the caller's image here.
         */
        for(n = 0; n < sizeof(Section->name); n++)
        {
            if(Section->name[n] == '\0')
            {
                break;
            }
        }

        if(n == sizeof(Section->name))
        {
            return NBM_ERROR_INVALID_SECTION;
        }
    }

    return NBM_SUCCESS;
}
