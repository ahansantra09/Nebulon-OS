/*
 * nbm-device-package - create an NBDE v1 device-bound NBM package.
 *
 * Host-only C17 tool. The NBM payload remains a normal NBEN v2 file;
 * only its per-package NBKM key file is wrapped to a TPM public key.
 */

#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/crypto.h>
#include <openssl/rsa.h>

#define NBKM_SIZE 114u
#define NBDE_HEADER_SIZE 64u
#define NBDE_WRAP_SIZE 384u

#pragma pack(push, 1)
typedef struct {
    char magic[4];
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

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put64(uint8_t *p, uint64_t v)
{
    unsigned i;
    for (i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (i * 8));
}

static int copy_file(FILE *out, const char *path, uint64_t *written)
{
    uint8_t buf[16384];
    size_t n;
    FILE *in = fopen(path, "rb");
    if (!in) return -1;
    *written = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) != 0) {
        if (fwrite(buf, 1, n, out) != n) { fclose(in); return -1; }
        *written += n;
    }
    if (ferror(in)) { fclose(in); return -1; }
    fclose(in);
    return 0;
}

static int run_encrypt(const char *tool, const char *key, const char *input,
                       const char *output)
{
    pid_t pid = fork();
    int status;
    if (pid < 0) return -1;
    if (pid == 0) {
        execl(tool, tool, "-key", key, input, output, (char *)NULL);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static int load_and_wrap(const char *pem, const uint8_t *plain, size_t plain_len,
                         uint8_t wrapped[NBDE_WRAP_SIZE], uint8_t id[16])
{
    FILE *f = fopen(pem, "rb");
    EVP_PKEY *key = NULL;
    EVP_PKEY_CTX *ctx = NULL;
    unsigned char *der = NULL;
    int der_len;
    size_t out_len = NBDE_WRAP_SIZE;
    int ok = -1;

    if (!f) return -1;
    key = PEM_read_PUBKEY(f, NULL, NULL, NULL);
    fclose(f);
    if (!key || EVP_PKEY_base_id(key) != EVP_PKEY_RSA ||
        EVP_PKEY_get_bits(key) != 3072) goto done;

    der_len = i2d_PUBKEY(key, &der);
    if (der_len <= 0 || !der) goto done;
    {
        uint8_t digest[SHA256_DIGEST_LENGTH];
        SHA256(der, (size_t)der_len, digest);
        memcpy(id, digest, 16);
        OPENSSL_cleanse(digest, sizeof(digest));
    }
    OPENSSL_free(der);
    der = NULL;

    ctx = EVP_PKEY_CTX_new(key, NULL);
    if (!ctx || EVP_PKEY_encrypt_init(ctx) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, EVP_sha256()) <= 0 ||
        EVP_PKEY_encrypt(ctx, wrapped, &out_len, plain, plain_len) <= 0 ||
        out_len != NBDE_WRAP_SIZE) goto done;
    ok = 0;
done:
    OPENSSL_free(der);
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(key);
    return ok;
}

static void usage(const char *p)
{
    fprintf(stderr,
        "Usage: %s --encrypt-tool <nbm-encrypt> --device-public-key <TPM-public.pem> "
        "--input <module.nbm> --output <module.nbde>\n", p);
}

int main(int argc, char **argv)
{
    const char *tool = NULL, *pub = NULL, *input = NULL, *output = NULL;
    char temp_template[] = "/tmp/neb-nbde-XXXXXX";
    char key_path[512], enc_path[512];
    uint8_t wrapped[NBDE_WRAP_SIZE], device_id[16], header[NBDE_HEADER_SIZE];
    NBKM_FILE keyfile;
    char *temp_dir;
    FILE *kf = NULL, *out = NULL, *enc = NULL;
    struct stat st;
    uint64_t payload_size = 0, copied = 0;
    uint8_t nben_header[64];
    int i, rc = 1;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--encrypt-tool") && i + 1 < argc) tool = argv[++i];
        else if (!strcmp(argv[i], "--device-public-key") && i + 1 < argc) pub = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc) output = argv[++i];
        else { usage(argv[0]); return 2; }
    }
    if (!tool || !pub || !input || !output) { usage(argv[0]); return 2; }
    if (stat(input, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size < 4 || strcmp(input + (strlen(input) > 4 ? strlen(input)-4 : 0), ".nbm")) {
        fprintf(stderr, "error: input must be a regular .nbm file\n");
        return 1;
    }

    temp_dir = mkdtemp(temp_template);
    if (!temp_dir) { perror("mkdtemp"); return 1; }
    if (snprintf(key_path, sizeof(key_path), "%s/key.nbkm", temp_dir) >= (int)sizeof(key_path) ||
        snprintf(enc_path, sizeof(enc_path), "%s/payload.nben", temp_dir) >= (int)sizeof(enc_path))
        goto cleanup;

    memset(&keyfile, 0, sizeof(keyfile));
    memcpy(keyfile.magic, "NBKM", 4);
    keyfile.version = 1;
    keyfile.algorithm = 1;
    keyfile.key_size = 32;
    if (RAND_bytes(keyfile.master_key, sizeof(keyfile.master_key)) != 1 ||
        RAND_bytes(keyfile.salt, sizeof(keyfile.salt)) != 1) {
        fprintf(stderr, "error: secure random generation failed\n");
        goto cleanup;
    }
    {
        uint8_t digest[SHA256_DIGEST_LENGTH];
        SHA256(keyfile.master_key, sizeof(keyfile.master_key), digest);
        memcpy(keyfile.key_id, digest, 8);
        OPENSSL_cleanse(digest, sizeof(digest));
    }
    kf = fopen(key_path, "wb");
    if (!kf || fchmod(fileno(kf), 0600) != 0 ||
        fwrite(&keyfile, 1, sizeof(keyfile), kf) != sizeof(keyfile) ||
        fclose(kf) != 0) {
        kf = NULL;
        fprintf(stderr, "error: cannot safely create temporary NBKM key\n");
        goto cleanup;
    }
    kf = NULL;

    if (run_encrypt(tool, key_path, input, enc_path) != 0) {
        fprintf(stderr, "error: nbm-encrypt failed\n");
        goto cleanup;
    }
    enc = fopen(enc_path, "rb");
    if (!enc || fread(nben_header, 1, sizeof(nben_header), enc) != sizeof(nben_header) ||
        memcmp(nben_header, "NBEN", 4) != 0 ||
        nben_header[4] != 2 || nben_header[5] != 0 ||
        nben_header[6] != 1 || nben_header[7] != 0) {
        fprintf(stderr, "error: produced payload is not NBEN v2 AES-256-GCM\n");
        goto cleanup;
    }
    if (fstat(fileno(enc), &st) != 0 || st.st_size < 80) goto cleanup;
    payload_size = (uint64_t)st.st_size;
    fclose(enc);
    enc = NULL;

    if (load_and_wrap(pub, (const uint8_t *)&keyfile, sizeof(keyfile),
                      wrapped, device_id) != 0) {
        fprintf(stderr, "error: expected a TPM RSA-3072 public key; OAEP wrap failed\n");
        goto cleanup;
    }

    memset(header, 0, sizeof(header));
    memcpy(header, "NBDE", 4);
    put16(header + 4, 1);
    put16(header + 6, 1);
    put16(header + 8, 1);
    put16(header + 10, NBDE_HEADER_SIZE);
    memcpy(header + 12, device_id, sizeof(device_id));
    put16(header + 28, NBDE_WRAP_SIZE);
    put64(header + 32, payload_size);

    out = fopen(output, "wb");
    if (!out || fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
        fwrite(wrapped, 1, sizeof(wrapped), out) != sizeof(wrapped) ||
        copy_file(out, enc_path, &copied) != 0 || copied != payload_size ||
        fflush(out) != 0 || fclose(out) != 0) {
        out = NULL;
        fprintf(stderr, "error: failed writing NBDE package\n");
        goto cleanup;
    }
    out = NULL;
    printf("NBDE v1 package created: %s (device key id ", output);
    for (i = 0; i < 16; ++i) printf("%02x", device_id[i]);
    printf(")\n");
    rc = 0;

cleanup:
    if (kf) fclose(kf);
    if (enc) fclose(enc);
    if (out) fclose(out);
    OPENSSL_cleanse(&keyfile, sizeof(keyfile));
    OPENSSL_cleanse(wrapped, sizeof(wrapped));
    OPENSSL_cleanse(device_id, sizeof(device_id));
    unlink(key_path);
    unlink(enc_path);
    rmdir(temp_dir);
    return rc;
}
