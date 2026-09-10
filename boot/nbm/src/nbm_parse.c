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

    ImageSize = Handle->header->image_size;

    if(Handle->image_size < ImageSize)
    {
        ImageSize = Handle->image_size;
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
        uint64_t End = Handle->header->section_table_offset +
            (uint64_t)Handle->header->section_count * sizeof(NBM_SECTION);

        if(End > ImageSize)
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
        uint64_t End = Handle->header->relocation_table_offset +
            (uint64_t)Handle->header->relocation_count * sizeof(NBM_RELOCATION);

        if(End > ImageSize)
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
        uint64_t End = Handle->header->import_table_offset +
            (uint64_t)Handle->header->import_count * sizeof(NBM_IMPORT);

        if(End > ImageSize)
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
        uint64_t End = Handle->header->export_table_offset +
            (uint64_t)Handle->header->export_count * sizeof(NBM_EXPORT);

        if(End > ImageSize)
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

    Handle->entry =
        (NBM_ENTRY_POINT)(Base + Handle->header->entry_point);

    return NBM_SUCCESS;
}
