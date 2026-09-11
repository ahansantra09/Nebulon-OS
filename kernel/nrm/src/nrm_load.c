/*
 * nrm_load.c - Full load sequence
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_load(NRM_HANDLE *handle)
{
    if (!handle)
        return NRM_ERROR_INVALID_PARAMETER;

    /* Validate */
    NRM_ERROR_CODE err = nrm_validate(handle);
    if (err != NRM_SUCCESS)
        return err;

    /* Parse */
    err = nrm_parse(handle);
    if (err != NRM_SUCCESS)
        return err;

    /* Checksum */
    err = nrm_checksum(handle);
    if (err != NRM_SUCCESS)
        return err;

    /* Signature */
    err = nrm_verify_signature(handle);
    if (err != NRM_SUCCESS)
        return err;

    /* Relocate against the actual load address */
    err = nrm_apply_relocations(handle, handle->base_address);
    if (err != NRM_SUCCESS)
        return err;

    return NRM_SUCCESS;
}
