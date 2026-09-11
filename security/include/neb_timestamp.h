/*
 * neb_timestamp.h - RFC 3161 Trusted Timestamping (host-side)
 *
 * Creates and verifies trusted timestamps for data integrity.
 * Provides cryptographically provable time-stamping.
 *
 * All code runs on the development host via OpenSSL.
 *
 * Nebulon Security Module v3.0
 */

#ifndef NEB_TIMESTAMP_H
#define NEB_TIMESTAMP_H

#include <stdint.h>
#include <stddef.h>

#define NEB_TS_MAX_DATA_SIZE    (1 << 20)  /* 1 MB max */
#define NEB_TS_MAX_TOKEN_SIZE   4096

/* Timestamp results */
typedef enum {
    NEB_TS_OK                =  0,
    NEB_TS_ERR_INVALID       = -1,
    NEB_TS_ERR_EXPIRED       = -2,
    NEB_TS_ERR_UNTRUSTED     = -3,
    NEB_TS_ERR_IO            = -4,
    NEB_TS_ERR_SIGNATURE     = -5,
    NEB_TS_ERR_TOO_LARGE     = -6,
    NEB_TS_ERR_POLICY        = -7
} NEB_TS_RESULT;

/* Timestamp token (stored with signed data) */
typedef struct {
    uint8_t  message_imprint[32];   /* SHA-256 of original data */
    uint64_t timestamp_time;        /* Trusted timestamp (unix epoch) */
    uint8_t  tsa_cert_serial[20];   /* TSA certificate serial */
    int      tsa_cert_serial_len;
    uint8_t  signature[96];         /* TSA signature over imprint+time */
    int      sig_len;
    uint8_t  tsa_cert_hash[32];     /* SHA-256 of TSA cert for identification */
} NEB_TS_TOKEN;

/* Timestamp policy */
typedef struct {
    uint32_t max_data_size;         /* Max data size to timestamp */
    uint32_t token_lifetime;        /* Token validity (seconds, 0 = unlimited */
    int      require_tsa_cert;      /* Require TSA certificate in token */
} NEB_TS_POLICY;

/* ================================================================
 * Timestamp Creation
 * ================================================================ */

/* Create a trusted timestamp token for data.
 * Signs with the TSA's private key (PEM file).
 * Returns 0 on success, fills token_out. */
int neb_ts_create(
    const uint8_t *data, size_t data_len,
    const char *tsa_key_path,
    const char *tsa_cert_path,
    NEB_TS_TOKEN *token_out
);

int neb_ts_create_file(
    const char *data_path,
    const char *tsa_key_path,
    const char *tsa_cert_path,
    const char *token_path
);

/* ================================================================
 * Timestamp Verification
 * ================================================================ */

/* Verify a timestamp token against data.
 * Checks TSA signature using the TSA's public key (PEM file).
 * Returns NEB_TS_OK or error code. */
int neb_ts_verify(
    const uint8_t *data, size_t data_len,
    const NEB_TS_TOKEN *token,
    const char *tsa_cert_path
);

/* Verify timestamp from file.
 * Loads token from token_path, data from data_path. */
int neb_ts_verify_file(
    const char *data_path,
    const char *token_path,
    const char *tsa_cert_path
);

/* ================================================================
 * Timestamp Policy
 * ================================================================ */

/* Set default timestamp policy */
void neb_ts_set_policy(const NEB_TS_POLICY *policy);

/* Get default timestamp policy */
void neb_ts_get_policy(NEB_TS_POLICY *policy);

/* ================================================================
 * TSA Certificate Management
 * ================================================================ */

/* Generate a self-signed TSA certificate.
 * The TSA cert has extendedKeyUsage for timestamping.
 * Returns 0 on success. */
int neb_ts_generate_tsa_cert(
    const char *subject,
    const char *cert_path,
    const char *key_path,
    uint32_t validity_days
);

/* ================================================================
 * Utilities
 * ================================================================ */

const char *neb_ts_result_str(NEB_TS_RESULT result);

/* Serialize/deserialize token for storage */
int neb_ts_token_serialize(const NEB_TS_TOKEN *token, uint8_t *out, size_t max_size);
int neb_ts_token_deserialize(NEB_TS_TOKEN *token, const uint8_t *data, size_t data_size);

#endif /* NEB_TIMESTAMP_H */
