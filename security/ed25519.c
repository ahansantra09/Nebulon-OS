/*
 * ed25519.c - Freestanding Ed25519 Signature Verification
 *
 * Based on the tweetnacl implementation (public domain).
 * Adapted for UEFI boot environment — no heap allocation.
 * Verification only (no signing).
 *
 * Field arithmetic: 16 limbs × 16 bits (radix-2^16).
 * Point arithmetic: extended projective coordinates (X:Y:Z:T).
 *
 * Nebulon Security Module v5.0
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* SHA from sha256.c / sha512.c */
extern void neb_sha512(const uint8_t *data, size_t len, uint8_t hash[64]);

/* ============================================================
 * Field Element Type: 16 × 16-bit limbs
 * ============================================================ */
typedef int64_t gf[16];

/* Forward declarations */
static void car25519(gf o);

/* ============================================================
 * Constants
 * ============================================================ */
static const gf gf0 = {0};
static const gf gf1 = {1};
static const gf D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141,
                     0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7,
                     0xfe73, 0x2b6f, 0x6cee, 0x5203};
static const gf D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283,
                      0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e,
                      0xfce7, 0x56df, 0xd9dc, 0x2406};
/* Base point X coordinate */
static const gf X = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525,
                     0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4,
                     0x53fe, 0xcd6e, 0x36d3, 0x2169};
/* Base point Y coordinate = 4/5 mod p */
static const gf Y = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
                     0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
                     0x6666, 0x6666, 0x6666, 0x6666};
/* i2 (sqrt(-1) mod p) used in point decompression */
static const gf I = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f,
                     0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d,
                     0xdf0b, 0x4fc1, 0x2480, 0x2b83};

/* ============================================================
 * Field Element Primitives
 * ============================================================ */

static void set25519(gf r, const gf a)
{
    int i;
    for(i=0;i<16;i++) r[i]=a[i];
}

static void car25519(gf o)
{
    int i;
    int64_t c;
    for(i=0;i<16;i++) {
        o[i]+=(1LL<<16);
        c=o[i]>>16;
        o[(i+1)*(i<15)]+=c-1+37*(c-1)*(i==15);
        o[i]-=c<<16;
    }
}

static void sel25519(gf p,gf q,int b)
{
    int64_t t,i,c=~(b-1);
    for(i=0;i<16;i++) {
        t= c&(p[i]^q[i]);
        p[i]^=t;
        q[i]^=t;
    }
}

static void pack25519(uint8_t *o,const gf n)
{
    int i,j,b;
    gf m,t;
    for(i=0;i<16;i++) t[i]=n[i];
    car25519(t);
    car25519(t);
    car25519(t);
    for(j=0;j<2;j++) {
        m[0]=t[0]-0xffed;
        for(i=1;i<15;i++) {
            m[i]=t[i]-0xffff-((m[i-1]>>16)&1);
            m[i-1]&=0xffff;
        }
        m[15]=t[15]-0x7fff-((m[14]>>16)&1);
        b=(m[15]>>16)&1;
        m[14]&=0xffff;
        sel25519(t,m,1-b);
    }
    for(i=0;i<16;i++) {
        o[2*i]=t[i]&0xff;
        o[2*i+1]=t[i]>>8;
    }
}

static int neq25519(const gf a, const gf b)
{
    uint8_t c[32],d[32];
    pack25519(c,a);
    pack25519(d,b);
    int r=0;
    int i;
    for(i=0;i<32;i++) r |= c[i]^d[i];
    return (1 & ((r - 1) >> 8)) - 1;
}

static uint8_t par25519(const gf a)
{
    uint8_t d[32];
    pack25519(d,a);
    return d[0]&1;
}

static void unpack25519(gf o, const uint8_t *n)
{
    int i;
    for(i=0;i<16;i++) o[i]=n[2*i]+((int64_t)n[2*i+1]<<8);
    o[15]&=0x7fff;
}

static void A(gf o,const gf a,const gf b)
{
    int i;
    for(i=0;i<16;i++) o[i]=a[i]+b[i];
}

