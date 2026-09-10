#ifndef NEB_CRL_H
#define NEB_CRL_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>

#define NEB_CRL_MAX_ENTRIES     256
#define NEB_CRL_REASON_LEN      64

typedef enum {
    NEB_CRL_UNSPECIFIED       = 0,
    NEB_CRL_KEY_COMPROMISE    = 1,
    NEB_CRL_CA_COMPROMISE     = 2,
    NEB_CRL_REASONAFFILIATION_CHANGED = 3,
    NEB_CRL_SUPERSEDED        = 4,
    NEB_CRL_CESSATION_OF_OPERATION = 5,
    NEB_CRL_CERTIFICATE_HOLD  = 6,
    NEB_CRL_REMOVE_FROM_CRL   = 8,
    NEB_CRL_PRIVILEGE_WITHDRAWN = 9,
    NEB_CRL_AA_COMPROMISE     = 10
} NEB_CRL_REASON;

typedef struct {
    uint8_t  serial[20];
    int      serial_len;
    uint64_t revocation_time;
    uint64_t invalidity_time;
    NEB_CRL_REASON reason;
    char     reason_str[NEB_CRL_REASON_LEN];
} NEB_CRL_ENTRY;

typedef struct {
    char     issuer[256];
    uint64_t this_update;
    uint64_t next_update;
    int      entry_count;
    NEB_CRL_ENTRY entries[NEB_CRL_MAX_ENTRIES];
} NEB_CRL_INFO;

typedef enum {
    NEB_CRL_OK                =  0,
    NEB_CRL_ERR_NOT_FOUND     = -1,
    NEB_CRL_ERR_REVOKED       = -2,
    NEB_CRL_ERR_EXPIRED       = -3,
    NEB_CRL_ERR_INVALID       = -4,
    NEB_CRL_ERR_IO            = -5,
    NEB_CRL_ERR_SIGNATURE     = -6,
    NEB_CRL_ERR_FULL          = -7
} NEB_CRL_RESULT;

int neb_crl_create(
    const char *ca_cert_path,
    const char *ca_key_path,
    const char *crl_path,
    uint32_t next_update_seconds
);

int neb_crl_revoke(
    const char *crl_path,
    const char *ca_cert_path,
    const char *ca_key_path,
    const uint8_t *serial, int serial_len,
    NEB_CRL_REASON reason,
    uint64_t invalidity_time
);

int neb_crl_unrevoke(
    const char *crl_path,
    const char *ca_cert_path,
    const char *ca_key_path,
    const uint8_t *serial, int serial_len
);

int neb_crl_check(
    const char *crl_path,
    const uint8_t *serial, int serial_len
);

int neb_crl_verify_signature(
    const char *crl_path,
    const char *ca_cert_path
);

int neb_crl_get_info(const char *crl_path, NEB_CRL_INFO *info);

int neb_crl_check_validity(const char *crl_path, uint64_t current_time);

const char *neb_crl_result_str(NEB_CRL_RESULT result);

#endif
