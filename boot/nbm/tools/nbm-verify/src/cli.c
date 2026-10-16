/*
 * cli.c - command-line parsing for nbm-verify.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
nbmverify_usage(const char *prog)
{
    fprintf(stderr,
        "nbm-verify v" NBM_TOOL_VERSION " - NBM signature verification\n"
        "\n"
        "Verifies the 160-byte NEB_SIG_BLOCK on a Nebulon Binary Module.\n"
        "By default it runs the bootloader's own verifier, so PASS here\n"
        "means nebuloader.efi will accept the image.\n"
        "\n"
        "Usage:\n"
        "  %s <file.nbm> [options]\n"
        "  %s -in <file.nbm> [options]\n"
        "\n"
        "Options:\n"
        "  -key <file>   verify against this Ed25519 public key PEM\n"
        "                instead of the bootloader's embedded trust anchor\n"
        "  -internal     verify the internal mknbm signature instead of\n"
        "                the external NEB_SIG_BLOCK (requires -key; the\n"
        "                image must carry NBM_FLAG_SIGNED)\n"
        "  -v            verbose output\n"
        "  -h, --help    this help\n"
        "\n"
        "Exit status: 0 = all requested checks passed, 1 = failed,\n"
        "             2 = usage or I/O error.\n"
        "\n"
        "Examples:\n"
        "  %s boot/nbm/build/bin/Recovery.nbm\n"
        "  %s boot/nbm/build/bin/built-signed.nbm \\\n"
        "     -key boot/key-management/security/nbm/keys/signing.pub.pem -internal\n",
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
nbmverify_parse(int argc, char **argv, NBMVERIFY_ARGS *args)
{
    int i;

    if (args == NULL) {
        return NBM_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (match_opt(arg, "h") || match_opt(arg, "help")) {
            return NBM_PARSE_HELP;
        } else if (match_opt(arg, "in")) {
            if (require_value(argc, argv, &i, "-in", &args->file) != 0) {
                return NBM_PARSE_ERR;
            }
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->key) != 0) {
                return NBM_PARSE_ERR;
            }
        } else if (match_opt(arg, "internal")) {
            args->internal = 1;
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else if (arg[0] == '-') {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NBM_PARSE_ERR;
        } else if (args->file == NULL) {
            args->file = arg;   /* positional <file.nbm> */
        } else {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return NBM_PARSE_ERR;
        }
    }

    if (args->file == NULL) {
        fprintf(stderr, "error: no .nbm file given\n");
        return NBM_PARSE_ERR;
    }

    if (args->internal && args->key == NULL) {
        fprintf(stderr,
                "error: -internal needs -key <pubkey.pem> (libnbm has no "
                "built-in trust anchor; pass the matching public key)\n");
        return NBM_PARSE_ERR;
    }

    return NBM_PARSE_OK;
}
