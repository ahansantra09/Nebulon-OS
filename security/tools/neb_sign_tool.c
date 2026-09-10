/*
 * neb_sign_tool.c - File Signing Tool
 *
 * Signs a file using Ed25519 and appends a 160-byte NEB_SIG_BLOCK.
 *
 * Usage:
 *   sign -in <file> [-out <file>] [--nvtx]
 *   sign -key <privkey.pem> -in <file> [-out <file>] [--nvtx]
 *
 * If -key is omitted, reads from security/keys/signing.priv.pem
 *
 * Nebulon Security Module v2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>

#include "../include/neb_sign.h"

/* Default private key location */
#ifndef SECURITY_DIR
#define SECURITY_DIR "/home/ahansantra09/Nebulon-OS/security"
#endif
#define DEFAULT_PRIVKEY SECURITY_DIR "/keys/signing.priv.pem"


static void
print_openssl_errors(void)
{
    unsigned long err;
    while ((err = ERR_get_error()) != 0) {
        char buf[256];
        ERR_error_string_n(err, buf, sizeof(buf));
        fprintf(stderr, "  OpenSSL: %s\n", buf);
    }
}


static uint8_t *
read_file(const char *path, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "Error: cannot open '%s'\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fprintf(stderr, "Error: file '%s' is empty\n", path);
        fclose(f);
        return NULL;
    }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf) {
        fprintf(stderr, "Error: out of memory\n");
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "Error: failed to read '%s'\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_size = (size_t)sz;
    return buf;
}


static int
write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "Error: cannot create '%s'\n", path);
        return -1;
    }
    if (fwrite(data, 1, size, f) != size) {
        fprintf(stderr, "Error: failed to write '%s'\n", path);
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}


static int
extract_raw_private_key(EVP_PKEY *pkey, uint8_t raw_out[32])
{
    size_t len = 0;
    if (EVP_PKEY_get_raw_private_key(pkey, NULL, &len) != 1) {
        fprintf(stderr, "Error: cannot get raw private key size\n");
        print_openssl_errors();
        return -1;
    }
    if (len != 32) {
        fprintf(stderr, "Error: expected 32-byte Ed25519 key, got %zu bytes\n", len);
        return -1;
    }
    if (EVP_PKEY_get_raw_private_key(pkey, raw_out, &len) != 1) {
        fprintf(stderr, "Error: cannot get raw private key\n");
        print_openssl_errors();
        return -1;
    }
    return 0;
}


static void
usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s -in <file> [-out <file>] [--nvtx | --ncfg] [-key <privkey.pem>]\n"
        "\n"
        "Signs a file using Ed25519 and appends a 160-byte signature block.\n"
        "\n"
        "If -key is omitted, uses " DEFAULT_PRIVKEY "\n"
        "\n"
        "Required:\n"
        "  -in <file>     Input file to sign\n"
        "\n"
        "Optional:\n"
        "  -out <file>    Output file (default: sign in-place)\n"
        "  --nvtx         NVTX mode: sign only first 4096 bytes\n"
        "  --ncfg         NCFG mode: sign [0..mutable_offset) only\n"
        "  -key <file>    Ed25519 private key (PEM)\n"
        "  -h, --help     Show this help\n",
        prog);
}


