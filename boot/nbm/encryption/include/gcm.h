/*
 * gcm.h - Freestanding AES-GCM API — DECRYPT ONLY in the boot path
 *
 * Galois/Counter Mode for the UEFI boot environment. The bootloader
 * links this to OPEN an encrypted .nbm; it deliberately exposes only
 * the decryption entry points (gcm_decrypt / gcm_decrypt_one_shot).
 * The encryption counterparts (gcm_encrypt / gcm_encrypt_one_shot)
 * have been removed so a compromised bootloader cannot produce new
 * ciphertext. Encryption lives host-side (encryption/host, via
 * OpenSSL's nbm-encrypt).
 *
 * Note: GCM decryption still needs the FORWARD AES block cipher
 * (aes256_encrypt_block) — the CTR keystream and H = E_K(0) are both
 * computed with it. That is inherent to GCM, not an encryption
 * capability: no path here turns plaintext into new ciphertext.
 *
 * Nebulon Security Module v7.0
 */

#ifndef GCM_H
#define GCM_H

#include <stdint.h>
#include <stddef.h>
#include "aes256.h"

#define GCM_NONCE_SIZE      12
#define GCM_TAG_SIZE        16
#define GCM_BLOCK_SIZE      16

/* Maximum plaintext size for boot-time decryption */
#define GCM_MAX_PLAINTEXT   (4 * 1024 * 1024)  /* 4 MB */

/*
 * GCM Context — holds intermediate state for incremental processing.
 */
typedef struct {
    uint8_t  expanded_key[AES256_EXP_KEY_SIZE];
    uint8_t  H[GCM_BLOCK_SIZE];          /* Hash subkey */
    uint8_t  J0[GCM_BLOCK_SIZE];         /* Initial counter */
    uint8_t  ghash_acc[GCM_BLOCK_SIZE];  /* GHASH accumulator */
    uint8_t  buf[GCM_BLOCK_SIZE];        /* Partial block buffer */
    uint32_t buf_len;                     /* Bytes in buffer */
    uint64_t aad_len;                     /* Total AAD length */
    uint64_t ct_len;                      /* Total ciphertext length */
} GCM_CTX;

/*
 * Initialize GCM context with key and nonce.
 * Computes hash subkey H and initial counter J0.
 */
void gcm_init(GCM_CTX *ctx,
              const uint8_t key[AES256_KEY_SIZE],
              const uint8_t nonce[GCM_NONCE_SIZE]);

/*
 * Process additional authenticated data (AAD).
 * Can be called multiple times before encrypt/decrypt.
 */
void gcm_update_aad(GCM_CTX *ctx, const uint8_t *aad, size_t len);

/*
 * Decrypt ciphertext in-place.
 * plaintext is written to the same buffer as ciphertext.
 * Returns 0 on success, -1 if tag verification fails.
 */
int gcm_decrypt(GCM_CTX *ctx,
                const uint8_t *ciphertext, uint8_t *plaintext,
                size_t len, const uint8_t tag[GCM_TAG_SIZE]);

/*
 * One-shot authenticated decryption.
 * Returns 0 on success, -1 if tag verification fails.
 */
int gcm_decrypt_one_shot(
    const uint8_t key[AES256_KEY_SIZE],
    const uint8_t nonce[GCM_NONCE_SIZE],
    const uint8_t *aad, size_t aad_len,
    const uint8_t *ciphertext, size_t ct_len,
    uint8_t *plaintext,
    const uint8_t tag[GCM_TAG_SIZE]);

#endif /* GCM_H */
