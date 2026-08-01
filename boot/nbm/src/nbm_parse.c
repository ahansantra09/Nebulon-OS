#include "nbm.h"

NBM_ERROR_CODE
nbm_parse(
    NBM_HANDLE *Handle
)
{
    uint8_t *Base;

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
     * Section table
     */
    if(Handle->header->section_count != 0)
    {
        Handle->sections =
            (NBM_SECTION *)
            (
                Base +
                Handle->header->section_table_offset
            );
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
        Handle->relocations =
            (NBM_RELOCATION *)
            (
                Base +
                Handle->header->relocation_table_offset
            );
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
        Handle->imports =
            (NBM_IMPORT *)
            (
                Base +
                Handle->header->import_table_offset
            );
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
        Handle->exports =
            (NBM_EXPORT *)
            (
                Base +
                Handle->header->export_table_offset
            );
    }
    else
    {
        Handle->exports = NULL;
    }



    /*
     * Entry point
     */
    Handle->entry =
        (NBM_ENTRY_POINT)
        (
            Base +
            Handle->header->entry_point
        );

    Print(L"[NBM:DEBUG] Base = %lx, entry_point = %lx, Handle->entry = %lx\r\n",
          Base, Handle->header->entry_point, Handle->entry);

    return NBM_SUCCESS;
}