static void Z(gf o,const gf a,const gf b)
{
    int i;
    for(i=0;i<16;i++) o[i]=a[i]-b[i];
}

static void M(gf o,const gf a,const gf b)
{
    int64_t i,j,t[31];
    for(i=0;i<31;i++) t[i]=0;
    for(i=0;i<16;i++) for(j=0;j<16;j++) t[i+j]+=a[i]*b[j];
    for(i=0;i<15;i++) t[i]+=38*t[i+16];
    for(i=0;i<16;i++) o[i]=t[i];
    car25519(o);
    car25519(o);
}

static void S(gf o,const gf a)
{
    M(o,a,a);
}

static void inv25519(gf o,const gf i)
{
    gf c;
    int a;
    for(a=0;a<16;a++) c[a]=i[a];
    for(a=253;a>=0;a--) {
        S(c,c);
        if(a!=2&&a!=4) M(c,c,i);
    }
    for(a=0;a<16;a++) o[a]=c[a];
}

static void pow2523(gf o,const gf i)
{
    gf c;
    int a;
    for(a=0;a<16;a++) c[a]=i[a];
    for(a=250;a>=0;a--) {
        S(c,c);
        if(a!=1) M(c,c,i);
    }
    for(a=0;a<16;a++) o[a]=c[a];
}

/* ============================================================
 * Point Type: Extended Projective (X:Y:Z:T)
 * ============================================================ */
/* p[0]=X, p[1]=Y, p[2]=Z, p[3]=T */

static void add(gf p[4],gf q[4])
{
    gf a,b,c,d,t,e,f,g,h;
    Z(a, p[1], p[0]);
    Z(t, q[1], q[0]);
    M(a, a, t);
    A(b, p[0], p[1]);
    A(t, q[0], q[1]);
    M(b, b, t);
    M(c, p[3], q[3]);
    M(c, c, D2);
    M(d, p[2], q[2]);
    A(d, d, d);
    Z(e, b, a);
    Z(f, d, c);
    A(g, d, c);
    A(h, b, a);
    M(p[0], e, f);
    M(p[1], h, g);
    M(p[2], g, f);
    M(p[3], e, h);
}

static void cswap(gf p[4],gf q[4],uint8_t b)
{
    int i;
    for(i=0;i<4;i++)
        sel25519(p[i],q[i],b);
}

static void pack(uint8_t *r,gf p[4])
{
    gf tx, ty, zi;
    inv25519(zi, p[2]);
    M(tx, p[0], zi);
    M(ty, p[1], zi);
    pack25519(r, ty);
    r[31] ^= par25519(tx) << 7;
}

static void scalarmult(gf p[4],gf q[4],const uint8_t *s)
{
    int i;
    set25519(p[0],gf0);
    set25519(p[1],gf1);
    set25519(p[2],gf1);
    set25519(p[3],gf0);
    for(i=255;i>=0;--i) {
        uint8_t b=(s[i/8]>>(i&7))&1;
        cswap(p,q,b);
        add(q,p);
        add(p,p);
        cswap(p,q,b);
    }
}

static void scalarbase(gf p[4],const uint8_t *s)
{
    gf q[4];
    set25519(q[0],X);
    set25519(q[1],Y);
    set25519(q[2],gf1);
    M(q[3],X,Y);
    scalarmult(p,q,s);
}

/* ============================================================
 * Point Decompression: compressed → extended projective
 *
 * Recovers X from Y and sign bit using:
 *   x = u * v^3 * (u * v^7)^((p-5)/8) mod p
 * ============================================================ */
