/*
 * neb_verify.h - Boot-Time Signature Verification API
 *
 * Freestanding verification for UEFI boot environment.
 * No OpenSSL dependency — uses embedded Ed25519 and SHA-256/512.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_VERIFY_H
#define NEB_VERIFY_H

#include <stdint.h>
#include <stddef.h>

/* ============================================================
 * Result Codes
 * ============================================================ */

typedef enum {
    NEB_VERIFY_OK               =  0,
    NEB_VERIFY_ERROR            = -1,
    NEB_VERIFY_BAD_COMMIT      = -2,
    NEB_VERIFY_BAD_ALGORITHM   = -3,
    NEB_VERIFY_BAD_CHECKSUM    = -4,
    NEB_VERIFY_KEY_UNTRUSTED   = -6,
    NEB_VERIFY_SIG_EXPIRED     = -7,
    NEB_VERIFY_ROLLBACK        = -8,
    NEB_VERIFY_BAD_SIGNATURE   = -10,
    NEB_VERIFY_NOT_SIGNED      = -11,
    NEB_VERIFY_TAMPERED        = -12
} NEB_VERIFY_RESULT;

/* ============================================================
 * Signature Block Layout (160 bytes, on-disk)
 * ============================================================ */

#define NEB_VERIFY_SIG_BLOCK_SIZE    160
#define NEB_VERIFY_COMMIT_MARKER     0x4E454253  /* "NEBS" */
#define NEB_VERIFY_ALG_ED25519       3
#define NEB_VERIFY_ALG_ECDSA_P384    4

#pragma pack(push, 1)
typedef struct {
    uint32_t algorithm;
    uint16_t key_version;
    uint16_t security_version;
    uint8_t  key_id[8];
    uint64_t timestamp;
    uint64_t expiration;
    uint8_t  data_hash[32];
    uint8_t  signature[64];
    uint16_t flags;
    uint16_t reserved;
    uint8_t  reserved2[24];
    uint32_t commit_marker;
} NEB_VERIFY_SIG_BLOCK;
#pragma pack(pop)

/* ============================================================
 * Verification Context (security policy)
 * ============================================================ */

typedef struct {
    uint64_t current_time;         /* Unix epoch for expiration check (0 = skip) */
    uint16_t min_security_version; /* Minimum security_version (0 = skip) */
    uint8_t  require_ed25519;      /* 1 = require Ed25519, 0 = accept either */
    uint8_t  require_ecdsa;        /* 1 = require ECDSA P-384, 0 = accept either */
    /* ECDSA P-384 public key for dual-key verification (33 bytes, uncompressed) */
    uint8_t  ecdsa_pubkey[97];
    uint8_t  ecdsa_pubkey_loaded;  /* 1 = ecdsa_pubkey is valid */
} NEB_VERIFY_CTX;

/* Default context (no expiration check, no version floor) */
#define NEB_VERIFY_CTX_DEFAULT { 0, 0, 0, 0, {0}, 0 }

/* ============================================================
 * API
 * ============================================================ */

/* Initialize trust table (loads embedded public key) */
void neb_verify_init(void);

/* Verify full file (for NBT, NBM) */
NEB_VERIFY_RESULT
neb_verify_nbt(const uint8_t *data, size_t size);

NEB_VERIFY_RESULT
neb_verify_nbm(const uint8_t *data, size_t size);

/* Verify NCFG (mutable region only: [0..mutable_offset)) */
NEB_VERIFY_RESULT
neb_verify_ncfg(const uint8_t *data, size_t size);

/* Verify EFI binary (embedded signature in last 160 bytes) */
NEB_VERIFY_RESULT
neb_verify_efi(const uint8_t *data, size_t size);

/* Verify with security context (expiration, anti-rollback, dual-key) */
NEB_VERIFY_RESULT
neb_verify_nbt_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);

NEB_VERIFY_RESULT
neb_verify_nbm_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);

NEB_VERIFY_RESULT
neb_verify_ncfg_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);

NEB_VERIFY_RESULT
neb_verify_efi_ctx(const uint8_t *data, size_t size, const NEB_VERIFY_CTX *ctx);

/* Result to string */
const char *neb_verify_result_str(NEB_VERIFY_RESULT result);

#endif /* NEB_VERIFY_H */
