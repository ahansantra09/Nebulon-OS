/*
 * nbt_verify.c - nbt-verify entry point.
 *
 * nbt-verify checks Nebulon Boot Tables only.  It links:
 *   - libnbmcrypto.a   the bootloader's verifier (neb_verify_nbt)
 *   - the host signing library for explicit-key verification
 *   - OpenSSL          for Ed25519 verification
 *   - nbt.h (header only) for the format magic - no libnbt.a: like
 *     nbm-verify, this tool checks the signature, not the table
 *
 * It never signs and never encrypts.
 */

#include "cli.h"
#include "verify.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NBTVERIFY_ARGS args;
    int parsed;

    parsed = nbtverify_parse(argc, argv, &args);

    if (parsed == NBT_PARSE_HELP) {
        nbtverify_usage(argv[0]);
        return 0;
    }

    if (parsed != NBT_PARSE_OK) {
        nbtverify_usage(argv[0]);
        return 2;
    }

    return nbtverify_run(&args);
}
