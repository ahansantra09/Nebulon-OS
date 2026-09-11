#include "nbm.h"

NBM_ERROR_CODE
nbm_validate(
    NBM_HANDLE *Handle
)
{
    uint8_t *Base;
    NBM_HEADER *Header;
    NBM_SECTION *Sections;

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

    Base   = (uint8_t *)Handle->image;
    Header = Handle->header;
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
     */
    if(Header->image_size > Handle->image_size)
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
        uint64_t End;

        End =
            Header->section_table_offset +
            ((uint64_t)Header->section_count *
             sizeof(NBM_SECTION));

        if(End > Header->image_size)
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        Sections =
            (NBM_SECTION *)
            (Base + Header->section_table_offset);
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
        uint64_t End;

        End =
            Header->relocation_table_offset +
            ((uint64_t)Header->relocation_count *
             sizeof(NBM_RELOCATION));

        if(End > Header->image_size)
        {
            return NBM_ERROR_INVALID_RELOCATION;
        }
    }

    /*
     * Import table
     */
    if(Header->import_count != 0)
    {
        uint64_t End;

        End =
            Header->import_table_offset +
            ((uint64_t)Header->import_count *
             sizeof(NBM_IMPORT));

        if(End > Header->image_size)
        {
            return NBM_ERROR_CORRUPTED;
        }
    }

    /*
     * Export table
     */
    if(Header->export_count != 0)
    {
        uint64_t End;

        End =
            Header->export_table_offset +
            ((uint64_t)Header->export_count *
             sizeof(NBM_EXPORT));

        if(End > Header->image_size)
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
     * Every section must fit inside image.
     */
    for(uint32_t i = 0; i < Header->section_count; i++)
    {
        NBM_SECTION *Section;

        Section =
            &Sections[i];

        if(Section->file_offset +
           Section->file_size >
           Header->image_size)
        {
            return NBM_ERROR_INVALID_SECTION;
        }

        if(Section->file_size >
           Section->memory_size)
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

        /* Ensure section name is null-terminated */
        Section->name[sizeof(Section->name) - 1] = '\0';
    }

    return NBM_SUCCESS;
}
