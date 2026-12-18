/*
 * sha256.h - Freestanding SHA-256 API
 *
 * FIPS 180-4 compliant SHA-256 for UEFI boot.
 * Exposes streaming and one-shot APIs.
 *
 * Nebulon Security Module v7.0
 */

#ifndef SHA256_FREESTANDING_H
#define SHA256_FREESTANDING_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t state[8];
    uint64_t count;
    uint8_t  buffer[64];
    uint32_t buf_len;
} SHA256_CTX;

void sha256_init(SHA256_CTX *ctx);
void sha256_update(SHA256_CTX *ctx, const uint8_t *data, size_t len);
void sha256_final(SHA256_CTX *ctx, uint8_t hash[32]);

/*
 * One-shot SHA-256.
 */
void neb_sha256(const uint8_t *data, size_t len, uint8_t hash[32]);

#endif /* SHA256_FREESTANDING_H */
