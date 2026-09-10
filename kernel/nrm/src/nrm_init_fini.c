/*
 * nrm_init_fini.c - Module init/fini call support
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_init(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    if (!(handle->flags & NRM_STATE_RESOLVED))
        return NRM_ERROR_NOT_LOADED;

    if (handle->header->init_offset == 0)
        return NRM_SUCCESS;  /* No init function — that's fine */

    uint8_t *base = (uint8_t *)handle->image;
    int (*init_func)(void) = (int (*)(void))(base + handle->header->init_offset);

    int result = init_func();

    if (result != 0)
        return NRM_ERROR_LOAD_FAILED;

    handle->flags |= NRM_STATE_INITIALIZED;

    return NRM_SUCCESS;
}

NRM_ERROR_CODE nrm_fini(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    if (handle->header->fini_offset == 0)
        return NRM_SUCCESS;  /* No fini function */

    uint8_t *base = (uint8_t *)handle->image;
    void (*fini_func)(void) = (void (*)(void))(base + handle->header->fini_offset);

    fini_func();

    handle->flags &= ~NRM_STATE_INITIALIZED;

    return NRM_SUCCESS;
}
