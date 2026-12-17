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
#define HKDF_MAX_OUTPUT (255U * HKDF_SHA256_HASH_SIZE)

static void secure_zero(void *ptr, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (length-- != 0) *p++ = 0;
}

/* ============================================================
 * HMAC-SHA256 (RFC 2104)
 * ============================================================ */

void hmac_sha256_init(HMAC_SHA256_CTX *ctx,
                     const uint8_t *key, size_t key_len)
{
    uint8_t key_block[SHA256_BLOCK_SIZE];
    uint8_t digest[SHA256_HASH_SIZE];
    uint8_t ipad[SHA256_BLOCK_SIZE];
    uint8_t opad[SHA256_BLOCK_SIZE];
    size_t i;

    if (!ctx)
        return;
    memset(ctx, 0, sizeof(*ctx));
    if (key == NULL && key_len != 0)
        return;
    memset(key_block, 0, sizeof(key_block));
    if (key && key_len > SHA256_BLOCK_SIZE) {
        neb_sha256(key, key_len, digest);
        memcpy(key_block, digest, sizeof(digest));
    } else if (key && key_len != 0) {
        memcpy(key_block, key, key_len);
    }
    for (i = 0; i < SHA256_BLOCK_SIZE; ++i) {
        ipad[i] = (uint8_t)(key_block[i] ^ IPAD);
        opad[i] = (uint8_t)(key_block[i] ^ OPAD);
    }
    sha256_init(&ctx->inner);
    sha256_update(&ctx->inner, ipad, sizeof(ipad));
    sha256_init(&ctx->outer);
    sha256_update(&ctx->outer, opad, sizeof(opad));
    secure_zero(key_block, sizeof(key_block));
    secure_zero(digest, sizeof(digest));
    secure_zero(ipad, sizeof(ipad));
    secure_zero(opad, sizeof(opad));
}

void hmac_sha256_update(HMAC_SHA256_CTX *ctx,
                        const uint8_t *data, size_t data_len)
{
    if (!ctx || (!data && data_len != 0))
        return;
    if (data_len != 0)
        sha256_update(&ctx->inner, data, data_len);
}

void hmac_sha256_final(HMAC_SHA256_CTX *ctx,
                       uint8_t out[HKDF_SHA256_HASH_SIZE])
{
    uint8_t inner_hash[SHA256_HASH_SIZE];
    if (!ctx || !out)
        return;
    sha256_final(&ctx->inner, inner_hash);
    sha256_update(&ctx->outer, inner_hash, sizeof(inner_hash));
    sha256_final(&ctx->outer, out);
    secure_zero(inner_hash, sizeof(inner_hash));
    secure_zero(ctx, sizeof(*ctx));
}

void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[HKDF_SHA256_HASH_SIZE])
{
    HMAC_SHA256_CTX ctx;
    if (out == NULL) return;
    if ((key == NULL && key_len != 0) || (msg == NULL && msg_len != 0)) {
        memset(out, 0, HKDF_SHA256_HASH_SIZE);
        return;
    }
    hmac_sha256_init(&ctx, key, key_len);
    hmac_sha256_update(&ctx, msg, msg_len);
    hmac_sha256_final(&ctx, out);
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

    if (prk == NULL) return;
    if ((ikm == NULL && ikm_len != 0) || (salt == NULL && salt_len != 0)) {
        secure_zero(prk, HKDF_SHA256_HASH_SIZE);
        return;
    }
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
    secure_zero(default_salt, sizeof(default_salt));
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

    if (okm == NULL && okm_len != 0) return;
    if (prk == NULL || (info == NULL && info_len != 0) || okm_len > HKDF_MAX_OUTPUT) {
        if (okm != NULL) secure_zero(okm, okm_len <= HKDF_MAX_OUTPUT ? okm_len : 0);
        return;
    }
    while(okm_len > 0)
    {
        /* RFC 5869: T(i) = HMAC(PRK, T(i-1) || info || counter). */
        HMAC_SHA256_CTX hmac;
        hmac_sha256_init(&hmac, prk, HKDF_SHA256_HASH_SIZE);
        if (T_len)
            hmac_sha256_update(&hmac, T, T_len);
        if (info && info_len)
            hmac_sha256_update(&hmac, info, info_len);
        hmac_sha256_update(&hmac, &counter, 1);
        hmac_sha256_final(&hmac, T);
        T_len = HKDF_SHA256_HASH_SIZE;

        /* Copy to output */
        size_t copy_len = (okm_len < HKDF_SHA256_HASH_SIZE) ? okm_len : HKDF_SHA256_HASH_SIZE;
        memcpy(okm + offset, T, copy_len);
        offset += copy_len;
        okm_len -= copy_len;

        counter++;
    }

    /* Zero intermediate state */
    secure_zero(T, sizeof(T));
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

    if (okm == NULL && okm_len != 0) return;
    if (okm_len > HKDF_MAX_OUTPUT || (ikm == NULL && ikm_len != 0) ||
        (salt == NULL && salt_len != 0) || (info == NULL && info_len != 0)) {
        if (okm != NULL && okm_len <= HKDF_MAX_OUTPUT) secure_zero(okm, okm_len);
        return;
    }
    hkdf_extract(salt, salt_len, ikm, ikm_len, prk);
    hkdf_expand(prk, info, info_len, okm, okm_len);

    secure_zero(prk, sizeof(prk));
}
