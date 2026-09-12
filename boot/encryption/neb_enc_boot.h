/*
 * neb_enc_boot.h - Freestanding Boot-Time Encryption API
 *
 * Decrypts encrypted NBM/EFI files during UEFI boot.
 * Uses AES-256-GCM + HKDF-SHA256 (freestanding, no OpenSSL).
 *
 * Nebulon Security Module v7.0
 */

#ifndef NEB_ENC_BOOT_H
#define NEB_ENC_BOOT_H

#include <stdint.h>
#include <stddef.h>

/* Encrypted file header magic */
#define NEB_ENC_BOOT_MAGIC          "NBEN"
#define NEB_ENC_BOOT_MAGIC_LE       0x4E45424E
#define NEB_ENC_BOOT_VERSION        1
#define NEB_ENC_BOOT_HEADER_SIZE    64
#define NEB_ENC_BOOT_NONCE_SIZE     12
#define NEB_ENC_BOOT_TAG_SIZE       16
#define NEB_ENC_BOOT_KEY_SIZE       32

/* File types for key derivation isolation */
#define NEB_ENC_FILE_NBM            0x01
#define NEB_ENC_FILE_EFI            0x02
#define NEB_ENC_FILE_KERNEL         0x03

/* HKDF info strings for per-file key derivation */
#define NEB_ENC_HKDF_INFO_NBM       "Nebulon-NBM-FileKey"
#define NEB_ENC_HKDF_INFO_EFI       "Nebulon-EFI-FileKey"
#define NEB_ENC_HKDF_INFO_KERNEL    "Nebulon-KRN-FileKey"

/* Result codes */
#define NEB_ENC_OK                  0
#define NEB_ENC_ERROR               (-1)
#define NEB_ENC_BAD_HEADER          (-2)
#define NEB_ENC_BAD_KEY             (-3)
#define NEB_ENC_AUTH_FAILED         (-4)
#define NEB_ENC_ALLOC_FAILED        (-5)

/*
 * Encrypted file header (on-disk, 64 bytes).
 */
#pragma pack(push, 1)
typedef struct {
    char      magic[4];             /* "NBEN" */
    uint16_t  version;              /* Format version */
    uint16_t  algorithm;            /* 1 = AES-256-GCM */
    uint8_t   key_id[8];            /* HKDF key identifier */
    uint8_t   nonce[12];            /* GCM nonce */
    uint32_t  plaintext_size;       /* Original file size */
    uint32_t  ciphertext_size;      /* Encrypted data size */
    uint16_t  tag_size;             /* GCM tag size (16) */
    uint16_t  file_type;            /* NBM, EFI, etc. */
    uint16_t  flags;                /* Signed, compressed, etc. */
    uint16_t  reserved;             /* Zero */
    uint8_t   reserved2[16];        /* Future use */
} NEB_ENC_BOOT_HEADER;             /* Total: 64 bytes */
#pragma pack(pop)

/*
 * Validate an encrypted file header.
 * Returns NEB_ENC_OK if valid, NEB_ENC_BAD_HEADER otherwise.
 */
int neb_enc_boot_validate_header(
    const NEB_ENC_BOOT_HEADER *header,
    uint32_t file_size
);

/*
 * Decrypt an encrypted file buffer.
 *
 * master_key: 32-byte master encryption key
 * data: pointer to entire file (header + ciphertext + tag)
 * data_size: total file size
 * out: output buffer (must be >= header->plaintext_size)
 * out_size: size of output buffer
 * bytes_written: actual plaintext size written
 *
 * Returns NEB_ENC_OK on success.
 */
int neb_enc_boot_decrypt(
    const uint8_t master_key[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t *data, uint32_t data_size,
    uint8_t *out, uint32_t out_size,
    uint32_t *bytes_written
);

/*
 * Derive a file-specific key from the master key using HKDF.
 *
 * master_key: 32-byte master key
 * salt: 32-byte salt from keyfile
 * file_type: NEB_ENC_FILE_NBM, NEB_ENC_FILE_EFI, etc.
 * file_key_out: 32-byte derived file key
 */
void neb_enc_boot_derive_key(
    const uint8_t master_key[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t salt[32],
    uint16_t file_type,
    uint8_t file_key_out[NEB_ENC_BOOT_KEY_SIZE]
);

/*
 * Zero sensitive key material from memory.
 */
void neb_enc_boot_zero_keys(void);

#endif /* NEB_ENC_BOOT_H */
