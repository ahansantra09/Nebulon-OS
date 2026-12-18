/*
 * nba_aes.c - Self-contained AES-256-CBC Implementation
 *
 * Standard AES-256 encryption/decryption with CBC mode and PKCS#7 padding.
 * No external dependencies. ~300 lines.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <string.h>

#include "nba_aes.h"


/* ================================================================
 * AES S-Box
 * ================================================================ */

static const uint8_t sbox[256] = {
    0x63,0x7C,0x77,0x7B,0xF2,0x6B,0x6F,0xC5,0x30,0x01,0x67,0x2B,0xFE,0xD7,0xAB,0x76,
    0xCA,0x82,0xC9,0x7D,0xFA,0x59,0x47,0xF0,0xAD,0xD4,0xA2,0xAF,0x9C,0xA4,0x72,0xC0,
    0xB7,0xFD,0x93,0x26,0x36,0x3F,0xF7,0xCC,0x34,0xA5,0xE5,0xF1,0x71,0xD8,0x31,0x15,
    0x04,0xC7,0x23,0xC3,0x18,0x96,0x05,0x9A,0x07,0x12,0x80,0xE2,0xEB,0x27,0xB2,0x75,
    0x09,0x83,0x2C,0x1A,0x1B,0x6E,0x5A,0xA0,0x52,0x3B,0xD6,0xB3,0x29,0xE3,0x2F,0x84,
    0x53,0xD1,0x00,0xED,0x20,0xFC,0xB1,0x5B,0x6A,0xCB,0xBE,0x39,0x4A,0x4C,0x58,0xCF,
    0xD0,0xEF,0xAA,0xFB,0x43,0x4D,0x33,0x85,0x45,0xF9,0x02,0x7F,0x50,0x3C,0x9F,0xA8,
    0x51,0xA3,0x40,0x8F,0x92,0x9D,0x38,0xF5,0xBC,0xB6,0xDA,0x21,0x10,0xFF,0xF3,0xD2,
    0xCD,0x0C,0x13,0xEC,0x5F,0x97,0x44,0x17,0xC4,0xA7,0x7E,0x3D,0x64,0x5D,0x19,0x73,
    0x60,0x81,0x4F,0xDC,0x22,0x2A,0x90,0x88,0x46,0xEE,0xB8,0x14,0xDE,0x5E,0x0B,0xDB,
    0xE0,0x32,0x3A,0x0A,0x49,0x06,0x24,0x5C,0xC2,0xD3,0xAC,0x62,0x91,0x95,0xE4,0x79,
    0xE7,0xC8,0x37,0x6D,0x8D,0xD5,0x4E,0xA9,0x6C,0x56,0xF4,0xEA,0x65,0x7A,0xAE,0x08,
    0xBA,0x78,0x25,0x2E,0x1C,0xA6,0xB4,0xC6,0xE8,0xDD,0x74,0x1F,0x4B,0xBD,0x8B,0x8A,
    0x70,0x3E,0xB5,0x66,0x48,0x03,0xF6,0x0E,0x61,0x35,0x57,0xB9,0x86,0xC1,0x1D,0x9E,
    0xE1,0xF8,0x98,0x11,0x69,0xD9,0x8E,0x94,0x9B,0x1E,0x87,0xE9,0xCE,0x55,0x28,0xDF,
    0x8C,0xA1,0x89,0x0D,0xBF,0xE6,0x42,0x68,0x41,0x99,0x2D,0x0F,0xB0,0x54,0xBB,0x16
};

/* AES round constants */
static const uint8_t rcon[10] = {
    0x01, 0x02, 0x04, 0x08, 0x10,
    0x20, 0x40, 0x80, 0x1B, 0x36
};


/* ================================================================
 * GF(2^8) Multiplication
 * ================================================================ */

static uint8_t
gfmul(uint8_t a, uint8_t b)
{
    uint8_t p = 0;
    int i;

    for(i = 0; i < 8; i++)
    {
        if(b & 1)
            p ^= a;
        a = (a << 1) ^ (a & 0x80 ? 0x1B : 0);
        b >>= 1;
    }

    return p;
}


/* ================================================================
 * AES-256 Key Expansion
 * ================================================================ */

typedef struct
{
    uint8_t round_keys[240]; /* 15 rounds * 16 bytes = 240 */
    int     rounds;          /* 14 for AES-256 */
} AES256_CTX;


