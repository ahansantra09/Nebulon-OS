#include "neb_crl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/err.h>
#include <openssl/bn.h>
#include <openssl/asn1.h>

static void set_reason_string(NEB_CRL_REASON reason, char *buf, size_t buflen)
{
    const char *s;
    switch (reason) {
    case NEB_CRL_KEY_COMPROMISE:          s = "keyCompromise"; break;
    case NEB_CRL_CA_COMPROMISE:           s = "cACompromise"; break;
    case NEB_CRL_REASONAFFILIATION_CHANGED: s = "affiliationChanged"; break;
    case NEB_CRL_SUPERSEDED:              s = "superseded"; break;
    case NEB_CRL_CESSATION_OF_OPERATION:  s = "cessationOfOperation"; break;
    case NEB_CRL_CERTIFICATE_HOLD:        s = "certificateHold"; break;
    case NEB_CRL_REMOVE_FROM_CRL:         s = "removeFromCRL"; break;
    case NEB_CRL_PRIVILEGE_WITHDRAWN:     s = "privilegeWithdrawn"; break;
    case NEB_CRL_AA_COMPROMISE:           s = "aACompromise"; break;
    default:                              s = "unspecified"; break;
    }
    snprintf(buf, buflen, "%s", s);
}

static X509_CRL *load_crl_der(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    X509_CRL *crl = d2i_X509_CRL_fp(f, NULL);
    fclose(f);
    return crl;
}

static int write_crl_der(const char *path, X509_CRL *crl)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = i2d_X509_CRL_fp(f, crl);
    fclose(f);
    return ok > 0 ? 0 : -1;
}

static X509 *load_cert(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    X509 *cert = PEM_read_X509(f, NULL, NULL, NULL);
    fclose(f);
    return cert;
}

static EVP_PKEY *load_key(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    EVP_PKEY *key = PEM_read_PrivateKey(f, NULL, NULL, NULL);
    fclose(f);
    return key;
}

int neb_crl_create(
    const char *ca_cert_path,
    const char *ca_key_path,
    const char *crl_path,
    uint32_t next_update_seconds)
{
    X509 *ca_cert = NULL;
    EVP_PKEY *ca_key = NULL;
    X509_CRL *crl = NULL;
    int ret = -1;

    ca_cert = load_cert(ca_cert_path);
    ca_key = load_key(ca_key_path);
    if (!ca_cert || !ca_key) goto cleanup;

    crl = X509_CRL_new();
    if (!crl) goto cleanup;

    X509_NAME *issuer = X509_get_subject_name(ca_cert);
    X509_CRL_set_issuer_name(crl, issuer);

    X509_gmtime_adj(X509_CRL_get0_lastUpdate(crl), 0);
    X509_gmtime_adj(X509_CRL_get0_nextUpdate(crl), (long)next_update_seconds);

    if (X509_CRL_sign(crl, ca_key, EVP_sha256()) <= 0) goto cleanup;

    ret = write_crl_der(crl_path, crl);

cleanup:
    X509_free(ca_cert);
    EVP_PKEY_free(ca_key);
    X509_CRL_free(crl);
    return ret;
}

int neb_crl_revoke(
    const char *crl_path,
    const char *ca_cert_path,
    const char *ca_key_path,
    const uint8_t *serial, int serial_len,
    NEB_CRL_REASON reason,
    uint64_t invalidity_time)
{
    X509 *ca_cert = NULL;
    EVP_PKEY *ca_key = NULL;
    X509_CRL *crl = NULL;
    X509_REVOKED *rev = NULL;
    ASN1_INTEGER *serial_asn1 = NULL;
    BIGNUM *bn = NULL;
    int ret = -1;

    (void)invalidity_time;

    ca_cert = load_cert(ca_cert_path);
    ca_key = load_key(ca_key_path);
    if (!ca_cert || !ca_key) goto cleanup;

    crl = load_crl_der(crl_path);
    if (!crl) {
        crl = X509_CRL_new();
        if (!crl) goto cleanup;
        X509_NAME *issuer = X509_get_subject_name(ca_cert);
        X509_CRL_set_issuer_name(crl, issuer);
    }

    rev = X509_REVOKED_new();
    if (!rev) goto cleanup;

    bn = BN_bin2bn(serial, serial_len, NULL);
    if (!bn) goto cleanup;
    serial_asn1 = BN_to_ASN1_INTEGER(bn, NULL);
    if (!serial_asn1) goto cleanup;

    X509_REVOKED_set_serialNumber(rev, serial_asn1);

    ASN1_TIME *rev_time = X509_REVOKED_get0_revocationDate(rev);
    X509_gmtime_adj(rev_time, 0);

    if (reason != NEB_CRL_UNSPECIFIED) {
        ASN1_ENUMERATED *reason_enum = ASN1_ENUMERATED_new();
        if (reason_enum) {
            ASN1_ENUMERATED_set(reason_enum, (long)reason);
            X509_REVOKED_add1_ext_i2d(rev, NID_crl_reason, reason_enum, 0, 0);
            ASN1_ENUMERATED_free(reason_enum);
        }
    }

    X509_CRL_add0_revoked(crl, rev);
    rev = NULL;

    X509_gmtime_adj(X509_CRL_get0_lastUpdate(crl), 0);

    if (X509_CRL_sign(crl, ca_key, EVP_sha256()) <= 0) goto cleanup;

    ret = write_crl_der(crl_path, crl);

cleanup:
    X509_free(ca_cert);
    EVP_PKEY_free(ca_key);
    X509_CRL_free(crl);
    X509_REVOKED_free(rev);
    ASN1_INTEGER_free(serial_asn1);
    BN_free(bn);
    return ret;
}

