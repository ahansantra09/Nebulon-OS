/*
 * cli.c - command-line parsing for nbm-decrypt.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
nbmdecrypt_usage(const char *prog)
{
    fprintf(stderr,
        "nbm-decrypt v" NBM_TOOL_VERSION " - NBM decryption tool\n"
        "\n"
        "Decrypts AES-256-GCM protected Nebulon Binary Modules.\n"
        "The GCM tag is authenticated first: a tampered file is\n"
        "rejected instead of decrypted.\n"
        "\n"
        "Usage:\n"
        "  %s -key <keyfile> <file.nbm> [output]\n"
        "  %s -key <keyfile> -dir <directory> [-r]\n"
        "\n"
        "Options:\n"
        "  -key <file>   AES-256-GCM master key file (required)\n"
        "  -dir <dir>    batch-decrypt every encrypted *.nbm in <dir>\n"
        "  -r            recurse into subdirectories (with -dir)\n"
        "  -v            verbose output\n"
        "  -n            dry run: authenticate, write nothing\n"
        "  -h, --help    this help\n"
        "\n"
        "NBM-specific: inputs must be .nbm files whose contents begin with NBEN.\n"
        "The extension is preserved; the binary header identifies encryption.\n"
        "\n"
        "Examples:\n"
        "  %s -key boot/key-management/encryption/nbm/keys/encryption.key \\\n"
        "     boot/nbm/build/bin/Recovery.nbm\n"
        "  %s -key boot/key-management/encryption/nbm/keys/encryption.key -dir build/ -r\n",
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
nbmdecrypt_parse(int argc, char **argv, NBMDECRYPT_ARGS *args)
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
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->keyfile) != 0) {
                return NBM_PARSE_ERR;
            }
        } else if (match_opt(arg, "dir")) {
            if (require_value(argc, argv, &i, "-dir",
                              &args->batch_dir) != 0) {
                return NBM_PARSE_ERR;
            }
        } else if (match_opt(arg, "r") || match_opt(arg, "recursive")) {
            args->recursive = 1;
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else if (match_opt(arg, "n") || match_opt(arg, "dry-run")) {
            args->dry_run = 1;
        } else if (arg[0] == '-') {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NBM_PARSE_ERR;
        } else if (args->input == NULL) {
            args->input = arg;              /* positional <file.nbm.enc> */
        } else if (args->output == NULL) {
            args->output = arg;             /* positional [output]       */
        } else {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return NBM_PARSE_ERR;
        }
    }

    if (args->keyfile == NULL) {
        fprintf(stderr, "error: -key <keyfile> is required\n");
        return NBM_PARSE_ERR;
    }

    if (args->batch_dir != NULL && args->input != NULL) {
        fprintf(stderr, "error: -dir and a positional input are exclusive\n");
        return NBM_PARSE_ERR;
    }

    if (args->batch_dir == NULL && args->input == NULL) {
        fprintf(stderr, "error: no input .nbm file given\n");
        return NBM_PARSE_ERR;
    }

    if (args->batch_dir != NULL && args->output != NULL) {
        fprintf(stderr, "error: -dir takes no output path\n");
        return NBM_PARSE_ERR;
    }

    if (args->dry_run && args->output != NULL) {
        fprintf(stderr, "error: -n (dry run) writes nothing, "
                        "so no output path is allowed\n");
        return NBM_PARSE_ERR;
    }

    return NBM_PARSE_OK;
}
