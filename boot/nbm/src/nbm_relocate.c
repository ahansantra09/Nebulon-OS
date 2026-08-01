/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * relocate.c
 *
 * Purpose:
 * Apply relocations to a loaded NBM image.
 *
 * ============================================================
 */

#include "../include/nbm.h"

NBM_ERROR_CODE
nbm_apply_relocations(
    NBM_HANDLE *Handle,
    uint64_t LoadAddress
)
{
    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    /*
     * No relocations.
     */

    if(Handle->header->relocation_count == 0)
    {
        return NBM_SUCCESS;
    }

    uint64_t Delta =
        LoadAddress -
        Handle->header->preferred_base;

    for(uint32_t i = 0;
        i < Handle->header->relocation_count;
        i++)
    {
        NBM_RELOCATION *Relocation =
            &Handle->relocations[i];

        uint8_t *Address =
            (uint8_t *)Handle->image +
            Relocation->offset;

        switch(Relocation->type)
        {
            case NBM_RELOC_ABSOLUTE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value += Delta;

                break;
            }

            case NBM_RELOC_RELATIVE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value += Delta;

                break;
            }

            case NBM_RELOC_RELATIVE32:
            {
                uint32_t *Value =
                    (uint32_t *)Address;

                *Value +=
                    (uint32_t)Delta;

                break;
            }

            case NBM_RELOC_POINTER:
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
                    NBM_ERROR_INVALID_RELOCATION;
            }
        }
    }

    return NBM_SUCCESS;
}
