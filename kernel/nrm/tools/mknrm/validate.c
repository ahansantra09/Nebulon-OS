/*
 * validate.c - Validate built NRM image before writing
 */

#include "internal.h"

MKNRM_ERROR mknrm_validate_image(MKNRM_CONTEXT *ctx)
{
    NRM_IMAGE *img = &ctx->image;

    if (!img->buffer || img->size < sizeof(NRM_HEADER))
        return MKNRM_ERROR_INTERNAL;

    NRM_HEADER *hdr = (NRM_HEADER *)img->buffer;

    /* Magic */
    if (hdr->magic != NRM_MAGIC) {
        fprintf(stderr, "Error: Invalid magic\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Version */
    if (hdr->version_major != NRM_VERSION_MAJOR) {
        fprintf(stderr, "Error: Invalid version\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Architecture */
    if (hdr->architecture != NRM_ARCH_X86_64) {
        fprintf(stderr, "Error: Invalid architecture\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Image size */
    if (hdr->image_size != img->size) {
        fprintf(stderr, "Error: Image size mismatch\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Section count */
    if (hdr->section_count > NRM_MAX_SECTIONS) {
        fprintf(stderr, "Error: Too many sections\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Relocation count */
    if (hdr->relocation_count > NRM_MAX_RELOCATIONS) {
        fprintf(stderr, "Error: Too many relocations\n");
        return MKNRM_ERROR_INVALID_NRM;
    }

    /* Section table bounds */
    if (hdr->section_count > 0) {
        uint64_t end = hdr->section_table_offset +
                       (uint64_t)hdr->section_count * sizeof(NRM_SECTION);
        if (end > img->size) {
            fprintf(stderr, "Error: Section table overflows image\n");
            return MKNRM_ERROR_INVALID_NRM;
        }
    }

    /* Relocation table bounds */
    if (hdr->relocation_count > 0) {
        uint64_t end = hdr->relocation_table_offset +
                       (uint64_t)hdr->relocation_count * sizeof(NRM_RELOCATION);
        if (end > img->size) {
            fprintf(stderr, "Error: Relocation table overflows image\n");
            return MKNRM_ERROR_INVALID_NRM;
        }
    }

    /* Export table bounds */
    if (hdr->export_count > 0) {
        uint64_t end = hdr->export_table_offset +
                       (uint64_t)hdr->export_count * sizeof(NRM_EXPORT);
        if (end > img->size) {
            fprintf(stderr, "Error: Export table overflows image\n");
            return MKNRM_ERROR_INVALID_NRM;
        }
    }

    /* Import table bounds */
    if (hdr->import_count > 0) {
        uint64_t end = hdr->import_table_offset +
                       (uint64_t)hdr->import_count * sizeof(NRM_IMPORT);
        if (end > img->size) {
            fprintf(stderr, "Error: Import table overflows image\n");
            return MKNRM_ERROR_INVALID_NRM;
        }
    }

    fprintf(stderr, "  Validation passed\n");

    return MKNRM_SUCCESS;
}
