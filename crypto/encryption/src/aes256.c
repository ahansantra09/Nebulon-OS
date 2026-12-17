/*
 * aes256.c - Freestanding AES-256 Implementation
 *
 * Pure C AES-256 for UEFI boot environment.
 * No stdlib beyond <stdint.h>, no heap, no OpenSSL.
 * Based on FIPS 197.
 *
 * Nebulon Security Module v7.0
 */

#include "aes256.h"
#include <string.h>

/*
 * Constant-time arithmetic AES S-box.
 * Fixed-iteration GF(2^8) arithmetic avoids secret-dependent table lookups.
 */
static uint8_t gf256_mul_ct(uint8_t a, uint8_t b)
{
    uint8_t result = 0;
    unsigned int i;
    for (i = 0; i < 8; ++i) {
        uint8_t bit_mask = (uint8_t)(0U - (unsigned int)(b & 1U));
        uint8_t high_mask = (uint8_t)(0U - (unsigned int)(a >> 7));
        result ^= (uint8_t)(a & bit_mask);
        a = (uint8_t)((a << 1) ^ (0x1bU & high_mask));
        b >>= 1;
    }
    return result;
}

static uint8_t rotl8(uint8_t x, unsigned int n)
{
    return (uint8_t)((x << n) | (x >> (8U - n)));
}

static uint8_t aes_sbox_ct(uint8_t x)
{
    uint8_t x2 = gf256_mul_ct(x, x);
    uint8_t x4 = gf256_mul_ct(x2, x2);
    uint8_t x8 = gf256_mul_ct(x4, x4);
    uint8_t x16 = gf256_mul_ct(x8, x8);
    uint8_t x32 = gf256_mul_ct(x16, x16);
    uint8_t x64 = gf256_mul_ct(x32, x32);
    uint8_t x128 = gf256_mul_ct(x64, x64);
    uint8_t inverse = gf256_mul_ct(
        gf256_mul_ct(gf256_mul_ct(x2, x4), gf256_mul_ct(x8, x16)),
        gf256_mul_ct(x32, gf256_mul_ct(x64, x128)));
    return (uint8_t)(inverse ^ rotl8(inverse, 1) ^
                     rotl8(inverse, 2) ^ rotl8(inverse, 3) ^
                     rotl8(inverse, 4) ^ 0x63U);
}

static void secure_zero(void *ptr, size_t length)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (length-- != 0) *p++ = 0;
}

/* ============================================================
 * Round Constants (FIPS 197, Section 5.2)
 * ============================================================ */

static const uint8_t rcon[10] = {
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36
};

/* ============================================================
 * GF(2^8) multiplication for MixColumns
 * ============================================================ */

static uint8_t gfmul2(uint8_t x)
{
    return (uint8_t)((x << 1) ^ (0x1bU & (uint8_t)(0U - (unsigned int)(x >> 7))));
}

static uint8_t gfmul3(uint8_t x)
{
    return gfmul2(x) ^ x;
}

/* ============================================================
 * Key Expansion (FIPS 197, Section 5.3)
 * ============================================================ */

void aes256_expand_key(const uint8_t key[AES256_KEY_SIZE],
                       uint8_t expanded_key[AES256_EXP_KEY_SIZE])
{
    int i;
    uint8_t temp[4];

    /* First 32 bytes are the original key */
    for(i = 0; i < AES256_KEY_SIZE; i++)
        expanded_key[i] = key[i];

    /* Generate remaining round keys */
    for(i = AES256_KEY_SIZE; i < AES256_EXP_KEY_SIZE; i += 4)
    {
        temp[0] = expanded_key[i - 4];
        temp[1] = expanded_key[i - 3];
        temp[2] = expanded_key[i - 2];
        temp[3] = expanded_key[i - 1];

        if((i % AES256_KEY_SIZE) == 0)
        {
            /* RotWord + SubWord + Rcon */
            uint8_t t = temp[0];
            temp[0] = aes_sbox_ct(temp[1]) ^ rcon[i / AES256_KEY_SIZE - 1];
            temp[1] = aes_sbox_ct(temp[2]);
            temp[2] = aes_sbox_ct(temp[3]);
            temp[3] = aes_sbox_ct(t);
        }
        else if((i % AES256_KEY_SIZE) == 16)
        {
            /* Extra SubWord for AES-256 */
            temp[0] = aes_sbox_ct(temp[0]);
            temp[1] = aes_sbox_ct(temp[1]);
            temp[2] = aes_sbox_ct(temp[2]);
            temp[3] = aes_sbox_ct(temp[3]);
        }

        expanded_key[i + 0] = expanded_key[i - AES256_KEY_SIZE + 0] ^ temp[0];
        expanded_key[i + 1] = expanded_key[i - AES256_KEY_SIZE + 1] ^ temp[1];
        expanded_key[i + 2] = expanded_key[i - AES256_KEY_SIZE + 2] ^ temp[2];
        expanded_key[i + 3] = expanded_key[i - AES256_KEY_SIZE + 3] ^ temp[3];
    }
    secure_zero(temp, sizeof(temp));
}

