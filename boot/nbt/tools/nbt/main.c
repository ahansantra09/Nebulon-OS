/* NBT unified host-tool dispatcher. */
#include <stdio.h>
#include <string.h>

extern int nbt_cmd_create(int, char **);
extern int nbt_cmd_sign(int, char **);
extern int nbt_cmd_verify(int, char **);

static int dispatch(const char *name, int argc, char **argv)
{
    if (strcmp(name, "mknbt") == 0) return nbt_cmd_create(argc, argv);
    else if (strcmp(name, "nbt-sign") == 0) return nbt_cmd_sign(argc, argv);
    else if (strcmp(name, "nbt-verify") == 0) return nbt_cmd_verify(argc, argv);
    else if (strcmp(name, "create") == 0) return nbt_cmd_create(argc, argv);
    else if (strcmp(name, "sign") == 0) return nbt_cmd_sign(argc, argv);
    else if (strcmp(name, "verify") == 0) return nbt_cmd_verify(argc, argv);
    return -1;
}

int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    int result;
    name = name ? name + 1 : argv[0];
    if (strcmp(name, "nbt") == 0) {
        if (argc < 2) {
            fprintf(stderr, "Usage: nbt <subcommand> [arguments]\n");
            return 2;
        }
        name = argv[1];
        argv += 1;
        argc -= 1;
    }
    result = dispatch(name, argc, argv);
    if (result < 0) {
        fprintf(stderr, "Unknown nbt command: %s\n", name);
        fprintf(stderr, "Supported commands: create, sign, verify\n");
        return 2;
    }
    return result;
}
