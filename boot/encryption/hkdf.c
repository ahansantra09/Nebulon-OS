/*
 * hkdf.c - Freestanding HKDF-SHA256 Implementation
 *
 * HMAC-based Key Derivation Function (RFC 5869).
 * Uses the existing freestanding SHA-256 from boot/security/.
 * No stdlib, no heap, no OpenSSL.
 *
 * Nebulon Security Module v7.0
 */

#include "hkdf.h"
#include "../security/sha256.h"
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

void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[HKDF_SHA256_HASH_SIZE])
{
    uint8_t k_pad[SHA256_BLOCK_SIZE];
    uint8_t o_key[SHA256_BLOCK_SIZE];
    uint8_t i_key[SHA256_BLOCK_SIZE];
    uint8_t inner_hash[SHA256_HASH_SIZE];
    size_t i;

    /* Step 1: If key > block_size, hash it */
    if(key_len > SHA256_BLOCK_SIZE)
    {
        uint8_t long_key_hash[SHA256_HASH_SIZE];
        neb_sha256(key, key_len, long_key_hash);
        memset(k_pad, 0, SHA256_BLOCK_SIZE);
        for(i = 0; i < SHA256_HASH_SIZE; i++)
            k_pad[i] = long_key_hash[i];
        /* Zero the rest (already zero) */
    }
    else
    {
        memset(k_pad, 0, SHA256_BLOCK_SIZE);
        for(i = 0; i < key_len; i++)
            k_pad[i] = key[i];
    }

    /* Step 2: Create inner and outer keys */
    for(i = 0; i < SHA256_BLOCK_SIZE; i++)
    {
        i_key[i] = k_pad[i] ^ IPAD;
        o_key[i] = k_pad[i] ^ OPAD;
    }

    /* Step 3: Inner hash = SHA256(i_key || msg) */
    {
        /* Build inner message: i_key || msg */
        size_t inner_len = SHA256_BLOCK_SIZE + msg_len;

        /* Process i_key block through SHA-256 */
        SHA256_CTX ctx;
        sha256_init(&ctx);

        /* Feed i_key in block-sized chunks */
        size_t offset = 0;
        while(offset < SHA256_BLOCK_SIZE)
        {
            size_t chunk = SHA256_BLOCK_SIZE - offset;
            if(chunk > SHA256_BLOCK_SIZE)
                chunk = SHA256_BLOCK_SIZE;
            sha256_update(&ctx, i_key + offset, chunk);
            offset += chunk;
        }

        /* Feed message */
        sha256_update(&ctx, msg, msg_len);
        sha256_final(&ctx, inner_hash);
    }

    /* Step 4: Outer hash = SHA256(o_key || inner_hash) */
    {
        SHA256_CTX ctx;
        sha256_init(&ctx);

        /* Feed o_key */
        sha256_update(&ctx, o_key, SHA256_BLOCK_SIZE);

        /* Feed inner_hash */
        sha256_update(&ctx, inner_hash, SHA256_HASH_SIZE);

        sha256_final(&ctx, out);
    }

    /* Step 5: Zero sensitive data */
    memset(k_pad, 0, SHA256_BLOCK_SIZE);
    memset(o_key, 0, SHA256_BLOCK_SIZE);
    memset(i_key, 0, SHA256_BLOCK_SIZE);
    memset(inner_hash, 0, SHA256_HASH_SIZE);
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
        /* Build input: T || info || counter */
        uint8_t input[HKDF_SHA256_HASH_SIZE + 256 + 1];  /* max info_len assumed 256 */
        size_t input_len = 0;

        /* T */
        if(T_len > 0)
        {
            memcpy(input + input_len, T, T_len);
            input_len += T_len;
        }

        /* info */
        if(info && info_len > 0)
        {
            size_t copy_len = (info_len < 256) ? info_len : 256;
            memcpy(input + input_len, info, copy_len);
            input_len += copy_len;
        }

        /* counter */
        input[input_len++] = counter;

        /* HMAC */
        hmac_sha256(prk, HKDF_SHA256_HASH_SIZE, input, input_len, T);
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
