/*
 * ============================================================
 * ed25519_sign.c - HOST-ONLY Ed25519 signing (RFC 8032)
 * ============================================================
 *
 * The signing half of Ed25519, physically separated from
 * security/src/ed25519.c (verification) so the bootloader — which
 * links libnbmcrypto.a — cannot forge a signature. This TU is
 * compiled only into libnbmsign.a and linked solely by the NBM
 * builder (mknbm).
 *
 * The shared field/group arithmetic lives in security/src/ed25519.c
 * and is reached through the PRIVATE seam ed25519_internal.h. The
 * base-point single-scalar path (ge_scalarmult_base), the
 * precomputed base table (base[32][8]), and the S = (r + k*a) mod L
 * combine are sign-only and live here.
 *
 * Based on orlp/ed25519 (ref10/SUPERCOP, CC0 license).
 * ============================================================
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* Shared curve primitives + types (PRIVATE seam) */
#include "ed25519_internal.h"

/* SHA-512 streaming + one-shot API */
#include "sha512.h"

/* Precomputed base-point table base[32][8] = (j+1)*256^i*B */
#include "precomp_base.h"

/* Public signing entry point */
#include "ed25519_sign.h"

/* ---- sign-only curve helpers (moved out of the verify TU) ---- */
static void fe_cmov(fe f, const fe g, unsigned int b) {
    int i; int32_t mask = -(int32_t)b;
    for(i=0;i<10;i++) f[i] ^= mask & (f[i] ^ g[i]);
}

static void ge_p3_0(ge_p3 *h) { fe_0(h->X); fe_1(h->Y); fe_1(h->Z); fe_0(h->T); }

static void ge_p3_tobytes(unsigned char *s, const ge_p3 *h) {
    fe recip,x,y;
    fe_invert(recip,h->Z);
    fe_mul(x,h->X,recip); fe_mul(y,h->Y,recip);
    fe_tobytes(s,y); s[31]^=(unsigned char)(fe_isnegative(x)<<7);
}

static void ge_select(ge_precomp *t, int pos, signed char b) {
    ge_precomp minust;
    unsigned char bnegative = (unsigned char)((uint64_t)b>>63);
    unsigned char babs = (unsigned char)(b - ((-bnegative & b)<<1));
    fe_1(t->yplusx); fe_1(t->yminusx); fe_0(t->xy2d);
    /* cmov for each possible value 1..8 */
    { unsigned char eq; eq=(unsigned char)(babs==1); fe_cmov(t->yplusx,base[pos][0].yplusx,eq); fe_cmov(t->yminusx,base[pos][0].yminusx,eq); fe_cmov(t->xy2d,base[pos][0].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==2); fe_cmov(t->yplusx,base[pos][1].yplusx,eq); fe_cmov(t->yminusx,base[pos][1].yminusx,eq); fe_cmov(t->xy2d,base[pos][1].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==3); fe_cmov(t->yplusx,base[pos][2].yplusx,eq); fe_cmov(t->yminusx,base[pos][2].yminusx,eq); fe_cmov(t->xy2d,base[pos][2].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==4); fe_cmov(t->yplusx,base[pos][3].yplusx,eq); fe_cmov(t->yminusx,base[pos][3].yminusx,eq); fe_cmov(t->xy2d,base[pos][3].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==5); fe_cmov(t->yplusx,base[pos][4].yplusx,eq); fe_cmov(t->yminusx,base[pos][4].yminusx,eq); fe_cmov(t->xy2d,base[pos][4].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==6); fe_cmov(t->yplusx,base[pos][5].yplusx,eq); fe_cmov(t->yminusx,base[pos][5].yminusx,eq); fe_cmov(t->xy2d,base[pos][5].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==7); fe_cmov(t->yplusx,base[pos][6].yplusx,eq); fe_cmov(t->yminusx,base[pos][6].yminusx,eq); fe_cmov(t->xy2d,base[pos][6].xy2d,eq); }
    { unsigned char eq; eq=(unsigned char)(babs==8); fe_cmov(t->yplusx,base[pos][7].yplusx,eq); fe_cmov(t->yminusx,base[pos][7].yminusx,eq); fe_cmov(t->xy2d,base[pos][7].xy2d,eq); }
    fe_copy(minust.yplusx,t->yminusx); fe_copy(minust.yminusx,t->yplusx); fe_neg(minust.xy2d,t->xy2d);
    fe_cmov(t->yplusx,minust.yplusx,bnegative); fe_cmov(t->yminusx,minust.yminusx,bnegative); fe_cmov(t->xy2d,minust.xy2d,bnegative);
}

static void ge_scalarmult_base(ge_p3 *h, const unsigned char *a) {
    signed char e[64]; signed char carry;
    ge_p1p1 r; ge_p2 s; ge_precomp t; int i;
    for(i=0;i<32;i++) { e[2*i+0]=(signed char)((a[i])&15); e[2*i+1]=(signed char)((a[i]>>4)&15); }
    carry=0;
    for(i=0;i<63;i++) { e[i]+=carry; carry=(signed char)(e[i]+8); carry>>=4; e[i]-=(signed char)(carry<<4); }
    e[63]+=carry;
    ge_p3_0(h);
    for(i=1;i<64;i+=2) { ge_select(&t,i/2,e[i]); ge_madd(&r,h,&t); ge_p1p1_to_p3(h,&r); }
    ge_p3_dbl(&r,h); ge_p1p1_to_p2(&s,&r);
    ge_p2_dbl(&r,&s); ge_p1p1_to_p2(&s,&r);
    ge_p2_dbl(&r,&s); ge_p1p1_to_p2(&s,&r);
    ge_p2_dbl(&r,&s); ge_p1p1_to_p3(h,&r);
    for(i=0;i<64;i+=2) { ge_select(&t,i/2,e[i]); ge_madd(&r,h,&t); ge_p1p1_to_p3(h,&r); }
}

