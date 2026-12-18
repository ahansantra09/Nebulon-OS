/*
 * nrm_close.c - Tear down a handle
 */

#include "nrm.h"
#include <string.h>

void nrm_close(NRM_HANDLE *handle)
{
    if (!handle)
        return;

    handle->image            = NULL;
    handle->image_size       = 0;
    handle->header           = NULL;
    handle->sections         = NULL;
    handle->relocations      = NULL;
    handle->imports          = NULL;
    handle->exports          = NULL;
    handle->dependencies     = NULL;
    handle->section_count    = 0;
    handle->relocation_count = 0;
    handle->import_count     = 0;
    handle->export_count     = 0;
    handle->dependency_count = 0;
    handle->base_address     = 0;
    handle->flags            = 0;
}
