/*
 * ed25519.c - Freestanding Ed25519 Signature Verification
 *
 * Based on orlp/ed25519 (ref10/SUPERCOP, CC0 license).
 * Adapted for UEFI boot environment — no heap, all static.
 * Verification only (no signing).
 *
 * Field arithmetic: 10 x 32-bit limbs (radix-2^25.5).
 * Uses ge_double_scalarmult_vartime for the verification equation.
 *
 * Nebulon Security Module v6.0
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* SHA-512 streaming + one-shot API from sha512.h/sha512.c */
#include "sha512.h"

/* ============================================================
 * Fixed-width integer types (freestanding)
 * ============================================================ */
#ifndef FIXEDINT_H_INCLUDED
#define FIXEDINT_H_INCLUDED
typedef int32_t  int32_t_freestanding;
typedef uint32_t uint32_t_freestanding;
typedef int64_t  int64_t_freestanding;
typedef uint64_t uint64_t_freestanding;
#endif

/* ============================================================
 * Field Element: fe = int32_t[10]
 * Represents element of GF(2^255-19) in radix-2^25.5
 * ============================================================ */
typedef int32_t fe[10];

/* ============================================================
 * Group Element Types
 * ============================================================ */
typedef struct { fe X; fe Y; fe Z; } ge_p2;
typedef struct { fe X; fe Y; fe Z; fe T; } ge_p3;
typedef struct { fe X; fe Y; fe Z; fe T; } ge_p1p1;
typedef struct { fe yplusx; fe yminusx; fe xy2d; } ge_precomp;
typedef struct { fe YplusX; fe YminusX; fe Z; fe T2d; } ge_cached;

/* ============================================================
 * Field Element Operations
 * ============================================================ */

static void fe_0(fe h) { memset(h, 0, sizeof(fe)); }
static void fe_1(fe h) { h[0]=1; memset(h+1, 0, 9*sizeof(int32_t)); }

static void fe_copy(fe h, const fe f) { memcpy(h, f, sizeof(fe)); }

static void fe_add(fe h, const fe f, const fe g) {
    int i; for(i=0;i<10;i++) h[i]=f[i]+g[i];
}
static void fe_sub(fe h, const fe f, const fe g) {
    int i; for(i=0;i<10;i++) h[i]=f[i]-g[i];
}

static void fe_neg(fe h, const fe f) {
    int i; for(i=0;i<10;i++) h[i]=-f[i];
}

static void fe_cmov(fe f, const fe g, unsigned int b) {
    int i; int32_t mask = -(int32_t)b;
    for(i=0;i<10;i++) f[i] ^= mask & (f[i] ^ g[i]);
}

static uint64_t load_3_fe(const unsigned char *in) {
    uint64_t r=(uint64_t)in[0]|((uint64_t)in[1]<<8)|((uint64_t)in[2]<<16);
    return r;
}
static uint64_t load_4_fe(const unsigned char *in) {
    uint64_t r=(uint64_t)in[0]|((uint64_t)in[1]<<8)|((uint64_t)in[2]<<16)|((uint64_t)in[3]<<24);
    return r;
}

static void fe_frombytes(fe h, const unsigned char *s) {
    int64_t h0=load_4_fe(s), h1=load_3_fe(s+4)<<6, h2=load_3_fe(s+7)<<5,
            h3=load_3_fe(s+10)<<3, h4=load_3_fe(s+13)<<2, h5=load_4_fe(s+16),
            h6=load_3_fe(s+20)<<7, h7=load_3_fe(s+23)<<5, h8=load_3_fe(s+26)<<4,
            h9=((int64_t)(load_3_fe(s+29)&8388607))<<2;
    int64_t carry9,carry1,carry3,carry5,carry7,carry0,carry2,carry4,carry6,carry8;
    carry9=(h9+(1LL<<24))>>25; h0+=carry9*19; h9-=carry9<<25;
    carry1=(h1+(1LL<<24))>>25; h2+=carry1; h1-=carry1<<25;
    carry3=(h3+(1LL<<24))>>25; h4+=carry3; h3-=carry3<<25;
    carry5=(h5+(1LL<<24))>>25; h6+=carry5; h5-=carry5<<25;
    carry7=(h7+(1LL<<24))>>25; h8+=carry7; h7-=carry7<<25;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    carry2=(h2+(1LL<<25))>>26; h3+=carry2; h2-=carry2<<26;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry6=(h6+(1LL<<25))>>26; h7+=carry6; h6-=carry6<<26;
    carry8=(h8+(1LL<<25))>>26; h9+=carry8; h8-=carry8<<26;
    h[0]=(int32_t)h0; h[1]=(int32_t)h1; h[2]=(int32_t)h2; h[3]=(int32_t)h3;
    h[4]=(int32_t)h4; h[5]=(int32_t)h5; h[6]=(int32_t)h6; h[7]=(int32_t)h7;
    h[8]=(int32_t)h8; h[9]=(int32_t)h9;
}

static void fe_tobytes(unsigned char *s, const fe h) {
    int32_t h0=h[0],h1=h[1],h2=h[2],h3=h[3],h4=h[4],h5=h[5],h6=h[6],h7=h[7],h8=h[8],h9=h[9];
    int32_t q,c0,c1,c2,c3,c4,c5,c6,c7,c8,c9;
    q=(19*h9+(1<<24))>>25; q=(h0+q)>>26; q=(h1+q)>>25; q=(h2+q)>>26;
    q=(h3+q)>>25; q=(h4+q)>>26; q=(h5+q)>>25; q=(h6+q)>>26;
    q=(h7+q)>>25; q=(h8+q)>>26; q=(h9+q)>>25;
    h0+=19*q;
    c0=h0>>26; h1+=c0; h0-=c0<<26; c1=h1>>25; h2+=c1; h1-=c1<<25;
    c2=h2>>26; h3+=c2; h2-=c2<<26; c3=h3>>25; h4+=c3; h3-=c3<<25;
    c4=h4>>26; h5+=c4; h4-=c4<<26; c5=h5>>25; h6+=c5; h5-=c5<<25;
    c6=h6>>26; h7+=c6; h6-=c6<<26; c7=h7>>25; h8+=c7; h7-=c7<<25;
    c8=h8>>26; h9+=c8; h8-=c8<<26; c9=h9>>25; h9-=c9<<25;
    s[0]=(unsigned char)(h0); s[1]=(unsigned char)(h0>>8);
    s[2]=(unsigned char)(h0>>16); s[3]=(unsigned char)((h0>>24)|(h1<<2));
    s[4]=(unsigned char)(h1>>6); s[5]=(unsigned char)(h1>>14);
    s[6]=(unsigned char)((h1>>22)|(h2<<3)); s[7]=(unsigned char)(h2>>5);
    s[8]=(unsigned char)(h2>>13); s[9]=(unsigned char)((h2>>21)|(h3<<5));
    s[10]=(unsigned char)(h3>>3); s[11]=(unsigned char)(h3>>11);
    s[12]=(unsigned char)((h3>>19)|(h4<<6)); s[13]=(unsigned char)(h4>>2);
    s[14]=(unsigned char)(h4>>10); s[15]=(unsigned char)(h4>>18);
    s[16]=(unsigned char)(h5); s[17]=(unsigned char)(h5>>8);
    s[18]=(unsigned char)(h5>>16); s[19]=(unsigned char)((h5>>24)|(h6<<1));
    s[20]=(unsigned char)(h6>>7); s[21]=(unsigned char)(h6>>15);
    s[22]=(unsigned char)((h6>>23)|(h7<<3)); s[23]=(unsigned char)(h7>>5);
    s[24]=(unsigned char)(h7>>13); s[25]=(unsigned char)((h7>>21)|(h8<<4));
    s[26]=(unsigned char)(h8>>4); s[27]=(unsigned char)(h8>>12);
    s[28]=(unsigned char)((h8>>20)|(h9<<6)); s[29]=(unsigned char)(h9>>2);
    s[30]=(unsigned char)(h9>>10); s[31]=(unsigned char)(h9>>18);
}

