/*
 * neb_encryption.h - Nebulon Proprietary Code Encryption API
 *
 * AES-256-GCM authenticated encryption for proprietary binaries.
 * AES-256-GCM with one random 256-bit DEK per artifact.
 *
 * Encrypts:
 *   - .nbm files (Nebulon Binary Modules — boot code)
 *
 * File format:
 *   [NEB_ENC_HEADER (64 bytes)] [ciphertext] [GCM tag (16 bytes)]
 *
 * Key model:
 *   Per-artifact DEK (32 random bytes) -> AES-256-GCM(plaintext) -> ciphertext + tag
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
#define NEB_ENC_VERSION             2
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
    uint8_t   key_id[8];            /* DEK identifier */
    uint8_t   nonce[12];            /* Random GCM nonce */
    uint32_t  plaintext_size;       /* Original file size */
    uint32_t  ciphertext_size;      /* Encrypted data size */
    uint16_t  tag_size;             /* GCM tag size (16) */
    uint16_t  file_type;            /* NBM, EFI, KERNEL, etc. */
    uint16_t  flags;                /* Signed, compressed, etc. */
    uint16_t  reserved;             /* Padding */
    uint8_t   reserved2[20];        /* Future use; completes the 64-byte header */
} NEB_ENC_HEADER;

_Static_assert(sizeof(NEB_ENC_HEADER) == NEB_ENC_HEADER_SIZE,
               "NBEN host header must be exactly 64 bytes");
#pragma pack(pop)

/* ================================================================
 * Per-artifact DEK Key File Layout
 * ================================================================ */

#define NEB_ENC_KEYFILE_MAGIC        "NBKM"
#define NEB_ENC_KEYFILE_VERSION      1

#pragma pack(push, 1)
typedef struct {
    char      magic[4];             /* "NBKM" */
    uint16_t  version;              /* Key file version */
    uint16_t  algorithm;            /* DEK algorithm: AES-256-GCM */
    uint16_t  key_size;             /* DEK size in bytes */
    uint8_t   key_id[8];            /* DEK identifier (SHA-256(DEK)[0..7]) */
    uint8_t   salt[32];             /* Reserved for NBKM v1 compatibility; zero for DEK mode */
    uint8_t   master_key[32];       /* Per-artifact DEK (plaintext only in protected build workspace) */
    uint8_t   tag[16];              /* Reserved, zero-filled */
    uint8_t   reserved[16];         /* Reserved, zero-filled */
} NEB_ENC_KEYFILE;                   /* Total: 114 bytes */
#pragma pack(pop)

/* ================================================================
 * Encryption Context
 * ================================================================ */

typedef struct {
    uint8_t   master_key[32];       /* Per-artifact DEK; legacy field name */
    uint8_t   key_id[8];            /* Key identifier */
    uint8_t   salt[32];             /* Reserved compatibility field */
    int       verbose;              /* Verbose output */
    int       dry_run;              /* Don't write files */
} NEB_ENC_CTX;

/* ================================================================
 * API
 * ================================================================ */

/* Initialize encryption context with the per-artifact DEK. */
void neb_enc_init_with_salt(NEB_ENC_CTX *ctx, const uint8_t master_key[32],
                            const uint8_t salt[32]);

/* Copy the per-artifact DEK to the AES-GCM key output. file_id is ignored. */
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

/* Batch encrypt: encrypt every .nbm in the directory (NBM-only).
 * Returns the number encrypted, or -1 if the directory cannot be
 * read or any file fails. */
int neb_enc_batch_encrypt(
    const NEB_ENC_CTX *ctx,
    const char *directory,
    int recursive
);

/* Batch decrypt: decrypt every *.nbm.enc in the directory (NBM-only).
 * Returns the number decrypted, or -1 on error. */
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

/* Key file loading (runtime).  Generation of the NBKM file - the
 * writer - lives beside the keys in
 * boot/key-management/encryption/nbm/tools/, because key material
 * and the code that creates it are managed together.  Only the
 * reader stays here, with the tools that open key files. */
int neb_enc_keyfile_load(
    uint8_t master_key_out[32],
    uint8_t salt_out[32],
    const char *keyfile_path
);

/* Get file type from extension */
uint16_t neb_enc_file_type_from_name(const char *filename);

/* Check if file should be encrypted */
int neb_enc_should_encrypt(const char *filename);

#endif /* NEB_ENCRYPTION_H */
