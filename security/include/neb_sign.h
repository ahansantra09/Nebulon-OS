/*
 * neb_sign.h - Generic Cryptographic Signing/Verification API
 *
 * Provides government-grade signing and verification for any data.
 * No file-type awareness — works on arbitrary buffers.
 *
 * Features:
 *   - Ed25519 signatures (128-bit security level)
 *   - ECDSA P-384 signatures (192-bit security level, FIPS-approved)
 *   - SHA-256 metadata binding (all fields covered by signature)
 *   - Key revocation checking
 *   - Key expiration enforcement
 *   - Forward-secure signing (key evolution + erasure)
 *   - Anti-rollback (security_version monotonic)
 *   - Maximum signature lifetime
 *   - Tamper detection
 *   - Constant-time verification
 *
 * Signing Block Layout (160 bytes, appended to any file):
 *   0x00  uint32  algorithm        (3 = Ed25519, 4 = ECDSA P-384)
 *   0x04  uint16  key_version
 *   0x06  uint16  security_version
 *   0x08  uint8[8] key_id          SHA-256(pubkey)[0..7]
 *   0x10  uint64  timestamp        (unix epoch)
 *   0x18  uint64  expiration       (unix epoch, 0 = no expiry)
 *   0x20  uint8[32] data_hash      SHA-256(original data)
 *   0x40  uint8[64] signature      Ed25519 sig or ECDSA P-384 (padded)
 *   0x80  uint16  flags
 *   0x82  uint16  reserved
 *   0x84  uint8[24] reserved2
 *   0x9C  uint32  commit_marker    (0x4E454253 = "NEBS")
 *   Total: 160 bytes
 *
 * Signature covers: SHA-256(algorithm || key_version || security_version
 *                    || key_id || timestamp || expiration || flags
 *                    || data_hash)
 *
 * Nebulon Security Module v2.0
 */

#ifndef NEB_SIGN_H
#define NEB_SIGN_H

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 * Constants
 * ================================================================ */

#define NEB_SIG_ALG_ED25519         3
#define NEB_SIG_ALG_ECDSA_P384      4
#define NEB_SIG_BLOCK_SIZE          160
#define NEB_SIG_COMMIT_MARKER       0x4E454253  /* "NEBS" */
#define NEB_KEY_ID_SIZE             8

/* ECDSA P-384 sizes */
#define NEB_ECDSA_P384_PRIVKEY_SIZE 48
#define NEB_ECDSA_P384_PUBKEY_SIZE  97
#define NEB_ECDSA_P384_SIG_MAX_SIZE 96

/* Maximum revoked key IDs tracked */
#define NEB_MAX_REVOKED_KEYS        32

/* Maximum signature lifetime (default: 365 days in seconds) */
#define NEB_SIG_MAX_LIFETIME_DEFAULT (365ULL * 24 * 3600)

/* Forward-secure defaults */
#define NEB_FS_MAX_SIGNATURES_DEFAULT (1000000U)

/* ================================================================
 * Signature Block (packed, on-disk)
 * ================================================================ */

#pragma pack(push, 1)
typedef struct {
    uint32_t algorithm;            /* 0x00: signing algorithm */
    uint16_t key_version;          /* 0x04: key version for rotation */
    uint16_t security_version;     /* 0x06: anti-rollback */
    uint8_t  key_id[8];            /* 0x08: SHA-256(pubkey)[0..7] */
    uint64_t timestamp;            /* 0x10: signing time (unix epoch) */
    uint64_t expiration;           /* 0x18: signature expiry (0 = none) */
    uint8_t  data_hash[32];        /* 0x20: SHA-256 of signed data */
    uint8_t  signature[64];        /* 0x40: Ed25519/ECDSA signature */
    uint16_t flags;                /* 0x80: bit flags */
    uint16_t reserved;             /* 0x82: reserved */
    uint8_t  reserved2[24];        /* 0x84: reserved (zero-fill) */
    uint32_t commit_marker;        /* 0x9C: 0x4E454253 */
} NEB_SIG_BLOCK;                   /* Total: 160 bytes */
#pragma pack(pop)

/* ================================================================
 * Signature Flags
 * ================================================================ */

#define NEB_SIG_FLAG_FORWARD_SECURE    (1 << 0)
#define NEB_SIG_FLAG_REVOKED           (1 << 1)
#define NEB_SIG_FLAG_KEY_ROTATED       (1 << 2)
#define NEB_SIG_FLAG_KEY_COMPROMISED   (1 << 3)

/* ================================================================
 * Revocation Reason Codes
 * ================================================================ */

typedef enum {
    NEB_REVOK_NONE              = 0,
    NEB_REVOK_KEY_COMPROMISE    = 1,
    NEB_REVOK_KEY_EXPIRED       = 2,
    NEB_REVOK_KEY_ROTATED       = 3,
    NEB_REVOK_POLICY_CHANGE     = 4,
    NEB_REVOK_ADMINISTRATIVE    = 5
} NEB_REVOK_REASON;

/* ================================================================
 * Verification Result Codes
 * ================================================================ */

