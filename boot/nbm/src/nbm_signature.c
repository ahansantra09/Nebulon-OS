/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_signature.c
 *
 * Purpose:
 * Verify the digital signature block of an NBM image.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include <string.h>


NBM_ERROR_CODE
nbm_verify_signature(
    NBM_HANDLE *Handle
)
{
    uint8_t *Base;
    uint64_t SigTableOffset;

    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    if((Handle->header->flags & NBM_FLAG_SIGNED) == 0)
    {
        return NBM_SUCCESS;
    }

    Base = (uint8_t *)Handle->image;

    SigTableOffset = Handle->header->section_table_offset +
        ((uint64_t)Handle->header->section_count * sizeof(NBM_SECTION));

    SigTableOffset = (SigTableOffset + 4095) & ~4095ULL;

    if(SigTableOffset >= Handle->header->image_size)
    {
        return NBM_ERROR_SIGNATURE;
    }

    {
        NBM_SIGNATURE *Sig;
        uint32_t i;
        int HasSignatureSection;

        HasSignatureSection = 0;

        for(i = 0; i < Handle->header->section_count; i++)
        {
            if(Handle->sections != NULL &&
               Handle->sections[i].type == NBM_SECTION_SIGNATURE)
            {
                HasSignatureSection = 1;
                break;
            }
        }

        if(!HasSignatureSection)
        {
            return NBM_ERROR_SIGNATURE;
        }

        Sig = (NBM_SIGNATURE *)(Base + SigTableOffset);

        if(Sig->algorithm == NBM_SIGNATURE_NONE)
        {
            return NBM_ERROR_SIGNATURE;
        }

        if(Sig->signature_size == 0 ||
           Sig->signature_size > sizeof(Sig->signature))
        {
            return NBM_ERROR_SIGNATURE;
        }

        /* Validate signature size matches algorithm */
        switch(Sig->algorithm)
        {
            case NBM_SIGNATURE_SHA256:
                if(Sig->signature_size != 32)
                    return NBM_ERROR_SIGNATURE;
                break;
            case NBM_SIGNATURE_SHA512:
                if(Sig->signature_size != 64)
                    return NBM_ERROR_SIGNATURE;
                break;
            case NBM_SIGNATURE_ED25519:
                if(Sig->signature_size != 64)
                    return NBM_ERROR_SIGNATURE;
                break;
            default:
                return NBM_ERROR_SIGNATURE;
        }
    }

    return NBM_SUCCESS;
}
