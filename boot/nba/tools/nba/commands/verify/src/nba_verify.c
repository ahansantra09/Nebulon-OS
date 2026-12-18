/*
 * nba_verify.c - nba-verify entry point.
 *
 * nba-verify checks Nebulon Boot Animations only.  It links:
 *   - libnbmcrypto.a   the bootloader's verifier (neb_verify_nba)
 *   - the host signing library for explicit-key verification
 *   - OpenSSL          for Ed25519 verification
 *   - nba.h (header only) for the format magic - no libnba.a:
 *     like nbt-verify, this tool checks the signature, not the file
 *
 * It never signs and never encrypts.
 */

#include "cli.h"
#include "verify.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NBAVERIFY_ARGS args;
    int parsed;

    parsed = nbaverify_parse(argc, argv, &args);

    if (parsed == NBA_PARSE_HELP) {
        nbaverify_usage(argv[0]);
        return 0;
    }

    if (parsed != NBA_PARSE_OK) {
        nbaverify_usage(argv[0]);
        return 2;
    }

    return nbaverify_run(&args);
}
