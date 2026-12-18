#include "nbm.h"

NBM_ERROR_CODE
nbm_parse(
    NBM_HANDLE *Handle
)
{
    uint8_t *Base;
    uint64_t ImageSize;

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

    Base =
        (uint8_t *)Handle->image;

    /*
     * Never trust the declared size over what we actually hold.
     */
    ImageSize = Handle->header->image_size;

    if((uint64_t)Handle->image_size < ImageSize)
    {
        ImageSize = (uint64_t)Handle->image_size;
    }

    if(ImageSize < (uint64_t)sizeof(NBM_HEADER))
    {
        return NBM_ERROR_CORRUPTED;
    }

    /* Validate magic before parsing */
    if(Handle->header->magic != NBM_MAGIC)
    {
        return NBM_ERROR_INVALID_MAGIC;
    }

    /*
     * Section table
     */
    if(Handle->header->section_count != 0)
    {
        if(!nbm_range_ok(Handle->header->section_table_offset,
                         Handle->header->section_count,
                         sizeof(NBM_SECTION),
                         ImageSize))
        {
            return NBM_ERROR_CORRUPTED;
        }

        Handle->sections =
            (NBM_SECTION *)(Base + Handle->header->section_table_offset);
    }
    else
    {
        Handle->sections = NULL;
    }

    /*
     * Relocation table
     */
    if(Handle->header->relocation_count != 0)
    {
        if(!nbm_range_ok(Handle->header->relocation_table_offset,
                         Handle->header->relocation_count,
                         sizeof(NBM_RELOCATION),
                         ImageSize))
        {
            return NBM_ERROR_CORRUPTED;
        }

        Handle->relocations =
            (NBM_RELOCATION *)(Base + Handle->header->relocation_table_offset);
    }
    else
    {
        Handle->relocations = NULL;
    }

    /*
     * Import table
     */
    if(Handle->header->import_count != 0)
    {
        if(!nbm_range_ok(Handle->header->import_table_offset,
                         Handle->header->import_count,
                         sizeof(NBM_IMPORT),
                         ImageSize))
        {
            return NBM_ERROR_CORRUPTED;
        }

        Handle->imports =
            (NBM_IMPORT *)(Base + Handle->header->import_table_offset);
    }
    else
    {
        Handle->imports = NULL;
    }

    /*
     * Export table
     */
    if(Handle->header->export_count != 0)
    {
        if(!nbm_range_ok(Handle->header->export_table_offset,
                         Handle->header->export_count,
                         sizeof(NBM_EXPORT),
                         ImageSize))
        {
            return NBM_ERROR_CORRUPTED;
        }

        Handle->exports =
            (NBM_EXPORT *)(Base + Handle->header->export_table_offset);
    }
    else
    {
        Handle->exports = NULL;
    }

    /*
     * Entry point
     */
    if(Handle->header->entry_point >= ImageSize)
    {
        return NBM_ERROR_INVALID_ENTRY_POINT;
    }

    /*
     * The entry point is a byte offset into the image, so turning it
     * into callable code is fundamentally an integer -> code-address
     * conversion. ISO C has no cast syntax for object-pointer ->
     * function-pointer; punning through a union is the
     * strictly-conforming form (C17 6.5.2.3p3 fn.95) and is what every
     * PE/ELF/UEFI loader does. The offset was bounds-checked against
     * ImageSize above.
     */
    {
        union
        {
            void          *Bytes;
            NBM_ENTRY_POINT Entry;
        } Caster;

        Caster.Bytes = (void *)(Base + Handle->header->entry_point);
        Handle->entry = Caster.Entry;
    }

    return NBM_SUCCESS;
}
