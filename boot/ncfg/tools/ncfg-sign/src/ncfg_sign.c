/*
 * ncfg_sign.c - ncfg-sign entry point.
 *
 * ncfg-sign signs Nebulon Configurations only.  It links:
 *   - the host signing library (neb_sign.c) for the Ed25519 primitive
 *   - libncfg.a                  for NCFG structural validation + CRC
 *   - the boot/key-management ncfg keygen objects (-keygen mode)
 *   - OpenSSL                   for Ed25519 + SHA-256
 *
 * It never signs .nbm or .nbt images, and it never encrypts.
 */

#include "cli.h"
#include "sign.h"
#include "keygen.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NCFGSIGN_ARGS args;
    int parsed;

    parsed = ncfgsign_parse(argc, argv, &args);

    if (parsed == NCFG_PARSE_HELP) {
        ncfgsign_usage(argv[0]);
        return 0;
    }

    if (parsed != NCFG_PARSE_OK) {
        ncfgsign_usage(argv[0]);
        return 1;
    }

    if (args.keygen != NULL) {
        return ncfgsign_keygen(args.keygen);
    }

    return ncfgsign_run(&args);
}
