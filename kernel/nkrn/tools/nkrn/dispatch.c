/* Unified NKRN host-tool dispatcher. */
#include <stdio.h>
#include <string.h>
extern int nkrn_cmd_build(int, char **);
extern int nkrn_cmd_signverify(int, char **);
int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    name = name ? name + 1 : argv[0];
    if (strcmp(name, "mknkrn") == 0) return nkrn_cmd_build(argc, argv);
    if (argc < 2) {
        fprintf(stderr, "Usage: nkrn <build|sign|verify> [arguments]\n");
        return 2;
    }
    if (strcmp(argv[1], "build") == 0) return nkrn_cmd_build(argc - 1, argv + 1);
    if (strcmp(argv[1], "sign") == 0 || strcmp(argv[1], "verify") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
        return nkrn_cmd_signverify(argc, argv);
    fprintf(stderr, "Unknown NKRN command: %s\n", argv[1]);
    return 2;
}
