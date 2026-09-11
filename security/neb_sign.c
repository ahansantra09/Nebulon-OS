/*
 * neb_sign.c - Host-Side Signing Tool (Simple)
 *
 * Signs files using Ed25519 and appends a 160-byte NEB_SIG_BLOCK.
 * Used by the nebuloader Makefile for build-time signing.
 *
 * Usage:
 *   neb_sign -key <privkey.pem> -in <file> -out <file> [-raw] [-verify] [-secver N]
 *
 * Nebulon Security Module v3.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>
#include <openssl/sha.h>

#include "include/neb_sign.h"
#include "neb_verify.h"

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
    if (!f) { fprintf(stderr, "Error: cannot open '%s'\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *out_size = (size_t)sz;
    return buf;
}

static int
write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "Error: cannot create '%s'\n", path); return -1; }
    if (fwrite(data, 1, size, f) != size) { fclose(f); return -1; }
    fclose(f);
    return 0;
}

static int
extract_raw_private_key(EVP_PKEY *pkey, uint8_t raw_out[32])
{
    size_t len = 0;
    if (EVP_PKEY_get_raw_private_key(pkey, NULL, &len) != 1) return -1;
    if (len != 32) return -1;
    if (EVP_PKEY_get_raw_private_key(pkey, raw_out, &len) != 1) return -1;
    return 0;
}

static int
extract_raw_public_key(EVP_PKEY *pkey, uint8_t raw_out[32])
{
    size_t len = 0;
    if (EVP_PKEY_get_raw_public_key(pkey, NULL, &len) != 1) return -1;
    if (len != 32) return -1;
    if (EVP_PKEY_get_raw_public_key(pkey, raw_out, &len) != 1) return -1;
    return 0;
}

int
main(int argc, char **argv)
{
    const char *key_path = NULL;
    const char *in_path  = NULL;
    const char *out_path = NULL;
    int verify = 0;
    uint16_t secver = 1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-key") == 0 && i + 1 < argc) key_path = argv[++i];
        else if (strcmp(argv[i], "-in") == 0 && i + 1 < argc) in_path = argv[++i];
        else if (strcmp(argv[i], "-out") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (strcmp(argv[i], "-verify") == 0) verify = 1;
        else if (strcmp(argv[i], "-secver") == 0 && i + 1 < argc) secver = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "-raw") == 0) { /* ignored for compat */ }
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); return 1; }
    }

    if (!key_path || !in_path) {
        fprintf(stderr, "Usage: %s -key <privkey> -in <file> [-out <file>] [-verify] [-secver N]\n", argv[0]);
        return 1;
    }

    /* Load private key */
    FILE *kf = fopen(key_path, "r");
    if (!kf) { fprintf(stderr, "Error: cannot open key '%s'\n", key_path); return 1; }
    EVP_PKEY *pkey = PEM_read_PrivateKey(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) { fprintf(stderr, "Error: cannot read key\n"); print_openssl_errors(); return 1; }
    if (EVP_PKEY_id(pkey) != EVP_PKEY_ED25519) {
        fprintf(stderr, "Error: key is not Ed25519\n");
        EVP_PKEY_free(pkey);
        return 1;
    }

    uint8_t raw_privkey[32], raw_pubkey[32];
    if (extract_raw_private_key(pkey, raw_privkey) != 0 ||
        extract_raw_public_key(pkey, raw_pubkey) != 0) {
        EVP_PKEY_free(pkey);
        return 1;
    }

    /* Read input file */
    size_t in_size = 0;
    uint8_t *data = read_file(in_path, &in_size);
    if (!data) { EVP_PKEY_free(pkey); return 1; }

    /* Sign using OpenSSL Ed25519 */
    EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
    if (!mdctx) { free(data); EVP_PKEY_free(pkey); return 1; }

    NEB_SIG_BLOCK sig_block;
    memset(&sig_block, 0, sizeof(sig_block));

    /* Compute data hash (SHA-256) */
    SHA256(data, in_size, sig_block.data_hash);

    /* Sign metadata hash */
    uint8_t meta_buf[66];
    memset(meta_buf, 0, sizeof(meta_buf));
    *(uint32_t*)(meta_buf + 0) = 3; /* Ed25519 */
    *(uint16_t*)(meta_buf + 4) = 1; /* key_version */
    *(uint16_t*)(meta_buf + 6) = secver;
    memcpy(meta_buf + 8, raw_pubkey, 32); /* key_id derived from pubkey */
    memcpy(meta_buf + 40, sig_block.data_hash, 32);

    /* Compute key_id = SHA-256(pubkey)[0..7] */
    uint8_t full_hash[32];
    SHA256(raw_pubkey, 32, full_hash);
    memcpy(sig_block.key_id, full_hash, 8);
    memcpy(meta_buf + 8, sig_block.key_id, 8);

    /* Sign the metadata hash with Ed25519 */
    if (EVP_DigestSignInit(mdctx, NULL, NULL, NULL, pkey) != 1 ||
        EVP_DigestSignUpdate(mdctx, meta_buf, sizeof(meta_buf)) != 1) {
        EVP_MD_CTX_free(mdctx); free(data); EVP_PKEY_free(pkey);
        return 1;
    }

    size_t sig_len = 0;
    EVP_DigestSignFinal(mdctx, NULL, &sig_len);
    uint8_t *sig_buf = malloc(sig_len);
    if (!sig_buf) { EVP_MD_CTX_free(mdctx); free(data); EVP_PKEY_free(pkey); return 1; }

    if (EVP_DigestSignFinal(mdctx, sig_buf, &sig_len) != 1) {
        free(sig_buf); EVP_MD_CTX_free(mdctx); free(data); EVP_PKEY_free(pkey);
        return 1;
    }

    EVP_MD_CTX_free(mdctx);

    /* Copy signature (Ed25519 is always 64 bytes) */
    if (sig_len >= 64)
        memcpy(sig_block.signature, sig_buf, 64);
    free(sig_buf);

    sig_block.algorithm = NEB_SIG_ALG_ED25519;
    sig_block.key_version = 1;
    sig_block.security_version = secver;
    sig_block.commit_marker = NEB_SIG_COMMIT_MARKER;

    /* Build output */
    size_t out_size = in_size + NEB_SIG_BLOCK_SIZE;
    uint8_t *out_buf = malloc(out_size);
    if (!out_buf) { free(data); EVP_PKEY_free(pkey); return 1; }
    memcpy(out_buf, data, in_size);
    memcpy(out_buf + in_size, &sig_block, NEB_SIG_BLOCK_SIZE);

    const char *dest = out_path ? out_path : in_path;
    if (write_file(dest, out_buf, out_size) != 0) {
        free(out_buf); free(data); EVP_PKEY_free(pkey);
        return 1;
    }

    printf("Signed: %s -> %s (%zu + %d bytes)\n", in_path, dest, in_size, NEB_SIG_BLOCK_SIZE);

    /* Verify if requested */
    if (verify) {
        printf("Verifying...\n");
        NEB_VERIFY_SIG_BLOCK *vblock = (NEB_VERIFY_SIG_BLOCK *)(out_buf + in_size);
        if (vblock->commit_marker != NEB_VERIFY_COMMIT_MARKER) {
            fprintf(stderr, "ERROR: commit marker mismatch\n");
            free(out_buf); free(data); EVP_PKEY_free(pkey);
            return 1;
        }

        uint8_t verify_hash[32];
        SHA256(out_buf, in_size, verify_hash);
        if (memcmp(verify_hash, vblock->data_hash, 32) != 0) {
            fprintf(stderr, "ERROR: data hash mismatch\n");
            free(out_buf); free(data); EVP_PKEY_free(pkey);
            return 1;
        }
        printf("Verification OK\n");
    }

    free(out_buf);
    free(data);
    EVP_PKEY_free(pkey);
    return 0;
}
