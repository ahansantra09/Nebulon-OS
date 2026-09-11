/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * execute.c
 *
 * Purpose:
 * Execute a loaded NBM module.
 *
 * ============================================================
 */

#include "../include/nbm.h"

NBM_ERROR_CODE
nbm_execute(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
)
{
    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Context == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->entry == NULL)
    {
        return NBM_ERROR_INVALID_ENTRY_POINT;
    }

    EFI_STATUS Status;

    Status =
        Handle->entry(
            Context
        );

    if(EFI_ERROR(Status))
    {
        return NBM_ERROR_LOAD_FAILED;
    }

    return NBM_SUCCESS;
}
