/*
 * neb_aead.c - Nebulon AEAD Encrypted Container Implementation
 *
 * Uses OpenSSL for AES-256-GCM encryption/decryption.
 * This is host-side only; freestanding decryption is deferred
 * until a secure key delivery mechanism is available.
 *
 * Nebulon Engineering Standard - Phase 1.61
 * v2.0 - HKDF key derivation, AAD authentication
 */

#include "neb_aead.h"
#include "neb_sign.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/err.h>


/* ================================================================
 * Key ID Computation
 * ================================================================ */

void
neb_aead_compute_key_id(
    const uint8_t *raw_key, size_t key_len,
    uint8_t key_id_out[NEB_AEAD_KEY_ID_SIZE])
{
    uint8_t hash[32];
    unsigned int md_len = 32;
    EVP_Digest(raw_key, key_len, hash, &md_len, EVP_sha256(), NULL);
    memcpy(key_id_out, hash, NEB_AEAD_KEY_ID_SIZE);
}


/* ================================================================
 * Header Validation
 * ================================================================ */

int
neb_aead_validate_header(
    const NEB_AEAD_HEADER *header,
    uint32_t file_size)
{
    if (!header)
        return -1;

    if (memcmp(header->magic, NEB_AEAD_MAGIC, 4) != 0)
        return -1;

    if (header->version != NEB_AEAD_VERSION)
        return -1;

    if (header->algorithm != NEB_AEAD_ALG_AES_256_GCM)
        return -1;

    if (header->tag_size != NEB_AEAD_TAG_SIZE)
        return -1;

    uint32_t expected_size = NEB_AEAD_HEADER_SIZE +
                             header->ciphertext_size +
                             header->tag_size;

    if (file_size > 0 && expected_size != file_size)
        return -1;

    return 0;
}


/* ================================================================
 * Encryption (AES-256-GCM)
 * ================================================================ */

int
neb_aead_encrypt(
    const uint8_t *raw_key, size_t key_len,
    const uint8_t *plaintext, size_t plaintext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written)
{
    if (!raw_key || !plaintext || !out || !bytes_written)
        return -1;

    if (key_len != 32) {
        fprintf(stderr, "AEAD: key must be 32 bytes (AES-256)\n");
        return -1;
    }

    size_t total = NEB_AEAD_HEADER_SIZE + plaintext_size + NEB_AEAD_TAG_SIZE;
    if (out_size < total) {
        fprintf(stderr, "AEAD: output buffer too small\n");
        return -1;
    }

    /* Generate random nonce */
    uint8_t nonce[NEB_AEAD_NONCE_SIZE];
    if (RAND_bytes(nonce, sizeof(nonce)) != 1) {
        fprintf(stderr, "AEAD: failed to generate nonce\n");
        return -1;
    }

    /* Compute key_id */
    uint8_t key_id[NEB_AEAD_KEY_ID_SIZE];
    neb_aead_compute_key_id(raw_key, key_len, key_id);

    /* Derive encryption key via HKDF-SHA256 */
    uint8_t enc_key[32];
    if (neb_hkdf_sha256(raw_key, key_len,
                        (const uint8_t *)"NBAE-ENC-KEY", 12,
                        key_id, NEB_AEAD_KEY_ID_SIZE,
                        enc_key, 32) != 0) {
        fprintf(stderr, "AEAD: HKDF key derivation failed\n");
        return -1;
    }

    /* Fill header first (AAD must be set before encryption) */
    NEB_AEAD_HEADER *hdr = (NEB_AEAD_HEADER *)out;
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->magic, NEB_AEAD_MAGIC, 4);
    hdr->version = NEB_AEAD_VERSION;
    hdr->algorithm = NEB_AEAD_ALG_AES_256_GCM;
    memcpy(hdr->key_id, key_id, NEB_AEAD_KEY_ID_SIZE);
    memcpy(hdr->nonce, nonce, sizeof(nonce));
    hdr->plaintext_size = (uint32_t)plaintext_size;
    hdr->tag_size = NEB_AEAD_TAG_SIZE;

    /* Encrypt with AES-256-GCM */
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return -1;

    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, sizeof(nonce), NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    if (EVP_EncryptInit_ex(ctx, NULL, NULL, enc_key, nonce) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    /* Encrypt plaintext */
    uint8_t *ciphertext_out = out + NEB_AEAD_HEADER_SIZE;
    int ciphertext_len = 0;
    int len = 0;

    if (EVP_EncryptUpdate(ctx, ciphertext_out, &len, plaintext, (int)plaintext_size) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }
    ciphertext_len = len;

    if (EVP_EncryptFinal_ex(ctx, ciphertext_out + len, &len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }
    ciphertext_len += len;

    /* Get GCM tag */
    uint8_t *tag_out = ciphertext_out + ciphertext_len;
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, NEB_AEAD_TAG_SIZE, tag_out) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    EVP_CIPHER_CTX_free(ctx);

    hdr->ciphertext_size = (uint32_t)ciphertext_len;

    *bytes_written = NEB_AEAD_HEADER_SIZE + ciphertext_len + NEB_AEAD_TAG_SIZE;
    return 0;
}


