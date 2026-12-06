#include "gcm.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int zeros(const uint8_t *p,size_t n){size_t i;for(i=0;i<n;i++)if(p[i])return 0;return 1;}
static const uint8_t ct[16]={0xce,0xa7,0x40,0x3d,0x4d,0x60,0x6b,0x6e,0x07,0x4e,0xc5,0xd3,0xba,0xf3,0x9d,0x18};
static const uint8_t tag[16]={0xd0,0xd1,0xc8,0xa7,0x99,0x99,0x6b,0xf0,0x26,0x5b,0x98,0xb5,0xd4,0x8a,0xb9,0x19};
static int known_answer(void){
 uint8_t k[32]={0},n[12]={0},out[16],expected[16]={0};
 return gcm_decrypt_one_shot(k,n,NULL,0,ct,16,out,tag)==0&&!memcmp(out,expected,16);
}
static int rejects(const uint8_t *aad,size_t al,const uint8_t *cipher,const uint8_t *auth){
 uint8_t k[32]={0},n[12]={0},out[16];memset(out,0xa5,sizeof(out));
 return gcm_decrypt_one_shot(k,n,aad,al,cipher,16,out,auth)!=0&&zeros(out,sizeof(out));
}
int main(void){
 uint8_t badtag[16],badct[16],aad=0;
 memcpy(badtag,tag,16);badtag[15]^=1;
 memcpy(badct,ct,16);badct[0]^=0x80;
 if(!known_answer()){fputs("FAIL NIST AES-256-GCM known-answer vector\n",stderr);return 1;}
 if(!rejects(NULL,0,ct,badtag)){fputs("FAIL modified tag not rejected safely\n",stderr);return 1;}
 if(!rejects(NULL,0,badct,tag)){fputs("FAIL modified ciphertext not rejected safely\n",stderr);return 1;}
 if(!rejects(&aad,1,ct,tag)){fputs("FAIL modified AAD not rejected safely\n",stderr);return 1;}
 puts("PASS AES-256-GCM NIST vector, tag/ciphertext/AAD tampering.");
 return 0;
}