static int fe_isnegative(const fe f) {
    unsigned char s[32]; fe_tobytes(s,f); return s[0]&1;
}

static int fe_isnonzero(const fe f) {
    unsigned char s[32]; fe_tobytes(s,f);
    unsigned char r=s[0]; int i;
    for(i=1;i<32;i++) r|=s[i]; return r!=0;
}

static void fe_sq(fe h, const fe f);

static void fe_mul(fe h, const fe f, const fe g) {
    int32_t f0=f[0],f1=f[1],f2=f[2],f3=f[3],f4=f[4],f5=f[5],f6=f[6],f7=f[7],f8=f[8],f9=f[9];
    int32_t g0=g[0],g1=g[1],g2=g[2],g3=g[3],g4=g[4],g5=g[5],g6=g[6],g7=g[7],g8=g[8],g9=g[9];
    int32_t g1_19=19*g1, g2_19=19*g2, g3_19=19*g3, g4_19=19*g4, g5_19=19*g5,
            g6_19=19*g6, g7_19=19*g7, g8_19=19*g8, g9_19=19*g9;
    int32_t f1_2=2*f1, f3_2=2*f3, f5_2=2*f5, f7_2=2*f7, f9_2=2*f9;
    int64_t f0g0=(int64_t)f0*g0, f0g1=(int64_t)f0*g1, f0g2=(int64_t)f0*g2,
            f0g3=(int64_t)f0*g3, f0g4=(int64_t)f0*g4, f0g5=(int64_t)f0*g5,
            f0g6=(int64_t)f0*g6, f0g7=(int64_t)f0*g7, f0g8=(int64_t)f0*g8,
            f0g9=(int64_t)f0*g9,
            f1g0=(int64_t)f1*g0, f1g1_2=(int64_t)f1_2*g1, f1g2=(int64_t)f1*g2,
            f1g3_2=(int64_t)f1_2*g3, f1g4=(int64_t)f1*g4, f1g5_2=(int64_t)f1_2*g5,
            f1g6=(int64_t)f1*g6, f1g7_2=(int64_t)f1_2*g7, f1g8=(int64_t)f1*g8,
            f1g9_38=(int64_t)f1_2*g9_19,
            f2g0=(int64_t)f2*g0, f2g1=(int64_t)f2*g1, f2g2=(int64_t)f2*g2,
            f2g3=(int64_t)f2*g3, f2g4=(int64_t)f2*g4, f2g5=(int64_t)f2*g5,
            f2g6=(int64_t)f2*g6, f2g7=(int64_t)f2*g7, f2g8_19=(int64_t)f2*g8_19,
            f2g9_19=(int64_t)f2*g9_19,
            f3g0=(int64_t)f3*g0, f3g1_2=(int64_t)f3_2*g1, f3g2=(int64_t)f3*g2,
            f3g3_2=(int64_t)f3_2*g3, f3g4=(int64_t)f3*g4, f3g5_2=(int64_t)f3_2*g5,
            f3g6=(int64_t)f3*g6, f3g7_38=(int64_t)f3_2*g7_19, f3g8_19=(int64_t)f3*g8_19,
            f3g9_38=(int64_t)f3_2*g9_19,
            f4g0=(int64_t)f4*g0, f4g1=(int64_t)f4*g1, f4g2=(int64_t)f4*g2,
            f4g3=(int64_t)f4*g3, f4g4=(int64_t)f4*g4, f4g5=(int64_t)f4*g5,
            f4g6_19=(int64_t)f4*g6_19, f4g7_19=(int64_t)f4*g7_19,
            f4g8_19=(int64_t)f4*g8_19, f4g9_19=(int64_t)f4*g9_19,
            f5g0=(int64_t)f5*g0, f5g1_2=(int64_t)f5_2*g1, f5g2=(int64_t)f5*g2,
            f5g3_2=(int64_t)f5_2*g3, f5g4=(int64_t)f5*g4, f5g5_38=(int64_t)f5_2*g5_19,
            f5g6_19=(int64_t)f5*g6_19, f5g7_38=(int64_t)f5_2*g7_19,
            f5g8_19=(int64_t)f5*g8_19, f5g9_38=(int64_t)f5_2*g9_19,
            f6g0=(int64_t)f6*g0, f6g1=(int64_t)f6*g1, f6g2=(int64_t)f6*g2,
            f6g3=(int64_t)f6*g3, f6g4_19=(int64_t)f6*g4_19, f6g5_19=(int64_t)f6*g5_19,
            f6g6_19=(int64_t)f6*g6_19, f6g7_19=(int64_t)f6*g7_19,
            f6g8_19=(int64_t)f6*g8_19, f6g9_19=(int64_t)f6*g9_19,
            f7g0=(int64_t)f7*g0, f7g1_2=(int64_t)f7_2*g1, f7g2=(int64_t)f7*g2,
            f7g3_38=(int64_t)f7_2*g3_19, f7g4_19=(int64_t)f7*g4_19,
            f7g5_38=(int64_t)f7_2*g5_19, f7g6_19=(int64_t)f7*g6_19,
            f7g7_38=(int64_t)f7_2*g7_19, f7g8_19=(int64_t)f7*g8_19,
            f7g9_38=(int64_t)f7_2*g9_19,
            f8g0=(int64_t)f8*g0, f8g1=(int64_t)f8*g1, f8g2_19=(int64_t)f8*g2_19,
            f8g3_19=(int64_t)f8*g3_19, f8g4_19=(int64_t)f8*g4_19, f8g5_19=(int64_t)f8*g5_19,
            f8g6_19=(int64_t)f8*g6_19, f8g7_19=(int64_t)f8*g7_19,
            f8g8_19=(int64_t)f8*g8_19, f8g9_19=(int64_t)f8*g9_19,
            f9g0=(int64_t)f9*g0, f9g1_38=(int64_t)f9_2*g1_19, f9g2_19=(int64_t)f9*g2_19,
            f9g3_38=(int64_t)f9_2*g3_19, f9g4_19=(int64_t)f9*g4_19,
            f9g5_38=(int64_t)f9_2*g5_19, f9g6_19=(int64_t)f9*g6_19,
            f9g7_38=(int64_t)f9_2*g7_19, f9g8_19=(int64_t)f9*g8_19,
            f9g9_38=(int64_t)f9_2*g9_19;
    int64_t h0=f0g0+f1g9_38+f2g8_19+f3g7_38+f4g6_19+f5g5_38+f6g4_19+f7g3_38+f8g2_19+f9g1_38;
    int64_t h1=f0g1+f1g0+f2g9_19+f3g8_19+f4g7_19+f5g6_19+f6g5_19+f7g4_19+f8g3_19+f9g2_19;
    int64_t h2=f0g2+f1g1_2+f2g0+f3g9_38+f4g8_19+f5g7_38+f6g6_19+f7g5_38+f8g4_19+f9g3_38;
    int64_t h3=f0g3+f1g2+f2g1+f3g0+f4g9_19+f5g8_19+f6g7_19+f7g6_19+f8g5_19+f9g4_19;
    int64_t h4=f0g4+f1g3_2+f2g2+f3g1_2+f4g0+f5g9_38+f6g8_19+f7g7_38+f8g6_19+f9g5_38;
    int64_t h5=f0g5+f1g4+f2g3+f3g2+f4g1+f5g0+f6g9_19+f7g8_19+f8g7_19+f9g6_19;
    int64_t h6=f0g6+f1g5_2+f2g4+f3g3_2+f4g2+f5g1_2+f6g0+f7g9_38+f8g8_19+f9g7_38;
    int64_t h7=f0g7+f1g6+f2g5+f3g4+f4g3+f5g2+f6g1+f7g0+f8g9_19+f9g8_19;
    int64_t h8=f0g8+f1g7_2+f2g6+f3g5_2+f4g4+f5g3_2+f6g2+f7g1_2+f8g0+f9g9_38;
    int64_t h9=f0g9+f1g8+f2g7+f3g6+f4g5+f5g4+f6g3+f7g2+f8g1+f9g0;
    int64_t carry0,carry1,carry2,carry3,carry4,carry5,carry6,carry7,carry8,carry9;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry1=(h1+(1LL<<24))>>25; h2+=carry1; h1-=carry1<<25;
    carry5=(h5+(1LL<<24))>>25; h6+=carry5; h5-=carry5<<25;
    carry2=(h2+(1LL<<25))>>26; h3+=carry2; h2-=carry2<<26;
    carry6=(h6+(1LL<<25))>>26; h7+=carry6; h6-=carry6<<26;
    carry3=(h3+(1LL<<24))>>25; h4+=carry3; h3-=carry3<<25;
    carry7=(h7+(1LL<<24))>>25; h8+=carry7; h7-=carry7<<25;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry8=(h8+(1LL<<25))>>26; h9+=carry8; h8-=carry8<<26;
    carry9=(h9+(1LL<<24))>>25; h0+=carry9*19; h9-=carry9<<25;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    h[0]=(int32_t)h0; h[1]=(int32_t)h1; h[2]=(int32_t)h2; h[3]=(int32_t)h3;
    h[4]=(int32_t)h4; h[5]=(int32_t)h5; h[6]=(int32_t)h6; h[7]=(int32_t)h7;
    h[8]=(int32_t)h8; h[9]=(int32_t)h9;
}

