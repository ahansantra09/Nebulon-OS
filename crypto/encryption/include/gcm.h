/* Freestanding AES-256-GCM authenticated-decryption API. */
#ifndef GCM_H
#define GCM_H
#include <stdint.h>
#include <stddef.h>
#include "aes256.h"
#define GCM_NONCE_SIZE 12U
#define GCM_TAG_SIZE 16U
#define GCM_BLOCK_SIZE 16U
#define GCM_MAX_PLAINTEXT (64U * 1024U * 1024U)
typedef struct {
 uint8_t expanded_key[AES256_EXP_KEY_SIZE], H[16], J0[16], ghash_acc[16], buf[16];
 /* Constant-time GHASH basis: 32 nibbles x 4 basis vectors x 2 64-bit words. */
 uint64_t ghash_basis[32][4][2];
 uint32_t buf_len;
 uint64_t aad_len, ct_len;
} GCM_CTX;
void gcm_init(GCM_CTX *,const uint8_t key[32],const uint8_t nonce[12]);
/* AAD may be supplied in consecutive calls before decryption. */
void gcm_update_aad(GCM_CTX *,const uint8_t *,size_t);
/* Authenticates before writing plaintext; clears output on tag failure; wipes ctx. */
int gcm_decrypt(GCM_CTX *,const uint8_t *,uint8_t *,size_t,const uint8_t tag[16]);
/* One-shot API uses a stack context and performs no heap allocation. */
int gcm_decrypt_one_shot(const uint8_t key[32],const uint8_t nonce[12],
 const uint8_t *aad,size_t aad_len,const uint8_t *ciphertext,size_t ct_len,
 uint8_t *plaintext,const uint8_t tag[16]);
#endif
