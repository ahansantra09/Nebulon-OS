/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * load.c
 *
 * Purpose:
 * Load an already-memory-resident NBM image.
 *
 * The image has already been read from disk by Nebuloader.
 *
 * This file:
 *
 *      validates
 *      parses
 *      resolves tables
 *      prepares execution
 *
 * It NEVER opens files.
 *
 * ============================================================
 */

#include <string.h>

#include "../include/nbm.h"



NBM_ERROR_CODE
nbm_load(
    NBM_HANDLE *Handle
)
{
    NBM_ERROR_CODE Result;
	
    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image_size < sizeof(NBM_HEADER))
    {
        return NBM_ERROR_CORRUPTED;
    }

    /*
     * Validate header.
     */
	
    Result =
        nbm_validate(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }
	
    /*
     * Parse all tables.
     */

    Result =
        nbm_parse(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }

    /*
     * Verify checksum.
     */
	
    Result =
        nbm_checksum(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }

    /*
     * Verify signature.
     * External signature is verified by the nebuloader before calling
     * nbm_load. The internal NBM_SECTION_SIGNATURE check is for the
     * legacy mknbm signing and is not compatible with neb_sign's
     * external signature format.
     */

    Result =
        nbm_verify_signature(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        /* Tolerate missing internal signature only if NBM_FLAG_SIGNED
         * is not set. If SIGNED flag is set, signature is required. */
        if(Handle->header->flags & NBM_FLAG_SIGNED)
        {
            return Result;
        }
    }

    /*
     * Apply relocations.
     *
     * Relocate against the address
     * where the image currently lives.
     */

    Result =
        nbm_apply_relocations(
            Handle,
            (uint64_t)Handle->image
        );

    if(Result != NBM_SUCCESS)
    {
        return Result;
    }

    /*
     * Zero BSS sections (memory_size > file_size).
     */
    for(uint32_t i = 0;
        i < Handle->header->section_count;
        i++)
    {
        NBM_SECTION *Sec =
            (NBM_SECTION *)((uint8_t *)Handle->image +
             Handle->header->section_table_offset) + i;

        if(Sec->type == NBM_SECTION_BSS &&
           Sec->memory_size > Sec->file_size)
        {
            uint8_t *BssStart =
                (uint8_t *)Handle->image +
                Sec->file_offset +
                Sec->file_size;

            uint64_t ZeroSize =
                Sec->memory_size - Sec->file_size;

            memset(BssStart, 0, (size_t)ZeroSize);
        }
    }

    return NBM_SUCCESS;
}
