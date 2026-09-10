/*
 * nrm_imports.c - Import resolution
 */

#include "nrm.h"
#include <string.h>

NRM_ERROR_CODE nrm_resolve_all_imports(
    NRM_HANDLE *handle,
    NRM_IMPORT_RESOLVER resolver,
    void *context)
{
    if (!handle || !resolver)
        return NRM_ERROR_INVALID_PARAMETER;

    if (!(handle->flags & NRM_STATE_PARSED))
        return NRM_ERROR_NOT_LOADED;

    for (uint32_t i = 0; i < handle->import_count; i++) {
        NRM_IMPORT *imp = &handle->imports[i];

        uint64_t address = resolver(imp->library, imp->symbol, context);

        if (address == 0)
            return NRM_ERROR_IMPORT_NOT_FOUND;

        /* Patch the image at the specified offset */
        uint8_t *patch_addr = (uint8_t *)handle->image + imp->patch_offset;

        if (imp->patch_size == 8) {
            *(uint64_t *)patch_addr = address;
        } else if (imp->patch_size == 4) {
            *(uint32_t *)patch_addr = (uint32_t)(address & 0xFFFFFFFF);
        } else {
            return NRM_ERROR_INVALID_IMPORT;
        }
    }

    handle->flags |= NRM_STATE_RESOLVED;

    return NRM_SUCCESS;
}

uint64_t nrm_find_export(NRM_HANDLE *handle, const char *symbol_name)
{
    if (!handle || !symbol_name)
        return 0;

    for (uint32_t i = 0; i < handle->export_count; i++) {
        NRM_EXPORT *exp = &handle->exports[i];
        if (strcmp(exp->symbol, symbol_name) == 0) {
            return exp->address;
        }
    }

    return 0;
}

uint64_t nrm_resolve_export(NRM_HANDLE *handle, const char *symbol_name)
{
    if (!handle)
        return 0;

    uint64_t offset = nrm_find_export(handle, symbol_name);
    if (offset == 0)
        return 0;

    return handle->base_address + offset;
}
