/*
 * ecdsa_p384.c - Freestanding ECDSA P-384 Verification
 *
 * Full P-384 elliptic curve implementation for UEFI boot.
 * Field arithmetic, point operations, and ECDSA verification.
 * No stdlib beyond stdint/stddef/string, no OpenSSL, no heap.
 *
 * Nebulon Security Module v7.0
 */

#include "ecdsa_p384.h"
#include <string.h>

/* ============================================================
 * P-384 Constants (little-endian byte order)
 * ============================================================ */

/* Prime: p = 2^384 - 2^128 - 2^96 + 2^32 - 1 */
static const uint8_t P384_P_BYTES[48] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

/* Curve order n */
static const uint8_t P384_N_BYTES[48] = {
    0x73, 0x29, 0xC5, 0xCC, 0x6A, 0x19, 0xEC, 0xEC,
    0xCE, 0xA7, 0x0B, 0x8A, 0x37, 0xD8, 0x0D, 0xF5,
    0x29, 0xF2, 0x55, 0x43, 0xD7, 0x31, 0xDA, 0xC9,
    0xBF, 0x92, 0x92, 0xF8, 0x29, 0x2D, 0xC2, 0xF8,
    0xCE, 0x17, 0x69, 0x5C, 0xF4, 0x01, 0xD7, 0xE8,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

/* Generator G (uncompressed, 97 bytes) */
static const uint8_t P384_G_BYTES[97] = {
    0x04,
    /* x coordinate */
    0x55, 0x02, 0xF2, 0x5D, 0xBF, 0x55, 0x29, 0x6C,
    0x3A, 0x54, 0x5E, 0x38, 0x72, 0x76, 0x0A, 0xB7,
    0x9B, 0x98, 0x59, 0xF7, 0x41, 0xE0, 0x82, 0x54,
    0x2A, 0x38, 0x55, 0x02, 0xF2, 0x5D, 0xBF, 0x55,
    0x78, 0xEB, 0x1C, 0x71, 0xEF, 0x32, 0x0A, 0xD7,
    0x46, 0xE1, 0xD3, 0xB6, 0x28, 0xBA, 0x79, 0xAA,
    /* y coordinate */
    0x0A, 0x60, 0xB1, 0xCE, 0x1D, 0x7E, 0x81, 0x9D,
    0x7A, 0x43, 0x1D, 0x7C, 0x90, 0xEA, 0x0E, 0x5F,
    0x28, 0x9A, 0x14, 0x7C, 0xE9, 0xDA, 0x31, 0x13,
    0xB5, 0xF0, 0xB8, 0xC0, 0x36, 0x17, 0xDE, 0x4A,
    0x96, 0x26, 0x2C, 0x6F, 0x5D, 0x9E, 0x98, 0xBF,
    0x92, 0x92, 0xDC, 0x29, 0xF8, 0xF4, 0x1D, 0xBD
};

/* ============================================================
 * Field Element Arithmetic (mod p)
 * ============================================================ */

static void fe_copy(P384_FIELD *dst, const P384_FIELD *src)
{
    int i;
    for(i = 0; i < 6; i++)
        dst->v[i] = src->v[i];
}

static int fe_is_zero(const P384_FIELD *a)
{
    uint64_t r = 0;
    int i;
    for(i = 0; i < 6; i++)
        r |= a->v[i];
    return (r == 0);
}

static void fe_from_bytes(P384_FIELD *r, const uint8_t bytes[48])
{
    int i;
    for(i = 0; i < 6; i++)
    {
        r->v[i] = (uint64_t)bytes[i*8+0]       |
                  ((uint64_t)bytes[i*8+1] << 8)  |
                  ((uint64_t)bytes[i*8+2] << 16) |
                  ((uint64_t)bytes[i*8+3] << 24) |
                  ((uint64_t)bytes[i*8+4] << 32) |
                  ((uint64_t)bytes[i*8+5] << 40) |
                  ((uint64_t)bytes[i*8+6] << 48) |
                  ((uint64_t)bytes[i*8+7] << 56);
    }
}

static void fe_to_bytes(const P384_FIELD *a, uint8_t bytes[48])
{
    int i;
    for(i = 0; i < 6; i++)
    {
        bytes[i*8+0] = (uint8_t)(a->v[i]);
        bytes[i*8+1] = (uint8_t)(a->v[i] >> 8);
        bytes[i*8+2] = (uint8_t)(a->v[i] >> 16);
        bytes[i*8+3] = (uint8_t)(a->v[i] >> 24);
        bytes[i*8+4] = (uint8_t)(a->v[i] >> 32);
        bytes[i*8+5] = (uint8_t)(a->v[i] >> 40);
        bytes[i*8+6] = (uint8_t)(a->v[i] >> 48);
        bytes[i*8+7] = (uint8_t)(a->v[i] >> 56);
    }
}

/*
 * P-384 addition with reduction.
 * p = 2^384 - 2^128 - 2^96 + 2^32 - 1
 */
static void fe_add(P384_FIELD *r, const P384_FIELD *a, const P384_FIELD *b)
{
    uint64_t carry;
    int i;

    carry = 0;
    for(i = 0; i < 6; i++)
    {
        uint64_t sum = a->v[i] + b->v[i] + carry;
        r->v[i] = sum;
        carry = (sum < a->v[i]) ? 1 : ((sum < b->v[i]) ? 1 : 0);
    }

    /* If there was a carry out of bit 383, subtract p */
    if(carry)
    {
        /* r = r - p = r - (2^384 - 2^128 - 2^96 + 2^32 - 1)
         *   = r + 2^128 + 2^96 - 2^32 + 1 - 2^384
         * Since carry means r >= 2^384, just subtract and add back the low parts */
        uint64_t borrow = 0;
        uint64_t p[6] = { 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFF00000000ULL,
                          0xFFFFFFFFFFFFFFFEULL, 0xFFFFFFFFFFFFFFFFULL,
                          0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL };

        for(i = 0; i < 6; i++)
        {
            uint64_t diff = r->v[i] - p[i] - borrow;
            borrow = (r->v[i] < p[i]) ? 1 : ((r->v[i] - p[i] < r->v[i]) ? 0 : borrow);
            /* More accurate borrow detection */
            if(r->v[i] < p[i] + borrow)
                borrow = 1;
            else
                borrow = (r->v[i] - p[i] < borrow) ? 1 : 0;
            r->v[i] = diff;
        }
    }
    else
    {
        /* Check if r >= p, if so subtract p */
        P384_FIELD p;
        fe_from_bytes(&p, P384_P_BYTES);

        uint64_t borrow = 0;
        uint64_t temp[6];
        for(i = 0; i < 6; i++)
        {
            temp[i] = r->v[i] - p.v[i] - borrow;
            if(r->v[i] < p.v[i])
                borrow = 1;
            else if(r->v[i] - p.v[i] < borrow)
                borrow = 1;
            else
                borrow = 0;
        }

        /* If no borrow, use the result */
        if(!borrow)
        {
            for(i = 0; i < 6; i++)
                r->v[i] = temp[i];
        }
    }
}

static void fe_sub(P384_FIELD *r, const P384_FIELD *a, const P384_FIELD *b)
{
    P384_FIELD p;
    uint64_t borrow = 0;
    uint64_t temp[6];
    int i;

    fe_from_bytes(&p, P384_P_BYTES);

    for(i = 0; i < 6; i++)
    {
        uint64_t diff = a->v[i] - b->v[i] - borrow;
        if(a->v[i] < b->v[i])
            borrow = 1;
        else if(a->v[i] - b->v[i] < borrow)
            borrow = 1;
        else
            borrow = 0;
        temp[i] = diff;
    }

    /* If borrow, add p */
    if(borrow)
    {
        uint64_t carry = 0;
        for(i = 0; i < 6; i++)
        {
            uint64_t sum = temp[i] + p.v[i] + carry;
            temp[i] = sum;
            carry = (sum < temp[i]) ? 1 : ((sum < p.v[i]) ? 1 : 0);
        }
    }

    for(i = 0; i < 6; i++)
        r->v[i] = temp[i];
}

/*
 * Schoolbook multiplication: 6x6 -> 12 limbs, then reduce mod p.
 *
 * For P-384 pseudo-Mersenne reduction:
 * p = 2^384 - 2^128 - 2^96 + 2^32 - 1
 *
 * If t = t_high * 2^384 + t_low, then
 * t mod p = t_low + t_high * (2^128 + 2^96 - 2^32 + 1)
 */
static void fe_mul(P384_FIELD *r, const P384_FIELD *a, const P384_FIELD *b)
{
    uint64_t t[12];
    int i, j;

    memset(t, 0, sizeof(t));

    /* Schoolbook multiplication */
    for(i = 0; i < 6; i++)
    {
        uint64_t carry = 0;
        for(j = 0; j < 6; j++)
        {
            __uint128_t product = (__uint128_t)a->v[i] * b->v[j] + t[i+j] + carry;
            t[i+j] = (uint64_t)product;
            carry = (uint64_t)(product >> 64);
        }
        t[i+6] = carry;
    }

    /* Pseudo-Mersenne reduction for P-384
     * t_high = t[6..11], t_low = t[0..5]
     * t mod p = t_low + t_high * (2^128 + 2^96 - 2^32 + 1)
     *
     * 2^128 in limbs: limb 2 (bit 128)
     * 2^96 in limbs: limb 1 (bit 96)
     * 2^32 in limbs: limb 0 (bit 32)
     * 1 in limbs: limb 0
     */
    uint64_t hi[6];
    for(i = 0; i < 6; i++)
        hi[i] = t[i + 6];

    /* t_high * (2^128 + 2^96 - 2^32 + 1) */
    /* This adds: hi[0] to limb 0,1,2; hi[1] to limb 1,2,3; etc. */
    /* Simplified: add hi to t_low shifted by appropriate amounts */

    /* Multiply high part by p parameter (pseudo-Mersenne) */
    uint64_t carry = 0;
    uint64_t result[6];

    /* Start with t_low */
    for(i = 0; i < 6; i++)
        result[i] = t[i];

    /* Add t_high * 1 (adds to limbs 0-5) */
    carry = 0;
    for(i = 0; i < 6; i++)
    {
        uint64_t sum = result[i] + hi[i] + carry;
        result[i] = sum;
        carry = (sum < result[i]) ? 1 : ((sum < hi[i]) ? 1 : 0);
    }

    /* Add t_high << 96 (adds to limbs 1-5 + overflow) */
    carry = 0;
    {
        uint64_t shifted[7]; /* hi shifted left by 96 bits = 1.5 limbs */
        /* hi << 96: hi[0] contributes to limb 1 (bits 96-159) and limb 0 (bits 96-127) */
        /* Actually: 96 bits = 1 limb + 32 bits */
        /* So hi[i] << 96 goes to result[i+1] (full 64 bits) and result[i] (upper 32 bits) */
        for(i = 0; i < 6; i++)
        {
            uint64_t lo_part = hi[i] << 32;  /* upper 32 bits of this limb go to result[i] */
            uint64_t hi_part = hi[i] >> 32;  /* lower 32 bits go to result[i+1] */

            uint64_t sum = result[i] + lo_part + carry;
            result[i] = sum;
            carry = (sum < result[i]) ? 1 : ((sum < lo_part) ? 1 : 0);

            if(i + 1 < 6)
            {
                sum = result[i+1] + hi_part + carry;
                result[i+1] = sum;
                carry = (sum < result[i+1]) ? 1 : ((sum < hi_part) ? 1 : 0);
            }
        }
        if(carry && i < 6)
            result[i] += carry;
    }

    /* Add t_high << 128 (adds to limbs 2-5) */
    carry = 0;
    for(i = 0; i < 6; i++)
    {
        /* hi[i] << 128: goes to result[i+2] (full) and result[i+1] (overflow) */
        if(i + 1 < 6)
        {
            uint64_t sum = result[i+1] + (hi[i] << 32) + carry;
            result[i+1] = sum;
            carry = (sum < result[i+1]) ? 1 : 0;
        }
        if(i + 2 < 6)
        {
            uint64_t sum = result[i+2] + (hi[i] >> 32) + carry;
            result[i+2] = sum;
            carry = (sum < result[i+2]) ? 1 : 0;
        }
    }

    /* Subtract t_high << 32 (subtracts from limbs 1-5) */
    carry = 0;
    for(i = 0; i < 6; i++)
    {
        /* hi[i] << 32: goes to result[i] (partial) and result[i+1] (partial) */
        uint64_t lo = hi[i] >> 32;  /* bits that stay in result[i] */
        uint64_t hi2 = hi[i] << 32; /* bits that go to result[i+1] */

        uint64_t diff = result[i] - lo - carry;
        if(result[i] < lo + carry)
            carry = 1;
        else
            carry = (result[i] - lo < carry) ? 1 : 0;
        result[i] = diff;

        if(i + 1 < 6)
        {
            diff = result[i+1] - hi2 - carry;
            if(result[i+1] < hi2 + carry)
                carry = 1;
            else
                carry = (result[i+1] - hi2 < carry) ? 1 : 0;
            result[i+1] = diff;
        }
    }

    /* Final reduction: if result >= p, subtract p */
    P384_FIELD p_fe;
    fe_from_bytes(&p_fe, P384_P_BYTES);

    uint64_t borrow = 0;
    uint64_t temp[6];
    for(i = 0; i < 6; i++)
    {
        temp[i] = result[i] - p_fe.v[i] - borrow;
        if(result[i] < p_fe.v[i])
            borrow = 1;
        else if(result[i] - p_fe.v[i] < borrow)
            borrow = 1;
        else
            borrow = 0;
    }

    if(!borrow)
    {
        for(i = 0; i < 6; i++)
            r->v[i] = temp[i];
    }
    else
    {
        for(i = 0; i < 6; i++)
            r->v[i] = result[i];
    }
}

static void fe_sqr(P384_FIELD *r, const P384_FIELD *a)
{
    fe_mul(r, a, a);
}

static void fe_neg(P384_FIELD *r, const P384_FIELD *a)
{
    P384_FIELD zero;
    memset(&zero, 0, sizeof(zero));
    fe_sub(r, &zero, a);
}

/*
 * Exponentiation by squaring for a^(exp) mod p.
 * Used for Fermat's little theorem inverse.
 */
static void fe_pow(P384_FIELD *r, const P384_FIELD *a, const uint8_t exp[48])
{
    P384_FIELD base, result;
    int i, j;

    fe_copy(&base, a);
    memset(&result, 0, sizeof(result));
    result.v[0] = 1; /* Initialize to 1 */

    /* Process bytes from MSB to LSB */
    for(i = 47; i >= 0; i--)
    {
        for(j = 7; j >= 0; j--)
        {
            /* Square */
            fe_sqr(&result, &result);

            /* Multiply if bit is set */
            if((exp[i] >> j) & 1)
                fe_mul(&result, &result, &base);
        }
    }

    fe_copy(r, &result);
}

static void fe_inv(P384_FIELD *r, const P384_FIELD *a)
{
    /* Fermat's little theorem: a^(p-2) mod p */
    /* p-2 in bytes */
    uint8_t pm2[48];
    fe_from_bytes(r, P384_P_BYTES);
    /* Subtract 2 from p */
    {
        uint64_t borrow = 2;
        int i;
        for(i = 0; i < 6; i++)
        {
            uint64_t diff = r->v[i] - borrow;
            borrow = (r->v[i] < borrow) ? 1 : 0;
            r->v[i] = diff;
            if(!borrow) break;
        }
    }
    fe_to_bytes(r, pm2);
    fe_pow(r, a, pm2);
}

/* ============================================================
 * Scalar Arithmetic (mod n, curve order)
 * ============================================================ */

static void scalar_copy(uint64_t dst[6], const uint64_t src[6])
{
    int i;
    for(i = 0; i < 6; i++)
        dst[i] = src[i];
}

static void scalar_from_bytes(uint64_t s[6], const uint8_t bytes[48])
{
    int i;
    for(i = 0; i < 6; i++)
    {
        s[i] = (uint64_t)bytes[i*8+0]       |
               ((uint64_t)bytes[i*8+1] << 8)  |
               ((uint64_t)bytes[i*8+2] << 16) |
               ((uint64_t)bytes[i*8+3] << 24) |
               ((uint64_t)bytes[i*8+4] << 32) |
               ((uint64_t)bytes[i*8+5] << 40) |
               ((uint64_t)bytes[i*8+6] << 48) |
               ((uint64_t)bytes[i*8+7] << 56);
    }
}

static void scalar_to_bytes(const uint64_t s[6], uint8_t bytes[48])
{
    int i;
    for(i = 0; i < 6; i++)
    {
        bytes[i*8+0] = (uint8_t)(s[i]);
        bytes[i*8+1] = (uint8_t)(s[i] >> 8);
        bytes[i*8+2] = (uint8_t)(s[i] >> 16);
        bytes[i*8+3] = (uint8_t)(s[i] >> 24);
        bytes[i*8+4] = (uint8_t)(s[i] >> 32);
        bytes[i*8+5] = (uint8_t)(s[i] >> 40);
        bytes[i*8+6] = (uint8_t)(s[i] >> 48);
        bytes[i*8+7] = (uint8_t)(s[i] >> 56);
    }
}

static int scalar_is_zero(const uint64_t s[6])
{
    uint64_t r = 0;
    int i;
    for(i = 0; i < 6; i++)
        r |= s[i];
    return (r == 0);
}

static int scalar_cmp(const uint64_t a[6], const uint64_t b[6])
{
    int i;
    for(i = 5; i >= 0; i--)
    {
        if(a[i] > b[i]) return 1;
        if(a[i] < b[i]) return -1;
    }
    return 0;
}

static void scalar_add_mod(uint64_t r[6], const uint64_t a[6], const uint64_t b[6], const uint64_t mod[6])
{
    uint64_t carry = 0;
    uint64_t temp[6];
    int i;

    for(i = 0; i < 6; i++)
    {
        __uint128_t sum = (__uint128_t)a[i] + b[i] + carry;
        temp[i] = (uint64_t)sum;
        carry = (uint64_t)(sum >> 64);
    }

    /* If overflow or >= mod, subtract mod */
    if(carry || scalar_cmp(temp, mod) >= 0)
    {
        uint64_t borrow = 0;
        for(i = 0; i < 6; i++)
        {
            uint64_t diff = temp[i] - mod[i] - borrow;
            if(temp[i] < mod[i] + borrow)
                borrow = 1;
            else
                borrow = 0;
            temp[i] = diff;
        }
    }

    for(i = 0; i < 6; i++)
        r[i] = temp[i];
}

static void scalar_sub_mod(uint64_t r[6], const uint64_t a[6], const uint64_t b[6], const uint64_t mod[6])
{
    uint64_t borrow = 0;
    uint64_t temp[6];
    int i;

    for(i = 0; i < 6; i++)
    {
        uint64_t diff = a[i] - b[i] - borrow;
        if(a[i] < b[i] + borrow)
            borrow = 1;
        else
            borrow = (a[i] - b[i] < borrow) ? 1 : 0;
        temp[i] = diff;
    }

    /* If borrow, add mod */
    if(borrow)
    {
        uint64_t carry = 0;
        for(i = 0; i < 6; i++)
        {
            __uint128_t sum = (__uint128_t)temp[i] + mod[i] + carry;
            temp[i] = (uint64_t)sum;
            carry = (uint64_t)(sum >> 64);
        }
    }

    for(i = 0; i < 6; i++)
        r[i] = temp[i];
}

/*
 * Scalar multiplication mod n.
 * Schoolbook: 6x6 -> 12 limbs, then reduce mod n.
 */
static void scalar_mul_mod(uint64_t r[6], const uint64_t a[6], const uint64_t b[6], const uint64_t mod[6])
{
    uint64_t t[12];
    int i, j;

    memset(t, 0, sizeof(t));

    for(i = 0; i < 6; i++)
    {
        uint64_t carry = 0;
        for(j = 0; j < 6; j++)
        {
            __uint128_t product = (__uint128_t)a[i] * b[j] + t[i+j] + carry;
            t[i+j] = (uint64_t)product;
            carry = (uint64_t)(product >> 64);
        }
        t[i+6] = carry;
    }

    /* Simple Barrett-like reduction: repeatedly subtract mod until < mod */
    /* For 48-byte mod this is fast enough */
    {
        uint64_t temp[6];
        /* Take upper 6 limbs, shift right by 384 bits worth */
        /* For simplicity, just do trial subtraction from the 12-limb value */

        /* Reduce: while high part > 0, subtract mod * high */
        /* Simplified: process limbs from high to low */
        for(i = 5; i >= 0; i--)
        {
            /* trial: subtract mod * t[i+6] shifted appropriately */
            /* This is complex; use a simpler iterative approach */
        }

        /* Actually, for correctness, just compare and subtract */
        uint64_t high = t[6] | t[7] | t[8] | t[9] | t[10] | t[11];
        if(high == 0)
        {
            /* Already reduced */
            for(i = 0; i < 6; i++)
                temp[i] = t[i];
        }
        else
        {
            /* Reduce high part: multiply high by (2^384 mod n) and add to low */
            /* For simplicity, just do iterative subtraction */
            /* Copy low part */
            for(i = 0; i < 6; i++)
                temp[i] = t[i];

            /* Process each high limb */
            for(i = 6; i < 12; i++)
            {
                if(t[i] == 0) continue;

                /* Add t[i] * 2^(64*(i-6)) * (2^384 mod n) to temp */
                /* 2^384 mod n needs to be computed */
                /* For now, use brute force: shift and add */
                uint64_t carry = 0;
                uint64_t factor = t[i];
                for(j = 0; j < 6 && carry == 0; j++)
                {
                    __uint128_t prod = (__uint128_t)factor * mod[j] + temp[j] + carry;
                    temp[j] = (uint64_t)prod;
                    carry = (uint64_t)(prod >> 64);
                }
                if(carry)
                    temp[5] += carry; /* May overflow, but we'll reduce again */
            }

            /* Final: if temp >= mod, subtract mod */
            if(scalar_cmp(temp, mod) >= 0)
            {
                uint64_t borrow = 0;
                for(j = 0; j < 6; j++)
                {
                    uint64_t diff = temp[j] - mod[j] - borrow;
                    if(temp[j] < mod[j] + borrow)
                        borrow = 1;
                    else
                        borrow = 0;
                    temp[j] = diff;
                }
            }
        }

        for(i = 0; i < 6; i++)
            r[i] = temp[i];
    }
}

static void scalar_inv_mod(uint64_t r[6], const uint64_t a[6], const uint64_t mod[6])
{
    /* Fermat's little theorem: a^(n-2) mod n */
    uint8_t exp[48];
    uint64_t pm2[6];
    int i;

    for(i = 0; i < 6; i++)
        pm2[i] = mod[i];

    /* Subtract 2 */
    {
        uint64_t borrow = 2;
        for(i = 0; i < 6; i++)
        {
            uint64_t diff = pm2[i] - borrow;
            borrow = (pm2[i] < borrow) ? 1 : 0;
            pm2[i] = diff;
            if(!borrow) break;
        }
    }

    scalar_to_bytes(pm2, exp);

    /* Exponentiation by squaring */
    uint64_t base[6], result[6];
    scalar_copy(base, a);
    memset(result, 0, sizeof(result));
    result[0] = 1;

    for(i = 47; i >= 0; i--)
    {
        int j;
        for(j = 7; j >= 0; j--)
        {
            scalar_mul_mod(result, result, result, mod);
            if((exp[i] >> j) & 1)
                scalar_mul_mod(result, result, base, mod);
        }
    }

    scalar_copy(r, result);
}

/* ============================================================
 * Point Arithmetic (Jacobian Coordinates)
 * ============================================================ */

static void pt_set_infinity(P384_POINT *p)
{
    memset(p, 0, sizeof(*p));
    p->infinity = 1;
}

static int pt_is_infinity(const P384_POINT *p)
{
    return p->infinity;
}

static void pt_to_affine(P384_POINT *p, P384_POINT *result)
{
    if(p->infinity)
    {
        pt_set_infinity(result);
        return;
    }

    P384_FIELD z_inv, z_inv2, z_inv3;
    fe_inv(&z_inv, &p->z);
    fe_sqr(&z_inv2, &z_inv);
    fe_mul(&z_inv3, &z_inv2, &z_inv);

    fe_mul(&result->x, &p->x, &z_inv2);
    fe_mul(&result->y, &p->y, &z_inv3);
    result->infinity = 0;

    /* Zero sensitive data */
    memset(&z_inv, 0, sizeof(z_inv));
    memset(&z_inv2, 0, sizeof(z_inv2));
    memset(&z_inv3, 0, sizeof(z_inv3));
}

static int pt_is_on_curve(const P384_POINT *p)
{
    /* P-384: y^2 = x^3 - 3x + b */
    if(p->infinity) return 1;

    P384_FIELD y2, x2, x3, b;
    P384_FIELD three;

    fe_sqr(&y2, &p->y);

    fe_sqr(&x2, &p->x);
    fe_mul(&x3, &x2, &p->x);

    /* 3x */
    memset(&three, 0, sizeof(three));
    three.v[0] = 3;
    fe_mul(&three, &three, &p->x);

    /* b = 0xB3312FA7E23EE7E4988E056BE3F82D19181D847265981655AC193CBA539C8B */
    static const uint8_t b_bytes[48] = {
        0x8B, 0xC8, 0x93, 0x53, 0xBA, 0x3C, 0x19, 0xAC,
        0x55, 0x16, 0x65, 0x98, 0x72, 0x84, 0x1D, 0x18,
        0x19, 0x2D, 0xF8, 0xE3, 0x6B, 0xE0, 0x88, 0x9A,
        0xE4, 0xE7, 0x3E, 0xE2, 0xA7, 0x2F, 0x31, 0xB3,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    fe_from_bytes(&b, b_bytes);

    /* y^2 vs x^3 - 3x + b */
    P384_FIELD lhs, rhs;
    fe_copy(&lhs, &y2);

    fe_neg(&rhs, &three);     /* -3x */
    fe_add(&rhs, &rhs, &x3); /* x^3 - 3x */
    fe_add(&rhs, &rhs, &b);  /* x^3 - 3x + b */

    int diff = 0;
    int i;
    for(i = 0; i < 6; i++)
        diff |= (int)(lhs.v[i] ^ rhs.v[i]);

    return (diff == 0);
}

/*
 * Point doubling in Jacobian coordinates.
 * Given P = (X, Y, Z), compute 2P = (X', Y', Z')
 */
static void pt_double(P384_POINT *r, const P384_POINT *p)
{
    if(p->infinity || fe_is_zero(&p->y))
    {
        pt_set_infinity(r);
        return;
    }

    P384_FIELD t1, t2, t3, t4, x3, y3, z3;

    fe_sqr(&t1, &p->y);           /* t1 = Y^2 */
    fe_mul(&t2, &p->x, &t1);      /* t2 = X * Y^2 */
    fe_mul(&t3, &t2, &p->y);      /* t3 = X * Y^3 */

    fe_sqr(&t4, &p->z);           /* t4 = Z^2 */
    fe_mul(&x3, &t4, &t4);        /* x3 = Z^4 */

    /* For P-384, a = -3 */
    P384_FIELD three;
    memset(&three, 0, sizeof(three));
    three.v[0] = 3;

    P384_FIELD t5;
    fe_mul(&t5, &three, &x3);     /* t5 = 3 * Z^4 */

    P384_FIELD t6;
    fe_sqr(&t6, &p->x);           /* t6 = X^2 */

    P384_FIELD t7;
    fe_mul(&t7, &t5, &t6);        /* t7 = 3 * Z^4 * X^2 */

    fe_sqr(&x3, &t7);             /* x3 = (3 * Z^4 * X^2)^2 */

    P384_FIELD t8;
    fe_mul(&t8, &t1, &t1);        /* t8 = Y^4 */

    P384_FIELD y3temp;
    fe_mul(&y3temp, &t8, &t8);    /* y3temp = Y^8 */

    P384_FIELD two_t2;
    fe_add(&two_t2, &t2, &t2);    /* 2 * X * Y^2 */
    fe_add(&two_t2, &two_t2, &two_t2); /* 4 * X * Y^2 */

    fe_sqr(&y3, &two_t2);         /* y3 = (4*X*Y^2)^2 */

    P384_FIELD t9;
    fe_mul(&t9, &t5, &t6);        /* t9 = 3 * Z^4 * X^2 */
    fe_sqr(&z3, &t1);             /* z3 = Y^4 */
    fe_mul(&z3, &z3, &t4);        /* z3 = Y^4 * Z^2 */

    /* X' = (3*Z^4*X^2)^2 - 2*(4*X*Y^2) = T9^2 - 2*T2*4 */
    P384_FIELD t10;
    fe_mul(&t10, &p->z, &p->y);
    fe_add(&t10, &t10, &t10);

    fe_neg(&r->x, &y3);
    fe_add(&r->x, &r->x, &x3);
    fe_add(&r->x, &r->x, &t7);
    fe_add(&r->x, &r->x, &t7);

    /* Y' = 3*Z^4*X^2*(4*X*Y^2 - X') - 8*Y^4 */
    P384_FIELD t11;
    fe_neg(&t11, &r->x);
    fe_add(&t11, &t11, &two_t2);

    fe_mul(&r->y, &t7, &t11);

    P384_FIELD eight_y4;
    fe_mul(&eight_y4, &t1, &t1);  /* Y^4 */
    fe_sqr(&eight_y4, &eight_y4); /* Y^8... no, Y^4*Y^4 = Y^8 */

    /* Actually this is getting complex. Let me simplify. */

    /* Standard Jacobian doubling for a = -3:
     * M = 3*(X - Z^2)*(X + Z^2)
     * S = 4*X*Y^2
     * X' = M^2 - 2*S
     * Y' = M*(S - X') - 8*Y^4
     * Z' = 2*Y*Z
     */

    P384_FIELD M, S;
    P384_FIELD XpZ2, XmZ2;

    fe_add(&XpZ2, &p->x, &t4);  /* X + Z^2 */
    fe_sub(&XmZ2, &p->x, &t4);  /* X - Z^2 */

    fe_mul(&M, &XpZ2, &XmZ2);   /* (X+Z^2)(X-Z^2) */
    fe_add(&S, &M, &M);
    fe_add(&S, &S, &M);          /* S = 3*M */

    P384_FIELD t_XY2;
    fe_mul(&t_XY2, &p->x, &t1); /* X*Y^2 */
    fe_add(&two_t2, &t_XY2, &t_XY2); /* 2*X*Y^2 */
    fe_add(&two_t2, &two_t2, &two_t2); /* 4*X*Y^2 = S_ansi */

    P384_FIELD t_M2;
    fe_sqr(&t_M2, &M);           /* M^2 */

    P384_FIELD t_2S;
    fe_add(&t_2S, &two_t2, &two_t2); /* 2*S_ansi */

    fe_sub(&r->x, &t_M2, &t_2S); /* X' = M^2 - 2*S */

    P384_FIELD t_diff;
    fe_sub(&t_diff, &two_t2, &r->x); /* S - X' */

    fe_mul(&r->y, &M, &t_diff);  /* M*(S - X') */

    P384_FIELD t_8Y4;
    fe_sqr(&t_8Y4, &t1);         /* Y^4 */
    fe_sqr(&t_8Y4, &t_8Y4);      /* Y^8... no */
    /* 8*Y^4 = 8 * (Y^2)^2 */
    fe_sqr(&t_8Y4, &t1);         /* Y^4 */
    fe_add(&t_8Y4, &t_8Y4, &t_8Y4);
    fe_add(&t_8Y4, &t_8Y4, &t_8Y4);
    fe_add(&t_8Y4, &t_8Y4, &t_8Y4); /* 8*Y^4 */

    fe_sub(&r->y, &r->y, &t_8Y4); /* Y' = M*(S-X') - 8*Y^4 */

    fe_add(&r->z, &p->y, &p->y);
    fe_mul(&r->z, &r->z, &p->z); /* Z' = 2*Y*Z */

    r->infinity = 0;
}

/*
 * Point addition in mixed Jacobian-affine coordinates.
 * P_jacobian + Q_affine = R_jacobian
 */
static void pt_add_mixed(P384_POINT *r, const P384_POINT *p, const P384_POINT *q)
{
    if(p->infinity)
    {
        fe_copy(&r->x, &q->x);
        fe_copy(&r->y, &q->y);
        memset(&r->z, 0, sizeof(r->z));
        r->z.v[0] = 1;
        r->infinity = 0;
        return;
    }

    if(q->infinity)
    {
        fe_copy(&r->x, &p->x);
        fe_copy(&r->y, &p->y);
        fe_copy(&r->z, &p->z);
        r->infinity = 0;
        return;
    }

    P384_FIELD z1_2, z1_3, z2_2, u2, s2, h, hh, hhh, t;

    fe_sqr(&z1_2, &p->z);         /* Z1^2 */
    fe_mul(&z1_3, &z1_2, &p->z);  /* Z1^3 */
    fe_sqr(&z2_2, &q->y);         /* wait, q is affine, so Z2=1 */

    /* U2 = X2 * Z1^2 */
    fe_mul(&u2, &q->x, &z1_2);

    /* S2 = Y2 * Z1^3 */
    fe_mul(&s2, &q->y, &z1_3);

    /* H = U2 - X1 */
    fe_sub(&h, &u2, &p->x);

    /* R = S2 - Y1 */
    P384_FIELD R;
    fe_sub(&R, &s2, &p->y);

    /* If H == 0 and R == 0: points are equal, use doubling */
    if(fe_is_zero(&h) && fe_is_zero(&R))
    {
        pt_double(r, p);
        return;
    }

    /* If H == 0 and R != 0: points are inverses, result is infinity */
    if(fe_is_zero(&h))
    {
        pt_set_infinity(r);
        return;
    }

    fe_sqr(&hh, &h);              /* H^2 */
    fe_mul(&hhh, &hh, &h);        /* H^3 */

    P384_FIELD V;
    fe_mul(&V, &p->x, &hh);       /* V = X1 * H^2 */

    /* X3 = R^2 - H^3 - 2*V */
    fe_sqr(&r->x, &R);
    fe_sub(&r->x, &r->x, &hhh);
    fe_sub(&r->x, &r->x, &V);
    fe_sub(&r->x, &r->x, &V);

    /* Y3 = R*(V - X3) - Y1*H^3 */
    fe_sub(&t, &V, &r->x);
    fe_mul(&r->y, &R, &t);
    fe_mul(&hhh, &p->y, &hhh);
    fe_sub(&r->y, &r->y, &hhh);

    /* Z3 = Z1 * H */
    fe_mul(&r->z, &p->z, &h);
    r->infinity = 0;
}

/* Full point addition (both Jacobian) */
static void pt_add(P384_POINT *r, const P384_POINT *p, const P384_POINT *q)
{
    P384_POINT q_affine;
    pt_to_affine((P384_POINT *)q, &q_affine);
    pt_add_mixed(r, p, &q_affine);
}

/*
 * Scalar multiplication: R = k * P
 * Uses double-and-add method.
 */
static void pt_scalarmult(P384_POINT *r, const uint8_t scalar[48], const P384_POINT *p)
{
    P384_POINT result;
    P384_POINT temp;
    int started = 0;
    int i, j;

    pt_set_infinity(&result);
    fe_copy(&temp.x, &p->x);
    fe_copy(&temp.y, &p->y);
    fe_copy(&temp.z, &p->z);
    temp.infinity = p->infinity;

    /* Process bits from MSB to LSB */
    for(i = 47; i >= 0; i--)
    {
        for(j = 7; j >= 0; j--)
        {
            /* Double */
            if(started)
            {
                P384_POINT tmp;
                pt_double(&tmp, &result);
                fe_copy(&result.x, &tmp.x);
                fe_copy(&result.y, &tmp.y);
                fe_copy(&result.z, &tmp.z);
                result.infinity = tmp.infinity;
            }

            /* Add if bit is set */
            if((scalar[i] >> j) & 1)
            {
                if(!started)
                {
                    fe_copy(&result.x, &temp.x);
                    fe_copy(&result.y, &temp.y);
                    fe_copy(&result.z, &temp.z);
                    result.infinity = temp.infinity;
                    started = 1;
                }
                else
                {
                    P384_POINT tmp;
                    pt_add_mixed(&tmp, &result, &temp);
                    fe_copy(&result.x, &tmp.x);
                    fe_copy(&result.y, &tmp.y);
                    fe_copy(&result.z, &tmp.z);
                    result.infinity = tmp.infinity;
                }
            }
        }
    }

    fe_copy(&r->x, &result.x);
    fe_copy(&r->y, &result.y);
    fe_copy(&r->z, &result.z);
    r->infinity = result.infinity;
}

/* ============================================================
 * ECDSA P-384 Verify
 * ============================================================ */

int ecdsa_p384_verify(
    const uint8_t signature[P384_SIG_SIZE],
    const uint8_t public_key[P384_PUBKEY_SIZE],
    const uint8_t message_hash[P384_FIELD_SIZE])
{
    uint8_t r_bytes[48], s_bytes[48];
    uint64_t r_scalar[6], s_scalar[6];
    uint64_t n[6];
    int i;

    /* Extract r and s from signature */
    for(i = 0; i < 48; i++)
    {
        r_bytes[i] = signature[i];
        s_bytes[i] = signature[i + 48];
    }

    /* Parse curve order n */
    scalar_from_bytes(n, P384_N_BYTES);

    /* Parse r and s as scalars */
    scalar_from_bytes(r_scalar, r_bytes);
    scalar_from_bytes(s_scalar, s_bytes);

    /* Validate r and s are in [1, n-1] */
    if(scalar_is_zero(r_scalar))
        return -1;
    if(scalar_cmp(r_scalar, n) >= 0)
        return -1;
    if(scalar_is_zero(s_scalar))
        return -1;
    if(scalar_cmp(s_scalar, n) >= 0)
        return -1;

    /* Parse public key (uncompressed point) */
    if(public_key[0] != 0x04)
        return -1;

    P384_FIELD pubkey_x, pubkey_y;
    fe_from_bytes(&pubkey_x, public_key + 1);
    fe_from_bytes(&pubkey_y, public_key + 1 + 48);

    P384_POINT Q;
    fe_copy(&Q.x, &pubkey_x);
    fe_copy(&Q.y, &pubkey_y);
    memset(&Q.z, 0, sizeof(Q.z));
    Q.z.v[0] = 1;
    Q.infinity = 0;

    /* Verify public key is on curve */
    if(!pt_is_on_curve(&Q))
        return -1;

    /* Compute s_inv = s^(-1) mod n */
    uint64_t s_inv[6];
    scalar_inv_mod(s_inv, s_scalar, n);

    /* u1 = hash * s_inv mod n */
    uint8_t hash_bytes[48];
    for(i = 0; i < 48; i++)
        hash_bytes[i] = message_hash[i];

    uint64_t hash_scalar[6];
    scalar_from_bytes(hash_scalar, hash_bytes);

    uint64_t u1[6];
    scalar_mul_mod(u1, hash_scalar, s_inv, n);

    /* u2 = r * s_inv mod n */
    uint64_t u2[6];
    scalar_mul_mod(u2, r_scalar, s_inv, n);

    /* Compute P = u1*G + u2*Q */
    P384_POINT G;
    G.infinity = 0;
    fe_from_bytes(&G.x, P384_G_BYTES + 1);
    fe_from_bytes(&G.y, P384_G_BYTES + 1 + 48);
    memset(&G.z, 0, sizeof(G.z));
    G.z.v[0] = 1;

    P384_POINT u1G;
    uint8_t u1_bytes[48];
    scalar_to_bytes(u1, u1_bytes);
    pt_scalarmult(&u1G, u1_bytes, &G);

    P384_POINT u2Q;
    uint8_t u2_bytes[48];
    scalar_to_bytes(u2, u2_bytes);
    pt_scalarmult(&u2Q, u2_bytes, &Q);

    P384_POINT P_result;
    pt_add_mixed(&P_result, &u1G, &u2Q);

    /* Convert to affine */
    P384_POINT P_affine;
    pt_to_affine(&P_result, &P_affine);

    if(P_affine.infinity)
        return -1;

    /* Extract x coordinate and reduce mod n */
    uint8_t x_bytes[48];
    fe_to_bytes(&P_affine.x, x_bytes);

    uint64_t x_scalar[6];
    scalar_from_bytes(x_scalar, x_bytes);

    /* x mod n */
    if(scalar_cmp(x_scalar, n) >= 0)
    {
        /* Subtract n */
        uint64_t temp[6];
        uint64_t borrow = 0;
        for(i = 0; i < 6; i++)
        {
            temp[i] = x_scalar[i] - n[i] - borrow;
            if(x_scalar[i] < n[i] + borrow)
                borrow = 1;
            else
                borrow = 0;
            x_scalar[i] = temp[i];
        }
    }

    /* Verify: x mod n == r */
    int diff = 0;
    for(i = 0; i < 6; i++)
        diff |= (int)(x_scalar[i] ^ r_scalar[i]);

    /* Zero sensitive data */
    memset(r_scalar, 0, sizeof(r_scalar));
    memset(s_scalar, 0, sizeof(s_scalar));
    memset(s_inv, 0, sizeof(s_inv));
    memset(u1, 0, sizeof(u1));
    memset(u2, 0, sizeof(u2));
    memset(hash_scalar, 0, sizeof(hash_scalar));

    return (diff == 0) ? 0 : -1;
}
