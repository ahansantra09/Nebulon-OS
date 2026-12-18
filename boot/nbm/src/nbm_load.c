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
     *
     * The external NEB_SIG_BLOCK is verified by the nebuloader
     * before nbm_load() is ever called. This checks the internal
     * NBM_SIGNATURE block (Ed25519) — fail-closed if the image
     * claims NBM_FLAG_SIGNED but no trusted key was installed.
     */

    Result =
        nbm_verify_signature(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        return Result;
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
     *
     * nbm_validate() already proved that file_offset +
     * memory_size stays inside the image, so the memset below
     * cannot run off the end of the buffer.
     */
    if(Handle->sections != NULL)
    {
        for(uint32_t i = 0;
            i < Handle->header->section_count;
            i++)
        {
            NBM_SECTION *Sec = &Handle->sections[i];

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
    }

    return NBM_SUCCESS;
}
