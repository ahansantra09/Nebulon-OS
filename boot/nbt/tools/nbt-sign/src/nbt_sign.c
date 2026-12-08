/*
 * nbt_sign.c - nbt-sign entry point.
 *
 * nbt-sign signs Nebulon Boot Tables only.  It links:
 *   - the host signing library (neb_sign.c) for the Ed25519 primitive
 *   - libnbt.a                  for NBT structural validation
 *   - the boot/key-management nbt keygen objects (-keygen mode)
 *   - OpenSSL                   for Ed25519 + SHA-256
 *
 * It never signs .nbm, NCFG or EFI images, and it never encrypts.
 */

#include "cli.h"
#include "sign.h"
#include "pem.h"

#include <stdio.h>


int
main(int argc, char **argv)
{
    NBTSIGN_ARGS args;
    int parsed;

    parsed = nbtsign_parse(argc, argv, &args);

    if (parsed == NBT_PARSE_HELP) {
        nbtsign_usage(argv[0]);
        return 0;
    }

    if (parsed != NBT_PARSE_OK) {
        nbtsign_usage(argv[0]);
        return 1;
    }

    if (args.keygen != NULL) {
        return neb_pem_generate_keypair(args.keygen, "boot/nbt/security/src/neb_verify.c (NBT_TRUSTED_PUBKEY)") == 0 ? 0 : 1;
    }

    return nbtsign_run(&args);
}