static void fe_sq(fe h, const fe f) {
    int32_t f0=f[0],f1=f[1],f2=f[2],f3=f[3],f4=f[4],f5=f[5],f6=f[6],f7=f[7],f8=f[8],f9=f[9];
    int32_t f0_2=2*f0,f1_2=2*f1,f2_2=2*f2,f3_2=2*f3,f4_2=2*f4,f5_2=2*f5,f6_2=2*f6,f7_2=2*f7;
    int32_t f5_38=38*f5,f6_19=19*f6,f7_38=38*f7,f8_19=19*f8,f9_38=38*f9;
    int64_t f0f0=(int64_t)f0*f0, f0f1_2=(int64_t)f0_2*f1, f0f2_2=(int64_t)f0_2*f2,
            f0f3_2=(int64_t)f0_2*f3, f0f4_2=(int64_t)f0_2*f4, f0f5_2=(int64_t)f0_2*f5,
            f0f6_2=(int64_t)f0_2*f6, f0f7_2=(int64_t)f0_2*f7, f0f8_2=(int64_t)f0_2*f8,
            f0f9_2=(int64_t)f0_2*f9,
            f1f1_2=(int64_t)f1_2*f1, f1f2_2=(int64_t)f1_2*f2, f1f3_4=(int64_t)f1_2*f3_2,
            f1f4_2=(int64_t)f1_2*f4, f1f5_4=(int64_t)f1_2*f5_2, f1f6_2=(int64_t)f1_2*f6,
            f1f7_4=(int64_t)f1_2*f7_2, f1f8_2=(int64_t)f1_2*f8, f1f9_76=(int64_t)f1_2*f9_38,
            f2f2=(int64_t)f2*f2, f2f3_2=(int64_t)f2_2*f3, f2f4_2=(int64_t)f2_2*f4,
            f2f5_2=(int64_t)f2_2*f5, f2f6_2=(int64_t)f2_2*f6, f2f7_2=(int64_t)f2_2*f7,
            f2f8_38=(int64_t)f2_2*f8_19, f2f9_38=(int64_t)f2*f9_38,
            f3f3_2=(int64_t)f3_2*f3, f3f4_2=(int64_t)f3_2*f4, f3f5_4=(int64_t)f3_2*f5_2,
            f3f6_2=(int64_t)f3_2*f6, f3f7_76=(int64_t)f3_2*f7_38, f3f8_38=(int64_t)f3_2*f8_19,
            f3f9_76=(int64_t)f3_2*f9_38,
            f4f4=(int64_t)f4*f4, f4f5_2=(int64_t)f4_2*f5, f4f6_38=(int64_t)f4_2*f6_19,
            f4f7_38=(int64_t)f4*f7_38, f4f8_38=(int64_t)f4_2*f8_19, f4f9_38=(int64_t)f4*f9_38,
            f5f5_38=(int64_t)f5*f5_38, f5f6_38=(int64_t)f5_2*f6_19, f5f7_76=(int64_t)f5_2*f7_38,
            f5f8_38=(int64_t)f5_2*f8_19, f5f9_76=(int64_t)f5_2*f9_38,
            f6f6_19=(int64_t)f6*f6_19, f6f7_38=(int64_t)f6*f7_38, f6f8_38=(int64_t)f6_2*f8_19,
            f6f9_38=(int64_t)f6*f9_38,
            f7f7_38=(int64_t)f7*f7_38, f7f8_38=(int64_t)f7_2*f8_19, f7f9_76=(int64_t)f7_2*f9_38,
            f8f8_19=(int64_t)f8*f8_19, f8f9_38=(int64_t)f8*f9_38, f9f9_38=(int64_t)f9*f9_38;
    int64_t h0=f0f0+f1f9_76+f2f8_38+f3f7_76+f4f6_38+f5f5_38;
    int64_t h1=f0f1_2+f2f9_38+f3f8_38+f4f7_38+f5f6_38;
    int64_t h2=f0f2_2+f1f1_2+f3f9_76+f4f8_38+f5f7_76+f6f6_19;
    int64_t h3=f0f3_2+f1f2_2+f4f9_38+f5f8_38+f6f7_38;
    int64_t h4=f0f4_2+f1f3_4+f2f2+f5f9_76+f6f8_38+f7f7_38;
    int64_t h5=f0f5_2+f1f4_2+f2f3_2+f6f9_38+f7f8_38;
    int64_t h6=f0f6_2+f1f5_4+f2f4_2+f3f3_2+f7f9_76+f8f8_19;
    int64_t h7=f0f7_2+f1f6_2+f2f5_2+f3f4_2+f8f9_38;
    int64_t h8=f0f8_2+f1f7_4+f2f6_2+f3f5_4+f4f4+f9f9_38;
    int64_t h9=f0f9_2+f1f8_2+f2f7_2+f3f6_2+f4f5_2;
    int64_t carry0,carry1,carry2,carry3,carry4,carry5,carry6,carry7,carry8,carry9;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry1=(h1+(1LL<<24))>>25; h2+=carry1; h1-=carry1<<25;
    carry5=(h5+(1LL<<24))>>25; h6+=carry5; h5-=carry5<<25;
    carry2=(h2+(1LL<<25))>>26; h3+=carry2; h2-=carry2<<26;
    carry6=(h6+(1LL<<25))>>26; h7+=carry6; h6-=carry6<<26;
    carry3=(h3+(1LL<<24))>>25; h4+=carry3; h3-=carry3<<25;
    carry7=(h7+(1LL<<24))>>25; h8+=carry7; h7-=carry7<<25;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry8=(h8+(1LL<<25))>>26; h9+=carry8; h8-=carry8<<26;
    carry9=(h9+(1LL<<24))>>25; h0+=carry9*19; h9-=carry9<<25;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    h[0]=(int32_t)h0; h[1]=(int32_t)h1; h[2]=(int32_t)h2; h[3]=(int32_t)h3;
    h[4]=(int32_t)h4; h[5]=(int32_t)h5; h[6]=(int32_t)h6; h[7]=(int32_t)h7;
    h[8]=(int32_t)h8; h[9]=(int32_t)h9;
}

