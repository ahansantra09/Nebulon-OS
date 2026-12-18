/* Freestanding AES-256-GCM authenticated decryption; no heap or OpenSSL. */
#include "gcm.h"
#include "aes256.h"
#include <string.h>

static void wipe(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}
static void inc32(uint8_t c[16]) {
    int i;
    for (i=15;i>=12;--i) if (++c[i] != 0) break;
}
static void ghash_mul_slow(uint8_t out[16], const uint8_t x[16], const uint8_t h[16]) {
    uint8_t v[16], z[16];
    int i,j,k;
    memcpy(v,h,16); memset(z,0,16);
    for(i=0;i<16;i++) for(j=0;j<8;j++) {
        {
            uint8_t bit_mask = (uint8_t)(0U - (unsigned int)((x[i] >> (7U - (unsigned int)j)) & 1U));
            for(k=0;k<16;k++) z[k] ^= (uint8_t)(v[k] & bit_mask);
        }
        {
            uint8_t carry=(uint8_t)(v[15]&1U);
            for(k=15;k>0;k--) v[k]=(uint8_t)((v[k]>>1)|(v[k-1]<<7));
            v[0]>>=1;
            v[0] ^= (uint8_t)(0xe1U & (uint8_t)(0U - (unsigned int)carry));
        }
    }
    memcpy(out,z,16); wipe(v,16); wipe(z,16);
}
static void ghash_table_init(GCM_CTX *c) {
    uint8_t basis[16];
    size_t pos, value;
    for (pos = 0; pos < 32; ++pos) {
        for (value = 0; value < 16; ++value) {
            memset(basis, 0, sizeof(basis));
            if ((pos & 1U) == 0)
                basis[pos / 2] = (uint8_t)(value << 4);
            else
                basis[pos / 2] = (uint8_t)value;
            ghash_mul_slow(c->ghash_table[pos][value], basis, c->H);
        }
    }
    wipe(basis, sizeof(basis));
}
static void ghash_mul_fast(uint8_t out[16], const uint8_t x[16], const GCM_CTX *c) {
    size_t pos, k;
    memset(out, 0, 16);
    for (pos = 0; pos < 32; ++pos) {
        uint8_t nibble = (pos & 1U) == 0
            ? (uint8_t)(x[pos / 2] >> 4)
            : (uint8_t)(x[pos / 2] & 0x0fU);
        const uint8_t *entry = c->ghash_table[pos][nibble];
        for (k = 0; k < 16; ++k)
            out[k] ^= entry[k];
    }
}
static void gh_block(GCM_CTX *c,const uint8_t b[16]) {
    uint8_t x[16]; size_t i;
    for(i=0;i<16;i++) x[i]=c->ghash_acc[i]^b[i];
    ghash_mul_fast(c->ghash_acc,x,c); wipe(x,16);
}
static void init_h(GCM_CTX *c,const uint8_t key[32]) {
    uint8_t z[16]={0};
    aes256_expand_key(key,c->expanded_key);
    aes256_encrypt_block(z,c->expanded_key);
    memcpy(c->H,z,16); wipe(z,16); ghash_table_init(c);
}
void gcm_init(GCM_CTX *c,const uint8_t key[32],const uint8_t nonce[12]) {
    if(!c||!key||!nonce) return;
    memset(c,0,sizeof(*c)); init_h(c,key);
    memcpy(c->J0,nonce,12); c->J0[15]=1;
}
void gcm_update_aad(GCM_CTX *c,const uint8_t *aad,size_t len) {
    size_t i;
    if(!c||(len&&!aad)) return;
    if((uint64_t)len>(UINT64_MAX/8U)-c->aad_len) { c->aad_len=UINT64_MAX; return; }
    c->aad_len+=(uint64_t)len;
    for(i=0;i<len;i++) {
        c->buf[c->buf_len++]=aad[i];
        if(c->buf_len==16) { gh_block(c,c->buf); c->buf_len=0; }
    }
}
static void gh_final(GCM_CTX *c,uint8_t tag[16]) {
    uint8_t lengths[16]; uint64_t a=c->aad_len*8U, t=c->ct_len*8U; size_t i;
    if(c->buf_len) {
        memset(c->buf+c->buf_len,0,16-c->buf_len);
        gh_block(c,c->buf); c->buf_len=0;
    }
    for(i=0;i<8;i++) {
        lengths[i]=(uint8_t)(a>>(56U-(unsigned)i*8U));
        lengths[8+i]=(uint8_t)(t>>(56U-(unsigned)i*8U));
    }
    gh_block(c,lengths); memcpy(tag,c->ghash_acc,16); wipe(lengths,16);
}
int gcm_decrypt(GCM_CTX *c,const uint8_t *ct,uint8_t *pt,size_t len,const uint8_t tag[16]) {
    uint8_t counter[16]={0}, stream[16]={0}, calc[16]={0}, ej0[16]={0}, diff=0;
    size_t i,j;
    if(!c||!tag||(len&&(!ct||!pt))||len>GCM_MAX_PLAINTEXT||
       (uint64_t)len>UINT64_MAX/8U||c->aad_len>UINT64_MAX/8U) {
        if(pt&&len&&len<=GCM_MAX_PLAINTEXT) wipe(pt,len);
        return -1;
    }
    /* Authenticate AAD and ciphertext before producing any plaintext. */
    if(c->aad_len&&c->buf_len) {
        memset(c->buf+c->buf_len,0,16-c->buf_len);
        gh_block(c,c->buf); c->buf_len=0;
    }
    for(i=0;i<len;i+=16) {
        size_t n=(len-i<16)?len-i:16;
        memset(c->buf,0,16); memcpy(c->buf,ct+i,n); gh_block(c,c->buf);
    }
    c->ct_len=(uint64_t)len; gh_final(c,calc);
    memcpy(ej0,c->J0,16); aes256_encrypt_block(ej0,c->expanded_key);
    for(i=0;i<16;i++) { calc[i]^=ej0[i]; diff|=(uint8_t)(calc[i]^tag[i]); }
    if(diff) {
        if(pt&&len) wipe(pt,len);
        wipe(counter,16); wipe(stream,16); wipe(calc,16); wipe(ej0,16); wipe(c,sizeof(*c));
        return -1;
    }
    memcpy(counter,c->J0,16); inc32(counter);
    for(i=0;i<len;i+=16) {
        size_t n=(len-i<16)?len-i:16;
        memcpy(stream,counter,16); aes256_encrypt_block(stream,c->expanded_key);
        for(j=0;j<n;j++) pt[i+j]=ct[i+j]^stream[j];
        inc32(counter);
    }
    wipe(counter,16); wipe(stream,16); wipe(calc,16); wipe(ej0,16); wipe(c,sizeof(*c));
    return 0;
}
int gcm_decrypt_one_shot(const uint8_t key[32],const uint8_t nonce[12],
 const uint8_t *aad,size_t aad_len,const uint8_t *ct,size_t ct_len,
 uint8_t *pt,const uint8_t tag[16]) {
    GCM_CTX c; int rc;
    if(!key||!nonce||!tag||(aad_len&&!aad)||(ct_len&&(!ct||!pt))||
       ct_len>GCM_MAX_PLAINTEXT||(uint64_t)aad_len>UINT64_MAX/8U) {
        if(pt&&ct_len&&ct_len<=GCM_MAX_PLAINTEXT) wipe(pt,ct_len);
        return -1;
    }
    memset(&c,0,sizeof(c)); gcm_init(&c,key,nonce);
    if(aad_len) gcm_update_aad(&c,aad,aad_len);
    rc=gcm_decrypt(&c,ct,pt,ct_len,tag); wipe(&c,sizeof(c)); return rc;
}