static int unpackneg(gf r[4],const uint8_t p[32])
{
    gf t, chk, num, den, den2, den4, den6;
    set25519(r[2],gf1);
    unpack25519(r[1],p);
    S(num,r[1]);
    M(den,num,D);
    Z(num,num,r[2]);
    A(den,r[2],den);

    S(den2,den);
    S(den4,den2);
    M(den6,den4,den2);
    M(t,den6,num);
    M(t,t,den);

    pow2523(t,t);
    M(t,t,num);
    M(t,t,den);
    M(t,t,den);
    M(r[0],t,den);

    S(chk,r[0]);
    M(chk,chk,den);
    if(neq25519(chk,num)) M(r[0],r[0],I);

    S(chk,r[0]);
    M(chk,chk,den);
    if(neq25519(chk,num)) return -1;

    if(par25519(r[0])==(p[31]>>7)) Z(r[0],gf0,r[0]);

    M(r[3],r[0],r[1]);
    return 0;
}

/* ============================================================
 * Constant-time comparison (returns 0 if equal, non-zero if not)
 * ============================================================ */
static int ct_compare(const uint8_t *a, const uint8_t *b, int len)
{
    int i;
    uint8_t r = 0;
    for(i=0;i<len;i++) r |= a[i]^b[i];
    return (1 & ((r - 1) >> 8)) - 1;
}

/* ============================================================
 * Scalar reduction modulo group order l
 *
 * l = 2^252 + 27742317777372353535851937790883648493
 *
 * Uses l = 2^252 + c where c = 0x14def9dea2f79cd65812631a5cf5d3ed.
 * Two-step reduction:
 *   n mod l = (n_lo - n_hi * c) mod l
 * where n_hi = floor(n / 2^252), n_lo = n mod 2^252.
 *
 * Input:  in[64]  - 512-bit number in little-endian bytes
 * Output: out[32] - result mod l in little-endian bytes
 * ============================================================ */
static void sc_reduce(uint8_t out[32], const uint8_t in[64])
{
    /* c = l - 2^252 in little-endian 32-bit limbs */
    static const uint32_t C[8] = {
        0x5cf5d3ed, 0x5812631a, 0xa2f79cd6, 0x14def9de,
        0x00000000, 0x00000000, 0x00000000, 0x00000000
    };
    /* l in little-endian 32-bit limbs */
    static const uint32_t L[8] = {
        0x5cf5d3ed, 0x5812631a, 0xa2f79cd6, 0x14def9de,
        0x00000000, 0x00000000, 0x00000000, 0x10000000
    };

    uint32_t n[16], n_lo[8], n_hi[8];
    uint32_t prod[16];  /* n_hi * c result (up to 16 limbs) */
    uint32_t diff[9];   /* n_lo - n_hi*c with borrow */
    int i, j;

    /* Load input as 16 x 32-bit limbs */
    for(i = 0; i < 16; i++) {
        n[i] = (uint32_t)in[i*4]
             | ((uint32_t)in[i*4+1] << 8)
             | ((uint32_t)in[i*4+2] << 16)
             | ((uint32_t)in[i*4+3] << 24);
    }

    /* Split at 252 bits: bits 0..251 → n_lo, bits 252..511 → n_hi
     * 252 bits = 7 full limbs (224 bits) + 28 bits of limb 7 */
    for(i = 0; i < 7; i++) n_lo[i] = n[i];
    /* Limb 7: low 28 bits go to n_lo, high 4 bits go to n_hi */
    n_lo[7] = n[7] & 0x0FFFFFFFu;
    n_hi[0] = n[7] >> 28;
    for(i = 1; i < 8; i++) n_hi[i] = n[i + 7];

    /* Compute n_hi * c (260-bit × 128-bit → up to 388 bits) */
    memset(prod, 0, sizeof(prod));
    for(i = 0; i < 8; i++) {
        if(n_hi[i] == 0) continue;
        uint64_t carry = 0;
        for(j = 0; j < 8; j++) {
            uint64_t val = (uint64_t)n_hi[i] * C[j] + prod[i+j] + carry;
            prod[i+j] = (uint32_t)val;
            carry = val >> 32;
        }
        prod[i+8] += (uint32_t)carry;
    }

    /* Compute diff = n_lo - prod (n_lo fits in 8 limbs, prod fits in 8 limbs
     * for the part that overlaps with n_lo) */
    uint64_t borrow = 0;
    for(i = 0; i < 8; i++) {
        uint64_t sub = (uint64_t)prod[i] + borrow;
        uint64_t d = (uint64_t)n_lo[i] - (uint32_t)sub;
        diff[i] = (uint32_t)d;
        borrow = (d >> 32) & 1; /* borrow if underflow */
    }
    /* diff[8] = -borrow (negative means the result is negative) */
    diff[8] = (uint32_t)(0 - borrow);

    /* If negative, add l until non-negative */
    while(diff[8] & 0x80000000u) {
        uint64_t carry = 0;
        for(i = 0; i < 8; i++) {
            uint64_t sum = (uint64_t)diff[i] + L[i] + carry;
            diff[i] = (uint32_t)sum;
            carry = sum >> 32;
        }
        diff[8] += (uint32_t)carry;
    }

    /* Reduce mod l: while diff >= l, subtract l */
    for(i = 0; i < 4; i++) {
        /* Compare diff[0..7] with L[0..7] */
        uint32_t gt = 0, eq = 1;
        for(j = 7; j >= 0; j--) {
            if(diff[j] > L[j]) { gt = 1; eq = 0; break; }
            if(diff[j] < L[j]) { eq = 0; break; }
        }
        if(!gt && !eq) break;
        if(gt || eq) {
            uint64_t b = 0;
            for(j = 0; j < 8; j++) {
                uint64_t d = (uint64_t)diff[j] - L[j] - b;
                diff[j] = (uint32_t)d;
                b = (d >> 32) & 1;
            }
        }
    }

    /* Store result */
    for(i = 0; i < 8; i++) {
        out[i*4]   = (uint8_t)(diff[i]);
        out[i*4+1] = (uint8_t)(diff[i] >> 8);
        out[i*4+2] = (uint8_t)(diff[i] >> 16);
        out[i*4+3] = (uint8_t)(diff[i] >> 24);
    }
}