static void fe_sq2(fe h, const fe f) {
    fe_sq(h, f);
    int i; for(i=0;i<10;i++) h[i]+=h[i];
    /* carry propagation */
    int64_t h0=h[0],h1=h[1],h2=h[2],h3=h[3],h4=h[4],h5=h[5],h6=h[6],h7=h[7],h8=h[8],h9=h[9];
    int64_t carry0,carry1,carry2,carry3,carry4,carry5,carry6,carry7,carry8,carry9;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry1=(h1+(1LL<<24))>>25; h2+=carry1; h1-=carry1<<25;
    carry5=(h5+(1LL<<24))>>25; h6+=carry5; h5-=carry5<<25;
    carry2=(h2+(1LL<<25))>>26; h3+=carry2; h2-=carry2<<26;
    carry6=(h6+(1LL<<25))>>26; h7+=carry6; h6-=carry6<<26;
    carry3=(h3+(1LL<<24))>>25; h4+=carry3; h3-=carry3<<25;
    carry7=(h7+(1LL<<24))>>25; h8+=carry7; h7-=carry7<<25;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry8=(h8+(1LL<<25))>>26; h9+=carry8; h8-=carry8<<26;
    carry9=(h9+(1LL<<24))>>25; h0+=carry9*19; h9-=carry9<<25;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    h[0]=(int32_t)h0; h[1]=(int32_t)h1; h[2]=(int32_t)h2; h[3]=(int32_t)h3;
    h[4]=(int32_t)h4; h[5]=(int32_t)h5; h[6]=(int32_t)h6; h[7]=(int32_t)h7;
    h[8]=(int32_t)h8; h[9]=(int32_t)h9;
}

