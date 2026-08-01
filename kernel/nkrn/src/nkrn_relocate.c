/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * File:
 * nkrn_relocate.c
 *
 * Purpose:
 * Apply relocations to a loaded NKRN image.
 *
 * ============================================================
 */

#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_apply_relocations(
    NKRN_HANDLE *Handle,
    uint64_t LoadAddress
)
{
    if(Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NKRN_ERROR_INVALID_HEADER;
    }

    /*
     * No relocations.
     */

    if(Handle->header->relocation_count == 0)
    {
        return NKRN_SUCCESS;
    }

    uint64_t Delta =
        LoadAddress -
        Handle->header->preferred_base;

    for(uint32_t i = 0;
        i < Handle->header->relocation_count;
        i++)
    {
        NKRN_RELOCATION *Relocation =
            &Handle->relocations[i];

        uint8_t *Address =
            (uint8_t *)Handle->image +
            Relocation->offset;

        switch(Relocation->type)
        {
            case NKRN_RELOC_ABSOLUTE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value += Delta;

                break;
            }

            case NKRN_RELOC_RELATIVE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value += Delta;

                break;
            }

            case NKRN_RELOC_RELATIVE32:
            {
                uint32_t *Value =
                    (uint32_t *)Address;

                *Value +=
                    (uint32_t)Delta;

                break;
            }

            case NKRN_RELOC_POINTER:
            {
                void **Pointer =
                    (void **)Address;

                *Pointer =
                    (void *)
                    ((uint64_t)(*Pointer) + Delta);

                break;
            }

            default:
            {
                return
                    NKRN_ERROR_INVALID_RELOCATION;
            }
        }
    }

    return NKRN_SUCCESS;
}
