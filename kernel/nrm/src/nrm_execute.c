/*
 * nrm_execute.c - Execute a loaded NRM module
 *
 * For NRM (library modules), this calls the init function.
 * For NKRN/NBM (executables), this calls the entry point with a context.
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_execute(NRM_HANDLE *handle, void *context)
{
    if (!handle)
        return NRM_ERROR_INVALID_PARAMETER;

    if (!(handle->flags & NRM_STATE_RESOLVED))
        return NRM_ERROR_NOT_LOADED;

    (void)context;

    /* For library modules, execute means call init */
    return nrm_init(handle);
}
