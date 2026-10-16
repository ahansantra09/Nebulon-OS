/*
 * nbkm_keyfile.c - NBKM master key file management, part of
 * boot/key-management/encryption/nbm.
 *
 * The management half of the key: generating the 112-byte NBKM file
 * that `nbm-encrypt -keygen` writes.  This is the only place a
 * master key is ever *created* - boot/nbm/tools never generates key
 * material.
 *
 * The run-time reader (neb_enc_keyfile_load) stays in
 * boot/nbm/tools/common: that is what nbm-encrypt / nbm-decrypt
 * open key files with.
 */

#include "nbkm_keyfile.h"

#include "neb_encryption.h"     /* NEB_ENC_KEYFILE layout, key id */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>          /* chmod() */

#include <openssl/rand.h>

int
neb_enc_keyfile_generate_random(uint8_t master_key_out[32])
{
    if (RAND_bytes(master_key_out, 32) != 1) {
        fprintf(stderr, "neb_enc: failed to generate random key\n");
        return -1;
    }
    return 0;
}

int
neb_enc_keyfile_generate(
    const char *keyfile_path,
    const uint8_t master_key[32])
{
    if (!keyfile_path || !master_key)
        return -1;

    NEB_ENC_KEYFILE kf;
    memset(&kf, 0, sizeof(kf));

    memcpy(kf.magic, NEB_ENC_KEYFILE_MAGIC, 4);
    kf.version = NEB_ENC_KEYFILE_VERSION;
    kf.algorithm = NEB_ENC_ALG_AES_256_GCM;
    kf.key_size = 32;

    /* Generate salt and key ID */
    RAND_bytes(kf.salt, 32);
    neb_enc_compute_key_id(master_key, 32, kf.key_id);

    /* Plaintext key file: master key stored as-is, tag and reserved
     * fields zero-filled. */
    memcpy(kf.master_key, master_key, 32);
    memset(kf.tag, 0, 16);

    FILE *f = fopen(keyfile_path, "wb");
    if (!f) {
        fprintf(stderr, "neb_enc: cannot create keyfile '%s'\n", keyfile_path);
        return -1;
    }

    if (fwrite(&kf, 1, sizeof(kf), f) != sizeof(kf)) {
        fprintf(stderr, "neb_enc: write error on keyfile\n");
        fclose(f);
        return -1;
    }

    fclose(f);

    if (chmod(keyfile_path, 0600) != 0) {
        fprintf(stderr, "neb_enc: warning: cannot set permissions on keyfile\n");
    }

    return 0;
}

