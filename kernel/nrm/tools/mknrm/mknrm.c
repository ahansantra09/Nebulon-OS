/*
 * mknrm.c - Core builder functions
 */

#include "internal.h"

MKNRM_ERROR mknrm_initialize(MKNRM_CONTEXT *ctx)
{
    if (!ctx)
        return MKNRM_ERROR_INVALID_PARAMETER;

    memset(ctx, 0, sizeof(MKNRM_CONTEXT));
    return MKNRM_SUCCESS;
}

void mknrm_destroy(MKNRM_CONTEXT *ctx)
{
    if (!ctx)
        return;

    if (ctx->elf.buffer)
        free(ctx->elf.buffer);
    if (ctx->elf.relocations)
        free(ctx->elf.relocations);
    if (ctx->elf.imports)
        free(ctx->elf.imports);
    if (ctx->elf.exports)
        free(ctx->elf.exports);
    if (ctx->image.buffer)
        free(ctx->image.buffer);
    if (ctx->image.sections)
        free(ctx->image.sections);

    memset(ctx, 0, sizeof(MKNRM_CONTEXT));
}

MKNRM_ERROR mknrm_build(MKNRM_CONTEXT *ctx)
{
    MKNRM_ERROR err;

    /* Load ELF */
    err = elf_load(ctx->input_file, &ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to load ELF file: %s\n", ctx->input_file);
        return err;
    }

    /* Parse ELF sections */
    err = elf_read_sections(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to read ELF sections\n");
        return err;
    }

    /* Parse string tables */
    err = elf_read_strings(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to read string tables\n");
        return err;
    }

    /* Parse symbols */
    err = elf_read_symbols(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to read symbols\n");
        return err;
    }

    /* Convert relocations */
    err = elf_read_relocations(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to read relocations\n");
        return err;
    }

    /* Build exports from global symbols */
    err = elf_build_exports(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to build exports\n");
        return err;
    }

    /* Build imports (stub for now) */
    err = elf_build_imports(&ctx->elf);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to build imports\n");
        return err;
    }

    /* Calculate NRM image layout */
    err = mknrm_layout(ctx);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to layout NRM image\n");
        return err;
    }

    /* Allocate and zero-fill image buffer */
    ctx->image.buffer = (uint8_t *)calloc(1, ctx->image.size);
    if (!ctx->image.buffer)
        return MKNRM_ERROR_OUT_OF_MEMORY;

    /* Write output */
    err = mknrm_write_output(ctx);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to write output\n");
        return err;
    }

    /* Validate the built image */
    err = mknrm_validate_image(ctx);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Image validation failed\n");
        return err;
    }

    return MKNRM_SUCCESS;
}
