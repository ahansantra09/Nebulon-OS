/*
 * keyfile.h - see common/include/host/keyfile.h
 * keyfile.c - shared master-key loading for nbm-encrypt / nbm-decrypt.
 *
 * Loads the NBKM master key file produced by `nbm-encrypt -keygen`
 * (or checked into boot/key-management/encryption/nbm/keys/encryption.key), initialises
 * the AES-256-GCM context with its HKDF salt and zeroes the raw key
 * material as soon as the context is built.
 */

#include "keyfile.h"

#include <stdio.h>
#include <string.h>

#include <openssl/crypto.h>


int
neb_host_key_open(NEB_ENC_CTX *ctx, const char *keyfile,
                  int verbose, int dry_run)
{
    uint8_t master_key[32];
    uint8_t salt[32];

    if (ctx == NULL || keyfile == NULL) {
        fprintf(stderr, "error: internal: key_open called with NULL\n");
        return -1;
    }

    if (neb_enc_keyfile_load(master_key, salt, keyfile) != 0) {
        fprintf(stderr, "error: cannot load master key '%s'\n", keyfile);
        return -1;
    }

    neb_enc_init_with_salt(ctx, master_key, salt);

    /* The context owns the only remaining copy of the key material. */
    OPENSSL_cleanse(master_key, sizeof(master_key));

    ctx->verbose = verbose;
    ctx->dry_run = dry_run;

    return 0;
}


void
neb_host_key_id_hex(const NEB_ENC_CTX *ctx, char *out)
{
    static const char hex[] = "0123456789abcdef";
    int i;

    if (ctx == NULL || out == NULL) {
        return;
    }

    for (i = 0; i < 8; i++) {
        out[i * 2]     = hex[(ctx->key_id[i] >> 4) & 0x0f];
        out[i * 2 + 1] = hex[ctx->key_id[i] & 0x0f];
    }
    out[16] = '\0';
}
