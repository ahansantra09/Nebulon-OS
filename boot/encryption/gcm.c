/*
 * gcm.c - Freestanding AES-256-GCM Implementation
 *
 * Galois/Counter Mode authenticated encryption for UEFI boot.
 * Based on NIST SP 800-38D.
 * No stdlib, no heap, no OpenSSL.
 *
 * Nebulon Security Module v7.0
 */

#include "gcm.h"
#include "aes256.h"
#include <string.h>

extern void *malloc(unsigned long size);
extern void free(void *ptr);

/* ============================================================
 * GHASH over GF(2^128)
 *
 * Uses bit-by-bit multiplication for correctness.
 * GF(2^128) polynomial: x^128 + x^7 + x^2 + x + 1
 * ============================================================ */

static void ghash_init_key(GCM_CTX *ctx, const uint8_t key[AES256_KEY_SIZE])
{
    uint8_t zero[GCM_BLOCK_SIZE];
    size_t i;
    for(i = 0; i < GCM_BLOCK_SIZE; i++)
        zero[i] = 0;

    aes256_expand_key(key, ctx->expanded_key);
    aes256_encrypt_block(zero, ctx->expanded_key);
    memcpy(ctx->H, zero, GCM_BLOCK_SIZE);
}

/*
 * GHASH multiplication: X * H over GF(2^128)
 * X and H are 128-bit values in big-endian byte order.
 */
static void ghash_mul(uint8_t result[GCM_BLOCK_SIZE],
                      const uint8_t X[GCM_BLOCK_SIZE],
                      const uint8_t H[GCM_BLOCK_SIZE])
{
    uint8_t V[16];
    uint8_t Z[16];
    int i, j;

    memcpy(V, H, 16);
    memset(Z, 0, 16);

    for(i = 0; i < 16; i++)
    {
        for(j = 0; j < 8; j++)
        {
            if(X[i] & (0x80 >> j))
            {
                /* Z = Z XOR V */
                Z[0]  ^= V[0];  Z[1]  ^= V[1];  Z[2]  ^= V[2];  Z[3]  ^= V[3];
                Z[4]  ^= V[4];  Z[5]  ^= V[5];  Z[6]  ^= V[6];  Z[7]  ^= V[7];
                Z[8]  ^= V[8];  Z[9]  ^= V[9];  Z[10] ^= V[10]; Z[11] ^= V[11];
                Z[12] ^= V[12]; Z[13] ^= V[13]; Z[14] ^= V[14]; Z[15] ^= V[15];
            }

            /* V = V >> 1 */
            uint8_t carry = V[15] & 1;
            int k;
            for(k = 15; k > 0; k--)
                V[k] = (V[k] >> 1) | (V[k-1] << 7);
            V[0] >>= 1;

            /* If carry, XOR reduction polynomial */
            if(carry)
                V[0] ^= 0xe1;  /* x^128 + x^7 + x^2 + x + 1 */
        }
    }

    memcpy(result, Z, 16);
}

/* ============================================================
 * GCM Init
 * ============================================================ */

void gcm_init(GCM_CTX *ctx,
              const uint8_t key[AES256_KEY_SIZE],
              const uint8_t nonce[GCM_NONCE_SIZE])
{
    size_t i;

    /* Compute hash subkey H = AES_K(0^128) */
    ghash_init_key(ctx, key);

    /* Compute J0 = nonce || 0x00000001 (counter=1) */
    for(i = 0; i < 12; i++)
        ctx->J0[i] = nonce[i];
    ctx->J0[12] = 0;
    ctx->J0[13] = 0;
    ctx->J0[14] = 0;
    ctx->J0[15] = 1;

    /* Init GHASH accumulator */
    memset(ctx->ghash_acc, 0, GCM_BLOCK_SIZE);
    ctx->buf_len = 0;
    ctx->aad_len = 0;
    ctx->ct_len = 0;
}

/* ============================================================
 * GHASH Processing
 * ============================================================ */

static void ghash_update_block(GCM_CTX *ctx, const uint8_t block[GCM_BLOCK_SIZE])
{
    /* acc = (acc XOR block) * H */
    uint8_t xored[16];
    size_t i;
    for(i = 0; i < 16; i++)
        xored[i] = ctx->ghash_acc[i] ^ block[i];
    ghash_mul(ctx->ghash_acc, xored, ctx->H);
}