static void fe_mul121666(fe h, fe f) {
    int32_t f0=f[0],f1=f[1],f2=f[2],f3=f[3],f4=f[4],f5=f[5],f6=f[6],f7=f[7],f8=f[8],f9=f[9];
    int64_t h0=(int64_t)f0*121666,h1=(int64_t)f1*121666,h2=(int64_t)f2*121666,
            h3=(int64_t)f3*121666,h4=(int64_t)f4*121666,h5=(int64_t)f5*121666,
            h6=(int64_t)f6*121666,h7=(int64_t)f7*121666,h8=(int64_t)f8*121666,h9=(int64_t)f9*121666;
    int64_t carry9,carry1,carry3,carry5,carry7,carry0,carry2,carry4,carry6,carry8;
    carry9=(h9+(1LL<<24))>>25; h0+=carry9*19; h9-=carry9<<25;
    carry1=(h1+(1LL<<24))>>25; h2+=carry1; h1-=carry1<<25;
    carry3=(h3+(1LL<<24))>>25; h4+=carry3; h3-=carry3<<25;
    carry5=(h5+(1LL<<24))>>25; h6+=carry5; h5-=carry5<<25;
    carry7=(h7+(1LL<<24))>>25; h8+=carry7; h7-=carry7<<25;
    carry0=(h0+(1LL<<25))>>26; h1+=carry0; h0-=carry0<<26;
    carry2=(h2+(1LL<<25))>>26; h3+=carry2; h2-=carry2<<26;
    carry4=(h4+(1LL<<25))>>26; h5+=carry4; h4-=carry4<<26;
    carry6=(h6+(1LL<<25))>>26; h7+=carry6; h6-=carry6<<26;
    carry8=(h8+(1LL<<25))>>26; h9+=carry8; h8-=carry8<<26;
    h[0]=(int32_t)h0; h[1]=(int32_t)h1; h[2]=(int32_t)h2; h[3]=(int32_t)h3;
    h[4]=(int32_t)h4; h[5]=(int32_t)h5; h[6]=(int32_t)h6; h[7]=(int32_t)h7;
    h[8]=(int32_t)h8; h[9]=(int32_t)h9;
}

static void fe_invert(fe out, const fe z) {
    fe t0,t1,t2,t3; int i;
    fe_sq(t0,z);
    fe_sq(t1,t0); fe_sq(t1,t1);
    fe_mul(t1,z,t1);
    fe_mul(t0,t0,t1);
    fe_sq(t2,t0);
    fe_mul(t1,t1,t2);
    fe_sq(t2,t1); for(i=1;i<5;i++) fe_sq(t2,t2);
    fe_mul(t1,t2,t1);
    fe_sq(t2,t1); for(i=1;i<10;i++) fe_sq(t2,t2);
    fe_mul(t2,t2,t1);
    fe_sq(t3,t2); for(i=1;i<20;i++) fe_sq(t3,t3);
    fe_mul(t2,t3,t2);
    fe_sq(t2,t2); for(i=1;i<10;i++) fe_sq(t2,t2);
    fe_mul(t1,t2,t1);
    fe_sq(t2,t1); for(i=1;i<50;i++) fe_sq(t2,t2);
    fe_mul(t2,t2,t1);
    fe_sq(t3,t2); for(i=1;i<100;i++) fe_sq(t3,t3);
    fe_mul(t2,t3,t2);
    fe_sq(t2,t2); for(i=1;i<50;i++) fe_sq(t2,t2);
    fe_mul(t1,t2,t1);
    fe_sq(t1,t1); for(i=1;i<5;i++) fe_sq(t1,t1);
    fe_mul(out,t1,t0);
}

static void fe_pow22523(fe out, const fe z) {
    fe t0,t1,t2; int i;
    fe_sq(t0,z);
    fe_sq(t1,t0); fe_sq(t1,t1);
    fe_mul(t1,z,t1);
    fe_mul(t0,t0,t1);
    fe_sq(t0,t0);
    fe_mul(t0,t1,t0);
    fe_sq(t1,t0); for(i=1;i<5;i++) fe_sq(t1,t1);
    fe_mul(t0,t1,t0);
    fe_sq(t1,t0); for(i=1;i<10;i++) fe_sq(t1,t1);
    fe_mul(t1,t1,t0);
    fe_sq(t2,t1); for(i=1;i<20;i++) fe_sq(t2,t2);
    fe_mul(t1,t2,t1);
    fe_sq(t1,t1); for(i=1;i<10;i++) fe_sq(t1,t1);
    fe_mul(t0,t1,t0);
    fe_sq(t1,t0); for(i=1;i<50;i++) fe_sq(t1,t1);
    fe_mul(t1,t1,t0);
    fe_sq(t2,t1); for(i=1;i<100;i++) fe_sq(t2,t2);
    fe_mul(t1,t2,t1);
    fe_sq(t1,t1); for(i=1;i<50;i++) fe_sq(t1,t1);
    fe_mul(t0,t1,t0);
    fe_sq(t0,t0); fe_sq(t0,t0);
    fe_mul(out,t0,z);
}

/* ============================================================
 * Group Element Operations
 * ============================================================ */
static const fe d = {
    -10913610,13857413,-15372611,6949391,114729,-8787816,-6275908,-3247719,-18696448,-12055116
};
static const fe sqrtm1 = {
    -32595792,-7943725,9377950,3500415,12389472,-272473,-25146209,-2005654,326686,11406482
};
static const fe d2 = {
    -21827239,-5839606,-30745221,13898782,229458,15978800,-12551817,-6495438,29715968,9444199
};

static void ge_p3_0(ge_p3 *h) { fe_0(h->X); fe_1(h->Y); fe_1(h->Z); fe_0(h->T); }
static void ge_p2_0(ge_p2 *h) { fe_0(h->X); fe_1(h->Y); fe_1(h->Z); }

static void ge_p3_to_p2(ge_p2 *r, const ge_p3 *p) { fe_copy(r->X,p->X); fe_copy(r->Y,p->Y); fe_copy(r->Z,p->Z); }
static void ge_p3_to_cached(ge_cached *r, const ge_p3 *p) {
    fe_add(r->YplusX,p->Y,p->X); fe_sub(r->YminusX,p->Y,p->X);
    fe_copy(r->Z,p->Z); fe_mul(r->T2d,p->T,d2);
}
static void ge_p1p1_to_p2(ge_p2 *r, const ge_p1p1 *p) {
    fe_mul(r->X,p->X,p->T); fe_mul(r->Y,p->Y,p->Z); fe_mul(r->Z,p->Z,p->T);
}
static void ge_p1p1_to_p3(ge_p3 *r, const ge_p1p1 *p) {
    fe_mul(r->X,p->X,p->T); fe_mul(r->Y,p->Y,p->Z);
    fe_mul(r->Z,p->Z,p->T); fe_mul(r->T,p->X,p->Y);
}

static void ge_p2_dbl(ge_p1p1 *r, const ge_p2 *p) {
    fe t0; fe_sq(r->X,p->X); fe_sq(r->Z,p->Y); fe_sq2(r->T,p->Z);
    fe_add(r->Y,p->X,p->Y); fe_sq(t0,r->Y);
    fe_add(r->Y,r->Z,r->X); fe_sub(r->Z,r->Z,r->X);
    fe_sub(r->X,t0,r->Y); fe_sub(r->T,r->T,r->Z);
}
static void ge_p3_dbl(ge_p1p1 *r, const ge_p3 *p) {
    ge_p2 q; ge_p3_to_p2(&q,p); ge_p2_dbl(r,&q);
}

