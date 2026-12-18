#define _POSIX_C_SOURCE 200809L
#include "nbde_host.h"
#include "neb_encryption.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/sha.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NBKM_FILE_SIZE 114u
#pragma pack(push, 1)
typedef struct {
    uint8_t magic[4];
    uint16_t version;
    uint16_t algorithm;
    uint16_t key_size;
    uint8_t key_id[8];
    uint8_t salt[32];
    uint8_t master_key[32];
    uint8_t tag[16];
    uint8_t reserved[16];
} NBKM_FILE;
#pragma pack(pop)
_Static_assert(sizeof(NBKM_FILE) == NBKM_FILE_SIZE, "NBKM v1 must be 114 bytes");

static int all_zero(const uint8_t *p, size_t n)
{
    uint8_t value = 0;
    size_t i;
    for (i = 0; i < n; ++i) value |= p[i];
    return value == 0;
}

static int read_keyfile(const char *path, NBKM_FILE *key)
{
    FILE *f = fopen(path, "rb");
    uint8_t extra;
    uint8_t digest[SHA256_DIGEST_LENGTH];
    int ok = -1;

    if (f == NULL) return -1;
    if (fread(key, 1, sizeof(*key), f) != sizeof(*key)) goto done;
    if (fread(&extra, 1, 1, f) != 0 || ferror(f)) goto done;
    if (memcmp(key->magic, "NBKM", 4) != 0 || key->version != 1 ||
        key->algorithm != 1 || key->key_size != 32 ||
        !all_zero(key->salt, sizeof(key->salt)) ||
        !all_zero(key->tag, sizeof(key->tag)) ||
        !all_zero(key->reserved, sizeof(key->reserved))) goto done;
    if (SHA256(key->master_key, sizeof(key->master_key), digest) == NULL ||
        memcmp(digest, key->key_id, sizeof(key->key_id)) != 0) goto done;
    ok = 0;
done:
    OPENSSL_cleanse(digest, sizeof(digest));
    fclose(f);
    return ok;
}

static int wrap_key(const char *pem_path, const NBKM_FILE *key,
                    uint8_t wrapped[NEB_NBDE_WRAPPED_KEY_SIZE],
                    uint8_t device_id[16])
{
    FILE *f = fopen(pem_path, "rb");
    EVP_PKEY *pub = NULL;
    EVP_PKEY_CTX *ctx = NULL;
    unsigned char *der = NULL;
    int der_size;
    size_t wrapped_size = NEB_NBDE_WRAPPED_KEY_SIZE;
    uint8_t digest[SHA256_DIGEST_LENGTH];
    int rc = -1;

    if (f == NULL) return -1;
    pub = PEM_read_PUBKEY(f, NULL, NULL, NULL);
    fclose(f);
    if (pub == NULL || EVP_PKEY_base_id(pub) != EVP_PKEY_RSA ||
        EVP_PKEY_get_bits(pub) != 3072) goto done;

    der_size = i2d_PUBKEY(pub, &der);
    if (der_size <= 0 || der == NULL) goto done;
    if (SHA256(der, (size_t)der_size, digest) == NULL) goto done;
    memcpy(device_id, digest, 16);
    OPENSSL_cleanse(digest, sizeof(digest));
    OPENSSL_free(der);
    der = NULL;

    ctx = EVP_PKEY_CTX_new(pub, NULL);
    if (ctx == NULL || EVP_PKEY_encrypt_init(ctx) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, EVP_sha256()) <= 0 ||
        EVP_PKEY_encrypt(ctx, wrapped, &wrapped_size,
                         (const uint8_t *)key, sizeof(*key)) <= 0 ||
        wrapped_size != NEB_NBDE_WRAPPED_KEY_SIZE) goto done;
    rc = 0;
done:
    OPENSSL_cleanse(digest, sizeof(digest));
    OPENSSL_free(der);
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(pub);
    return rc;
}

static int validate_payload(const char *path, uint16_t expected_type,
                            uint64_t *payload_size)
{
    uint8_t header[NEB_ENC_HEADER_SIZE];
    struct stat st;
    FILE *f = fopen(path, "rb");
    int rc = -1;

    if (f == NULL) return -1;
    if (fread(header, 1, sizeof(header), f) != sizeof(header) ||
        fstat(fileno(f), &st) != 0 ||
        st.st_size < (off_t)(NEB_ENC_HEADER_SIZE + NEB_ENC_TAG_SIZE))
        goto done;
    if (memcmp(header, NEB_ENC_MAGIC, 4) != 0 ||
        header[4] != NEB_ENC_VERSION || header[5] != 0 ||
        header[6] != NEB_ENC_ALG_AES_256_GCM || header[7] != 0 ||
        header[38] != (uint8_t)expected_type || header[39] != 0 ||
        (header[40] & NEB_ENC_FLAG_SIGNED) == 0 ||
        header[41] != 0)
        goto done;
    *payload_size = (uint64_t)st.st_size;
    rc = 0;
done:
    fclose(f);
    return rc;
}

