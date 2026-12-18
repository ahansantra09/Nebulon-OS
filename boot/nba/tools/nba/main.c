/* Single NBA host executable: all operations are subcommands. */
#include <stdio.h>
#include <string.h>

extern int nba_cmd_build(int, char **);
extern int nba_cmd_generate(int, char **);
extern int nba_cmd_view(int, char **);
extern int nba_cmd_sign(int, char **);
extern int nba_cmd_verify(int, char **);

static void
usage(FILE *stream)
{
    fprintf(stream,
        "Usage: nba <command> [arguments]\n"
        "\n"
        "Commands:\n"
        "  build      Encode PNG frames into an .nba animation\n"
        "  generate   Generate a synthetic .nba fixture\n"
        "  view       Inspect an .nba animation\n"
        "  sign       Sign an .nba file\n"
        "  verify     Verify an .nba signature and trust anchor\n"
        "\n"
        "Run 'nba <command> --help' for command-specific help.\n");
}

int
main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "--help") == 0 ||
        strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "help") == 0) {
        usage(stdout);
        return (argc < 2) ? 2 : 0;
    }

    if (strcmp(argv[1], "build") == 0)
        return nba_cmd_build(argc - 1, argv + 1);
    if (strcmp(argv[1], "generate") == 0)
        return nba_cmd_generate(argc - 1, argv + 1);
    if (strcmp(argv[1], "view") == 0)
        return nba_cmd_view(argc - 1, argv + 1);
    if (strcmp(argv[1], "sign") == 0)
        return nba_cmd_sign(argc - 1, argv + 1);
    if (strcmp(argv[1], "verify") == 0)
        return nba_cmd_verify(argc - 1, argv + 1);

    fprintf(stderr, "nba: unknown command '%s'\n", argv[1]);
    usage(stderr);
    return 2;
}
