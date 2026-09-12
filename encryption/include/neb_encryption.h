/*
 * neb_encryption.h - Nebulon Proprietary Code Encryption API
 *
 * AES-256-GCM authenticated encryption for proprietary binaries.
 * Government-grade encryption: AES-256-GCM + HKDF-SHA256 key derivation.
 *
 * Encrypts:
 *   - .nbm files (Nebulon Binary Modules — boot code)
 *   - nebuloader.efi (UEFI boot manager)
 *   - Any file marked as proprietary
 *
 * File format:
 *   [NEB_AEAD_HEADER (64 bytes)] [ciphertext] [GCM tag (16 bytes)]
 *
 * Key hierarchy:
 *   Master Key (32 bytes) -> HKDF("NBE-FILE-KEY", file_id) -> File Key (32 bytes)
 *   File Key -> AES-256-GCM(plaintext) -> ciphertext + tag
 *
 * Nebulon Security Module v7.0
 */

#ifndef NEB_ENCRYPTION_H
#define NEB_ENCRYPTION_H

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 * Constants
 * ================================================================ */

#define NEB_ENC_MAGIC               "NBEN"
#define NEB_ENC_MAGIC_LE            0x4E45424E
#define NEB_ENC_VERSION             1
#define NEB_ENC_HEADER_SIZE         64
#define NEB_ENC_NONCE_SIZE          12
#define NEB_ENC_TAG_SIZE            16
#define NEB_ENC_KEY_SIZE            32
#define NEB_ENC_KEY_ID_SIZE         8
#define NEB_ENC_MAX_PATH            260

/* Algorithms */
#define NEB_ENC_ALG_AES_256_GCM     1

/* File types we encrypt */
#define NEB_ENC_FILE_NBM            0x01
#define NEB_ENC_FILE_EFI            0x02
#define NEB_ENC_FILE_KERNEL         0x03
#define NEB_ENC_FILE_ANY            0xFF

/* Encrypted file extension */
#define NEB_ENC_EXTENSION           ".enc"

/* Flags */
#define NEB_ENC_FLAG_SIGNED         (1 << 0)   /* File has NEB_SIG_BLOCK appended */
#define NEB_ENC_FLAG_COMPRESSED     (1 << 1)   /* File is compressed before encrypt */

/* ================================================================
 * Encrypted File Header (on-disk)
 * ================================================================ */

#pragma pack(push, 1)
typedef struct {
    char      magic[4];             /* "NBEN" */
    uint16_t  version;              /* Format version */
    uint16_t  algorithm;            /* Encryption algorithm */
    uint8_t   key_id[8];            /* HKDF key identifier */
    uint8_t   nonce[12];            /* Random GCM nonce */
    uint32_t  plaintext_size;       /* Original file size */
    uint32_t  ciphertext_size;      /* Encrypted data size */
    uint16_t  tag_size;             /* GCM tag size (16) */
    uint16_t  file_type;            /* NBM, EFI, KERNEL, etc. */
    uint16_t  flags;                /* Signed, compressed, etc. */
    uint16_t  reserved;             /* Padding */
    uint8_t   reserved2[16];        /* Future use */
} NEB_ENC_HEADER;                   /* Total: 64 bytes */
#pragma pack(pop)

/* ================================================================
 * Master Key File Layout
 * ================================================================ */

#define NEB_ENC_KEYFILE_MAGIC        "NBKM"
#define NEB_ENC_KEYFILE_VERSION      1

#pragma pack(push, 1)
typedef struct {
    char      magic[4];             /* "NBKM" */
    uint16_t  version;              /* Key file version */
    uint16_t  algorithm;            /* Key derivation algorithm */
    uint16_t  key_size;             /* Master key size in bytes */
    uint8_t   key_id[8];            /* Key identifier (SHA-256(master_key)[0..7]) */
    uint8_t   salt[32];             /* HKDF salt */
    uint8_t   master_key[32];       /* Encrypted master key (AES-256-GCM with passphrase) */
    uint8_t   tag[16];              /* GCM tag for master key */
    uint8_t   reserved[16];         /* Future use */
} NEB_ENC_KEYFILE;                   /* Total: 112 bytes */
#pragma pack(pop)