typedef enum {
    NEB_SIG_OK                  =  0,
    NEB_SIG_ERROR               = -1,
    NEB_SIG_BAD_COMMIT          = -2,
    NEB_SIG_BAD_ALGORITHM       = -3,
    NEB_SIG_BAD_CHECKSUM        = -4,
    NEB_SIG_KEY_REVOKED         = -5,
    NEB_SIG_KEY_UNTRUSTED       = -6,
    NEB_SIG_KEY_EXPIRED         = -7,
    NEB_SIG_SIG_EXPIRED         = -8,
    NEB_SIG_ROLLBACK            = -9,
    NEB_SIG_BAD_SIGNATURE       = -10,
    NEB_SIG_NOT_SIGNED          = -11,
    NEB_SIG_TAMPERED            = -12,
    NEB_SIG_VERSION_MISMATCH    = -13,
    NEB_SIG_MAX_LIFETIME        = -14
} NEB_SIG_RESULT;

/* ================================================================
 * Forward-Secure Key State
 *
 * Implements Bellare-Yee forward-secure signing:
 *   - Master key evolves after each signature
 *   - Old key material is securely erased
 *   - Signing count enforced (bounded signing)
 * ================================================================ */

typedef struct {
    uint8_t  master_key[32];       /* Current signing key (erased after use) */
    uint32_t sign_count;           /* Number of signatures made */
    uint32_t max_signatures;       /* Maximum allowed signatures */
    uint8_t  initialized;          /* 1 = initialized, 0 = fresh */
} NEB_FORWARD_SECURE_STATE;

/* ================================================================
 * Constant-Time Helpers
 * ================================================================ */

/* Constant-time comparison — returns 0 if equal, non-zero otherwise */
int neb_consttime_memcmp(const void *a, const void *b, size_t len);

/* Secure zeroization — uses explicit_bzero where available */
void neb_secure_zeroize(void *ptr, size_t len);

/* ================================================================
 * Generic Sign API (buffer-level, no file I/O)
 * ================================================================ */

int neb_sign_data(
    const uint8_t *data, size_t data_len,
    const uint8_t *private_key, size_t privkey_len,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out
);

/* Forward-secure signing: evolves key state, erases old key material.
 * Returns 0 on success. sig_out->signature is filled.
 * state is updated (master_key evolved, sign_count incremented). */
int neb_sign_data_forward_secure(
    const uint8_t *data, size_t data_len,
    NEB_FORWARD_SECURE_STATE *state,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out
);

int neb_verify_signature(
    const uint8_t *data, size_t data_len,
    const NEB_SIG_BLOCK *sig,
    const uint8_t *public_key, size_t pubkey_len,
    const uint8_t revoked_ids[][NEB_KEY_ID_SIZE],
    int revoked_count,
    uint16_t min_security_version,
    uint64_t max_sig_lifetime,
    uint64_t current_time
);

void neb_compute_key_id(
    const uint8_t *public_key, size_t pubkey_len,
    uint8_t key_id_out[NEB_KEY_ID_SIZE]
);

const char *neb_sig_result_str(NEB_SIG_RESULT result);

int neb_sig_block_validate(const NEB_SIG_BLOCK *sig);

/* ================================================================
 * ECDSA P-384 Sign/Verify (PEM file-based)
 * ================================================================ */

int neb_sign_data_ecdsa_p384(
    const uint8_t *data, size_t data_len,
    const char *privkey_pem_path,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out
);

int neb_verify_signature_ecdsa_p384(
    const uint8_t *data, size_t data_len,
    const NEB_SIG_BLOCK *sig,
    const char *pubkey_pem_path,
    const uint8_t revoked_ids[][NEB_KEY_ID_SIZE],
    int revoked_count,
    uint16_t min_security_version,
    uint64_t max_sig_lifetime,
    uint64_t current_time
);

/* ================================================================
 * Forward-Secure State Management
 * ================================================================ */

/* Initialize forward-secure state from a 32-byte seed */
void neb_forward_secure_init(
    NEB_FORWARD_SECURE_STATE *state,
    const uint8_t seed[32],
    uint32_t max_signatures
);

/* Save state to buffer (for persistence) */
int neb_forward_secure_save(
    const NEB_FORWARD_SECURE_STATE *state,
    uint8_t *out, size_t max_size
);

/* Load state from buffer */
int neb_forward_secure_load(
    NEB_FORWARD_SECURE_STATE *state,
    const uint8_t *data, size_t data_size
);

/* ================================================================
 * FIPS Self-Tests (Known Answer Tests)
 * ================================================================ */

/* Run all FIPS self-tests. Returns 0 on success, -1 on failure.
 * Should be called once at module initialization. */
int neb_fips_self_test(void);

/* ================================================================
 * HKDF (HMAC-based Key Derivation Function)
 * ================================================================ */

/* HKDF-SHA256: extract then expand.
 * Returns 0 on success. */
int neb_hkdf_sha256(
    const uint8_t *ikm, size_t ikm_len,     /* input keying material */
    const uint8_t *salt, size_t salt_len,    /* salt (can be NULL) */
    const uint8_t *info, size_t info_len,    /* context info */
    uint8_t *okm, size_t okm_len             /* output keying material */
);

#endif /* NEB_SIGN_H */
