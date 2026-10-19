/*
 * cli.c - mkvmimg command-line surface: usage and dispatch.
 */

#include "mkvmimg.h"

#include <stdio.h>
#include <string.h>

void
mkvmimg_usage(const char *prog)
{
    printf("Nebulon VM Disk Image Tool (mkvmimg) v"
           MKVMIMG_TOOL_VERSION "\n\n");
    printf("Usage: %s <command> [args]\n\n", prog);
    printf("Commands:\n");
    printf("  create <path>   Create the sparse GPT image "
           "(EFI 1 GiB FAT32,\n"
           "                  SYSTEM 24 GiB unformatted; never "
           "mounts anything)\n");
    printf("  verify <path>   Verify capacity, GPT layout, partition\n"
           "                  types/sizes/alignment, EFI filesystem "
           "and that\n"
           "                  SYSTEM is unformatted\n");
    printf("  info <path>     Print the image layout\n");
    printf("  help            Show this help\n");
    printf("\n");
    printf("The default image path used by the job tool is "
           "./VM/Nebulon.img\n");
    printf("(env NEBVM_IMAGE).\n");
}

int
main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "help") == 0 ||
        strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
    {
        mkvmimg_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }
    if (strcmp(argv[1], "create") == 0)
    {
        if (argc != 3)
        {
            fprintf(stderr, "error: create needs exactly one path\n");
            mkvmimg_usage(argv[0]);
            return 1;
        }
        return mkvmimg_cmd_create(argv[2]);
    }
    if (strcmp(argv[1], "verify") == 0)
    {
        if (argc != 3)
        {
            fprintf(stderr, "error: verify needs exactly one path\n");
            return 1;
        }
        return mkvmimg_cmd_verify(argv[2]);
    }
    if (strcmp(argv[1], "info") == 0)
    {
        if (argc != 3)
        {
            fprintf(stderr, "error: info needs exactly one path\n");
            return 1;
        }
        return mkvmimg_cmd_info(argv[2]);
    }

    fprintf(stderr, "error: unknown command '%s'\n", argv[1]);
    mkvmimg_usage(argv[0]);
    return 1;
}
