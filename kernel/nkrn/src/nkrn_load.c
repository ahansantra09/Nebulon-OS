/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * File:
 * nkrn_load.c
 *
 * Purpose:
 * Load an already-memory-resident NKRN image.
 *
 * The image has already been read from disk.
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

#include "nkrn.h"



NKRN_ERROR_CODE
nkrn_load(
    NKRN_HANDLE *Handle
)
{
    NKRN_ERROR_CODE Result;
	
    if(Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->image_size < sizeof(NKRN_HEADER))
    {
        return NKRN_ERROR_CORRUPTED;
    }

    /*
     * Validate header.
     */
	
    Result =
        nkrn_validate(
            Handle
        );

    if(Result != NKRN_SUCCESS)
    {
        return Result;
    }
	
    /*
     * Parse all tables.
     */

    Result =
        nkrn_parse(
            Handle
        );

    if(Result != NKRN_SUCCESS)
    {
        return Result;
    }

    /*
     * Verify checksum.
     */
	
    Result =
        nkrn_checksum(
            Handle
        );

    if(Result != NKRN_SUCCESS)
    {
        return Result;
    }

    /*
     * Verify signature.
     */

    Result =
        nkrn_verify_signature(
            Handle
        );

    if(Result != NKRN_SUCCESS)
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
        nkrn_apply_relocations(
            Handle,
            (uint64_t)Handle->image
        );

    if(Result != NKRN_SUCCESS)
    {
        return Result;
    }

    return NKRN_SUCCESS;
}
