/*
 * nrm_relocate.c - Apply position-dependent relocations
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_apply_relocations(NRM_HANDLE *handle, uint64_t load_address)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    if (!(handle->flags & NRM_STATE_PARSED))
        return NRM_ERROR_NOT_LOADED;

    uint64_t preferred = handle->header->preferred_base;
    int64_t delta = (int64_t)(load_address - preferred);

    handle->base_address = load_address;

    for (uint32_t i = 0; i < handle->relocation_count; i++) {
        NRM_RELOCATION *reloc = &handle->relocations[i];
        uint8_t *addr = (uint8_t *)handle->image + reloc->offset;

        switch (reloc->type) {
            case NRM_RELOC_ABSOLUTE64:
                *(uint64_t *)addr += (uint64_t)delta;
                break;

            case NRM_RELOC_RELATIVE64:
                *(uint64_t *)addr += (uint64_t)delta;
                break;

            case NRM_RELOC_RELATIVE32:
                *(uint32_t *)addr += (uint32_t)delta;
                break;

            case NRM_RELOC_POINTER:
                *(void **)addr = (void *)((uint64_t)(*(void **)addr) + delta);
                break;

            case NRM_RELOC_GOT_ENTRY:
            case NRM_RELOC_PLT_ENTRY:
            case NRM_RELOC_COPY:
                /* These require runtime support; for now they're no-ops */
                break;

            case NRM_RELOC_NONE:
            default:
                return NRM_ERROR_INVALID_RELOCATION;
        }
    }

    handle->flags |= NRM_STATE_RELOCATED;

    return NRM_SUCCESS;
}
