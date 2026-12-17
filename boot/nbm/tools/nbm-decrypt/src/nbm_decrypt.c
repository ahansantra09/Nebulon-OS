/*
 * nbm_decrypt.c - nbm-decrypt entry point.
 *
 * nbm-decrypt decrypts *.nbm.enc images only.  It links:
 *   - the host encryption library (neb_encryption.c) for AES-256-GCM
 *   - shared host helpers (hostfile/keyfile)
 *   - OpenSSL
 *
 * It never signs and never encrypts - decryption is the only
 * direction this binary can move.
 */

#include "cli.h"
#include "decrypt.h"

#include <stdio.h>


int
nbm_cmd_decrypt(int argc, char **argv)
{
    NBMDECRYPT_ARGS args;
    int parsed;

    parsed = nbmdecrypt_parse(argc, argv, &args);

    if (parsed == NBM_PARSE_HELP) {
        nbmdecrypt_usage(argv[0]);
        return 0;
    }

    if (parsed != NBM_PARSE_OK) {
        nbmdecrypt_usage(argv[0]);
        return 1;
    }

    return nbmdecrypt_run(&args);
}