int neb_crl_unrevoke(
    const char *crl_path,
    const char *ca_cert_path,
    const char *ca_key_path,
    const uint8_t *serial, int serial_len)
{
    X509 *ca_cert = NULL;
    EVP_PKEY *ca_key = NULL;
    X509_CRL *crl = NULL;
    BIGNUM *bn = NULL;
    ASN1_INTEGER *target = NULL;
    int ret = -1;

    ca_cert = load_cert(ca_cert_path);
    ca_key = load_key(ca_key_path);
    if (!ca_cert || !ca_key) goto cleanup;

    crl = load_crl_der(crl_path);
    if (!crl) goto cleanup;

    bn = BN_bin2bn(serial, serial_len, NULL);
    if (!bn) goto cleanup;
    target = BN_to_ASN1_INTEGER(bn, NULL);
    if (!target) goto cleanup;

    STACK_OF(X509_REVOKED) *revoked = X509_CRL_get_REVOKED(crl);
    if (!revoked) goto cleanup;

    for (int i = sk_X509_REVOKED_num(revoked) - 1; i >= 0; i--) {
        X509_REVOKED *entry = sk_X509_REVOKED_value(revoked, i);
        const ASN1_INTEGER *sn = X509_REVOKED_get0_serialNumber(entry);
        if (ASN1_INTEGER_cmp(sn, target) == 0) {
            sk_X509_REVOKED_delete(revoked, i);
            X509_REVOKED_free(entry);
        }
    }

    if (X509_CRL_sign(crl, ca_key, EVP_sha256()) <= 0) goto cleanup;

    ret = write_crl_der(crl_path, crl);

cleanup:
    X509_free(ca_cert);
    EVP_PKEY_free(ca_key);
    X509_CRL_free(crl);
    ASN1_INTEGER_free(target);
    BN_free(bn);
    return ret;
}

int neb_crl_check(
    const char *crl_path,
    const uint8_t *serial, int serial_len)
{
    X509_CRL *crl = NULL;
    BIGNUM *bn = NULL;
    ASN1_INTEGER *target = NULL;
    int ret = NEB_CRL_ERR_NOT_FOUND;

    crl = load_crl_der(crl_path);
    if (!crl) return NEB_CRL_ERR_IO;

    bn = BN_bin2bn(serial, serial_len, NULL);
    if (!bn) goto cleanup;
    target = BN_to_ASN1_INTEGER(bn, NULL);
    if (!target) goto cleanup;

    STACK_OF(X509_REVOKED) *revoked = X509_CRL_get_REVOKED(crl);
    if (!revoked) goto cleanup;

    for (int i = 0; i < sk_X509_REVOKED_num(revoked); i++) {
        X509_REVOKED *entry = sk_X509_REVOKED_value(revoked, i);
        const ASN1_INTEGER *sn = X509_REVOKED_get0_serialNumber(entry);
        if (ASN1_INTEGER_cmp(sn, target) == 0) {
            ret = NEB_CRL_ERR_REVOKED;
            goto cleanup;
        }
    }

cleanup:
    X509_CRL_free(crl);
    ASN1_INTEGER_free(target);
    BN_free(bn);
    return ret;
}

