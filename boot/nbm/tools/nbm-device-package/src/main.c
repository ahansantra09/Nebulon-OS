/*
 * nbm-device-package - create NBDE v1 device-bound NBM or EFI packages.
 *
 * Host-only C17 tool. NBEN v2 remains the authenticated payload format;
 * NBDE wraps the 114-byte NBKM keyfile to a TPM-resident RSA-3072 key.
 *
 * Modes:
 *   NBM: --encrypt-tool TOOL --input module.nbm
 *        Generates a fresh NBKM and creates the NBEN payload.
 *   EFI: --payload-nben stage2.nben --keyfile stage2.nbkm
 *        Wraps an NBEN EFI payload already produced by efi-pack.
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
#define NBDE_TYPE_NBM 1u
#define NBDE_TYPE_EFI 2u
#define NBEN_HEADER_SIZE 64u
#define NBEN_TAG_SIZE 16u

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

_Static_assert(sizeof(NBKM_FILE) == NBKM_SIZE, "NBKM v1 must be 114 bytes");

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put64(uint8_t *p, uint64_t v)
{
    unsigned i;
    for (i = 0; i < 8; ++i)
        p[i] = (uint8_t)(v >> (i * 8));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static int all_zero(const uint8_t *p, size_t n)
{
    size_t i;
    uint8_t acc = 0;
    for (i = 0; i < n; ++i)
        acc |= p[i];
    return acc == 0;
}

static int read_keyfile(const char *path, NBKM_FILE *keyfile)
{
    FILE *f = fopen(path, "rb");
    uint8_t extra;
    uint8_t digest[SHA256_DIGEST_LENGTH];
    int ok = -1;

    if (!f)
        return -1;
    if (fread(keyfile, 1, sizeof(*keyfile), f) != sizeof(*keyfile))
        goto done;
    if (fread(&extra, 1, 1, f) != 0)
        goto done;
    if (ferror(f))
        goto done;
    if (memcmp(keyfile->magic, "NBKM", 4) != 0 ||
        keyfile->version != 1 || keyfile->algorithm != 1 ||
        keyfile->key_size != 32 ||
        !all_zero(keyfile->tag, sizeof(keyfile->tag)) ||
        !all_zero(keyfile->reserved, sizeof(keyfile->reserved)))
        goto done;
    SHA256(keyfile->master_key, sizeof(keyfile->master_key), digest);
    if (memcmp(digest, keyfile->key_id, sizeof(keyfile->key_id)) != 0)
        goto done;
    ok = 0;
done:
    OPENSSL_cleanse(digest, sizeof(digest));
    fclose(f);
    return ok;
}

static int write_keyfile(const char *path, const NBKM_FILE *keyfile)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    size_t done = 0;
    const uint8_t *p = (const uint8_t *)keyfile;
    if (fd < 0)
        return -1;
    while (done < sizeof(*keyfile)) {
        ssize_t n = write(fd, p + done, sizeof(*keyfile) - done);
        if (n <= 0) {
            close(fd);
            unlink(path);
            return -1;
        }
        done += (size_t)n;
    }
    if (fsync(fd) != 0 || close(fd) != 0) {
        unlink(path);
        return -1;
    }
    return 0;
}

static int copy_file(FILE *out, const char *path, uint64_t *written)
{
    uint8_t buf[16384];
    size_t n;
    FILE *in = fopen(path, "rb");
    if (!in)
        return -1;
    *written = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) != 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            return -1;
        }
        *written += n;
    }
    if (ferror(in)) {
        fclose(in);
        return -1;
    }
    fclose(in);
    return 0;
}

static int run_encrypt(const char *tool, const char *key,
                       const char *input, const char *output)
{
    pid_t pid = fork();
    int status;
    if (pid < 0)
        return -1;
    if (pid == 0) {
        execl(tool, tool, "encrypt", "-key", key, input, output, (char *)NULL);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static int generate_keyfile(NBKM_FILE *keyfile)
{
    uint8_t digest[SHA256_DIGEST_LENGTH];
    memset(keyfile, 0, sizeof(*keyfile));
    memcpy(keyfile->magic, "NBKM", 4);
    keyfile->version = 1;
    keyfile->algorithm = 1;
    keyfile->key_size = 32;
    if (RAND_bytes(keyfile->master_key, sizeof(keyfile->master_key)) != 1 ||
        RAND_bytes(keyfile->salt, sizeof(keyfile->salt)) != 1)
        return -1;
    SHA256(keyfile->master_key, sizeof(keyfile->master_key), digest);
    memcpy(keyfile->key_id, digest, sizeof(keyfile->key_id));
    OPENSSL_cleanse(digest, sizeof(digest));
    return 0;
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

    if (!f)
        return -1;
    key = PEM_read_PUBKEY(f, NULL, NULL, NULL);
    fclose(f);
    if (!key || EVP_PKEY_base_id(key) != EVP_PKEY_RSA ||
        EVP_PKEY_get_bits(key) != 3072)
        goto done;

    der_len = i2d_PUBKEY(key, &der);
    if (der_len <= 0 || !der)
        goto done;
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
        out_len != NBDE_WRAP_SIZE)
        goto done;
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
        "NBM mode: %s --encrypt-tool <nbm> --input <module.nbm> "
        "--device-public-key <TPM-public.pem> --output <module.nbde>\n"
        "EFI mode: %s --payload-nben <stage2.nben> --keyfile <stage2.nbkm> "
        "--artifact-type efi --device-public-key <TPM-public.pem> "
        "--output <stage2.nbde>\n", p, p);
}

int main(int argc, char **argv)
{
    const char *tool = NULL, *pub = NULL, *input = NULL, *output = NULL;
    const char *payload = NULL, *keyfile_path = NULL;
    uint16_t artifact_type = NBDE_TYPE_NBM;
    char temp_template[] = "/tmp/neb-nbde-XXXXXX";
    char key_path[512], enc_path[512];
    uint8_t wrapped[NBDE_WRAP_SIZE], device_id[16], header[NBDE_HEADER_SIZE];
    NBKM_FILE keyfile;
    char *temp_dir = NULL;
    FILE *kf = NULL, *out = NULL, *enc = NULL;
    struct stat st;
    uint64_t payload_size = 0, copied = 0;
    uint8_t nben_header[NBEN_HEADER_SIZE];
    int i, generated_key = 0, rc = 1;

    memset(&keyfile, 0, sizeof(keyfile));
    memset(wrapped, 0, sizeof(wrapped));
    memset(device_id, 0, sizeof(device_id));
    memset(header, 0, sizeof(header));

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--encrypt-tool") && i + 1 < argc)
            tool = argv[++i];
        else if (!strcmp(argv[i], "--device-public-key") && i + 1 < argc)
            pub = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc)
            input = argv[++i];
        else if (!strcmp(argv[i], "--payload-nben") && i + 1 < argc)
            payload = argv[++i];
        else if (!strcmp(argv[i], "--keyfile") && i + 1 < argc)
            keyfile_path = argv[++i];
        else if (!strcmp(argv[i], "--artifact-type") && i + 1 < argc) {
            const char *t = argv[++i];
            if (!strcmp(t, "nbm"))
                artifact_type = NBDE_TYPE_NBM;
            else if (!strcmp(t, "efi"))
                artifact_type = NBDE_TYPE_EFI;
            else {
                usage(argv[0]);
                return 2;
            }
        }
        else if (!strcmp(argv[i], "--output") && i + 1 < argc)
            output = argv[++i];
        else {
            usage(argv[0]);
            return 2;
        }
    }

    if (!pub || !output ||
        (input && (payload || keyfile_path || !tool || artifact_type != NBDE_TYPE_NBM)) ||
        (!input && (!payload || !keyfile_path || tool)) ||
        (artifact_type == NBDE_TYPE_EFI && input) ||
        (artifact_type == NBDE_TYPE_NBM && !input)) {
        usage(argv[0]);
        return 2;
    }

    temp_dir = mkdtemp(temp_template);
    if (!temp_dir) {
        perror("mkdtemp");
        return 1;
    }
    if (snprintf(key_path, sizeof(key_path), "%s/key.nbkm", temp_dir) >= (int)sizeof(key_path) ||
        snprintf(enc_path, sizeof(enc_path), "%s/payload.nben", temp_dir) >= (int)sizeof(enc_path))
        goto cleanup;

    if (input) {
        if (stat(input, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size < 4 || strcmp(input + (strlen(input) > 4 ? strlen(input)-4 : 0), ".nbm")) {
            fprintf(stderr, "error: NBM input must be a regular .nbm file\n");
            goto cleanup;
        }
        if (generate_keyfile(&keyfile) != 0 || write_keyfile(key_path, &keyfile) != 0) {
            fprintf(stderr, "error: cannot safely generate temporary NBKM key\n");
            goto cleanup;
        }
        generated_key = 1;
        if (run_encrypt(tool, key_path, input, enc_path) != 0) {
            fprintf(stderr, "error: nbm encrypt failed\n");
            goto cleanup;
        }
        payload = enc_path;
    } else {
        if (stat(payload, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size < NBEN_HEADER_SIZE + NBEN_TAG_SIZE) {
            fprintf(stderr, "error: NBEN payload is missing or too small\n");
            goto cleanup;
        }
        if (read_keyfile(keyfile_path, &keyfile) != 0) {
            fprintf(stderr, "error: invalid NBKM v1 keyfile\n");
            goto cleanup;
        }
    }

    enc = fopen(payload, "rb");
    if (!enc || fread(nben_header, 1, sizeof(nben_header), enc) != sizeof(nben_header) ||
        memcmp(nben_header, "NBEN", 4) != 0 ||
        get16(nben_header + 4) != 2 || get16(nben_header + 6) != 1 ||
        get16(nben_header + 38) != artifact_type ||
        get16(nben_header + 36) != NBEN_TAG_SIZE ||
        get16(nben_header + 40) != 1) {
        fprintf(stderr, "error: payload is not a signed NBEN v2 artifact of requested type\n");
        goto cleanup;
    }
    if (fstat(fileno(enc), &st) != 0 || st.st_size < NBEN_HEADER_SIZE + NBEN_TAG_SIZE)
        goto cleanup;
    payload_size = (uint64_t)st.st_size;
    fclose(enc);
    enc = NULL;

    if (load_and_wrap(pub, (const uint8_t *)&keyfile, sizeof(keyfile),
                      wrapped, device_id) != 0) {
        fprintf(stderr, "error: expected a TPM RSA-3072 public key; OAEP wrap failed\n");
        goto cleanup;
    }

    memcpy(header, "NBDE", 4);
    put16(header + 4, 1);
    put16(header + 6, 1);
    put16(header + 8, artifact_type);
    put16(header + 10, NBDE_HEADER_SIZE);
    memcpy(header + 12, device_id, sizeof(device_id));
    put16(header + 28, NBDE_WRAP_SIZE);
    put64(header + 32, payload_size);

    out = fopen(output, "wb");
    if (!out || fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
        fwrite(wrapped, 1, sizeof(wrapped), out) != sizeof(wrapped) ||
        copy_file(out, payload, &copied) != 0 || copied != payload_size ||
        fflush(out) != 0 || fclose(out) != 0) {
        out = NULL;
        fprintf(stderr, "error: failed writing NBDE package\n");
        goto cleanup;
    }
    out = NULL;

    printf("NBDE v1 type %u package created: %s (device key id ", artifact_type, output);
    for (i = 0; i < 16; ++i)
        printf("%02x", device_id[i]);
    printf(")\n");
    rc = 0;

cleanup:
    if (kf)
        fclose(kf);
    if (enc)
        fclose(enc);
    if (out)
        fclose(out);
    OPENSSL_cleanse(&keyfile, sizeof(keyfile));
    OPENSSL_cleanse(wrapped, sizeof(wrapped));
    OPENSSL_cleanse(device_id, sizeof(device_id));
    if (generated_key)
        unlink(key_path);
    if (input)
        unlink(enc_path);
    if (temp_dir)
        rmdir(temp_dir);
    return rc;
}
