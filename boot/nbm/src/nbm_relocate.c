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
#include <string.h>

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

        /* Validate relocation offset is within image bounds */
        uint64_t access_size =
            (Relocation->type == NBM_RELOC_RELATIVE32)
            ? sizeof(uint32_t) : sizeof(uint64_t);

        if(Relocation->offset + access_size > Handle->image_size)
        {
            return NBM_ERROR_INVALID_RELOCATION;
        }

        uint8_t *Address =
            (uint8_t *)Handle->image +
            Relocation->offset;

        switch(Relocation->type)
        {
            case NBM_RELOC_ABSOLUTE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value = Relocation->addend + Delta;

                break;
            }

            case NBM_RELOC_RELATIVE64:
            {
                uint64_t *Value =
                    (uint64_t *)Address;

                *Value = Relocation->addend + Delta;

                break;
            }

            case NBM_RELOC_RELATIVE32:
            {
                uint32_t Value;
                memcpy(&Value, Address, sizeof(uint32_t));
                Value += (uint32_t)(Relocation->addend + Delta);
                memcpy(Address, &Value, sizeof(uint32_t));
                break;
            }

            case NBM_RELOC_POINTER:
            {
                void **Pointer =
                    (void **)Address;

                *Pointer =
                    (void *)
                    (Relocation->addend + (uint64_t)(*Pointer) + Delta);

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
