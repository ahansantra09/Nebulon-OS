/*
 * ncfg_verify.c - ncfg-verify entry point.
 *
 * ncfg-verify checks Nebulon Configurations only.  It links:
 *   - libnbmcrypto.a   the bootloader's verifier (neb_verify_ncfg)
 *   - the host signing library for explicit-key verification
 *   - OpenSSL          for Ed25519 verification
 *   - ncfg_types.h (header only) for the format magic - no libncfg.a:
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
    NCFGVERIFY_ARGS args;
    int parsed;

    parsed = ncfgverify_parse(argc, argv, &args);

    if (parsed == NCFG_PARSE_HELP) {
        ncfgverify_usage(argv[0]);
        return 0;
    }

    if (parsed != NCFG_PARSE_OK) {
        ncfgverify_usage(argv[0]);
        return 2;
    }

    return ncfgverify_run(&args);
}
