/*
 * nba_sign.c - nba-sign entry point.
 *
 * nba-sign signs Nebulon Boot Animations only.  It links:
 *   - the host signing library (neb_sign.c) for the Ed25519 primitive
 *   - libnba.a                  for NBA structural validation
 *   - the boot/key-management nba keygen objects (-keygen mode)
 *   - OpenSSL                   for Ed25519 + SHA-256
 *
 * It never signs .nbm or .nbt images, and it never encrypts.
 */

#include "cli.h"
#include "sign.h"
#include "pem.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NBASIGN_ARGS args;
    int parsed;

    parsed = nbasign_parse(argc, argv, &args);

    if (parsed == NBA_PARSE_HELP) {
        nbasign_usage(argv[0]);
        return 0;
    }

    if (parsed != NBA_PARSE_OK) {
        nbasign_usage(argv[0]);
        return 1;
    }

    if (args.keygen != NULL) {
        return neb_pem_generate_keypair(args.keygen, "boot/nba/security/src/neb_verify.c (NBA_TRUSTED_PUBKEY)") == 0 ? 0 : 1;
    }

    return nbasign_run(&args);
}