static void
aes256_key_expand(AES256_CTX *ctx, const uint8_t key[32])
{
    uint8_t temp[4];
    int i;

    /* First 32 bytes of round keys are the key itself */
    memcpy(ctx->round_keys, key, 32);

    /* Expand remaining round keys */
    for(i = 8; i < 60; i++) /* 60 = 4 * 15 */
    {
        memcpy(temp, &ctx->round_keys[(i - 1) * 4], 4);

        if(i % 8 == 0)
        {
            /* RotWord + SubWord + Rcon */
            uint8_t t = temp[0];
            temp[0] = sbox[temp[1]] ^ rcon[i / 8 - 1];
            temp[1] = sbox[temp[2]];
            temp[2] = sbox[temp[3]];
            temp[3] = sbox[t];
        }
        else if(i % 8 == 4)
        {
            /* SubWord only */
            temp[0] = sbox[temp[0]];
            temp[1] = sbox[temp[1]];
            temp[2] = sbox[temp[2]];
            temp[3] = sbox[temp[3]];
        }

        ctx->round_keys[i * 4 + 0] = ctx->round_keys[(i - 8) * 4 + 0] ^ temp[0];
        ctx->round_keys[i * 4 + 1] = ctx->round_keys[(i - 8) * 4 + 1] ^ temp[1];
        ctx->round_keys[i * 4 + 2] = ctx->round_keys[(i - 8) * 4 + 2] ^ temp[2];
        ctx->round_keys[i * 4 + 3] = ctx->round_keys[(i - 8) * 4 + 3] ^ temp[3];
    }

    ctx->rounds = 14;
}


/* ================================================================
 * AES Block Encrypt (single 16-byte block)
 * ================================================================ */

static void
aes256_encrypt_block(const AES256_CTX *ctx, const uint8_t in[16], uint8_t out[16])
{
    uint8_t state[16];
    int round, i, j;

    /* Copy input to state (column-major) */
    for(i = 0; i < 16; i++)
        state[i] = in[i];

    /* AddRoundKey (round 0) */
    for(i = 0; i < 16; i++)
        state[i] ^= ctx->round_keys[i];

    /* Rounds 1 to 13 */
    for(round = 1; round < ctx->rounds; round++)
    {
        /* SubBytes */
        for(i = 0; i < 16; i++)
            state[i] = sbox[state[i]];

        /* ShiftRows */
        {
            uint8_t t;
            /* Row 1: shift left 1 */
            t = state[1];
            state[1] = state[5];
            state[5] = state[9];
            state[9] = state[13];
            state[13] = t;
            /* Row 2: shift left 2 */
            t = state[2];
            state[2] = state[10];
            state[10] = t;
            t = state[6];
            state[6] = state[14];
            state[14] = t;
            /* Row 3: shift left 3 */
            t = state[15];
            state[15] = state[11];
            state[11] = state[7];
            state[7] = state[3];
            state[3] = t;
        }

        /* MixColumns */
        for(j = 0; j < 4; j++)
        {
            uint8_t s0 = state[j * 4 + 0];
            uint8_t s1 = state[j * 4 + 1];
            uint8_t s2 = state[j * 4 + 2];
            uint8_t s3 = state[j * 4 + 3];

            state[j * 4 + 0] = gfmul(s0, 2) ^ gfmul(s1, 3) ^ s2 ^ s3;
            state[j * 4 + 1] = s0 ^ gfmul(s1, 2) ^ gfmul(s2, 3) ^ s3;
            state[j * 4 + 2] = s0 ^ s1 ^ gfmul(s2, 2) ^ gfmul(s3, 3);
            state[j * 4 + 3] = gfmul(s0, 3) ^ s1 ^ s2 ^ gfmul(s3, 2);
        }

        /* AddRoundKey */
        for(i = 0; i < 16; i++)
            state[i] ^= ctx->round_keys[round * 16 + i];
    }

    /* Final round (no MixColumns) */
    for(i = 0; i < 16; i++)
        state[i] = sbox[state[i]];

    {
        uint8_t t;
        t = state[1];
        state[1] = state[5];
        state[5] = state[9];
        state[9] = state[13];
        state[13] = t;
        t = state[2];
        state[2] = state[10];
        state[10] = t;
        t = state[6];
        state[6] = state[14];
        state[14] = t;
        t = state[15];
        state[15] = state[11];
        state[11] = state[7];
        state[7] = state[3];
        state[3] = t;
    }

    for(i = 0; i < 16; i++)
        state[i] ^= ctx->round_keys[ctx->rounds * 16 + i];

    memcpy(out, state, 16);
}


/* ================================================================
 * AES Block Decrypt (single 16-byte block)
 * ================================================================ */

