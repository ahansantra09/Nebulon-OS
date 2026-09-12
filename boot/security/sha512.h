/*
 * sha512.h - Freestanding SHA-512 API
 *
 * Streaming and one-shot SHA-512 for UEFI boot environment.
 * No libc dependencies beyond basic operations.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_SHA512_H
#define NEB_SHA512_H

#include <stdint.h>
#include <stddef.h>

/* SHA-512 context — 240 bytes, stack-allocatable */
typedef struct {
    uint64_t state[8];
    uint64_t count;
    uint8_t  buffer[128];
    size_t   buf_len;
} SHA512_CTX;

/* Streaming API */
void sha512_init(SHA512_CTX *ctx);
void sha512_update(SHA512_CTX *ctx, const uint8_t *data, size_t len);
void sha512_final(SHA512_CTX *ctx, uint8_t hash[64]);

/* One-shot convenience */
void neb_sha512(const uint8_t *data, size_t len, uint8_t hash[64]);

#endif /* NEB_SHA512_H */