static int append_file(FILE *out, const char *path, uint64_t expected)
{
    uint8_t buffer[16384];
    uint64_t total = 0;
    size_t count;
    FILE *in = fopen(path, "rb");

    if (in == NULL) return -1;
    while ((count = fread(buffer, 1, sizeof(buffer), in)) != 0) {
        if (fwrite(buffer, 1, count, out) != count) {
            fclose(in);
            return -1;
        }
        total += count;
    }
    if (ferror(in) || total != expected) {
        fclose(in);
        return -1;
    }
    fclose(in);
    return 0;
}

static int write_package(const char *path, const uint8_t header[NEB_NBDE_HEADER_SIZE],
                         const uint8_t wrapped[NEB_NBDE_WRAPPED_KEY_SIZE],
                         const char *payload, uint64_t payload_size)
{
    size_t path_size = strlen(path) + 16;
    char *temporary = malloc(path_size);
    int fd = -1;
    FILE *out = NULL;
    int rc = -1;

    if (temporary == NULL) return -1;
    if (snprintf(temporary, path_size, "%s.tmp.XXXXXX", path) >= (int)path_size)
        goto done;
    fd = mkstemp(temporary);
    if (fd < 0) goto done;
    out = fdopen(fd, "wb");
    if (out == NULL) {
        close(fd);
        fd = -1;
        goto done;
    }
    fd = -1;
    if (fwrite(header, 1, NEB_NBDE_HEADER_SIZE, out) != NEB_NBDE_HEADER_SIZE ||
        fwrite(wrapped, 1, NEB_NBDE_WRAPPED_KEY_SIZE, out) != NEB_NBDE_WRAPPED_KEY_SIZE ||
        append_file(out, payload, payload_size) != 0 ||
        fflush(out) != 0 || fsync(fileno(out)) != 0)
        goto done;
    if (fclose(out) != 0) {
        out = NULL;
        goto done;
    }
    out = NULL;
    if (rename(temporary, path) != 0) goto done;
    rc = 0;
done:
    if (out != NULL) fclose(out);
    if (fd >= 0) close(fd);
    if (rc != 0) unlink(temporary);
    free(temporary);
    return rc;
}

int neb_nbde_host_build_file(const char *payload_nben,
                             const char *nbkm_keyfile,
                             const char *device_public_key,
                             const char *output_nbde,
                             uint16_t expected_artifact_type)
{
    NBKM_FILE key;
    uint8_t header[NEB_NBDE_HEADER_SIZE] = {0};
    uint8_t wrapped[NEB_NBDE_WRAPPED_KEY_SIZE] = {0};
    uint8_t device_id[16] = {0};
    uint64_t payload_size = 0;
    int rc = -1;

    memset(&key, 0, sizeof(key));
    if (payload_nben == NULL || nbkm_keyfile == NULL ||
        device_public_key == NULL || output_nbde == NULL ||
        (expected_artifact_type != NEB_NBDE_TYPE_NBM &&
         expected_artifact_type != NEB_NBDE_TYPE_EFI))
        goto done;
    if (read_keyfile(nbkm_keyfile, &key) != 0) {
        fprintf(stderr, "NBDE: invalid NBKM v1 key file\n");
        goto done;
    }
    if (validate_payload(payload_nben, expected_artifact_type, &payload_size) != 0) {
        fprintf(stderr, "NBDE: NBEN payload type does not match this command\n");
        goto done;
    }
    if (wrap_key(device_public_key, &key, wrapped, device_id) != 0) {
        fprintf(stderr, "NBDE: RSA-3072 OAEP-SHA256 key wrapping failed\n");
        goto done;
    }
    if (neb_nbde_header_init(header, expected_artifact_type,
                             device_id, payload_size) != 0 ||
        write_package(output_nbde, header, wrapped,
                      payload_nben, payload_size) != 0) {
        fprintf(stderr, "NBDE: package creation failed\n");
        goto done;
    }
    printf("NBDE v1 package created: %s (type=%s, payload=%llu bytes)\n",
           output_nbde,
           expected_artifact_type == NEB_NBDE_TYPE_NBM ? "nbm" : "efi",
           (unsigned long long)payload_size);
    rc = 0;
done:
    OPENSSL_cleanse(&key, sizeof(key));
    OPENSSL_cleanse(header, sizeof(header));
    OPENSSL_cleanse(wrapped, sizeof(wrapped));
    OPENSSL_cleanse(device_id, sizeof(device_id));
    return rc;
}