/* ============================================================
 * Ed25519 Signature Verification (RFC 8032)
 *
 * Verifies: -[h]A + [s]B == R
 * (unpackneg returns -P, so scalarmult gives -[h]A;
 *  adding [s]B yields -[h]A + [s]B = R when valid)
 *
 * Returns 0 on success, -1 on failure.
 * ============================================================ */
int
ed25519_verify(
    const uint8_t *signature,
    const uint8_t *public_key,
    const uint8_t *message,
    size_t message_len
)
{
    uint8_t h[64];
    gf A[4], sB[4], hA[4];
    uint8_t check[32];

    /* Reject s >= 2^255 */
    if(signature[63] & 0xE0)
        return -1;

    /* Reject zero public key */
    uint8_t allzero[32];
    memset(allzero, 0, 32);
    if(ct_compare(public_key, allzero, 32) == 0)
        return -1;

    /* Decompress public key A (unpackneg returns -A) */
    if(unpackneg(A, public_key) != 0)
        return -1;

    /* h = SHA-512(R || A || M) */
    {
        size_t hash_len = 64 + message_len;
        if(hash_len <= 512) {
            uint8_t hash_input[512];
            memcpy(hash_input, signature, 32);
            memcpy(hash_input + 32, public_key, 32);
            memcpy(hash_input + 64, message, message_len);
            neb_sha512(hash_input, hash_len, h);
        } else {
            return -1;
        }
    }

    /* Reduce h modulo the group order l (RFC 8032 §5.1.7) */
    sc_reduce(h, h);

    /* hA = [h](-A) = -[h]A (unpackneg gave us -A) */
    scalarmult(hA, A, h);

    /* sB = [s]B (fixed-base scalar multiply) */
    {
        uint8_t s_clamped[32];
        memcpy(s_clamped, signature + 32, 32);
        s_clamped[31] &= 127;
        scalarbase(sB, s_clamped);
    }

    /* hA = -[h]A + [s]B (should equal R if signature is valid) */
    add(hA, sB);

    /* Pack result and compare with R from signature */
    pack(check, hA);
    return ct_compare(check, signature, 32);
}