static void ge_madd(ge_p1p1 *r, const ge_p3 *p, const ge_precomp *q) {
    fe t0;
    fe_add(r->X,p->Y,p->X); fe_sub(r->Y,p->Y,p->X);
    fe_mul(r->Z,r->X,q->yplusx); fe_mul(r->Y,r->Y,q->yminusx);
    fe_mul(r->T,q->xy2d,p->T); fe_add(t0,p->Z,p->Z);
    fe_sub(r->X,r->Z,r->Y); fe_add(r->Y,r->Z,r->Y);
    fe_add(r->Z,t0,r->T); fe_sub(r->T,t0,r->T);
}
static void ge_msub(ge_p1p1 *r, const ge_p3 *p, const ge_precomp *q) {
    fe t0;
    fe_add(r->X,p->Y,p->X); fe_sub(r->Y,p->Y,p->X);
    fe_mul(r->Z,r->X,q->yminusx); fe_mul(r->Y,r->Y,q->yplusx);
    fe_mul(r->T,q->xy2d,p->T); fe_add(t0,p->Z,p->Z);
    fe_sub(r->X,r->Z,r->Y); fe_add(r->Y,r->Z,r->Y);
    fe_sub(r->Z,t0,r->T); fe_add(r->T,t0,r->T);
}
static void ge_add(ge_p1p1 *r, const ge_p3 *p, const ge_cached *q) {
    fe t0;
    fe_add(r->X,p->Y,p->X); fe_sub(r->Y,p->Y,p->X);
    fe_mul(r->Z,r->X,q->YplusX); fe_mul(r->Y,r->Y,q->YminusX);
    fe_mul(r->T,q->T2d,p->T); fe_mul(r->X,p->Z,q->Z);
    fe_add(t0,r->X,r->X);
    fe_sub(r->X,r->Z,r->Y); fe_add(r->Y,r->Z,r->Y);
    fe_add(r->Z,t0,r->T); fe_sub(r->T,t0,r->T);
}
static void ge_sub(ge_p1p1 *r, const ge_p3 *p, const ge_cached *q) {
    fe t0;
    fe_add(r->X,p->Y,p->X); fe_sub(r->Y,p->Y,p->X);
    fe_mul(r->Z,r->X,q->YminusX); fe_mul(r->Y,r->Y,q->YplusX);
    fe_mul(r->T,q->T2d,p->T); fe_mul(r->X,p->Z,q->Z);
    fe_add(t0,r->X,r->X);
    fe_sub(r->X,r->Z,r->Y); fe_add(r->Y,r->Z,r->Y);
    fe_sub(r->Z,t0,r->T); fe_add(r->T,t0,r->T);
}

static void ge_tobytes(unsigned char *s, const ge_p2 *h) {
    fe recip,x,y;
    fe_invert(recip,h->Z);
    fe_mul(x,h->X,recip); fe_mul(y,h->Y,recip);
    fe_tobytes(s,y); s[31]^=(unsigned char)(fe_isnegative(x)<<7);
}
static void ge_p3_tobytes(unsigned char *s, const ge_p3 *h) {
    fe recip,x,y;
    fe_invert(recip,h->Z);
    fe_mul(x,h->X,recip); fe_mul(y,h->Y,recip);
    fe_tobytes(s,y); s[31]^=(unsigned char)(fe_isnegative(x)<<7);
}

int ge_frombytes_negate_vartime(ge_p3 *h, const unsigned char *s) {
    fe u,v,v3,vxx,check;
    fe_frombytes(h->Y,s);
    fe_1(h->Z);
    fe_sq(u,h->Y);
    fe_mul(v,u,d);
    fe_sub(u,u,h->Z); /* u = y^2-1 */
    fe_add(v,v,h->Z); /* v = dy^2+1 */
    fe_sq(v3,v); fe_mul(v3,v3,v); /* v3 = v^3 */
    fe_sq(h->X,v3); fe_mul(h->X,h->X,v); fe_mul(h->X,h->X,u); /* x = uv^7 */
    fe_pow22523(h->X,h->X); /* x = (uv^7)^((q-5)/8) */
    fe_mul(h->X,h->X,v3); fe_mul(h->X,h->X,u); /* x = uv^3(uv^7)^((q-5)/8) */
    fe_sq(vxx,h->X); fe_mul(vxx,vxx,v);
    fe_sub(check,vxx,u); /* vx^2-u */
    if(fe_isnonzero(check)) {
        fe_add(check,vxx,u); /* vx^2+u */
        if(fe_isnonzero(check)) return -1;
        fe_mul(h->X,h->X,sqrtm1);
    }
    if(fe_isnegative(h->X)==(s[31]>>7)) fe_neg(h->X,h->X);
    fe_mul(h->T,h->X,h->Y);
    return 0;
}

/* ============================================================
 * Precomputed base point table (Bi + base[32][8])
 * from orlp/ed25519 precomp_data.h (inlined)
 * ============================================================ */
#include "precomp_data.h"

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

