/*
 * nrm_validate.c - Validate magic, version, architecture, and bounds
 */

#include "nrm.h"

NRM_ERROR_CODE nrm_validate(NRM_HANDLE *handle)
{
    if (!handle || !handle->header)
        return NRM_ERROR_INVALID_PARAMETER;

    NRM_HEADER *hdr = handle->header;
    size_t total = handle->image_size;

    /* Magic */
    if (hdr->magic != NRM_MAGIC)
        return NRM_ERROR_INVALID_MAGIC;

    /* Version */
    if (hdr->version_major != NRM_VERSION_MAJOR)
        return NRM_ERROR_UNSUPPORTED_VERSION;

    /* Architecture */
    if (hdr->architecture != NRM_ARCH_X86_64)
        return NRM_ERROR_UNSUPPORTED_FORMAT;

    /* Image size fits in buffer */
    if (hdr->image_size > total)
        return NRM_ERROR_CORRUPTED;

    /* Section count */
    if (hdr->section_count > NRM_MAX_SECTIONS)
        return NRM_ERROR_INVALID_HEADER;

    /* Section table bounds */
    if (hdr->section_count > 0) {
        uint64_t end = hdr->section_table_offset +
                       (uint64_t)hdr->section_count * sizeof(NRM_SECTION);
        if (end > total)
            return NRM_ERROR_CORRUPTED;
    }

    /* Relocation count */
    if (hdr->relocation_count > NRM_MAX_RELOCATIONS)
        return NRM_ERROR_INVALID_HEADER;

    /* Relocation table bounds */
    if (hdr->relocation_count > 0) {
        uint64_t end = hdr->relocation_table_offset +
                       (uint64_t)hdr->relocation_count * sizeof(NRM_RELOCATION);
        if (end > total)
            return NRM_ERROR_CORRUPTED;
    }

    /* Import table bounds */
    if (hdr->import_count > 0) {
        uint64_t end = hdr->import_table_offset +
                       (uint64_t)hdr->import_count * sizeof(NRM_IMPORT);
        if (end > total)
            return NRM_ERROR_CORRUPTED;
    }

    /* Export table bounds */
    if (hdr->export_count > 0) {
        uint64_t end = hdr->export_table_offset +
                       (uint64_t)hdr->export_count * sizeof(NRM_EXPORT);
        if (end > total)
            return NRM_ERROR_CORRUPTED;
    }

    /* Dependency table bounds */
    if (hdr->dependency_count > 0) {
        uint64_t end = hdr->dependency_table_offset +
                       (uint64_t)hdr->dependency_count * sizeof(NRM_DEPENDENCY);
        if (end > total)
            return NRM_ERROR_CORRUPTED;
    }

    /* Section data bounds */
    for (uint32_t i = 0; i < hdr->section_count; i++) {
        NRM_SECTION *sec = (NRM_SECTION *)((uint8_t *)handle->image +
                            hdr->section_table_offset) + i;
        if (sec->file_size > 0) {
            uint64_t end = sec->file_offset + sec->file_size;
            if (end > total)
                return NRM_ERROR_CORRUPTED;
        }
        if (sec->file_size > sec->memory_size)
            return NRM_ERROR_CORRUPTED;
    }

    handle->flags |= NRM_STATE_VALIDATED;

    return NRM_SUCCESS;
}