static const uint8_t inv_sbox[256] = {
    0x52,0x09,0x6A,0xD5,0x30,0x36,0xA5,0x38,0xBF,0x40,0xA3,0x9E,0x81,0xF3,0xD7,0xFB,
    0x7C,0xE3,0x39,0x82,0x9B,0x2F,0xFF,0x87,0x34,0x8E,0x43,0x44,0xC4,0xDE,0xE9,0xCB,
    0x54,0x7B,0x94,0x32,0xA6,0xC2,0x23,0x3D,0xEE,0x4C,0x95,0x0B,0x42,0xFA,0xC3,0x4E,
    0x08,0x2E,0xA1,0x66,0x28,0xD9,0x24,0xB2,0x76,0x5B,0xA2,0x49,0x6D,0x8B,0xD1,0x25,
    0x72,0xF8,0xF6,0x64,0x86,0x68,0x98,0x16,0xD4,0xA4,0x5C,0xCC,0x5D,0x65,0xB6,0x92,
    0x6C,0x70,0x48,0x50,0xFD,0xED,0xB9,0xDA,0x5E,0x15,0x46,0x57,0xA7,0x8D,0x9D,0x84,
    0x90,0xD8,0xAB,0x00,0x8C,0xBC,0xD3,0x0A,0xF7,0xE4,0x58,0x05,0xB8,0xB3,0x45,0x06,
    0xD0,0x2C,0x1E,0x8F,0xCA,0x3F,0x0F,0x02,0xC1,0xAF,0xBD,0x03,0x01,0x13,0x8A,0x6B,
    0x3A,0x91,0x11,0x41,0x4F,0x67,0xDC,0xEA,0x97,0xF2,0xCF,0xCE,0xF0,0xB4,0xE6,0x73,
    0x96,0xAC,0x74,0x22,0xE7,0xAD,0x35,0x85,0xE2,0xF9,0x37,0xE8,0x1C,0x75,0xDF,0x6E,
    0x47,0xF1,0x1A,0x71,0x1D,0x29,0xC5,0x89,0x6F,0xB7,0x62,0x0E,0xAA,0x18,0xBE,0x1B,
    0xFC,0x56,0x3E,0x4B,0xC6,0xD2,0x79,0x20,0x9A,0xDB,0xC0,0xFE,0x78,0xCD,0x5A,0xF4,
    0x1F,0xDD,0xA8,0x33,0x88,0x07,0xC7,0x31,0xB1,0x12,0x10,0x59,0x27,0x80,0xEC,0x5F,
    0x60,0x51,0x7F,0xA9,0x19,0xB5,0x4A,0x0D,0x2D,0xE5,0x7A,0x9F,0x93,0xC9,0x9C,0xEF,
    0xA0,0xE0,0x3B,0x4D,0xAE,0x2A,0xF5,0xB0,0xC8,0xEB,0xBB,0x3C,0x83,0x53,0x99,0x61,
    0x17,0x2B,0x04,0x7E,0xBA,0x77,0xD6,0x26,0xE1,0x69,0x14,0x63,0x55,0x21,0x0C,0x7D
};

static void
aes256_decrypt_block(const AES256_CTX *ctx, const uint8_t in[16], uint8_t out[16])
{
    uint8_t state[16];
    int round, i, j;

    for(i = 0; i < 16; i++)
        state[i] = in[i];

    /* AddRoundKey (final round key) */
    for(i = 0; i < 16; i++)
        state[i] ^= ctx->round_keys[ctx->rounds * 16 + i];

    /* Inverse rounds 13 down to 1 */
    for(round = ctx->rounds - 1; round >= 1; round--)
    {
        /* InvShiftRows */
        {
            uint8_t t;
            t = state[13];
            state[13] = state[9];
            state[9] = state[5];
            state[5] = state[1];
            state[1] = t;
            t = state[10];
            state[10] = state[2];
            state[2] = t;
            t = state[14];
            state[14] = state[6];
            state[6] = t;
            t = state[3];
            state[3] = state[7];
            state[7] = state[11];
            state[11] = state[15];
            state[15] = t;
        }

        /* InvSubBytes */
        for(i = 0; i < 16; i++)
            state[i] = inv_sbox[state[i]];

        /* AddRoundKey */
        for(i = 0; i < 16; i++)
            state[i] ^= ctx->round_keys[round * 16 + i];

        /* InvMixColumns */
        for(j = 0; j < 4; j++)
        {
            uint8_t s0 = state[j * 4 + 0];
            uint8_t s1 = state[j * 4 + 1];
            uint8_t s2 = state[j * 4 + 2];
            uint8_t s3 = state[j * 4 + 3];

            state[j * 4 + 0] = gfmul(s0, 0x0E) ^ gfmul(s1, 0x0B) ^ gfmul(s2, 0x0D) ^ gfmul(s3, 0x09);
            state[j * 4 + 1] = gfmul(s0, 0x09) ^ gfmul(s1, 0x0E) ^ gfmul(s2, 0x0B) ^ gfmul(s3, 0x0D);
            state[j * 4 + 2] = gfmul(s0, 0x0D) ^ gfmul(s1, 0x09) ^ gfmul(s2, 0x0E) ^ gfmul(s3, 0x0B);
            state[j * 4 + 3] = gfmul(s0, 0x0B) ^ gfmul(s1, 0x0D) ^ gfmul(s2, 0x09) ^ gfmul(s3, 0x0E);
        }
    }

    /* Final round: InvShiftRows + InvSubBytes (no InvMixColumns) */
    /* InvShiftRows */
    {
        uint8_t t;
        t = state[13];
        state[13] = state[9];
        state[9] = state[5];
        state[5] = state[1];
        state[1] = t;
        t = state[10];
        state[10] = state[2];
        state[2] = t;
        t = state[14];
        state[14] = state[6];
        state[6] = t;
        t = state[3];
        state[3] = state[7];
        state[7] = state[11];
        state[11] = state[15];
        state[15] = t;
    }

    /* InvSubBytes */
    for(i = 0; i < 16; i++)
        state[i] = inv_sbox[state[i]];

    /* AddRoundKey (round 0) */
    for(i = 0; i < 16; i++)
        state[i] ^= ctx->round_keys[i];

    memcpy(out, state, 16);
}


