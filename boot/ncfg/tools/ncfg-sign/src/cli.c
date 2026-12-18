/*
 * cli.c - command-line parsing for ncfg-sign.
 *
 * Both "-opt" and "--opt" spellings are accepted.  Only NCFG options
 * exist here: ncfg-sign owns the .ncfg format and nothing else.
 */

#include "cli.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


void
ncfgsign_usage(const char *prog)
{
    fprintf(stderr,
        "ncfg-sign v" NCFG_TOOL_VERSION " - NCFG signing tool\n"
        "\n"
        "Signs a Nebulon Configuration (.ncfg) with Ed25519 and appends\n"
        "the 160-byte NEB_SIG_BLOCK that nebuloader verifies\n"
        "(neb_verify_ncfg, against the embedded NCFG_TRUSTED_PUBKEY)\n"
        "before the configuration is used.\n"
        "\n"
        "The signature covers the SIGNED region [0..mutable_offset), or\n"
        "[0..security_offset) when mutable_offset == 0.  Strings of keys\n"
        "marked NCFG_KEY_MUTABLE live in [mutable_offset..security_offset)\n"
        "and stay CRC32-only, so the loader can rewrite them (Boot.fail)\n"
        "without breaking the signature.\n"
        "\n"
        "Usage:\n"
        "  %s -in <file.ncfg> -key <privkey.pem> [options]\n"
        "  %s -keygen <basename>\n"
        "\n"
        "Options:\n"
        "  -in <file>      configuration to sign (sign mode, required)\n"
        "  -out <file>     write here instead of signing in place\n"
        "  -key <file>     Ed25519 private key, PKCS#8 PEM (required)\n"
        "  -keygen <base>  generate <base>.priv.pem + <base>.pub.pem\n"
        "  -keyver <n>     key version stamped in the block (default 1)\n"
        "  -secver <n>     anti-rollback security version (default 1)\n"
        "  -v              verbose\n"
        "  -h, --help      this help\n"
        "\n"
        "Notes:\n"
        "  Signing sets the SIGNED header flag and refreshes the CRC-32\n"
        "  over [0..security_offset); the in-file NCFG_SECURITY signature\n"
        "  fields stay reserved - the external trailer is authoritative.\n"
        "  An existing valid NEB_SIG_BLOCK is replaced, so re-signing is\n"
        "  idempotent.  After editing with ncfg-edit or rebuilding with\n"
        "  mkncfg, sign again - the edit drops the stale trailer.\n"
        "  ncfg-sign accepts .ncfg files only: .nbm, .nbt and EFI images\n"
        "  are rejected - use the tool that owns that format.\n"
        "\n"
        "Examples:\n"
        "  %s -in boot/ncfg/build/boot.ncfg \\\n"
        "     -key boot/key-management/security/ncfg/keys/signing.priv.pem\n"
        "  %s -keygen boot/key-management/security/ncfg/keys/signing\n",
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
ncfgsign_parse(int argc, char **argv, NCFGSIGN_ARGS *args)
{
    int i;

    if (args == NULL) {
        return NCFG_PARSE_ERR;
    }

    memset(args, 0, sizeof(*args));
    args->key_version = 1;
    args->security_version = 1;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (match_opt(arg, "h") || match_opt(arg, "help")) {
            return NCFG_PARSE_HELP;
        } else if (match_opt(arg, "in")) {
            if (require_value(argc, argv, &i, "-in", &args->in) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "out")) {
            if (require_value(argc, argv, &i, "-out", &args->out) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "key")) {
            if (require_value(argc, argv, &i, "-key", &args->key) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "keygen")) {
            if (require_value(argc, argv, &i, "-keygen",
                              &args->keygen) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "keyver")) {
            const char *v = NULL;

            if (require_value(argc, argv, &i, "-keyver", &v) != 0) {
                return NCFG_PARSE_ERR;
            }
            if (parse_u16(v, &args->key_version) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "secver")) {
            const char *v = NULL;

            if (require_value(argc, argv, &i, "-secver", &v) != 0) {
                return NCFG_PARSE_ERR;
            }
            if (parse_u16(v, &args->security_version) != 0) {
                return NCFG_PARSE_ERR;
            }
        } else if (match_opt(arg, "v") || match_opt(arg, "verbose")) {
            args->verbose = 1;
        } else {
            fprintf(stderr, "error: unknown option '%s'\n", arg);
            return NCFG_PARSE_ERR;
        }
    }

    /* Mode selection: -keygen is exclusive. */
    if (args->keygen != NULL) {
        if (args->in != NULL || args->out != NULL || args->key != NULL) {
            fprintf(stderr,
                    "error: -keygen cannot be combined with -in/-out/-key\n");
            return NCFG_PARSE_ERR;
        }
        return NCFG_PARSE_OK;
    }

    if (args->in == NULL) {
        fprintf(stderr, "error: -in <file.ncfg> is required\n");
        return NCFG_PARSE_ERR;
    }

    if (args->key == NULL) {
        fprintf(stderr,
                "error: -key <privkey.pem> is required "
                "(ncfg-sign has no built-in default key)\n");
        return NCFG_PARSE_ERR;
    }

    return NCFG_PARSE_OK;
}