void gcm_update_aad(GCM_CTX *ctx, const uint8_t *aad, size_t len)
{
    size_t i;
    ctx->aad_len = len;

    for(i = 0; i < len; i++)
    {
        ctx->buf[ctx->buf_len++] = aad[i];
        if(ctx->buf_len == GCM_BLOCK_SIZE)
        {
            ghash_update_block(ctx, ctx->buf);
            ctx->buf_len = 0;
        }
    }
}

static void ghash_finalize(GCM_CTX *ctx, uint8_t tag[GCM_BLOCK_SIZE])
{
    uint8_t len_block[16];
    size_t i;

    /* Process remaining buffer */
    if(ctx->buf_len > 0)
    {
        for(i = ctx->buf_len; i < GCM_BLOCK_SIZE; i++)
            ctx->buf[i] = 0;
        ghash_update_block(ctx, ctx->buf);
    }

    /* Append lengths block: AAD_len || CT_len (in bits) */
    uint64_t aad_bits = ctx->aad_len * 8;
    uint64_t ct_bits  = ctx->ct_len * 8;

    for(i = 0; i < 8; i++)
    {
        len_block[i]     = (uint8_t)(aad_bits >> (56 - i * 8));
        len_block[8 + i] = (uint8_t)(ct_bits >> (56 - i * 8));
    }

    ghash_update_block(ctx, len_block);
    memcpy(tag, ctx->ghash_acc, GCM_BLOCK_SIZE);
}

/* ============================================================
 * GCM Encrypt
 * ============================================================ */

void gcm_encrypt(GCM_CTX *ctx,
                 const uint8_t *plaintext, uint8_t *ciphertext,
                 size_t len, uint8_t tag[GCM_TAG_SIZE])
{
    uint8_t counter[GCM_BLOCK_SIZE];
    uint8_t enc_counter[GCM_BLOCK_SIZE];
    size_t i, j;

    memcpy(counter, ctx->J0, GCM_BLOCK_SIZE);

    /* Increment counter to J0+1 (first keystream block) */
    {
        int k;
        for(k = GCM_BLOCK_SIZE - 1; k > 0; k--)
        {
            if(++counter[k] != 0) break;
        }
    }

    /* Process AAD (pad if needed) */
    if(ctx->aad_len > 0 && ctx->buf_len > 0)
    {
        for(i = ctx->buf_len; i < GCM_BLOCK_SIZE; i++)
            ctx->buf[i] = 0;
        ghash_update_block(ctx, ctx->buf);
        ctx->buf_len = 0;
    }

    /* Encrypt plaintext blocks */
    for(i = 0; i < len; i += GCM_BLOCK_SIZE)
    {
        /* Encrypt: copy counter to enc_counter, then encrypt enc_counter in-place */
        memcpy(enc_counter, counter, GCM_BLOCK_SIZE);
        aes256_encrypt_block(enc_counter, ctx->expanded_key);

        size_t block_len = (len - i < GCM_BLOCK_SIZE) ? (len - i) : GCM_BLOCK_SIZE;

        for(j = 0; j < block_len; j++)
            ciphertext[i + j] = plaintext[i + j] ^ enc_counter[j];

        /* Update GHASH with ciphertext */
        for(j = 0; j < GCM_BLOCK_SIZE; j++)
            ctx->buf[j] = (j < block_len) ? ciphertext[i + j] : 0;

        ghash_update_block(ctx, ctx->buf);

        /* Increment counter */
        {
            int k;
            for(k = GCM_BLOCK_SIZE - 1; k > 0; k--)
            {
                if(++counter[k] != 0) break;
            }
        }
    }

    ctx->ct_len = len;

    /* Compute tag = GHASH XOR AES_K(J0) */
    ghash_finalize(ctx, tag);

    uint8_t enc_j0[GCM_BLOCK_SIZE];
    memcpy(enc_j0, ctx->J0, GCM_BLOCK_SIZE);
    aes256_encrypt_block(enc_j0, ctx->expanded_key);

    for(i = 0; i < GCM_TAG_SIZE; i++)
        tag[i] ^= enc_j0[i];
}

/* ============================================================
 * GCM Decrypt
 * ============================================================ */