/* ---- S = (r + k*a) mod L via schoolbook multiply + sc_reduce_ref ---- */
/*
 * out[64] = a[32] * b[32]  (both little-endian, unsigned).
 *
 * Byte-wise schoolbook with carry propagation. Every accumulator
 * byte holds at most 255, and each step adds a*b (<= 65025) plus
 * a carry (< 256), so a uint32_t is always sufficient.
 */
static void
mul_256_to_512(
    unsigned char out[64],
    const unsigned char a[32],
    const unsigned char b[32]
)
{
    uint32_t acc[64];
    int i, j, k;

    for(i = 0; i < 64; i++)
        acc[i] = 0;

    for(i = 0; i < 32; i++)
    {
        uint32_t carry = 0;

        for(j = 0; j < 32; j++)
        {
            uint32_t cur = acc[i + j] + (uint32_t)a[i] * b[j] + carry;

            acc[i + j] = cur & 0xFFu;
            carry = cur >> 8;
        }

        /* Propagate the remaining carry into higher bytes. */
        k = i + 32;
        while(carry != 0 && k < 64)
        {
            uint32_t cur = acc[k] + carry;

            acc[k] = cur & 0xFFu;
            carry = cur >> 8;
            k++;
        }
    }

    for(i = 0; i < 64; i++)
        out[i] = (unsigned char)acc[i];
}

/*
 * s[32] = (a[32] * b[32] + c[32]) mod L
 *
 * All inputs are little-endian 32-byte scalars. The 64-byte
 * intermediate is reduced in place by sc_reduce_ref().
 */
static void
sc_muladd_reduce(
    unsigned char s[32],
    const unsigned char a[32],
    const unsigned char b[32],
    const unsigned char c[32]
)
{
    unsigned char prod[64];
    uint32_t carry = 0;
    int i;

    mul_256_to_512(prod, a, b);

    /* prod += c (c only touches the low 32 bytes). */
    for(i = 0; i < 32; i++)
    {
        uint32_t cur = prod[i] + c[i] + carry;

        prod[i] = (unsigned char)(cur & 0xFFu);
        carry = cur >> 8;
    }

    for(i = 32; i < 64 && carry != 0; i++)
    {
        uint32_t cur = prod[i] + carry;

        prod[i] = (unsigned char)(cur & 0xFFu);
        carry = cur >> 8;
    }

    /* Reduce the 512-bit value mod L; writes 32 canonical bytes. */
    sc_reduce_ref(prod);

    memcpy(s, prod, 32);
}

int
ed25519_sign(
    const uint8_t *message,
    size_t message_len,
    const uint8_t seed[ED25519_SEED_SIZE],
    uint8_t signature[ED25519_SIGNATURE_SIZE]
)
{
    unsigned char h[64];        /* SHA-512(seed) */
    unsigned char a[32];        /* clamped secret scalar */
    unsigned char prefix[32];   /* h[32..63] — nonce seed */
    unsigned char r[32];        /* nonce scalar */
    unsigned char R[32];        /* R = r*B */
    unsigned char A[32];        /* public key = a*B */
    unsigned char k[64];        /* challenge hash workspace */
    unsigned char S[32];        /* S = (r + k*a) mod L */
    ge_p3 Rp;

    if(seed == NULL || signature == NULL)
        return 0;

    if(message == NULL && message_len != 0)
        return 0;

    /* h = SHA-512(seed) */
    neb_sha512(seed, ED25519_SEED_SIZE, h);

    /* Secret scalar a = clamp(h[0..31]); prefix = h[32..63]. */
    memcpy(a, h, 32);
    a[0]  &= 248;
    a[31] &= 127;
    a[31] |= 64;

    memcpy(prefix, h + 32, 32);

    /* Public key A = a*B */
    ge_scalarmult_base(&Rp, a);
    ge_p3_tobytes(A, &Rp);

    /* r = SHA-512(prefix || message) mod L */
    {
        SHA512_CTX sha;

        sha512_init(&sha);
        sha512_update(&sha, prefix, 32);
        sha512_update(&sha, message, message_len);
        sha512_final(&sha, k);

        sc_reduce_ref(k);
        memcpy(r, k, 32);
    }

    /* R = r*B */
    ge_scalarmult_base(&Rp, r);
    ge_p3_tobytes(R, &Rp);

    /* k = SHA-512(R || A || message) mod L */
    {
        SHA512_CTX sha;

        sha512_init(&sha);
        sha512_update(&sha, R, 32);
        sha512_update(&sha, A, 32);
        sha512_update(&sha, message, message_len);
        sha512_final(&sha, k);

        sc_reduce_ref(k);
    }

    /* S = (r + k*a) mod L */
    sc_muladd_reduce(S, k, a, r);

    /* signature = R || S */
    memcpy(signature, R, 32);
    memcpy(signature + 32, S, 32);

    return 1;
}
