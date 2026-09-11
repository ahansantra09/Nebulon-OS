#ifndef NEBULON_AEAD_H
#define NEBULON_AEAD_H

#include <stdint.h>
#include <stddef.h>

#include "neb_sign.h"

#define NEB_AEAD_MAGIC          "NBAE"
#define NEB_AEAD_MAGIC_LE       0x4541424E
#define NEB_AEAD_VERSION        1
#define NEB_AEAD_HEADER_SIZE    64
#define NEB_AEAD_NONCE_SIZE     12
#define NEB_AEAD_TAG_SIZE       16
#define NEB_AEAD_KEY_ID_SIZE    8

#define NEB_AEAD_ALG_AES_256_GCM    1
#define NEB_AEAD_ALG_CHACHA20_POLY1305  2

#pragma pack(push, 1)
typedef struct {
    char      magic[4];
    uint16_t  version;
    uint16_t  algorithm;
    uint8_t   key_id[8];
    uint8_t   nonce[12];
    uint32_t  plaintext_size;
    uint32_t  ciphertext_size;
    uint16_t  tag_size;
    uint16_t  flags;
    uint8_t   reserved[24];
} NEB_AEAD_HEADER;
#pragma pack(pop)

void neb_aead_compute_key_id(
    const uint8_t *raw_key, size_t key_len,
    uint8_t key_id_out[NEB_AEAD_KEY_ID_SIZE]
);

int neb_aead_encrypt(
    const uint8_t *raw_key, size_t key_len,
    const uint8_t *plaintext, size_t plaintext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written
);

int neb_aead_decrypt(
    const uint8_t *raw_key, size_t key_len,
    const uint8_t *ciphertext, size_t ciphertext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written
);

int neb_aead_validate_header(
    const NEB_AEAD_HEADER *header,
    uint32_t file_size
);

#endif