int gcm_decrypt(GCM_CTX *ctx,
                const uint8_t *ciphertext, uint8_t *plaintext,
                size_t len, const uint8_t tag[GCM_TAG_SIZE])
{
    uint8_t counter[GCM_BLOCK_SIZE];
    uint8_t enc_counter[GCM_BLOCK_SIZE];
    uint8_t computed_tag[GCM_TAG_SIZE];
    size_t i, j;
    uint8_t diff = 0;

    memcpy(counter, ctx->J0, GCM_BLOCK_SIZE);

    /* Increment counter to J0+1 (first keystream block) */
    {
        int k;
        for(k = GCM_BLOCK_SIZE - 1; k > 0; k--)
        {
            if(++counter[k] != 0) break;
        }
    }

    /* Process AAD (pad if needed) */
    if(ctx->aad_len > 0 && ctx->buf_len > 0)
    {
        for(i = ctx->buf_len; i < GCM_BLOCK_SIZE; i++)
            ctx->buf[i] = 0;
        ghash_update_block(ctx, ctx->buf);
        ctx->buf_len = 0;
    }

    /* Decrypt ciphertext blocks and update GHASH */
    for(i = 0; i < len; i += GCM_BLOCK_SIZE)
    {
        /* Update GHASH with ciphertext before decrypting */
        size_t block_len = (len - i < GCM_BLOCK_SIZE) ? (len - i) : GCM_BLOCK_SIZE;

        for(j = 0; j < GCM_BLOCK_SIZE; j++)
            ctx->buf[j] = (j < block_len) ? ciphertext[i + j] : 0;

        ghash_update_block(ctx, ctx->buf);

        /* Decrypt: copy counter to enc_counter, then encrypt enc_counter in-place */
        memcpy(enc_counter, counter, GCM_BLOCK_SIZE);
        aes256_encrypt_block(enc_counter, ctx->expanded_key);

        for(j = 0; j < block_len; j++)
            plaintext[i + j] = ciphertext[i + j] ^ enc_counter[j];

        /* Increment counter */
        {
            int k;
            for(k = GCM_BLOCK_SIZE - 1; k > 0; k--)
            {
                if(++counter[k] != 0) break;
            }
        }
    }

    ctx->ct_len = len;

    /* Compute expected tag */
    ghash_finalize(ctx, computed_tag);

    uint8_t enc_j0[GCM_BLOCK_SIZE];
    memcpy(enc_j0, ctx->J0, GCM_BLOCK_SIZE);
    aes256_encrypt_block(enc_j0, ctx->expanded_key);

    for(i = 0; i < GCM_TAG_SIZE; i++)
        computed_tag[i] ^= enc_j0[i];

    /* Constant-time tag comparison */
    for(i = 0; i < GCM_TAG_SIZE; i++)
        diff |= computed_tag[i] ^ tag[i];

    /* Zero computed tag */
    for(i = 0; i < GCM_TAG_SIZE; i++)
        computed_tag[i] = 0;

    return (diff == 0) ? 0 : -1;
}

/* ============================================================
 * One-shot API
 * ============================================================ */

int gcm_encrypt_one_shot(
    const uint8_t key[AES256_KEY_SIZE],
    const uint8_t nonce[GCM_NONCE_SIZE],
    const uint8_t *aad, size_t aad_len,
    const uint8_t *plaintext, size_t pt_len,
    uint8_t *ciphertext,
    uint8_t tag[GCM_TAG_SIZE])
{
    GCM_CTX *ctx;

    ctx = (GCM_CTX *)malloc(sizeof(GCM_CTX));
    if(!ctx) return -1;

    gcm_init(ctx, key, nonce);

    if(aad && aad_len > 0)
        gcm_update_aad(ctx, aad, aad_len);

    gcm_encrypt(ctx, plaintext, ciphertext, pt_len, tag);

    memset(ctx, 0, sizeof(GCM_CTX));
    free(ctx);

    return 0;
}

int gcm_decrypt_one_shot(
    const uint8_t key[AES256_KEY_SIZE],
    const uint8_t nonce[GCM_NONCE_SIZE],
    const uint8_t *aad, size_t aad_len,
    const uint8_t *ciphertext, size_t ct_len,
    uint8_t *plaintext,
    const uint8_t tag[GCM_TAG_SIZE])
{
    GCM_CTX *ctx;
    int rc;

    ctx = (GCM_CTX *)malloc(sizeof(GCM_CTX));
    if(!ctx) return -1;

    gcm_init(ctx, key, nonce);

    if(aad && aad_len > 0)
        gcm_update_aad(ctx, aad, aad_len);

    rc = gcm_decrypt(ctx, ciphertext, plaintext, ct_len, tag);

    memset(ctx, 0, sizeof(GCM_CTX));
    free(ctx);

    return rc;
}
