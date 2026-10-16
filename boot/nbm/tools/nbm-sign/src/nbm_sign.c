/*
 * nbm_sign.c - nbm-sign entry point.
 *
 * nbm-sign signs Nebulon Binary Modules only.  It links:
 *   - the host signing library (neb_sign.c) for the Ed25519 primitive
 *   - libnbm.a                 for NBM structural validation
 *   - OpenSSL                  for Ed25519 + SHA-256
 *
 * It never signs NBT, NCFG, NVTX or EFI images, and it never encrypts.
 */

#include "cli.h"
#include "sign.h"
#include "keygen.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NBMSIGN_ARGS args;
    int parsed;

    parsed = nbmsign_parse(argc, argv, &args);

    if (parsed == NBM_PARSE_HELP) {
        nbmsign_usage(argv[0]);
        return 0;
    }

    if (parsed != NBM_PARSE_OK) {
        nbmsign_usage(argv[0]);
        return 1;
    }

    if (args.keygen != NULL) {
        return nbmsign_keygen(args.keygen);
    }

    return nbmsign_run(&args);
}
