/*
 * neb_key_table.h - Trusted Key Table with Revocation Support
 *
 * Manages trusted public keys, key revocation, key rotation,
 * and key expiration for government-grade security.
 *
 * Features:
 *   - Up to 16 trusted keys (compile-time configurable)
 *   - Key revocation list (up to 32 revoked key IDs)
 *   - Key rotation (version-based)
 *   - Key expiration enforcement
 *   - Per-key policy flags
 *   - Audit trail for key operations
 *   - Emergency revocation procedure
 *
 * Nebulon Security Module v2.0
 */

#ifndef NEB_KEY_TABLE_H
#define NEB_KEY_TABLE_H

#include <stdint.h>
#include <stddef.h>
#include "neb_sign.h"

/* ================================================================
 * Constants
 * ================================================================ */

#define NEB_MAX_TRUSTED_KEYS        16
#define NEB_KEY_TABLE_VERSION       1

/* ================================================================
 * Key Entry
 * ================================================================ */

typedef struct {
    uint8_t  pubkey[32];              /* Raw Ed25519 public key */
    uint8_t  key_id[NEB_KEY_ID_SIZE]; /* SHA-256(pubkey)[0..7] */
    uint16_t key_version;             /* Key version (for rotation) */
    uint16_t min_security_version;    /* Minimum security_version */
    uint64_t created_at;              /* Key creation time (unix epoch) */
    uint64_t expires_at;              /* Key expiration (0 = no expiry) */
    uint8_t  enabled;                 /* 1 = active, 0 = disabled */
    uint8_t  revoked;                 /* 1 = revoked, 0 = active */
    uint8_t  policy_flags;            /* Per-key policy */
    uint8_t  reserved[5];             /* Reserved (zero-fill) */
} NEB_KEY_ENTRY;

/* ================================================================
 * Key Policy Flags
 * ================================================================ */

#define NEB_KEY_POLICY_SIGNING       (1 << 0)  /* Key can sign */
#define NEB_KEY_POLICY_VERIFYING     (1 << 1)  /* Key can verify */
#define NEB_KEY_POLICY_ADMIN         (1 << 2)  /* Key can manage other keys */
#define NEB_KEY_POLICY_EMBEDDED      (1 << 3)  /* Key embedded in disk image */

/* ================================================================
 * Audit Entry
 * ================================================================ */

typedef enum {
    NEB_AUDIT_KEY_ADDED        = 1,
    NEB_AUDIT_KEY_REMOVED      = 2,
    NEB_AUDIT_KEY_REVOKED      = 3,
    NEB_AUDIT_KEY_UNREVOKED    = 4,
    NEB_AUDIT_KEY_DISABLED     = 5,
    NEB_AUDIT_KEY_ENABLED      = 6,
    NEB_AUDIT_KEY_ROTATED      = 7,
    NEB_AUDIT_SIGN_OP          = 8,
    NEB_AUDIT_VERIFY_OP        = 9,
    NEB_AUDIT_VERIFY_FAILED    = 10
} NEB_AUDIT_EVENT;

typedef struct {
    uint64_t timestamp;                 /* Event time */
    uint8_t  event_type;                /* NEB_AUDIT_* */
    uint8_t  key_id[NEB_KEY_ID_SIZE];   /* Affected key */
    uint32_t details;                   /* Additional info */
} NEB_AUDIT_ENTRY;

#define NEB_MAX_AUDIT_ENTRIES       64

/* ================================================================
 * Key Table API
 * ================================================================ */

/*
 * Initialize the key table. Clears all entries and audit log.
 */
void neb_key_table_init(void);

/*
 * Add a trusted key. Computes key_id automatically.
 * Returns 0 on success, -1 if table is full or key already exists.
 */
int neb_key_table_add(
    const uint8_t pubkey[32],
    uint16_t key_version,
    uint16_t min_security_version,
    uint64_t expires_at,
    uint8_t policy_flags
);

/*
 * Remove a trusted key by key_id.
 * Returns 0 on success, -1 if not found.
 */
int neb_key_table_remove(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Revoke a key. The key remains in the table but is marked revoked.
 * All future verifications with this key will fail.
 * Returns 0 on success, -1 if not found.
 */
int neb_key_table_revoke(
    const uint8_t key_id[NEB_KEY_ID_SIZE],
    NEB_REVOK_REASON reason
);

/*
 * Unrevoke a key (emergency recovery).
 * Returns 0 on success, -1 if not found.
 */
int neb_key_table_unrevoke(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Disable a key (soft disable, no revocation).
 * Returns 0 on success, -1 if not found.
 */
int neb_key_table_disable(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Enable a disabled key.
 * Returns 0 on success, -1 if not found.
 */
int neb_key_table_enable(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Look up a key by key_id.
 * Returns pointer to entry, or NULL if not found.
 */
const NEB_KEY_ENTRY *neb_key_table_lookup(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Check if a key_id is revoked.
 * Returns 1 if revoked, 0 if not.
 */
int neb_key_table_is_revoked(const uint8_t key_id[NEB_KEY_ID_SIZE]);

/*
 * Get the number of trusted keys.
 */
int neb_key_table_count(void);

/*
 * Get a key by index (0..count-1).
 * Returns NULL if index is out of range.
 */
const NEB_KEY_ENTRY *neb_key_table_get(int index);

/*
 * Get the number of revoked keys.
 */
int neb_key_table_revoked_count(void);

/*
 * Get revoked key IDs as a simple array for neb_verify_signature().
 * revoked_ids_out: caller-allocated array of [NEB_MAX_REVOKED_KEYS][8].
 * Returns number of revoked keys written.
 */
int neb_key_table_get_revoked_ids(uint8_t revoked_ids_out[][NEB_KEY_ID_SIZE]);

/*
 * Rotate a key: add new key, revoke old key.
 * Returns 0 on success, -1 on error.
 */
int neb_key_table_rotate(
    const uint8_t old_key_id[NEB_KEY_ID_SIZE],
    const uint8_t new_pubkey[32],
    uint16_t new_key_version,
    uint64_t expires_at
);

/*
 * Get audit trail.
 * entries_out: caller-allocated array.
 * max_entries: capacity of entries_out.
 * Returns number of entries written.
 */
int neb_key_table_get_audit(
    NEB_AUDIT_ENTRY *entries_out,
    int max_entries
);

/*
 * Check if a key is valid for signing at a given time.
 * Returns 1 if valid, 0 if not (expired, revoked, disabled).
 */
int neb_key_table_is_valid_signer(
    const uint8_t key_id[NEB_KEY_ID_SIZE],
    uint64_t current_time
);

/*
 * Export the key table as a binary blob (for disk storage).
 * out: caller-allocated buffer.
 * max_size: capacity of out.
 * Returns bytes written, or -1 on error.
 */
int neb_key_table_export(uint8_t *out, size_t max_size);

/*
 * Import a key table from a binary blob.
 * Returns 0 on success, -1 on error.
 */
int neb_key_table_import(const uint8_t *data, size_t data_size);

#endif /* NEB_KEY_TABLE_H */