int
main(int argc, char **argv)
{
    const char *key_path  = DEFAULT_PRIVKEY;
    const char *in_path   = NULL;
    const char *out_path  = NULL;
    int         nvtx_mode = 0;
    int         ncfg_mode = 0;
    uint16_t    secver    = 1;
    int         raw_mode  = 0;
    int         verify    = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-key") == 0 && i + 1 < argc) {
            key_path = argv[++i];
        } else if (strcmp(argv[i], "-in") == 0 && i + 1 < argc) {
            in_path = argv[++i];
        } else if (strcmp(argv[i], "-out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--nvtx") == 0) {
            nvtx_mode = 1;
        } else if (strcmp(argv[i], "--ncfg") == 0) {
            ncfg_mode = 1;
        } else if (strcmp(argv[i], "-raw") == 0) {
            raw_mode = 1;
        } else if (strcmp(argv[i], "-verify") == 0) {
            verify = 1;
        } else if (strcmp(argv[i], "-secver") == 0 && i + 1 < argc) {
            secver = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    if (!in_path) {
        usage(argv[0]);
        return 1;
    }

    /* Load private key from PEM */
    FILE *kf = fopen(key_path, "r");
    if (!kf) {
        fprintf(stderr, "Error: cannot open key '%s'\n", key_path);
        return 1;
    }
    EVP_PKEY *pkey = PEM_read_PrivateKey(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) {
        fprintf(stderr, "Error: cannot read private key from '%s'\n", key_path);
        print_openssl_errors();
        return 1;
    }
    if (EVP_PKEY_id(pkey) != EVP_PKEY_ED25519) {
        fprintf(stderr, "Error: key is not Ed25519\n");
        EVP_PKEY_free(pkey);
        return 1;
    }

    uint8_t raw_privkey[32];
    if (extract_raw_private_key(pkey, raw_privkey) != 0) {
        EVP_PKEY_free(pkey);
        return 1;
    }

    /* Read input file */
    size_t in_size = 0;
    uint8_t *data = read_file(in_path, &in_size);
    if (!data) {
        EVP_PKEY_free(pkey);
        return 1;
    }
    printf("Input:  %s (%zu bytes)\n", in_path, in_size);

    /* Determine what portion to sign */
    size_t sign_size = in_size;
    if (nvtx_mode) {
        if (in_size < 4096) {
            fprintf(stderr, "Error: --nvtx requires file >= 4096 bytes (got %zu)\n", in_size);
            free(data);
            EVP_PKEY_free(pkey);
            return 1;
        }
        sign_size = 4096;
        printf("Mode:   nvtx (signing first 4096 bytes)\n");
    } else if (ncfg_mode) {
        if (in_size < 64) {
            fprintf(stderr, "Error: --ncfg requires file >= 64 bytes (got %zu)\n", in_size);
            free(data);
            EVP_PKEY_free(pkey);
            return 1;
        }
        uint32_t mutable_off = 0;
        memcpy(&mutable_off, data + 0x28, 4);
        if (mutable_off == 0 || mutable_off > in_size) {
            fprintf(stderr, "Error: --ncfg invalid mutable_offset=%u (file=%zu)\n",
                    mutable_off, in_size);
            free(data);
            EVP_PKEY_free(pkey);
            return 1;
        }
        sign_size = mutable_off;
        printf("Mode:   ncfg (signing [0..%u), %zu bytes)\n", mutable_off, sign_size);
    }

    /* Sign */
    NEB_SIG_BLOCK sig_block;
    memset(&sig_block, 0, sizeof(sig_block));

    int rc = neb_sign_data(
        data, sign_size,
        raw_privkey, sizeof(raw_privkey),
        1,       /* key_version */
        secver,  /* security_version */
        0,       /* max_lifetime (default) */
        0,       /* flags */
        &sig_block
    );

    if (rc != 0) {
        fprintf(stderr, "Error: signing failed (%s)\n",
                neb_sig_result_str((NEB_SIG_RESULT)rc));
        free(data);
        EVP_PKEY_free(pkey);
        return 1;
    }

    neb_secure_zeroize(raw_privkey, sizeof(raw_privkey));

    /* Build output: data + signature block */
    size_t out_size = in_size + NEB_SIG_BLOCK_SIZE;
    uint8_t *out_buf = malloc(out_size);
    if (!out_buf) {
        fprintf(stderr, "Error: out of memory\n");
        free(data);
        EVP_PKEY_free(pkey);
        return 1;
    }
    memcpy(out_buf, data, in_size);
    memcpy(out_buf + in_size, &sig_block, NEB_SIG_BLOCK_SIZE);

    /* Determine output path: in-place or specified */
    const char *dest = out_path ? out_path : in_path;
    if (write_file(dest, out_buf, out_size) != 0) {
        free(out_buf);
        free(data);
        EVP_PKEY_free(pkey);
        return 1;
    }

    printf("Output: %s (%zu bytes, +%d byte signature)\n",
           dest, out_size, NEB_SIG_BLOCK_SIZE);
    printf("key_id: ");
    for (int i = 0; i < 8; i++)
        printf("%02x", sig_block.key_id[i]);
    printf("\n");
    printf("Signed OK\n");

    if (verify) {
        /* Read back and verify */
        size_t verify_size = 0;
        uint8_t *verify_data = read_file(dest, &verify_size);
        if (verify_data) {
            size_t v_data_size = verify_size - NEB_SIG_BLOCK_SIZE;
            const NEB_SIG_BLOCK *v_sig = (const NEB_SIG_BLOCK *)(verify_data + v_data_size);
            uint8_t verify_hash[32];
            SHA256(verify_data, v_data_size, verify_hash);
            if (v_sig->commit_marker == NEB_SIG_COMMIT_MARKER &&
                memcmp(verify_hash, v_sig->data_hash, 32) == 0) {
                printf("Verification OK\n");
            } else {
                fprintf(stderr, "Verification FAILED\n");
                free(verify_data);
                free(out_buf);
                free(data);
                neb_secure_zeroize(&sig_block, sizeof(sig_block));
                EVP_PKEY_free(pkey);
                return 1;
            }
            free(verify_data);
        }
    }

    free(out_buf);
    free(data);
    neb_secure_zeroize(&sig_block, sizeof(sig_block));
    EVP_PKEY_free(pkey);
    return 0;
}
