/*
 * hkdf.c - Freestanding HKDF-SHA256 Implementation
 *
 * HMAC-based Key Derivation Function (RFC 5869).
 * Uses the existing freestanding SHA-256 from boot/nbm/security/.
 * No stdlib, no heap, no OpenSSL.
 *
 * Nebulon Security Module v7.0
 */

#include "hkdf.h"
#include "sha256.h"
#include <string.h>
#include <stdint.h>

/* SHA-256 block size */
#define SHA256_BLOCK_SIZE   64
#define SHA256_HASH_SIZE    32

/* HMAC inner/outer padding */
#define IPAD 0x36
#define OPAD 0x5C

/* ============================================================
 * HMAC-SHA256 (RFC 2104)
 * ============================================================ */

static void hmac_sha256_parts(const uint8_t *key, size_t key_len,
                                const uint8_t *p1, size_t n1,
                                const uint8_t *p2, size_t n2,
                                const uint8_t *p3, size_t n3,
                                uint8_t out[HKDF_SHA256_HASH_SIZE])
{
    uint8_t k_pad[SHA256_BLOCK_SIZE], o_key[SHA256_BLOCK_SIZE];
    uint8_t i_key[SHA256_BLOCK_SIZE], inner_hash[SHA256_HASH_SIZE];
    size_t i;
    SHA256_CTX ctx;

    memset(k_pad, 0, sizeof(k_pad));
    if (key_len > SHA256_BLOCK_SIZE) {
        neb_sha256(key, key_len, k_pad);
    } else if (key_len != 0) {
        memcpy(k_pad, key, key_len);
    }
    for (i = 0; i < SHA256_BLOCK_SIZE; ++i) {
        i_key[i] = (uint8_t)(k_pad[i] ^ IPAD);
        o_key[i] = (uint8_t)(k_pad[i] ^ OPAD);
    }

    sha256_init(&ctx);
    sha256_update(&ctx, i_key, sizeof(i_key));
    if (n1) sha256_update(&ctx, p1, n1);
    if (n2) sha256_update(&ctx, p2, n2);
    if (n3) sha256_update(&ctx, p3, n3);
    sha256_final(&ctx, inner_hash);

    sha256_init(&ctx);
    sha256_update(&ctx, o_key, sizeof(o_key));
    sha256_update(&ctx, inner_hash, sizeof(inner_hash));
    sha256_final(&ctx, out);

    memset(&ctx, 0, sizeof(ctx));
    memset(k_pad, 0, sizeof(k_pad));
    memset(o_key, 0, sizeof(o_key));
    memset(i_key, 0, sizeof(i_key));
    memset(inner_hash, 0, sizeof(inner_hash));
}

void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[HKDF_SHA256_HASH_SIZE])
{
    hmac_sha256_parts(key, key_len, msg, msg_len, NULL, 0, NULL, 0, out);
}

/* ============================================================
 * HKDF-SHA256 Extract (RFC 5869, Section 2.2)
 * ============================================================ */

void hkdf_extract(const uint8_t *salt, size_t salt_len,
                   const uint8_t *ikm, size_t ikm_len,
                   uint8_t prk[HKDF_SHA256_HASH_SIZE])
{
    uint8_t default_salt[HKDF_SHA256_HASH_SIZE];
    const uint8_t *used_salt;
    size_t used_salt_len;

    if(salt == NULL || salt_len == 0)
    {
        memset(default_salt, 0, HKDF_SHA256_HASH_SIZE);
        used_salt = default_salt;
        used_salt_len = HKDF_SHA256_HASH_SIZE;
    }
    else
    {
        used_salt = salt;
        used_salt_len = salt_len;
    }

    hmac_sha256(used_salt, used_salt_len, ikm, ikm_len, prk);
}

/* ============================================================
 * HKDF-SHA256 Expand (RFC 5869, Section 2.3)
 * ============================================================ */

void hkdf_expand(const uint8_t prk[HKDF_SHA256_HASH_SIZE],
                  const uint8_t *info, size_t info_len,
                  uint8_t *okm, size_t okm_len)
{
    size_t T_len = 0;
    size_t offset = 0;
    uint8_t T[HKDF_SHA256_HASH_SIZE];
    uint8_t counter = 1;

    while(okm_len > 0)
    {
        /* RFC 5869 requires the complete info string; stream it into HMAC. */
        hmac_sha256_parts(prk, HKDF_SHA256_HASH_SIZE,
                          T, T_len, info, info ? info_len : 0, &counter, 1, T);
        T_len = HKDF_SHA256_HASH_SIZE;

        /* Copy to output */
        size_t copy_len = (okm_len < HKDF_SHA256_HASH_SIZE) ? okm_len : HKDF_SHA256_HASH_SIZE;
        memcpy(okm + offset, T, copy_len);
        offset += copy_len;
        okm_len -= copy_len;

        counter++;
    }

    /* Zero intermediate state */
    memset(T, 0, HKDF_SHA256_HASH_SIZE);
}

/* ============================================================
 * HKDF-SHA256 Convenience (Extract + Expand)
 * ============================================================ */

void hkdf_sha256(const uint8_t *salt, size_t salt_len,
                 const uint8_t *ikm, size_t ikm_len,
                 const uint8_t *info, size_t info_len,
                 uint8_t *okm, size_t okm_len)
{
    uint8_t prk[HKDF_SHA256_HASH_SIZE];

    hkdf_extract(salt, salt_len, ikm, ikm_len, prk);
    hkdf_expand(prk, info, info_len, okm, okm_len);

    memset(prk, 0, HKDF_SHA256_HASH_SIZE);
}