int neb_crl_verify_signature(
    const char *crl_path,
    const char *ca_cert_path)
{
    X509_CRL *crl = NULL;
    X509 *ca_cert = NULL;
    EVP_PKEY *pkey = NULL;
    int ret = -1;

    crl = load_crl_der(crl_path);
    ca_cert = load_cert(ca_cert_path);
    if (!crl || !ca_cert) goto cleanup;

    pkey = X509_get_pubkey(ca_cert);
    if (!pkey) goto cleanup;

    ret = X509_CRL_verify(crl, pkey) > 0 ? 0 : -1;

cleanup:
    X509_CRL_free(crl);
    X509_free(ca_cert);
    EVP_PKEY_free(pkey);
    return ret;
}

int neb_crl_get_info(const char *crl_path, NEB_CRL_INFO *info)
{
    if (!info) return -1;
    memset(info, 0, sizeof(*info));

    X509_CRL *crl = load_crl_der(crl_path);
    if (!crl) return -1;

    X509_NAME *issuer = X509_CRL_get_issuer(crl);
    if (issuer)
        X509_NAME_oneline(issuer, info->issuer, sizeof(info->issuer));

    const ASN1_TIME *this_up = X509_CRL_get0_lastUpdate(crl);
    const ASN1_TIME *next_up = X509_CRL_get0_nextUpdate(crl);
    struct tm tm_val;

    if (this_up && ASN1_TIME_to_tm(this_up, &tm_val) == 1)
        info->this_update = (uint64_t)timegm(&tm_val);
    if (next_up && ASN1_TIME_to_tm(next_up, &tm_val) == 1)
        info->next_update = (uint64_t)timegm(&tm_val);

    STACK_OF(X509_REVOKED) *revoked = X509_CRL_get_REVOKED(crl);
    if (revoked) {
        info->entry_count = sk_X509_REVOKED_num(revoked);
        int count = info->entry_count < NEB_CRL_MAX_ENTRIES ?
                    info->entry_count : NEB_CRL_MAX_ENTRIES;
        for (int i = 0; i < count; i++) {
            X509_REVOKED *entry = sk_X509_REVOKED_value(revoked, i);
            NEB_CRL_ENTRY *e = &info->entries[i];

            const ASN1_INTEGER *sn = X509_REVOKED_get0_serialNumber(entry);
            int slen = sn->length < 20 ? sn->length : 20;
            memcpy(e->serial, sn->data, slen);
            e->serial_len = slen;

            const ASN1_TIME *rev_time = X509_REVOKED_get0_revocationDate(entry);
            struct tm tm_rt;
            if (rev_time && ASN1_TIME_to_tm(rev_time, &tm_rt) == 1)
                e->revocation_time = (uint64_t)timegm(&tm_rt);

            int crit = 0;
            ASN1_ENUMERATED *reason_enum = (ASN1_ENUMERATED *)
                X509_REVOKED_get_ext_d2i(entry, NID_crl_reason, &crit, NULL);
            if (reason_enum) {
                long val = ASN1_ENUMERATED_get(reason_enum);
                e->reason = (NEB_CRL_REASON)val;
                ASN1_ENUMERATED_free(reason_enum);
            }

            set_reason_string(e->reason, e->reason_str, sizeof(e->reason_str));
        }
    }

    X509_CRL_free(crl);
    return 0;
}

int neb_crl_check_validity(const char *crl_path, uint64_t current_time)
{
    X509_CRL *crl = load_crl_der(crl_path);
    if (!crl) return -1;

    const ASN1_TIME *next_up = X509_CRL_get0_nextUpdate(crl);
    if (!next_up) {
        X509_CRL_free(crl);
        return -1;
    }

    struct tm tm_val;
    if (ASN1_TIME_to_tm(next_up, &tm_val) != 1) {
        X509_CRL_free(crl);
        return -1;
    }

    time_t next_t = timegm(&tm_val);
    X509_CRL_free(crl);

    return (time_t)current_time > next_t ? -1 : 0;
}

const char *neb_crl_result_str(NEB_CRL_RESULT result)
{
    switch (result) {
    case NEB_CRL_OK:                return "OK";
    case NEB_CRL_ERR_NOT_FOUND:     return "Certificate not in CRL";
    case NEB_CRL_ERR_REVOKED:       return "Certificate is revoked";
    case NEB_CRL_ERR_EXPIRED:       return "CRL has expired";
    case NEB_CRL_ERR_INVALID:       return "Invalid CRL";
    case NEB_CRL_ERR_IO:            return "I/O error";
    case NEB_CRL_ERR_SIGNATURE:     return "CRL signature invalid";
    case NEB_CRL_ERR_FULL:          return "CRL is full";
    }
    return "Unknown error";
}
