/* Unified NBDRV host-tool dispatcher. */
#include <stdio.h>
#include <string.h>
extern int nbdrv_cmd_build(int, char **);
extern int nbdrv_cmd_dump(int, char **);
extern int nbdrv_cmd_signverify(int, char **);
int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    name = name ? name + 1 : argv[0];
    if (strcmp(name, "mknbdrv") == 0) return nbdrv_cmd_build(argc, argv);
    if (strcmp(name, "dumpnbdrv") == 0) return nbdrv_cmd_dump(argc, argv);
    if (argc < 2) {
        fprintf(stderr, "Usage: nbdrv <build|dump|sign|verify> [arguments]\n");
        return 2;
    }
    if (strcmp(argv[1], "build") == 0) return nbdrv_cmd_build(argc - 1, argv + 1);
    if (strcmp(argv[1], "dump") == 0) return nbdrv_cmd_dump(argc - 1, argv + 1);
    if (strcmp(argv[1], "sign") == 0 || strcmp(argv[1], "verify") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
        return nbdrv_cmd_signverify(argc, argv);
    fprintf(stderr, "Unknown NBDRV command: %s\n", argv[1]);
    return 2;
}
