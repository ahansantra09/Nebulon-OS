/*
 * cli.c - command-line parsing for ncfg-verify.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
ncfgverify_usage(const char *prog)
{
    fprintf(stderr,
        "ncfg-verify v" NCFG_TOOL_VERSION " - NCFG signature verification\n"
        "\n"
        "Verifies the 160-byte NEB_SIG_BLOCK on a Nebulon Configuration.\n"
        "The signed region is [0..mutable_offset), or [0..security_offset)\n"
        "when mutable_offset == 0.  By default it runs the bootloader's own\n"
        "verifier (neb_verify_ncfg), so PASS here means nebuloader.efi will\n"
        "accept the configuration.\n"
        "\n"
        "Usage:\n"
        "  %s <file.ncfg> [options]\n"
        "  %s -in <file.ncfg> [options]\n"
        "\n"
        "Options:\n"
        "  -key <file>   verify against this Ed25519 public key PEM\n"
        "                instead of the bootloader's embedded\n"
        "                NCFG_TRUSTED_PUBKEY\n"
        "  -v            verbose output\n"
        "  -h, --help    this help\n"
        "\n"
        "Exit status: 0 = all requested checks passed, 1 = failed,\n"
        "             2 = usage or I/O error.\n"
        "\n"
        "Examples:\n"
        "  %s boot/ncfg/build/boot.ncfg\n"
        "  %s boot/ncfg/build/boot.ncfg \\\n"
        "     -key boot/key-management/security/ncfg/keys/signing.pub.pem\n",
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
ncfgverify_parse(int argc, char **argv, NCFGVERIFY_ARGS *args)
{
    int i;

    if (args == NULL) {
        return NCFG_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (match_opt(arg, "h") || match_opt(arg, "help")) {
            return NCFG_PARSE_HELP;
        } else if (match_opt(arg, "in")) {
            if (require_value(argc, argv, &i, "-in", &args->file) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->key) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else if (arg[0] == '-') {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NCFG_PARSE_ERR;
        } else if (args->file == NULL) {
            args->file = arg;   /* positional <file.ncfg> */
        } else {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return NCFG_PARSE_ERR;
        }
    }

    if (args->file == NULL) {
        fprintf(stderr, "error: no .ncfg file given\n");
        return NCFG_PARSE_ERR;
    }

    return NCFG_PARSE_OK;
}