/* ================================================================
 * CBC Mode Encrypt with PKCS#7 Padding
 * ================================================================ */

int
nba_aes_cbc_encrypt(
    const uint8_t *key,
    const uint8_t *iv,
    const uint8_t *plaintext,
    size_t pt_len,
    uint8_t *ciphertext,
    size_t *ct_len
)
{
    AES256_CTX ctx;
    uint8_t block[16];
    uint8_t prev[16];
    size_t pad_len;
    size_t num_blocks;
    size_t i, j;

    if(key == NULL || iv == NULL || ciphertext == NULL || ct_len == NULL)
        return -1;

    if(plaintext == NULL && pt_len != 0)
        return -1;

    aes256_key_expand(&ctx, key);

    /* PKCS#7 padding: always add at least 1 byte */
    pad_len = NBA_AES_BLOCK_SIZE - (pt_len % NBA_AES_BLOCK_SIZE);
    *ct_len = pt_len + pad_len;
    num_blocks = *ct_len / NBA_AES_BLOCK_SIZE;

    /* CBC encrypt */
    memcpy(prev, iv, 16);

    for(i = 0; i < num_blocks; i++)
    {
        /* Build block with PKCS#7 padding */
        for(j = 0; j < 16; j++)
        {
            size_t idx = i * 16 + j;

            if(idx < pt_len)
                block[j] = plaintext[idx];
            else
                block[j] = (uint8_t)pad_len;
        }

        /* XOR with previous ciphertext block (CBC) */
        for(j = 0; j < 16; j++)
            block[j] ^= prev[j];

        /* Encrypt block */
        aes256_encrypt_block(&ctx, block, ciphertext + i * 16);

        /* Save ciphertext for next CBC iteration */
        memcpy(prev, ciphertext + i * 16, 16);
    }

    return 0;
}


/* ================================================================
 * CBC Mode Decrypt with PKCS#7 Unpadding
 * ================================================================ */

int
nba_aes_cbc_decrypt(
    const uint8_t *key,
    const uint8_t *iv,
    const uint8_t *ciphertext,
    size_t ct_len,
    uint8_t *plaintext,
    size_t *pt_len
)
{
    AES256_CTX ctx;
    uint8_t block[16];
    uint8_t prev[16];
    uint8_t pad_val;
    size_t num_blocks;
    size_t i, j;

    if(key == NULL || iv == NULL || ciphertext == NULL ||
       plaintext == NULL || pt_len == NULL)
        return -1;

    if(ct_len == 0 || ct_len % NBA_AES_BLOCK_SIZE != 0)
        return -1;

    aes256_key_expand(&ctx, key);

    num_blocks = ct_len / 16;

    /* CBC decrypt */
    memcpy(prev, iv, 16);

    for(i = 0; i < num_blocks; i++)
    {
        /* Decrypt block */
        aes256_decrypt_block(&ctx, ciphertext + i * 16, block);

        /* XOR with previous ciphertext block */
        for(j = 0; j < 16; j++)
            plaintext[i * 16 + j] = block[j] ^ prev[j];

        /* Save ciphertext for next iteration */
        memcpy(prev, ciphertext + i * 16, 16);
    }

    /* Validate and remove PKCS#7 padding */
    pad_val = plaintext[ct_len - 1];

    if(pad_val == 0 || pad_val > 16)
        return -1;

    /* Verify all padding bytes */
    for(i = 0; i < pad_val; i++)
    {
        if(plaintext[ct_len - 1 - i] != pad_val)
            return -1;
    }

    *pt_len = ct_len - pad_val;

    return 0;
}