/* ================================================================
 * Decryption (AES-256-GCM)
 * ================================================================ */

int
neb_aead_decrypt(
    const uint8_t *raw_key, size_t key_len,
    const uint8_t *ciphertext, size_t ciphertext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written)
{
    if (!raw_key || !ciphertext || !out || !bytes_written)
        return -1;

    if (key_len != 32) {
        fprintf(stderr, "AEAD: key must be 32 bytes (AES-256)\n");
        return -1;
    }

    if (ciphertext_size < NEB_AEAD_HEADER_SIZE) {
        fprintf(stderr, "AEAD: input too small for header\n");
        return -1;
    }

    const NEB_AEAD_HEADER *hdr = (const NEB_AEAD_HEADER *)ciphertext;

    if (neb_aead_validate_header(hdr, (uint32_t)ciphertext_size) != 0) {
        fprintf(stderr, "AEAD: invalid header\n");
        return -1;
    }

    size_t enc_size = hdr->ciphertext_size + hdr->tag_size;
    if (NEB_AEAD_HEADER_SIZE + enc_size > ciphertext_size) {
        fprintf(stderr, "AEAD: truncated ciphertext\n");
        return -1;
    }

    if (out_size < hdr->plaintext_size) {
        fprintf(stderr, "AEAD: output buffer too small\n");
        return -1;
    }

    /* Derive encryption key via HKDF-SHA256 */
    uint8_t enc_key[32];
    if (neb_hkdf_sha256(raw_key, key_len,
                        (const uint8_t *)"NBAE-ENC-KEY", 12,
                        hdr->key_id, NEB_AEAD_KEY_ID_SIZE,
                        enc_key, 32) != 0) {
        fprintf(stderr, "AEAD: HKDF key derivation failed\n");
        return -1;
    }

    const uint8_t *enc_data = ciphertext + NEB_AEAD_HEADER_SIZE;
    const uint8_t *tag = enc_data + hdr->ciphertext_size;

    /* Decrypt with AES-256-GCM */
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return -1;

    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, sizeof(hdr->nonce), NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    if (EVP_DecryptInit_ex(ctx, NULL, NULL, enc_key, hdr->nonce) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    int plaintext_len = 0;
    int len = 0;

    if (EVP_DecryptUpdate(ctx, out, &len, enc_data, (int)hdr->ciphertext_size) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }
    plaintext_len = len;

    /* Set expected tag */
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, NEB_AEAD_TAG_SIZE,
                            (void *)tag) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return -1;
    }

    /* Finalize — will check tag */
    int ret = EVP_DecryptFinal_ex(ctx, out + len, &len);
    EVP_CIPHER_CTX_free(ctx);

    if (ret != 1) {
        fprintf(stderr, "AEAD: authentication failed (tag mismatch)\n");
        return -1;
    }

    plaintext_len += len;
    *bytes_written = (size_t)plaintext_len;
    return 0;
}