/* ================================================================
 * Encryption Context
 * ================================================================ */

typedef struct {
    uint8_t   master_key[32];       /* Raw master key */
    uint8_t   key_id[8];            /* Key identifier */
    uint8_t   salt[32];             /* HKDF salt */
    int       verbose;              /* Verbose output */
    int       dry_run;              /* Don't write files */
} NEB_ENC_CTX;

/* ================================================================
 * API
 * ================================================================ */

/* Initialize encryption context with master key (random salt) */
void neb_enc_init(NEB_ENC_CTX *ctx, const uint8_t master_key[32]);

/* Initialize encryption context with master key and specific salt */
void neb_enc_init_with_salt(NEB_ENC_CTX *ctx, const uint8_t master_key[32],
                            const uint8_t salt[32]);

/* Derive a file-specific key from the master key */
void neb_enc_derive_file_key(
    const NEB_ENC_CTX *ctx,
    const uint8_t *file_id, size_t file_id_len,
    uint8_t file_key_out[32]
);

/* Compute key ID (SHA-256 of key material) */
void neb_enc_compute_key_id(
    const uint8_t *key, size_t key_len,
    uint8_t key_id_out[8]
);

/* Encrypt a buffer in-place (header + ciphertext + tag) */
int neb_enc_encrypt_buffer(
    const NEB_ENC_CTX *ctx,
    const uint8_t *plaintext, size_t plaintext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written,
    uint16_t file_type, uint16_t flags
);

/* Decrypt a buffer (header + ciphertext + tag) */
int neb_enc_decrypt_buffer(
    const NEB_ENC_CTX *ctx,
    const uint8_t *ciphertext, size_t ciphertext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written
);

/* Encrypt a file (reads input, writes output) */
int neb_enc_encrypt_file(
    const NEB_ENC_CTX *ctx,
    const char *input_path,
    const char *output_path,
    uint16_t file_type
);

/* Decrypt a file */
int neb_enc_decrypt_file(
    const NEB_ENC_CTX *ctx,
    const char *input_path,
    const char *output_path
);

/* Batch encrypt: scan directory for .nbm and .efi files */
int neb_enc_batch_encrypt(
    const NEB_ENC_CTX *ctx,
    const char *directory,
    int recursive
);

/* Batch decrypt: scan directory for .enc files */
int neb_enc_batch_decrypt(
    const NEB_ENC_CTX *ctx,
    const char *directory,
    int recursive
);

/* Validate encrypted file header */
int neb_enc_validate_header(
    const NEB_ENC_HEADER *header,
    uint32_t file_size
);

/* Key file management */
int neb_enc_keyfile_generate(
    const char *keyfile_path,
    const uint8_t master_key[32]
);

int neb_enc_keyfile_load(
    uint8_t master_key_out[32],
    uint8_t salt_out[32],
    const char *keyfile_path
);

/* Passphrase-encrypted keyfile management */
int neb_enc_keyfile_generate_passphrase(
    const char *keyfile_path,
    const uint8_t master_key[32],
    const char *passphrase
);

int neb_enc_keyfile_load_passphrase(
    uint8_t master_key_out[32],
    uint8_t salt_out[32],
    const char *keyfile_path,
    const char *passphrase
);

int neb_enc_keyfile_generate_random(
    uint8_t master_key_out[32]
);

/* Get file type from extension */
uint16_t neb_enc_file_type_from_name(const char *filename);

/* Check if file should be encrypted */
int neb_enc_should_encrypt(const char *filename);

#endif /* NEB_ENCRYPTION_H */
