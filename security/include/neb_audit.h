/*
 * neb_audit.h - Cryptographic Audit Trail (host-side)
 *
 * Provides tamper-evident audit logging with hash chain integrity.
 * Each audit entry is chained to the previous via SHA-256,
 * making it impossible to insert, delete, or modify entries
 * without breaking the chain.
 *
 * All code runs on the development host via OpenSSL.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_AUDIT_H
#define NEB_AUDIT_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>

#define NEB_AUDIT_MAX_ENTRIES   100000
#define NEB_AUDIT_MAX_MSG_LEN   256
#define NEB_AUDIT_HASH_SIZE     32

/* Audit event types */
typedef enum {
    NEB_AUDIT_KEY_GENERATED     = 1,
    NEB_AUDIT_KEY_REVOKED       = 2,
    NEB_AUDIT_KEY_ROTATED       = 3,
    NEB_AUDIT_FILE_SIGNED       = 4,
    NEB_AUDIT_FILE_VERIFIED     = 5,
    NEB_AUDIT_CERT_GENERATED    = 6,
    NEB_AUDIT_CERT_REVOKED      = 7,
    NEB_AUDIT_CRL_UPDATED       = 8,
    NEB_AUDIT_TIMESTAMP_CREATED = 9,
    NEB_AUDIT_TIMESTAMP_VERIFIED = 10,
    NEB_AUDIT_DEPLOY_COMPLETED  = 11,
    NEB_AUDIT_SECURITY_EVENT    = 12,
    NEB_AUDIT_CUSTOM            = 100
} NEB_AUDIT_EVENT;

/* Audit entry (on-disk, packed) */
#pragma pack(push, 1)
typedef struct {
    uint32_t sequence;              /* Monotonic sequence number */
    uint64_t timestamp;             /* Unix epoch */
    uint32_t event_type;            /* NEB_AUDIT_EVENT */
    uint8_t  key_id[8];             /* Associated key (if any) */
    uint8_t  data_hash[32];         /* SHA-256 of associated data */
    uint8_t  prev_hash[32];         /* Hash of previous entry (chain) */
    uint8_t  entry_hash[32];        /* SHA-256 of this entry (excluding entry_hash) */
    char     message[NEB_AUDIT_MAX_MSG_LEN];
} NEB_AUDIT_ENTRY;                  /* Total: 368 bytes */
#pragma pack(pop)

#define NEB_AUDIT_ENTRY_SIZE 368

/* Audit log state */
typedef struct {
    uint32_t next_sequence;
    uint8_t  chain_hash[NEB_AUDIT_HASH_SIZE]; /* Hash of last entry */
    int      initialized;
} NEB_AUDIT_STATE;

/* Audit results */
typedef enum {
    NEB_AUDIT_OK                =  0,
    NEB_AUDIT_ERR_IO            = -1,
    NEB_AUDIT_ERR_FULL          = -2,
    NEB_AUDIT_ERR_INVALID       = -3,
    NEB_AUDIT_ERR_CHAIN         = -4,
    NEB_AUDIT_ERR_SIGNATURE     = -5,
    NEB_AUDIT_ERR_INIT          = -6
} NEB_AUDIT_RESULT;

/* ================================================================
 * Audit Log Operations
 * ================================================================ */

/* Initialize an audit log state */
void neb_audit_init(NEB_AUDIT_STATE *state);

/* Append an audit entry to a log file.
 * Automatically chains to previous entry via hash.
 * Returns 0 on success. */
int neb_audit_log(
    NEB_AUDIT_STATE *state,
    const char *log_path,
    NEB_AUDIT_EVENT event_type,
    const uint8_t *key_id,
    const uint8_t *data, size_t data_len,
    const char *message
);

/* ================================================================
 * Audit Log Verification
 * ================================================================ */

/* Verify the integrity of an entire audit log.
 * Checks hash chain and entry hashes.
 * Returns number of valid entries, or -1 if chain is broken. */
int neb_audit_verify(const char *log_path);

/* Verify a single entry's hash.
 * Returns 0 if valid. */
int neb_audit_verify_entry(const NEB_AUDIT_ENTRY *entry, const uint8_t *prev_hash);

/* ================================================================
 * Audit Log Query
 * ================================================================ */

/* Read all entries from log file.
 * Returns number of entries read, or -1 on error. */
int neb_audit_read(
    const char *log_path,
    NEB_AUDIT_ENTRY *entries,
    int max_entries
);

/* Get the last entry from log.
 * Returns 0 on success, -1 if log is empty. */
int neb_audit_get_last(const char *log_path, NEB_AUDIT_ENTRY *entry);

/* Get entry count in log */
int neb_audit_count(const char *log_path);

/* ================================================================
 * Utilities
 * ================================================================ */

const char *neb_audit_event_str(NEB_AUDIT_EVENT event);
const char *neb_audit_result_str(NEB_AUDIT_RESULT result);

/* Export audit log as human-readable text */
int neb_audit_export_text(const char *log_path, const char *text_path);

#endif /* NEB_AUDIT_H */
