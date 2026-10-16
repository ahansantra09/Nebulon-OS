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

    /*
     * nbm_parse() rejects this, but never dereference a table we
     * have not positively confirmed.
     */
    if(Handle->relocations == NULL || Handle->image == NULL)
    {
        return NBM_ERROR_INVALID_RELOCATION;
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

        uint64_t access_size;

        /* Reject unknown types before sizing the access. */
        switch(Relocation->type)
        {
            case NBM_RELOC_ABSOLUTE64:
            case NBM_RELOC_RELATIVE64:
            case NBM_RELOC_POINTER:
                access_size = sizeof(uint64_t);
                break;

            case NBM_RELOC_RELATIVE32:
                access_size = sizeof(uint32_t);
                break;

            default:
                return NBM_ERROR_INVALID_RELOCATION;
        }

        /* Validate relocation offset is within image bounds */
        if(!nbm_fits(Relocation->offset, access_size,
                     (uint64_t)Handle->image_size))
        {
            return NBM_ERROR_INVALID_RELOCATION;
        }

        uint8_t *Address =
            (uint8_t *)Handle->image +
            Relocation->offset;

        /*
         * Write through memcpy, never by dereferencing a cast
         * pointer. Relocation->offset is an arbitrary in-image byte
         * offset and is not guaranteed to be aligned, so a direct
         * uint64_t store would be undefined behaviour (and would
         * fault on strict-alignment targets). memcpy reads/writes
         * the object representation and is always well-defined.
         */
        switch(Relocation->type)
        {
            case NBM_RELOC_ABSOLUTE64:
            case NBM_RELOC_RELATIVE64:
            {
                uint64_t Value = Relocation->addend + Delta;
                memcpy(Address, &Value, sizeof(uint64_t));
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
                void *Existing;
                memcpy(&Existing, Address, sizeof(void *));
                Existing = (void *)((Relocation->addend +
                                     (uint64_t)(uintptr_t)Existing + Delta));
                memcpy(Address, &Existing, sizeof(void *));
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
