/*
 * keygen.c - master-key generation for the .nbm encryption format.
 *
 * Lives under boot/key-management/encryption/nbm/, beside the key it
 * produces: keys are managed per file format, so this folder owns the
 * one AES-256 master key every .nbm is encrypted with.  boot/nbm/tools
 * holds no key material and no keygen code - nbm-encrypt links this
 * object and exposes it as `-keygen`.
 *
 * Produces an NBKM key file: 114 bytes holding a random AES-256
 * master key together with its HKDF salt and key id. The key id lets
 * an operator tell which master key a .nbm.enc was produced with
 * without exposing the key itself.
 */

#include "keygen.h"
#include "nbkm_keyfile.h"

#include "neb_encryption.h"

#include <stdio.h>

#include <openssl/crypto.h>


int
nbmencrypt_keygen(const char *keyfile)
{
    static const char hex[] = "0123456789abcdef";
    uint8_t master_key[32];
    uint8_t key_id[8];
    char id_hex[17];
    int i;

    if (neb_enc_keyfile_generate_random(master_key) != 0) {
        fprintf(stderr, "error: cannot generate a random master key\n");
        return 1;
    }

    if (neb_enc_keyfile_generate(keyfile, master_key) != 0) {
        fprintf(stderr, "error: cannot write key file '%s'\n", keyfile);
        OPENSSL_cleanse(master_key, sizeof(master_key));
        return 1;
    }

    neb_enc_compute_key_id(master_key, sizeof(master_key), key_id);
    OPENSSL_cleanse(master_key, sizeof(master_key));

    for (i = 0; i < 8; i++) {
        id_hex[i * 2]     = hex[(key_id[i] >> 4) & 0x0f];
        id_hex[i * 2 + 1] = hex[key_id[i] & 0x0f];
    }
    id_hex[16] = '\0';

    printf("generated master key: %s\n", keyfile);
    printf("key_id: %s\n", id_hex);
    printf("note: images encrypted with this key only decrypt with it;\n"
           "      the bootloader's embedded master key is the one in\n"
           "      boot/nbm/encryption/include/neb_enc_key.h - keep the\n"
           "      two in sync or keep them separate on purpose.\n");

    return 0;
}
