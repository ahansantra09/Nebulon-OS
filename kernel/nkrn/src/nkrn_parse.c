#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_parse(
    NKRN_HANDLE *Handle
)
{
    uint8_t *Base;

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

    Base =
        (uint8_t *)Handle->image;



    /*
     * Section table
     */
    if(Handle->header->section_count != 0)
    {
        Handle->sections =
            (NKRN_SECTION *)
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
            (NKRN_RELOCATION *)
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
            (NKRN_IMPORT *)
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
            (NKRN_EXPORT *)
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
        (NKRN_ENTRY_POINT)
        (
            Base +
            Handle->header->entry_point
        );

    return NKRN_SUCCESS;
}
