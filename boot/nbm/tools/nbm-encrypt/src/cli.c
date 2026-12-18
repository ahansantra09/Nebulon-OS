/*
 * cli.c - command-line parsing for nbm-encrypt.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <string.h>


void
nbmencrypt_usage(const char *prog)
{
    fprintf(stderr,
        "nbm-encrypt v" NBM_TOOL_VERSION " - NBM encryption tool\n"
        "\n"
        "Encrypts Nebulon Binary Modules with AES-256-GCM:\n"
        "  [64-byte NBEN header][ciphertext][16-byte GCM tag]\n"
        "\n"
        "Usage:\n"
        "  %s -key <keyfile> <file.nbm> [output]\n"
        "  %s -key <keyfile> -dir <directory> [-r]\n"
        "  %s -keygen <keyfile>\n"
        "\n"
        "Options:\n"
        "  -key <file>     AES-256-GCM master key file (required)\n"
        "  -keygen <file>  generate a new master key file\n"
        "  -dir <dir>      batch-encrypt every .nbm found in <dir>\n"
        "  -r              recurse into subdirectories (with -dir)\n"
        "  -v              verbose output\n"
        "  -n              dry run: validate, write nothing\n"
        "  -h, --help      this help\n"
        "\n"
        "NBM-specific: inputs must be .nbm files. NBT, NCFG, NVTX and\n"
        "EFI images are rejected - encryption never applies to them.\n"
        "\n"
        "Examples:\n"
        "  %s -keygen boot/key-management/encryption/nbm/keys/encryption\n"
        "  %s -key boot/key-management/encryption/nbm/keys/encryption.key \\\n"
        "     boot/nbm/build/bin/Recovery.nbm\n",
        prog, prog, prog, prog, prog);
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
nbmencrypt_parse(int argc, char **argv, NBMENCRYPT_ARGS *args)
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
        } else if (match_opt(arg, "keygen")) {
            if (require_value(argc, argv, &i, "-keygen",
                              &args->keygen) != 0) {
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
            args->input = arg;              /* positional <file.nbm> */
        } else if (args->output == NULL) {
            args->output = arg;             /* positional [output]    */
        } else {
            fprintf(stderr, "error: unexpected argument '%s'\n", arg);
            return NBM_PARSE_ERR;
        }
    }

    /* Key generation mode is self-contained. */
    if (args->keygen != NULL) {
        if (args->keyfile != NULL || args->input != NULL ||
            args->batch_dir != NULL) {
            fprintf(stderr,
                    "error: -keygen cannot be combined with "
                    "-key/-dir or input files\n");
            return NBM_PARSE_ERR;
        }
        return NBM_PARSE_OK;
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