void ge_scalarmult_base(ge_p3 *h, const unsigned char *a) {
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

static void slide(signed char *r, const unsigned char *a) {
    int i,b,k;
    for(i=0;i<256;i++) r[i]=(signed char)(1&(a[i>>3]>>(i&7)));
    for(i=0;i<256;i++) if(r[i]) {
        for(b=1;b<=6&&i+b<256;b++) {
            if(r[i+b]) {
                if(r[i]+(r[i+b]<<b)<=15) { r[i]+=(signed char)(r[i+b]<<b); r[i+b]=0; }
                else if(r[i]-(r[i+b]<<b)>=-15) { r[i]-=(signed char)(r[i+b]<<b); for(k=i+b;k<256;k++) { if(!r[k]) { r[k]=1; break; } r[k]=0; } }
                else break;
            }
        }
    }
}

void ge_double_scalarmult_vartime(ge_p2 *r, const unsigned char *a, const ge_p3 *A, const unsigned char *b) {
    signed char aslide[256],bslide[256];
    ge_cached Ai[8]; ge_p1p1 t; ge_p3 u,A2; int i;
    slide(aslide,a); slide(bslide,b);
    ge_p3_to_cached(&Ai[0],A);
    ge_p3_dbl(&t,A); ge_p1p1_to_p3(&A2,&t);
    ge_add(&t,&A2,&Ai[0]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[1],&u);
    ge_add(&t,&A2,&Ai[1]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[2],&u);
    ge_add(&t,&A2,&Ai[2]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[3],&u);
    ge_add(&t,&A2,&Ai[3]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[4],&u);
    ge_add(&t,&A2,&Ai[4]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[5],&u);
    ge_add(&t,&A2,&Ai[5]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[6],&u);
    ge_add(&t,&A2,&Ai[6]); ge_p1p1_to_p3(&u,&t); ge_p3_to_cached(&Ai[7],&u);
    ge_p2_0(r);
    for(i=255;i>=0;i--) if(aslide[i]||bslide[i]) break;
    for(;i>=0;i--) {
        ge_p2_dbl(&t,r);
        if(aslide[i]>0) { ge_p1p1_to_p3(&u,&t); ge_add(&t,&u,&Ai[aslide[i]/2]); }
        else if(aslide[i]<0) { ge_p1p1_to_p3(&u,&t); ge_sub(&t,&u,&Ai[(-aslide[i])/2]); }
        if(bslide[i]>0) { ge_p1p1_to_p3(&u,&t); ge_madd(&t,&u,&Bi[bslide[i]/2]); }
        else if(bslide[i]<0) { ge_p1p1_to_p3(&u,&t); ge_msub(&t,&u,&Bi[(-bslide[i])/2]); }
        ge_p1p1_to_p2(r,&t);
    }
}

/* ============================================================
 * Scalar Reduction modulo l (ref10)
 * ============================================================ */
static uint64_t sc_load3(const unsigned char *in) {
    return (uint64_t)in[0]|((uint64_t)in[1]<<8)|((uint64_t)in[2]<<16);
}
static uint64_t sc_load4(const unsigned char *in) {
    return (uint64_t)in[0]|((uint64_t)in[1]<<8)|((uint64_t)in[2]<<16)|((uint64_t)in[3]<<24);
}

static void sc_reduce_ref(unsigned char *s) {
    int64_t s0=2097151&sc_load3(s),s1=2097151&(sc_load4(s+2)>>5),s2=2097151&(sc_load3(s+5)>>2),
            s3=2097151&(sc_load4(s+7)>>7),s4=2097151&(sc_load4(s+10)>>4),s5=2097151&(sc_load3(s+13)>>1),
            s6=2097151&(sc_load4(s+15)>>6),s7=2097151&(sc_load3(s+18)>>3),s8=2097151&sc_load3(s+21),
            s9=2097151&(sc_load4(s+23)>>5),s10=2097151&(sc_load3(s+26)>>2),s11=2097151&(sc_load4(s+28)>>7),
            s12=2097151&(sc_load4(s+31)>>4),s13=2097151&(sc_load3(s+34)>>1),s14=2097151&(sc_load4(s+36)>>6),
            s15=2097151&(sc_load3(s+39)>>3),s16=2097151&sc_load3(s+42),s17=2097151&(sc_load4(s+44)>>5),
            s18=2097151&(sc_load3(s+47)>>2),s19=2097151&(sc_load4(s+49)>>7),s20=2097151&(sc_load4(s+52)>>4),
            s21=2097151&(sc_load3(s+55)>>1),s22=2097151&(sc_load4(s+57)>>6),s23=(int64_t)(sc_load4(s+60)>>3);
    int64_t carry0,carry1,carry2,carry3,carry4,carry5,carry6,carry7,carry8,carry9,carry10,carry11,
            carry12,carry13,carry14,carry15,carry16;
    s11+=s23*666643; s12+=s23*470296; s13+=s23*654183; s14-=s23*997805; s15+=s23*136657; s16-=s23*683901; s23=0;
    s10+=s22*666643; s11+=s22*470296; s12+=s22*654183; s13-=s22*997805; s14+=s22*136657; s15-=s22*683901; s22=0;
    s9+=s21*666643; s10+=s21*470296; s11+=s21*654183; s12-=s21*997805; s13+=s21*136657; s14-=s21*683901; s21=0;
    s8+=s20*666643; s9+=s20*470296; s10+=s20*654183; s11-=s20*997805; s12+=s20*136657; s13-=s20*683901; s20=0;
    s7+=s19*666643; s8+=s19*470296; s9+=s19*654183; s10-=s19*997805; s11+=s19*136657; s12-=s19*683901; s19=0;
    s6+=s18*666643; s7+=s18*470296; s8+=s18*654183; s9-=s18*997805; s10+=s18*136657; s11-=s18*683901; s18=0;
    carry6=(s6+(1<<20))>>21; s7+=carry6; s6-=carry6<<21;
    carry8=(s8+(1<<20))>>21; s9+=carry8; s8-=carry8<<21;
    carry10=(s10+(1<<20))>>21; s11+=carry10; s10-=carry10<<21;
    carry12=(s12+(1<<20))>>21; s13+=carry12; s12-=carry12<<21;
    carry14=(s14+(1<<20))>>21; s15+=carry14; s14-=carry14<<21;
    carry16=(s16+(1<<20))>>21; s17+=carry16; s16-=carry16<<21;
    carry7=(s7+(1<<20))>>21; s8+=carry7; s7-=carry7<<21;
    carry9=(s9+(1<<20))>>21; s10+=carry9; s9-=carry9<<21;
    carry11=(s11+(1<<20))>>21; s12+=carry11; s11-=carry11<<21;
    carry13=(s13+(1<<20))>>21; s14+=carry13; s13-=carry13<<21;
    carry15=(s15+(1<<20))>>21; s16+=carry15; s15-=carry15<<21;
    s5+=s17*666643; s6+=s17*470296; s7+=s17*654183; s8-=s17*997805; s9+=s17*136657; s10-=s17*683901; s17=0;
    s4+=s16*666643; s5+=s16*470296; s6+=s16*654183; s7-=s16*997805; s8+=s16*136657; s9-=s16*683901; s16=0;
    s3+=s15*666643; s4+=s15*470296; s5+=s15*654183; s6-=s15*997805; s7+=s15*136657; s8-=s15*683901; s15=0;
    s2+=s14*666643; s3+=s14*470296; s4+=s14*654183; s5-=s14*997805; s6+=s14*136657; s7-=s14*683901; s14=0;
    s1+=s13*666643; s2+=s13*470296; s3+=s13*654183; s4-=s13*997805; s5+=s13*136657; s6-=s13*683901; s13=0;
    s0+=s12*666643; s1+=s12*470296; s2+=s12*654183; s3-=s12*997805; s4+=s12*136657; s5-=s12*683901; s12=0;
    carry0=(s0+(1<<20))>>21; s1+=carry0; s0-=carry0<<21;
    carry2=(s2+(1<<20))>>21; s3+=carry2; s2-=carry2<<21;
    carry4=(s4+(1<<20))>>21; s5+=carry4; s4-=carry4<<21;
    carry6=(s6+(1<<20))>>21; s7+=carry6; s6-=carry6<<21;
    carry8=(s8+(1<<20))>>21; s9+=carry8; s8-=carry8<<21;
    carry10=(s10+(1<<20))>>21; s11+=carry10; s10-=carry10<<21;
    carry1=(s1+(1<<20))>>21; s2+=carry1; s1-=carry1<<21;
    carry3=(s3+(1<<20))>>21; s4+=carry3; s3-=carry3<<21;
    carry5=(s5+(1<<20))>>21; s6+=carry5; s5-=carry5<<21;
    carry7=(s7+(1<<20))>>21; s8+=carry7; s7-=carry7<<21;
    carry9=(s9+(1<<20))>>21; s10+=carry9; s9-=carry9<<21;
    carry11=(s11+(1<<20))>>21; s12+=carry11; s11-=carry11<<21;
    s0+=s12*666643; s1+=s12*470296; s2+=s12*654183; s3-=s12*997805; s4+=s12*136657; s5-=s12*683901; s12=0;
    carry0=s0>>21; s1+=carry0; s0-=carry0<<21;
    carry1=s1>>21; s2+=carry1; s1-=carry1<<21;
    carry2=s2>>21; s3+=carry2; s2-=carry2<<21;
    carry3=s3>>21; s4+=carry3; s3-=carry3<<21;
    carry4=s4>>21; s5+=carry4; s4-=carry4<<21;
    carry5=s5>>21; s6+=carry5; s5-=carry5<<21;
    carry6=s6>>21; s7+=carry6; s6-=carry6<<21;
    carry7=s7>>21; s8+=carry7; s7-=carry7<<21;
    carry8=s8>>21; s9+=carry8; s8-=carry8<<21;
    carry9=s9>>21; s10+=carry9; s9-=carry9<<21;
    carry10=s10>>21; s11+=carry10; s10-=carry10<<21;
    carry11=s11>>21; s12+=carry11; s11-=carry11<<21;
    s0+=s12*666643; s1+=s12*470296; s2+=s12*654183; s3-=s12*997805; s4+=s12*136657; s5-=s12*683901; s12=0;
    carry0=s0>>21; s1+=carry0; s0-=carry0<<21;
    carry1=s1>>21; s2+=carry1; s1-=carry1<<21;
    carry2=s2>>21; s3+=carry2; s2-=carry2<<21;
    carry3=s3>>21; s4+=carry3; s3-=carry3<<21;
    carry4=s4>>21; s5+=carry4; s4-=carry4<<21;
    carry5=s5>>21; s6+=carry5; s5-=carry5<<21;
    carry6=s6>>21; s7+=carry6; s6-=carry6<<21;
    carry7=s7>>21; s8+=carry7; s7-=carry7<<21;
    carry8=s8>>21; s9+=carry8; s8-=carry8<<21;
    carry9=s9>>21; s10+=carry9; s9-=carry9<<21;
    carry10=s10>>21; s11+=carry10; s10-=carry10<<21;
    s[0]=(unsigned char)(s0>>0); s[1]=(unsigned char)(s0>>8);
    s[2]=(unsigned char)((s0>>16)|(s1<<5)); s[3]=(unsigned char)(s1>>3);
    s[4]=(unsigned char)(s1>>11); s[5]=(unsigned char)((s1>>19)|(s2<<2));
    s[6]=(unsigned char)(s2>>6); s[7]=(unsigned char)((s2>>14)|(s3<<7));
    s[8]=(unsigned char)(s3>>1); s[9]=(unsigned char)(s3>>9);
    s[10]=(unsigned char)((s3>>17)|(s4<<4)); s[11]=(unsigned char)(s4>>4);
    s[12]=(unsigned char)(s4>>12); s[13]=(unsigned char)((s4>>20)|(s5<<1));
    s[14]=(unsigned char)(s5>>7); s[15]=(unsigned char)((s5>>15)|(s6<<6));
    s[16]=(unsigned char)(s6>>2); s[17]=(unsigned char)(s6>>10);
    s[18]=(unsigned char)((s6>>18)|(s7<<3)); s[19]=(unsigned char)(s7>>5);
    s[20]=(unsigned char)(s7>>13); s[21]=(unsigned char)(s8>>0);
    s[22]=(unsigned char)(s8>>8); s[23]=(unsigned char)((s8>>16)|(s9<<5));
    s[24]=(unsigned char)(s9>>3); s[25]=(unsigned char)(s9>>11);
    s[26]=(unsigned char)((s9>>19)|(s10<<2)); s[27]=(unsigned char)(s10>>6);
    s[28]=(unsigned char)((s10>>14)|(s11<<7)); s[29]=(unsigned char)(s11>>1);
    s[30]=(unsigned char)(s11>>9); s[31]=(unsigned char)(s11>>17);
}

/* ============================================================
 * Constant-time comparison
 * ============================================================ */
static int ct_compare(const uint8_t *a, const uint8_t *b, int len) {
    unsigned char r=0; int i;
    for(i=0;i<len;i++) r|=(unsigned char)(a[i]^b[i]);
    return !r;
}

/* ============================================================
 * Ed25519 Signature Verification (RFC 8032)
 * ============================================================ */
int ed25519_verify(const uint8_t *signature, const uint8_t *public_key,
                   const uint8_t *message, size_t message_len)
{
    unsigned char h[64], checker[32];
    ge_p3 A;
    ge_p2 R;

    if(signature[63] & 224) return 0;
    if(ge_frombytes_negate_vartime(&A, public_key) != 0) return 0;

    /* h = SHA-512(R || pk || msg) — streaming for arbitrary message size */
    {
        SHA512_CTX sha_ctx;
        sha512_init(&sha_ctx);
        sha512_update(&sha_ctx, signature, 32);
        sha512_update(&sha_ctx, public_key, 32);
        sha512_update(&sha_ctx, message, message_len);
        sha512_final(&sha_ctx, h);
    }

    sc_reduce_ref(h);
    ge_double_scalarmult_vartime(&R, h, &A, signature+32);
    ge_tobytes(checker, &R);

    return ct_compare(checker, signature, 32) ? 1 : 0;
}