/* ============================================================
 * Single Block Encryption (FIPS 197, Section 5.1)
 * ============================================================ */

void aes256_encrypt_block(uint8_t block[AES256_BLOCK_SIZE],
                          const uint8_t expanded_key[AES256_EXP_KEY_SIZE])
{
    int round, i;
    uint8_t temp[16];

    /* AddRoundKey (round 0) */
    for(i = 0; i < 16; i++)
        block[i] ^= expanded_key[i];

    for(round = 1; round <= AES256_ROUNDS; round++)
    {
        /* SubBytes */
        for(i = 0; i < 16; i++)
            block[i] = aes_sbox_ct(block[i]);

        /* ShiftRows (column-major state) */
        /* Row 0: no shift */
        /* Row 1: shift left by 1 */
        temp[0]  = block[0];
        temp[1]  = block[5];
        temp[2]  = block[10];
        temp[3]  = block[15];
        temp[4]  = block[4];
        temp[5]  = block[9];
        temp[6]  = block[14];
        temp[7]  = block[3];
        temp[8]  = block[8];
        temp[9]  = block[13];
        temp[10] = block[2];
        temp[11] = block[7];
        temp[12] = block[12];
        temp[13] = block[1];
        temp[14] = block[6];
        temp[15] = block[11];

        for(i = 0; i < 16; i++)
            block[i] = temp[i];

        /* MixColumns (skip on last round) */
        if(round < AES256_ROUNDS)
        {
            for(i = 0; i < 16; i += 4)
            {
                uint8_t a0 = block[i + 0];
                uint8_t a1 = block[i + 1];
                uint8_t a2 = block[i + 2];
                uint8_t a3 = block[i + 3];

                block[i + 0] = gfmul2(a0) ^ gfmul3(a1) ^ a2 ^ a3;
                block[i + 1] = a0 ^ gfmul2(a1) ^ gfmul3(a2) ^ a3;
                block[i + 2] = a0 ^ a1 ^ gfmul2(a2) ^ gfmul3(a3);
                block[i + 3] = gfmul3(a0) ^ a1 ^ a2 ^ gfmul2(a3);
            }
        }

        /* AddRoundKey */
        for(i = 0; i < 16; i++)
            block[i] ^= expanded_key[round * 16 + i];
    }
    secure_zero(temp, sizeof(temp));
}

/* ============================================================
 * AES-256-CTR Mode (for GCM)
 * ============================================================ */

static void aes256_ctr_increment(uint8_t counter[AES256_BLOCK_SIZE])
{
    int i;
    for(i = AES256_BLOCK_SIZE - 1; i >= 0; i--)
    {
        if(++counter[i] != 0)
            break;
    }
}

void aes256_ctr_crypt(const uint8_t key[AES256_KEY_SIZE],
                      const uint8_t nonce[AES256_BLOCK_SIZE],
                      uint64_t initial_counter,
                      const uint8_t *plaintext, uint8_t *ciphertext,
                      size_t length)
{
    uint8_t expanded_key[AES256_EXP_KEY_SIZE];
    uint8_t counter_block[AES256_BLOCK_SIZE];
    size_t i, j;

    aes256_expand_key(key, expanded_key);

    /* Set up counter: nonce || counter */
    for(i = 0; i < 12; i++)
        counter_block[i] = nonce[i];
    counter_block[12] = (uint8_t)(initial_counter >> 24);
    counter_block[13] = (uint8_t)(initial_counter >> 16);
    counter_block[14] = (uint8_t)(initial_counter >> 8);
    counter_block[15] = (uint8_t)(initial_counter);

    for(i = 0; i < length; i += AES256_BLOCK_SIZE)
    {
        /* Encrypt counter block to produce keystream */
        uint8_t keystream[AES256_BLOCK_SIZE];
        memcpy(keystream, counter_block, AES256_BLOCK_SIZE);
        aes256_encrypt_block(keystream, expanded_key);

        /* XOR plaintext with keystream */
        for(j = 0; j < AES256_BLOCK_SIZE && (i + j) < length; j++)
            ciphertext[i + j] = plaintext[i + j] ^ keystream[j];

        secure_zero(keystream, sizeof(keystream));
        aes256_ctr_increment(counter_block);
    }

    /* Zero expanded key and counter */
    for(i = 0; i < AES256_EXP_KEY_SIZE; i++)
        expanded_key[i] = 0;
    secure_zero(expanded_key, sizeof(expanded_key));
    secure_zero(counter_block, sizeof(counter_block));
}
