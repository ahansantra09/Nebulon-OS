#ifndef NEB_X509_H
#define NEB_X509_H

#include <stdint.h>
#include <stddef.h>

#define NEB_X509_MAX_CERT_CHAIN    8
#define NEB_X509_MAX_NAME_LEN      256
#define NEB_X509_SERIAL_SIZE       20

#define NEB_X509_PURPOSE_SIGNING   (1 << 0)
#define NEB_X509_PURPOSE_VERIFYING (1 << 1)
#define NEB_X509_PURPOSE_CA        (1 << 2)

typedef enum {
    NEB_X509_OK                =  0,
    NEB_X509_ERR_INVALID       = -1,
    NEB_X509_ERR_EXPIRED       = -2,
    NEB_X509_ERR_NOT_YET_VALID = -3,
    NEB_X509_ERR_UNTRUSTED     = -4,
    NEB_X509_ERR_REVOKED       = -5,
    NEB_X509_ERR_CHAIN         = -6,
    NEB_X509_ERR_PURPOSE       = -7,
    NEB_X509_ERR_SELF_SIGNED   = -8,
    NEB_X509_ERR_IO            = -9
} NEB_X509_RESULT;

typedef struct {
    char     subject[NEB_X509_MAX_NAME_LEN];
    char     issuer[NEB_X509_MAX_NAME_LEN];
    uint8_t  serial[NEB_X509_SERIAL_SIZE];
    uint64_t not_before;
    uint64_t not_after;
    uint32_t purpose;
    int      is_ca;
    int      path_length;
} NEB_X509_INFO;

int neb_x509_generate_ca(
    const char *org_name,
    const char *ca_name,
    const char *ca_key_path,
    const char *ca_cert_path
);

int neb_x509_generate_cert(
    const char *ca_key_path,
    const char *ca_cert_path,
    const char *org_name,
    const char *cert_name,
    const char *ee_key_path,
    const char *ee_cert_path,
    uint32_t purpose,
    uint32_t validity_days
);

int neb_x509_validate_chain(
    const char *cert_path,
    const char *trust_anchor_paths[],
    int trust_count
);

int neb_x509_validate_cert(const char *cert_path, const char *ca_cert_path);

int neb_x509_get_info(const char *cert_path, NEB_X509_INFO *info);

int neb_x509_check_validity(const char *cert_path);

const char *neb_x509_result_str(NEB_X509_RESULT result);

int neb_x509_export_pubkey(const char *cert_path, uint8_t *out, size_t max_size);

#endif
