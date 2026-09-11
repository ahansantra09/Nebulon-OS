/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * File:
 * nkrn_execute.c
 *
 * Purpose:
 * Execute a loaded NKRN module.
 *
 * ============================================================
 */

#include "nkrn.h"

NKRN_ERROR_CODE
nkrn_execute(
    NKRN_HANDLE *Handle,
    NKRN_BOOT_CONTEXT *Context
)
{
    if(Handle == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Context == NULL)
    {
        return NKRN_ERROR_INVALID_PARAMETER;
    }

    if(Handle->entry == NULL)
    {
        return NKRN_ERROR_INVALID_ENTRY_POINT;
    }

    Handle->entry(
        Context
    );

    return NKRN_SUCCESS;
}
