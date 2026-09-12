/*
 * aes256.h - Freestanding AES-256 API
 *
 * Pure C AES-256 implementation for UEFI boot environment.
 * No stdlib, no OpenSSL, no heap allocation.
 *
 * Nebulon Security Module v7.0
 */

#ifndef AES256_H
#define AES256_H

#include <stdint.h>
#include <stddef.h>

#define AES256_KEY_SIZE     32
#define AES256_BLOCK_SIZE   16
#define AES256_ROUNDS       14
#define AES256_EXP_KEY_SIZE (4 * (AES256_ROUNDS + 1) * 4)  /* 240 bytes */

/*
 * Expand a 256-bit key into the round key schedule.
 * expanded_key must point to at least AES256_EXP_KEY_SIZE bytes.
 */
void aes256_expand_key(const uint8_t key[AES256_KEY_SIZE],
                       uint8_t expanded_key[AES256_EXP_KEY_SIZE]);

/*
 * Encrypt a single 16-byte block in-place.
 */
void aes256_encrypt_block(uint8_t block[AES256_BLOCK_SIZE],
                          const uint8_t expanded_key[AES256_EXP_KEY_SIZE]);

/*
 * Decrypt a single 16-byte block in-place.
 */
void aes256_decrypt_block(uint8_t block[AES256_BLOCK_SIZE],
                          const uint8_t expanded_key[AES256_EXP_KEY_SIZE]);

/*
 * CTR-mode encryption/decryption (works for both).
 * counter is modified in-place (incremented by num_blocks).
 */
void aes256_ctr_crypt(const uint8_t key[AES256_KEY_SIZE],
                      const uint8_t nonce[AES256_BLOCK_SIZE],
                      uint64_t initial_counter,
                      const uint8_t *plaintext, uint8_t *ciphertext,
                      size_t length);

#endif /* AES256_H */
