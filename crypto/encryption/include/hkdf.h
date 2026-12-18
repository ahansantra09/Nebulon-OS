/*
 * hkdf.h - Freestanding HKDF-SHA256 API
 *
 * HMAC-based Key Derivation Function (RFC 5869) for UEFI boot.
 * No stdlib, no heap, no OpenSSL.
 *
 * Nebulon Security Module v7.0
 */

#ifndef HKDF_H
#define HKDF_H

#include <stdint.h>
#include <stddef.h>
#include "sha256.h"

#define HKDF_SHA256_KEY_SIZE    32
#define HKDF_SHA256_HASH_SIZE   32

typedef struct {
    SHA256_CTX inner;
    SHA256_CTX outer;
} HMAC_SHA256_CTX;

void hmac_sha256_init(HMAC_SHA256_CTX *ctx, const uint8_t *key, size_t key_len);
void hmac_sha256_update(HMAC_SHA256_CTX *ctx, const uint8_t *data, size_t data_len);
void hmac_sha256_final(HMAC_SHA256_CTX *ctx, uint8_t out[HKDF_SHA256_HASH_SIZE]);

/*
 * HMAC-SHA256 (RFC 2104).
 * key: up to 64 bytes (padded internally if shorter)
 * msg: message
 * msg_len: message length
 * out: 32-byte HMAC output
 */
void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[HKDF_SHA256_HASH_SIZE]);

/*
 * HKDF-SHA256 Extract (RFC 5869, Section 2.2).
 * salt: salt (can be NULL for zero salt)
 * salt_len: salt length
 * ikm: input keying material
 * ikm_len: IKM length
 * prk: 32-byte pseudo-random key output
 */
void hkdf_extract(const uint8_t *salt, size_t salt_len,
                   const uint8_t *ikm, size_t ikm_len,
                   uint8_t prk[HKDF_SHA256_HASH_SIZE]);

/*
 * HKDF-SHA256 Expand (RFC 5869, Section 2.3).
 * prk: 32-byte pseudo-random key
 * info: context info (can be NULL)
 * info_len: info length
 * okm: output keying material
 * okm_len: desired output length (max 255 * 32 = 8160 bytes).
 * Invalid pointer/length combinations are rejected; output is not derived.
 */
void hkdf_expand(const uint8_t prk[HKDF_SHA256_HASH_SIZE],
                  const uint8_t *info, size_t info_len,
                  uint8_t *okm, size_t okm_len);

/*
 * HKDF-SHA256 (extract + expand).
 * Convenience function combining extract and expand.
 */
void hkdf_sha256(const uint8_t *salt, size_t salt_len,
                 const uint8_t *ikm, size_t ikm_len,
                 const uint8_t *info, size_t info_len,
                 uint8_t *okm, size_t okm_len);

#endif /* HKDF_H */
