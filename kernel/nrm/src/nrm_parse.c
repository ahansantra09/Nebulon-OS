/*
 * nrm_parse.c - Parse all table pointers from header offsets
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_parse(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    NRM_HEADER *hdr = handle->header;
    uint8_t *base = (uint8_t *)handle->image;

    /* Section table */
    if (hdr->section_count > 0) {
        handle->sections      = (NRM_SECTION *)(base + hdr->section_table_offset);
        handle->section_count = hdr->section_count;
    }

    /* Relocation table */
    if (hdr->relocation_count > 0) {
        handle->relocations      = (NRM_RELOCATION *)(base + hdr->relocation_table_offset);
        handle->relocation_count = hdr->relocation_count;
    }

    /* Import table */
    if (hdr->import_count > 0) {
        handle->imports      = (NRM_IMPORT *)(base + hdr->import_table_offset);
        handle->import_count = hdr->import_count;
    }

    /* Export table */
    if (hdr->export_count > 0) {
        handle->exports      = (NRM_EXPORT *)(base + hdr->export_table_offset);
        handle->export_count = hdr->export_count;
    }

    /* Dependency table */
    if (hdr->dependency_count > 0) {
        handle->dependencies     = (NRM_DEPENDENCY *)(base + hdr->dependency_table_offset);
        handle->dependency_count = hdr->dependency_count;
    }

    handle->flags |= NRM_STATE_PARSED;

    return NRM_SUCCESS;
}
