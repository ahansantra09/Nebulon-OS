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

    return NBM_SUCCESS;
}
