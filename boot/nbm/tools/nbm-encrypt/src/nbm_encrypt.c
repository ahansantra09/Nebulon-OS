/*
 * nbm_encrypt.c - nbm-encrypt entry point.
 *
 * nbm-encrypt encrypts Nebulon Binary Modules only.  It links:
 *   - the host encryption library (neb_encryption.c) for AES-256-GCM
 *   - shared host helpers (hostfile/keyfile)
 *   - OpenSSL
 *
 * It never signs, and it never encrypts NBT/NCFG/NVTX/EFI images.
 */

#include "cli.h"
#include "encrypt.h"
#include "keygen.h"

#include <stdio.h>


int
nbm_cmd_encrypt(int argc, char **argv)
{
    NBMENCRYPT_ARGS args;
    int parsed;

    parsed = nbmencrypt_parse(argc, argv, &args);

    if (parsed == NBM_PARSE_HELP) {
        nbmencrypt_usage(argv[0]);
        return 0;
    }

    if (parsed != NBM_PARSE_OK) {
        nbmencrypt_usage(argv[0]);
        return 1;
    }

    if (args.keygen != NULL) {
        return nbmencrypt_keygen(args.keygen);
    }

    return nbmencrypt_run(&args);
}
