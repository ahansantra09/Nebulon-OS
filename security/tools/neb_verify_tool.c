/*
 * neb_verify_tool.c - File Verification Tool
 *
 * Verifies a file signed by the sign tool.
 *
 * Usage:
 *   verify -in <file> [--nvtx]
 *   verify -key <pubkey.pem> -in <file> [--nvtx]
 *
 * If -key is omitted, reads from security/keys/signing.pub.pem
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

/* Default public key location */
#ifndef SECURITY_DIR
#define SECURITY_DIR "/home/ahansantra09/Nebulon-OS/security"
#endif
#define DEFAULT_PUBKEY SECURITY_DIR "/keys/signing.pub.pem"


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


static void
usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s -in <signed_file> [--nvtx | --ncfg] [-key <pubkey.pem>]\n"
        "\n"
        "Verifies a file signed by the sign tool.\n"
        "\n"
        "If -key is omitted, uses " DEFAULT_PUBKEY "\n"
        "\n"
        "Required:\n"
        "  -in <file>     Signed file to verify\n"
        "\n"
        "Optional:\n"
        "  --nvtx         NVTX mode: verify header-only (first 4096 bytes)\n"
        "  --ncfg         NCFG mode: verify [0..mutable_offset) only\n"
        "  -key <file>    Ed25519 public key (PEM)\n"
        "  -h, --help     Show this help\n",
        prog);
}


int
main(int argc, char **argv)
{
    const char *key_path  = DEFAULT_PUBKEY;
    const char *in_path   = NULL;
    int         nvtx_mode = 0;
    int         ncfg_mode = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-key") == 0 && i + 1 < argc) {
            key_path = argv[++i];
        } else if (strcmp(argv[i], "-in") == 0 && i + 1 < argc) {
            in_path = argv[++i];
        } else if (strcmp(argv[i], "--nvtx") == 0) {
            nvtx_mode = 1;
        } else if (strcmp(argv[i], "--ncfg") == 0) {
            ncfg_mode = 1;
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

    /* Load public key from PEM */
    FILE *kf = fopen(key_path, "r");
    if (!kf) {
        fprintf(stderr, "Error: cannot open key '%s'\n", key_path);
        return 1;
    }
    EVP_PKEY *pkey = PEM_read_PUBKEY(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) {
        fprintf(stderr, "Error: cannot read public key from '%s'\n", key_path);
        print_openssl_errors();
        return 1;
    }
    if (EVP_PKEY_id(pkey) != EVP_PKEY_ED25519) {
        fprintf(stderr, "Error: key is not Ed25519\n");
        EVP_PKEY_free(pkey);
        return 1;
    }

    /* Extract raw 32-byte public key */
    uint8_t raw_pubkey[32];
    size_t pubkey_len = 0;
    if (EVP_PKEY_get_raw_public_key(pkey, NULL, &pubkey_len) != 1) {
        fprintf(stderr, "Error: cannot get raw public key size\n");
        print_openssl_errors();
        EVP_PKEY_free(pkey);
        return 1;
    }
    if (pubkey_len != 32) {
        fprintf(stderr, "Error: unexpected public key size %zu\n", pubkey_len);
        EVP_PKEY_free(pkey);
        return 1;
    }
    if (EVP_PKEY_get_raw_public_key(pkey, raw_pubkey, &pubkey_len) != 1) {
        fprintf(stderr, "Error: cannot get raw public key\n");
        print_openssl_errors();
        EVP_PKEY_free(pkey);
        return 1;
    }
    EVP_PKEY_free(pkey);

    /* Read signed file */
    size_t file_size = 0;
    uint8_t *file_data = read_file(in_path, &file_size);
    if (!file_data) return 1;

    printf("Input:  %s (%zu bytes)\n", in_path, file_size);

    /* Validate minimum size */
    if (file_size < NEB_SIG_BLOCK_SIZE) {
        fprintf(stderr, "Error: file too small (%zu bytes, need at least %d)\n",
                file_size, NEB_SIG_BLOCK_SIZE);
        free(file_data);
        return 1;
    }

    /* Split: data + trailing 160-byte signature block */
    size_t data_size = file_size - NEB_SIG_BLOCK_SIZE;
    const NEB_SIG_BLOCK *sig_block =
        (const NEB_SIG_BLOCK *)(file_data + data_size);

    /* Validate signature block structure */
    if (neb_sig_block_validate(sig_block) != 0) {
        fprintf(stderr, "Error: invalid signature block\n");
        free(file_data);
        return 1;
    }

    /* Print signature block info */
    printf("Signature block:\n");
    printf("  algorithm:    %u", sig_block->algorithm);
    if (sig_block->algorithm == NEB_SIG_ALG_ED25519)
        printf(" (Ed25519)");
    printf("\n");
    printf("  key_version:  %u\n", sig_block->key_version);
    printf("  security_ver: %u\n", sig_block->security_version);
    printf("  key_id:       ");
    for (int i = 0; i < 8; i++)
        printf("%02x", sig_block->key_id[i]);
    printf("\n");
    printf("  timestamp:    %lu\n", (unsigned long)sig_block->timestamp);
    printf("  expiration:   %lu\n", (unsigned long)sig_block->expiration);

    /* For NVTX mode, verify header-only */
    size_t verify_size = data_size;
    if (nvtx_mode) {
        if (data_size < 4096) {
            fprintf(stderr, "Error: --nvtx requires data >= 4096 bytes\n");
            free(file_data);
            return 1;
        }
        verify_size = 4096;
        printf("Mode:   nvtx (verifying header-only)\n");
    } else if (ncfg_mode) {
        if (data_size < 64) {
            fprintf(stderr, "Error: --ncfg requires data >= 64 bytes\n");
            free(file_data);
            return 1;
        }
        uint32_t mutable_off = 0;
        memcpy(&mutable_off, file_data + 0x28, 4);
        if (mutable_off == 0 || mutable_off > data_size) {
            fprintf(stderr, "Error: --ncfg invalid mutable_offset=%u (data=%zu)\n",
                    mutable_off, data_size);
            free(file_data);
            return 1;
        }
        verify_size = mutable_off;
        printf("Mode:   ncfg (verifying [0..%u), %zu bytes)\n", mutable_off, verify_size);
    }

    /* Verify */
    printf("\nVerifying...\n");

    uint64_t now = (uint64_t)time(NULL);
    int rc = neb_verify_signature(
        file_data, verify_size,
        sig_block,
        raw_pubkey, sizeof(raw_pubkey),
        NULL, 0,       /* no revoked keys */
        0,             /* min_security_version */
        0,             /* max_sig_lifetime (default) */
        now
    );

    if (rc == NEB_SIG_OK) {
        printf("Result: OK\n");
        printf("  Data verified: %zu bytes\n", verify_size);
        free(file_data);
        return 0;
    } else {
        fprintf(stderr, "Result: FAILED\n");
        fprintf(stderr, "  Reason: %s (code %d)\n",
                neb_sig_result_str((NEB_SIG_RESULT)rc), rc);
        free(file_data);
        return 1;
    }
}
