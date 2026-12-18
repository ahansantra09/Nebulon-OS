/*
 * cli.c - vmfs command-line surface: usage and argv parsing.
 *
 *   vmfs mount [-f] <image> <mountpoint>
 *   vmfs umount <mountpoint>
 *   vmfs help
 */

#include "vmfs.h"

#include <stdio.h>
#include <string.h>

void
vmfs_usage(const char *prog)
{
    printf("Nebulon EFI partition mount (FUSE) v" VMFS_TOOL_VERSION "\n\n");
    printf("Usage:\n");
    printf("  %s mount [-f|-d] <image> <mountpoint>\n", prog);
    printf("  %s umount <mountpoint>\n", prog);
    printf("  %s help\n", prog);
    printf("\n");
    printf("  mount    Expose the image's EFI partition as a real\n");
    printf("           directory; use normal tools on it (ls, cp, cat,\n");
    printf("           rm, mkdir, mv, df).  Daemonises by default;\n");
    printf("           -f stays in the foreground, -d also logs every\n");
    printf("           FUSE operation to stderr.\n");
    printf("  umount   Detach the mountpoint (alias: unmount).\n");
    printf("\n");
    printf("Only the EFI partition is ever mounted: SYSTEM stays raw\n");
    printf("and untouched.  Requires FUSE (libfuse3, /dev/fuse).\n");
    printf("\n");
    printf("Honest limits: no permissions on the FAT volume (FAT has\n");
    printf("none - files read 0644, directories 0755, no chmod),\n");
    printf("names must be printable ASCII, and a file's changes reach\n");
    printf("the image when it is closed, not while it is open.\n");
}

int
main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "help") == 0 ||
        strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
    {
        vmfs_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }

    if (strcmp(argv[1], "mount") == 0)
    {
        int foreground = 0;
        int debug = 0;
        int i = 2;

        while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0')
        {
            if (strcmp(argv[i], "-f") == 0)
            {
                foreground = 1;
            }
            else if (strcmp(argv[i], "--foreground") == 0)
            {
                foreground = 1;
            }
            else if (strcmp(argv[i], "-d") == 0)
            {
                debug = 1;
                foreground = 1;
            }
            else
            {
                fprintf(stderr, "error: unknown mount option '%s'\n",
                        argv[i]);
                vmfs_usage(argv[0]);
                return 1;
            }
            i++;
        }
        if (argc - i != 2)
        {
            fprintf(stderr,
                    "error: mount needs exactly '<image>' "
                    "'<mountpoint>'\n");
            vmfs_usage(argv[0]);
            return 1;
        }
        return vmfs_cmd_mount(argv[i], argv[i + 1], foreground, debug);
    }

    if (strcmp(argv[1], "umount") == 0 ||
        strcmp(argv[1], "unmount") == 0)
    {
        if (argc != 3)
        {
            fprintf(stderr, "error: umount needs exactly "
                    "'<mountpoint>'\n");
            vmfs_usage(argv[0]);
            return 1;
        }
        return vmfs_cmd_umount(argv[2]);
    }

    fprintf(stderr, "error: unknown command '%s'\n", argv[1]);
    vmfs_usage(argv[0]);
    return 1;
}
