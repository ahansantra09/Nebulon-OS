/* NBA unified host-tool dispatcher. */
#include <stdio.h>
#include <string.h>

extern int nba_cmd_build(int, char **);
extern int nba_cmd_generate(int, char **);
extern int nba_cmd_view(int, char **);
extern int nba_cmd_sign(int, char **);
extern int nba_cmd_verify(int, char **);

static int dispatch(const char *name, int argc, char **argv)
{
    if (strcmp(name, "mknba") == 0) return nba_cmd_build(argc, argv);
    else if (strcmp(name, "nba-gen") == 0) return nba_cmd_generate(argc, argv);
    else if (strcmp(name, "nba-view") == 0) return nba_cmd_view(argc, argv);
    else if (strcmp(name, "nba-sign") == 0) return nba_cmd_sign(argc, argv);
    else if (strcmp(name, "nba-verify") == 0) return nba_cmd_verify(argc, argv);
    else if (strcmp(name, "build") == 0) return nba_cmd_build(argc, argv);
    else if (strcmp(name, "generate") == 0) return nba_cmd_generate(argc, argv);
    else if (strcmp(name, "view") == 0) return nba_cmd_view(argc, argv);
    else if (strcmp(name, "sign") == 0) return nba_cmd_sign(argc, argv);
    else if (strcmp(name, "verify") == 0) return nba_cmd_verify(argc, argv);
    return -1;
}

int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    int result;
    name = name ? name + 1 : argv[0];
    if (strcmp(name, "nba") == 0) {
        if (argc < 2) {
            fprintf(stderr, "Usage: nba <subcommand> [arguments]\n");
            return 2;
        }
        name = argv[1];
        argv += 1;
        argc -= 1;
    }
    result = dispatch(name, argc, argv);
    if (result < 0) {
        fprintf(stderr, "Unknown nba command: %s\n", name);
        fprintf(stderr, "Supported commands: build, generate, view, sign, verify\n");
        return 2;
    }
    return result;
}
