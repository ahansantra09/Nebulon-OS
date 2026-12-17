/*
 * nbm_verify.c - nbm-verify entry point.
 *
 * nbm-verify checks Nebulon Binary Modules only.  It links:
 *   - libnbmcrypto.a   the bootloader's verifier (neb_verify_nbm)
 *   - libnbm.a         the loader's structural + internal checks
 *   - the host signing library for explicit-key verification
 *   - OpenSSL          Ed25519 verification
 *
 * It never signs and never encrypts.
 */

#include "cli.h"
#include "verify.h"

#include <stdio.h>


int
nbm_cmd_verify(int argc, char **argv)
{
    NBMVERIFY_ARGS args;
    int parsed;

    parsed = nbmverify_parse(argc, argv, &args);

    if (parsed == NBM_PARSE_HELP) {
        nbmverify_usage(argv[0]);
        return 0;
    }

    if (parsed != NBM_PARSE_OK) {
        nbmverify_usage(argv[0]);
        return 2;
    }

    return nbmverify_run(&args);
}
