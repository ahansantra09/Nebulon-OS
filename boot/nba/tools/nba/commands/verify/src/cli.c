/*
 * cli.c - command-line parsing for nba verify.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
nbaverify_usage(const char *prog)
{
    fprintf(stderr,
        "nba verify v" NBA_TOOL_VERSION " - NBA signature verification\n"
        "\n"
        "Verifies the 160-byte NEB_SIG_BLOCK on a Nebulon Boot Animation.\n"
        "The signed region is the WHOLE image: [0..total_size) as the NBA\n"
        "header declares (total_size + 160 on disk once signed).  By\n"
        "default it runs the bootloader's own verifier (neb_verify_nba),\n"
        "so PASS here means nebuloader.efi will play the animation.\n"
        "\n"
        "Usage:\n"
        "  %s <file.nba> [options]\n"
        "  %s -in <file.nba> [options]\n"
        "\n"
        "Options:\n"
        "  -key <file>   verify against this Ed25519 public key PEM\n"
        "                instead of the bootloader's embedded\n"
        "                NBA_TRUSTED_PUBKEY\n"
        "  -v            verbose output\n"
        "  -h, --help    this help\n"
        "\n"
        "Exit status: 0 = all requested checks passed, 1 = failed,\n"
        "             2 = usage or I/O error.\n"
        "\n"
        "Examples:\n"
        "  %s boot/nba/splash.nba\n"
        "  %s boot/nba/splash.nba \\\n"
        "     -key boot/key-management/security/nba/keys/signing.pub.pem\n",
        prog, prog, prog, prog);
}


static int
match_opt(const char *arg, const char *name)
{
    size_t len;

    if (arg[0] != '-') {
        return 0;
    }

    arg++;
    if (*arg == '-') {
        arg++;
    }

    len = strlen(name);
    return strncmp(arg, name, len) == 0 && arg[len] == '\0';
}


static int
require_value(int argc, char **argv, int *i, const char *opt,
              const char **out)
{
    if (*i + 1 >= argc) {
        fprintf(stderr, "error: %s requires a value\n", opt);
        return -1;
    }

    *out = argv[++(*i)];
    return 0;
}


int
nbaverify_parse(int argc, char **argv, NBAVERIFY_ARGS *args)
{
    int i;

    if (args == NULL) {
        return NBA_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (match_opt(arg, "h") || match_opt(arg, "help")) {
            return NBA_PARSE_HELP;
        } else if (match_opt(arg, "in")) {
            if (require_value(argc, argv, &i, "-in", &args->file) != 0) {
                return NBA_PARSE_ERR;
            }
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->key) != 0) {
                return NBA_PARSE_ERR;
            }
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else if (arg[0] == '-') {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NBA_PARSE_ERR;
        } else if (args->file == NULL) {
            args->file = arg;   /* positional <file.nba> */
        } else {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return NBA_PARSE_ERR;
        }
    }

    if (args->file == NULL) {
        fprintf(stderr, "error: no .nba file given\n");
        return NBA_PARSE_ERR;
    }

    return NBA_PARSE_OK;
}
