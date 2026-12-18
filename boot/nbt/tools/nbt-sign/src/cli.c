/*
 * cli.c - command-line parsing for nbt-sign.
 *
 * Both "-opt" and "--opt" spellings are accepted.  Only NBT options
 * exist here: nbt-sign owns the .nbt format and nothing else.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


void
nbtsign_usage(const char *prog)
{
    fprintf(stderr,
        "nbt-sign v" NBT_TOOL_VERSION " - NBT signing tool\n"
        "\n"
        "Signs a Nebulon Boot Table (.nbt) with Ed25519 and appends the\n"
        "160-byte NEB_SIG_BLOCK that nebuloader verifies (neb_verify_nbt,\n"
        "against the embedded NBT_TRUSTED_PUBKEY) before booting.\n"
        "\n"
        "Usage:\n"
        "  %s -in <file.nbt> -key <privkey.pem> [options]\n"
        "  %s -keygen <basename>\n"
        "\n"
        "Options:\n"
        "  -in <file>      boot table to sign (sign mode, required)\n"
        "  -out <file>     write here instead of signing in place\n"
        "  -key <file>     Ed25519 private key, PKCS#8 PEM (required)\n"
        "  -keygen <base>  generate <base>.priv.pem + <base>.pub.pem\n"
        "  -keyver <n>     key version stamped in the block (default 1)\n"
        "  -secver <n>     anti-rollback security version (default 1)\n"
        "  -v              verbose\n"
        "  -h, --help      this help\n"
        "\n"
        "Notes:\n"
        "  The signature covers the whole file. An existing valid\n"
        "  NEB_SIG_BLOCK is replaced, so re-signing is idempotent.\n"
        "  After editing a table with mknbt, sign it again - the edit\n"
        "  drops the stale signature block.\n"
        "  nbt-sign accepts .nbt files only: .nbm, NCFG and EFI images\n"
        "  are rejected - use the tool that owns that format.\n"
        "\n"
        "Examples:\n"
        "  %s -in boot/nbt/nebulon.nbt \\\n"
        "     -key boot/key-management/security/nbt/keys/signing.priv.pem\n"
        "  %s -keygen boot/key-management/security/nbt/keys/signing\n",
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


static int
parse_u16(const char *text, uint16_t *out)
{
    char *end = NULL;
    unsigned long v;

    v = strtoul(text, &end, 10);
    if (end == text || *end != '\0' || v > 0xFFFFul) {
        fprintf(stderr, "error: bad number '%s' (expected 0..65535)\n", text);
        return -1;
    }

    *out = (uint16_t)v;
    return 0;
}


int
nbtsign_parse(int argc, char **argv, NBTSIGN_ARGS *args)
{
    int i;

    if (args == NULL) {
        return NBT_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));
    args->key_version = 1;
    args->security_version = 1;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (match_opt(arg, "h") || match_opt(arg, "help")) {
            return NBT_PARSE_HELP;
        } else if (match_opt(arg, "in")) {
            if (require_value(argc, argv, &i, "-in", &args->in) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "out")) {
            if (require_value(argc, argv, &i, "-out", &args->out) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->key) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "keygen")) {
            if (require_value(argc, argv, &i, "-keygen",
                              &args->keygen) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "keyver")) {
            const char *v = NULL;

            if (require_value(argc, argv, &i, "-keyver", &v) != 0) {
                return NBT_PARSE_ERR;
            }
            if (parse_u16(v, &args->key_version) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "secver")) {
            const char *v = NULL;

            if (require_value(argc, argv, &i, "-secver", &v) != 0) {
                return NBT_PARSE_ERR;
            }
            if (parse_u16(v, &args->security_version) != 0) {
                return NBT_PARSE_ERR;
            }
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NBT_PARSE_ERR;
        }
    }

    /* Mode selection: -keygen is exclusive. */
    if (args->keygen != NULL) {
        if (args->in != NULL || args->out != NULL || args->key != NULL) {
            fprintf(stderr,
                    "error: -keygen cannot be combined with -in/-out/-key\n");
            return NBT_PARSE_ERR;
        }
        return NBT_PARSE_OK;
    }

    if (args->in == NULL) {
        fprintf(stderr, "error: -in <file.nbt> is required\n");
        return NBT_PARSE_ERR;
    }

    if (args->key == NULL) {
        fprintf(stderr,
                "error: -key <privkey.pem> is required "
                "(nbt-sign has no built-in default key)\n");
        return NBT_PARSE_ERR;
    }

    return NBT_PARSE_OK;
}
