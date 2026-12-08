#define _POSIX_C_SOURCE 200809L
/*
 * nbkm_keyfile.c - NBKM master key file management, part of
 * boot/key-management/encryption/nbm.
 *
 * The management half of the key: generating the 114-byte NBKM file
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
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <openssl/rand.h>
#include <openssl/crypto.h>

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

    if (RAND_bytes(kf.salt, sizeof(kf.salt)) != 1) {
        OPENSSL_cleanse(&kf, sizeof(kf));
        fprintf(stderr, "neb_enc: secure salt generation failed\n");
        return -1;
    }
    neb_enc_compute_key_id(master_key, 32, kf.key_id);
    memcpy(kf.master_key, master_key, 32);

    /* Create with O_EXCL and mode 0600; never overwrite a previous key. */
    int fd = open(keyfile_path, O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
    if (fd < 0) {
        OPENSSL_cleanse(&kf, sizeof(kf));
        fprintf(stderr, "neb_enc: cannot create keyfile '%s' (already exists or inaccessible)\n",
                keyfile_path);
        return -1;
    }

    FILE *f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        unlink(keyfile_path);
        OPENSSL_cleanse(&kf, sizeof(kf));
        return -1;
    }

    int rc = -1;
    int write_ok = fwrite(&kf, 1, sizeof(kf), f) == sizeof(kf);
    if (write_ok)
        write_ok = fflush(f) == 0;
    if (write_ok)
        write_ok = fsync(fileno(f)) == 0;
    int close_ok = fclose(f) == 0;
    f = NULL;
    if (write_ok && close_ok) {
        rc = 0;
    } else {
        unlink(keyfile_path);
    }

    OPENSSL_cleanse(&kf, sizeof(kf));
    return rc;
}
