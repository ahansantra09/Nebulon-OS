#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_validate(
    NKRN_HANDLE *Handle
)
{
    uint8_t *Base;
    NKRN_HEADER *Header;
    NKRN_SECTION *Sections;

    if(Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NKRN_ERROR_INVALID_HEADER;
    }

    Base   = (uint8_t *)Handle->image;
    Header = Handle->header;
    Sections = NULL;

    /*
     * Magic
     */
    if(Header->magic != NKRN_MAGIC)
    {
        return NKRN_ERROR_INVALID_MAGIC;
    }

    if(Header->version_major != NKRN_VERSION_MAJOR)
    {
        return NKRN_ERROR_UNSUPPORTED_VERSION;
    }

    /*
     * Architecture
     */
    if(Header->architecture != NKRN_ARCH_X86_64)
    {
        return NKRN_ERROR_UNSUPPORTED_FORMAT;
    }

    /*
     * Image size
     */
    if(Header->image_size > Handle->image_size)
    {
        return NKRN_ERROR_CORRUPTED;
    }

    /*
     * Section table
     */
    if(Header->section_count > NKRN_MAX_SECTIONS)
    {
        return NKRN_ERROR_INVALID_SECTION;
    }

    if(Header->section_count != 0)
    {
        uint64_t End;

        End =
            Header->section_table_offset +
            ((uint64_t)Header->section_count *
             sizeof(NKRN_SECTION));

        if(End > Header->image_size)
        {
            return NKRN_ERROR_INVALID_SECTION;
        }

        Sections =
            (NKRN_SECTION *)
            (Base + Header->section_table_offset);
    }

    /*
     * Relocation table
     */
    if(Header->relocation_count > NKRN_MAX_RELOCATIONS)
    {
        return NKRN_ERROR_INVALID_RELOCATION;
    }

    if(Header->relocation_count != 0)
    {
        uint64_t End;

        End =
            Header->relocation_table_offset +
            ((uint64_t)Header->relocation_count *
             sizeof(NKRN_RELOCATION));

        if(End > Header->image_size)
        {
            return NKRN_ERROR_INVALID_RELOCATION;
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
             sizeof(NKRN_IMPORT));

        if(End > Header->image_size)
        {
            return NKRN_ERROR_CORRUPTED;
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
             sizeof(NKRN_EXPORT));

        if(End > Header->image_size)
        {
            return NKRN_ERROR_CORRUPTED;
        }
    }

    /*
     * Entry point
     */
    if(Header->entry_point >= Header->image_size)
    {
        return NKRN_ERROR_INVALID_ENTRY_POINT;
    }

    /*
     * Every section must fit inside image.
     */
    for(uint32_t i = 0; i < Header->section_count; i++)
    {
        NKRN_SECTION *Section;

        Section =
            &Sections[i];

        if(Section->file_offset +
           Section->file_size >
           Header->image_size)
        {
            return NKRN_ERROR_INVALID_SECTION;
        }

        if(Section->file_size >
           Section->memory_size)
        {
            return NKRN_ERROR_INVALID_SECTION;
        }
    }

    return NKRN_SUCCESS;
}
