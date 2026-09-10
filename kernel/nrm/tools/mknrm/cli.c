/*
 * cli.c - Main entry point for mknrm
 */

#include "internal.h"

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <input.elf> <output.nrm>\n", prog);
    fprintf(stderr, "\n");
    fprintf(stderr, "Convert an ELF relocatable object to NRM format.\n");
    fprintf(stderr, "\n");
    fprintf(stderr, "Input:  ELF x86_64 relocatable object (.o)\n");
    fprintf(stderr, "Output: NRM relocatable module (.nrm)\n");
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        usage(argv[0]);
        return 1;
    }

    MKNRM_CONTEXT ctx;
    MKNRM_ERROR err;

    err = mknrm_initialize(&ctx);
    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Failed to initialize context\n");
        return 1;
    }

    strncpy(ctx.input_file, argv[1], MKNRM_MAX_PATH_LENGTH - 1);
    strncpy(ctx.output_file, argv[2], MKNRM_MAX_PATH_LENGTH - 1);

    fprintf(stderr, "mknrm: %s -> %s\n", ctx.input_file, ctx.output_file);

    err = mknrm_build(&ctx);

    mknrm_destroy(&ctx);

    if (err != MKNRM_SUCCESS) {
        fprintf(stderr, "Error: Build failed (%d)\n", err);
        return 1;
    }

    return 0;
}
