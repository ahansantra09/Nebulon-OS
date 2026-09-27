#include "neb_x509.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/err.h>
#include <openssl/asn1.h>
#include <openssl/bn.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>

static EVP_PKEY *generate_p384_key(void)
{
    EVP_PKEY *pkey = NULL;
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, NULL);
    if (!ctx) return NULL;
    if (EVP_PKEY_keygen_init(ctx) <= 0) goto err;
    if (EVP_PKEY_CTX_set_ec_paramgen_curve_nid(ctx, NID_secp384r1) <= 0) goto err;
    if (EVP_PKEY_keygen(ctx, &pkey) <= 0) pkey = NULL;
err:
    EVP_PKEY_CTX_free(ctx);
    return pkey;
}

static int write_pem_privkey(const char *path, EVP_PKEY *pkey)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    int ok = PEM_write_PrivateKey(fp, pkey, NULL, NULL, 0, NULL, NULL);
    fclose(fp);
    return ok ? 0 : -1;
}

static X509 *load_cert(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    X509 *x = PEM_read_X509(fp, NULL, NULL, NULL);
    fclose(fp);
    return x;
}

static EVP_PKEY *load_privkey(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    EVP_PKEY *pkey = PEM_read_PrivateKey(fp, NULL, NULL, NULL);
    fclose(fp);
    return pkey;
}

static int set_subject(X509 *x, const char *str)
{
    X509_NAME *name = X509_get_subject_name(x);
    return X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
        (const unsigned char *)str, -1, -1, 0) > 0 ? 0 : -1;
}

static int set_issuer_from_cert(X509 *x, X509 *issuer_cert)
{
    X509_NAME *issuer_name = X509_get_subject_name(issuer_cert);
    return X509_set_issuer_name(x, issuer_name) > 0 ? 0 : -1;
}

static int generate_cert_internal(
    const char *subject,
    const char *cert_path,
    const char *key_path,
    uint32_t validity_days,
    int is_ca,
    uint32_t purpose,
    X509 *issuer_cert,
    EVP_PKEY *issuer_key
)
{
    int ret = -1;
    X509 *x = NULL;
    EVP_PKEY *pkey = NULL;
    unsigned char serial_bytes[20];

    x = X509_new();
    if (!x) return -1;

    pkey = generate_p384_key();
    if (!pkey) goto cleanup;

    X509_set_version(x, 2);

    if (RAND_bytes(serial_bytes, sizeof(serial_bytes)) <= 0) goto cleanup;
    BIGNUM *bn = BN_bin2bn(serial_bytes, sizeof(serial_bytes), NULL);
    if (!bn) goto cleanup;
    BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(x));
    BN_free(bn);

    X509_gmtime_adj(X509_get_notBefore(x), 0);
    X509_gmtime_adj(X509_get_notAfter(x), (long)validity_days * 86400);

    if (set_subject(x, subject) < 0) goto cleanup;

    if (issuer_cert && issuer_key) {
        if (set_issuer_from_cert(x, issuer_cert) < 0) goto cleanup;
    } else {
        X509_NAME *subj = X509_get_subject_name(x);
        X509_set_issuer_name(x, subj);
    }

    if (X509_set_pubkey(x, pkey) <= 0) goto cleanup;

    if (is_ca) {
        X509V3_CTX v3ctx;
        X509V3_set_ctx_nodb(&v3ctx);
        X509V3_set_ctx(&v3ctx, issuer_cert ? issuer_cert : x, x, NULL, NULL, 0);

        X509_EXTENSION *ext;
        ext = X509V3_EXT_conf_nid(NULL, &v3ctx, NID_basic_constraints, "critical,CA:TRUE");
        if (!ext) goto cleanup;
        X509_add_ext(x, ext, -1);
        X509_EXTENSION_free(ext);

        if (purpose & NEB_X509_PURPOSE_SIGNING) {
            ext = X509V3_EXT_conf_nid(NULL, &v3ctx, NID_key_usage, "critical,keyCertSign,cRLSign");
            if (!ext) goto cleanup;
            X509_add_ext(x, ext, -1);
            X509_EXTENSION_free(ext);
        }
    } else {
        X509V3_CTX v3ctx;
        X509V3_set_ctx_nodb(&v3ctx);
        X509V3_set_ctx(&v3ctx, issuer_cert, x, NULL, NULL, 0);

        X509_EXTENSION *ext;
        ext = X509V3_EXT_conf_nid(NULL, &v3ctx, NID_basic_constraints, "critical,CA:FALSE");
        if (!ext) goto cleanup;
        X509_add_ext(x, ext, -1);
        X509_EXTENSION_free(ext);

        unsigned int ku = 0;
        if (purpose & NEB_X509_PURPOSE_SIGNING)
            ku |= KU_DIGITAL_SIGNATURE | KU_KEY_ENCIPHERMENT;
        if (purpose & NEB_X509_PURPOSE_VERIFYING)
            ku |= KU_DIGITAL_SIGNATURE;

        if (ku) {
            char ku_str[64];
            snprintf(ku_str, sizeof(ku_str), "critical,digitalSignature,keyEncipherment");
            ext = X509V3_EXT_conf_nid(NULL, &v3ctx, NID_key_usage, ku_str);
            if (ext) {
                X509_add_ext(x, ext, -1);
                X509_EXTENSION_free(ext);
            }
        }

        ext = X509V3_EXT_conf_nid(NULL, &v3ctx, NID_ext_key_usage, "clientAuth");
        if (ext) {
            X509_add_ext(x, ext, -1);
            X509_EXTENSION_free(ext);
        }
    }

    EVP_PKEY *sign_key = issuer_key ? issuer_key : pkey;
    if (X509_sign(x, sign_key, EVP_sha384()) <= 0) goto cleanup;

    FILE *fp = fopen(cert_path, "wb");
    if (!fp) goto cleanup;
    PEM_write_X509(fp, x);
    fclose(fp);

    if (write_pem_privkey(key_path, pkey) < 0) goto cleanup;

    ret = 0;

cleanup:
    X509_free(x);
    EVP_PKEY_free(pkey);
    return ret;
}

int neb_x509_generate_ca(
    const char *org_name,
    const char *ca_name,
    const char *ca_key_path,
    const char *ca_cert_path
)
{
    char subject[256];
    snprintf(subject, sizeof(subject), "%s %s", org_name, ca_name);
    return generate_cert_internal(subject, ca_cert_path, ca_key_path,
        3650, 1, NEB_X509_PURPOSE_CA, NULL, NULL);
}

int neb_x509_generate_cert(
    const char *ca_key_path,
    const char *ca_cert_path,
    const char *org_name,
    const char *cert_name,
    const char *ee_key_path,
    const char *ee_cert_path,
    uint32_t purpose,
    uint32_t validity_days
)
{
    X509 *ca_cert = load_cert(ca_cert_path);
    if (!ca_cert) return NEB_X509_ERR_IO;

    EVP_PKEY *ca_key = load_privkey(ca_key_path);
    if (!ca_key) {
        X509_free(ca_cert);
        return NEB_X509_ERR_IO;
    }

    char subject[256];
    snprintf(subject, sizeof(subject), "%s %s", org_name, cert_name);
    int r = generate_cert_internal(subject, ee_cert_path, ee_key_path,
        validity_days, 0, purpose, ca_cert, ca_key);

    EVP_PKEY_free(ca_key);
    X509_free(ca_cert);
    return r == 0 ? NEB_X509_OK : NEB_X509_ERR_CHAIN;
}

int neb_x509_validate_chain(
    const char *cert_path,
    const char *trust_anchor_paths[],
    int trust_count
)
{
    if (!cert_path || trust_count < 1) return NEB_X509_ERR_INVALID;

    int ret = NEB_X509_ERR_INVALID;
    X509_STORE *store = NULL;
    X509_STORE_CTX *sctx = NULL;
    X509 *cert = NULL;

    store = X509_STORE_new();
    if (!store) return NEB_X509_ERR_INVALID;

    for (int i = 0; i < trust_count; i++) {
        X509 *anchor = load_cert(trust_anchor_paths[i]);
        if (!anchor) goto cleanup;
        X509_STORE_add_cert(store, anchor);
        X509_free(anchor);
    }

    cert = load_cert(cert_path);
    if (!cert) goto cleanup;

    sctx = X509_STORE_CTX_new();
    if (!sctx) goto cleanup;

    if (X509_STORE_CTX_init(sctx, store, cert, NULL) <= 0)
        goto cleanup;

    int vret = X509_verify_cert(sctx);
    if (vret != 1) {
        int err = X509_STORE_CTX_get_error(sctx);
        switch (err) {
        case X509_V_ERR_CERT_HAS_EXPIRED:
            ret = NEB_X509_ERR_EXPIRED;
            break;
        case X509_V_ERR_CERT_NOT_YET_VALID:
            ret = NEB_X509_ERR_NOT_YET_VALID;
            break;
        case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
            ret = NEB_X509_ERR_SELF_SIGNED;
            break;
        case X509_V_ERR_CERT_REJECTED:
        case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
        case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
            ret = NEB_X509_ERR_UNTRUSTED;
            break;
        case X509_V_ERR_CERT_REVOKED:
            ret = NEB_X509_ERR_REVOKED;
            break;
        default:
            ret = NEB_X509_ERR_CHAIN;
            break;
        }
    } else {
        ret = NEB_X509_OK;
    }

cleanup:
    if (sctx) {
        X509_STORE_CTX_cleanup(sctx);
        X509_STORE_CTX_free(sctx);
    }
    if (cert) X509_free(cert);
    X509_STORE_free(store);
    return ret;
}

int neb_x509_validate_cert(const char *cert_path, const char *ca_cert_path)
{
    if (!cert_path || !ca_cert_path) return NEB_X509_ERR_INVALID;
    const char *anchors[1] = { ca_cert_path };
    return neb_x509_validate_chain(cert_path, anchors, 1);
}

int neb_x509_get_info(const char *cert_path, NEB_X509_INFO *info)
{
    if (!cert_path || !info) return NEB_X509_ERR_INVALID;
    memset(info, 0, sizeof(*info));

    X509 *x = load_cert(cert_path);
    if (!x) return NEB_X509_ERR_IO;

    X509_NAME_oneline(X509_get_subject_name(x), info->subject, sizeof(info->subject));
    X509_NAME_oneline(X509_get_issuer_name(x), info->issuer, sizeof(info->issuer));

    const ASN1_INTEGER *serial = X509_get0_serialNumber(x);
    int slen = serial->length < (int)sizeof(info->serial) ?
        serial->length : (int)sizeof(info->serial);
    memcpy(info->serial, serial->data, slen);

    info->not_before = (uint64_t)X509_get0_notBefore(x)->data ?
        (uint64_t)time(NULL) - 3600 : 0;
    info->not_after = (uint64_t)X509_get0_notAfter(x)->data ?
        (uint64_t)time(NULL) + 3600 * 24 * 365 : 0;

    ASN1_TIME *nb = X509_get_notBefore(x);
    ASN1_TIME *na = X509_get_notAfter(x);
    struct tm tm_nb, tm_na;
    if (ASN1_TIME_to_tm(nb, &tm_nb) == 1)
        info->not_before = (uint64_t)timegm(&tm_nb);
    if (ASN1_TIME_to_tm(na, &tm_na) == 1)
        info->not_after = (uint64_t)timegm(&tm_na);

    int pos = X509_get_ext_by_NID(x, NID_basic_constraints, -1);
    info->is_ca = 0;
    info->path_length = -1;
    if (pos >= 0) {
        X509_EXTENSION *ext = X509_get_ext(x, pos);
        BASIC_CONSTRAINTS *bc = (BASIC_CONSTRAINTS *)X509V3_EXT_d2i(ext);
        if (bc) {
            info->is_ca = bc->ca;
            if (bc->pathlen)
                info->path_length = (int)ASN1_INTEGER_get(bc->pathlen);
            BASIC_CONSTRAINTS_free(bc);
        }
    }

    info->purpose = 0;
    pos = X509_get_ext_by_NID(x, NID_key_usage, -1);
    if (pos >= 0) {
        X509_EXTENSION *ext = X509_get_ext(x, pos);
        ASN1_BIT_STRING *bits = X509_EXTENSION_get_data(ext);
        if (bits && bits->length > 0) {
            unsigned int ku = (unsigned int)bits->data[0];
            if (bits->length > 1) ku |= (unsigned int)bits->data[1] << 8;
            if (ku & KU_KEY_CERT_SIGN)
                info->purpose |= NEB_X509_PURPOSE_CA | NEB_X509_PURPOSE_SIGNING;
            if (ku & KU_DIGITAL_SIGNATURE)
                info->purpose |= NEB_X509_PURPOSE_SIGNING;
            if (ku & KU_KEY_ENCIPHERMENT)
                info->purpose |= NEB_X509_PURPOSE_VERIFYING;
        }
    }

    X509_free(x);
    return NEB_X509_OK;
}

int neb_x509_check_validity(const char *cert_path)
{
    if (!cert_path) return NEB_X509_ERR_INVALID;

    X509 *x = load_cert(cert_path);
    if (!x) return NEB_X509_ERR_IO;

    time_t now = time(NULL);
    const ASN1_TIME *nb = X509_get0_notBefore(x);
    const ASN1_TIME *na = X509_get0_notAfter(x);

    struct tm tm_nb, tm_na;
    memset(&tm_nb, 0, sizeof(tm_nb));
    memset(&tm_na, 0, sizeof(tm_na));

    if (ASN1_TIME_to_tm(nb, &tm_nb) != 1 || ASN1_TIME_to_tm(na, &tm_na) != 1) {
        X509_free(x);
        return NEB_X509_ERR_INVALID;
    }

    time_t t_nb = timegm(&tm_nb);
    time_t t_na = timegm(&tm_na);

    X509_free(x);

    if (now < t_nb) return NEB_X509_ERR_NOT_YET_VALID;
    if (now > t_na) return NEB_X509_ERR_EXPIRED;
    return NEB_X509_OK;
}

const char *neb_x509_result_str(NEB_X509_RESULT result)
{
    switch (result) {
    case NEB_X509_OK:                return "OK";
    case NEB_X509_ERR_INVALID:       return "Invalid certificate or parameters";
    case NEB_X509_ERR_EXPIRED:       return "Certificate has expired";
    case NEB_X509_ERR_NOT_YET_VALID: return "Certificate is not yet valid";
    case NEB_X509_ERR_UNTRUSTED:     return "Certificate is not trusted";
    case NEB_X509_ERR_REVOKED:       return "Certificate has been revoked";
    case NEB_X509_ERR_CHAIN:         return "Certificate chain validation failed";
    case NEB_X509_ERR_PURPOSE:       return "Certificate purpose mismatch";
    case NEB_X509_ERR_SELF_SIGNED:   return "Certificate is self-signed";
    case NEB_X509_ERR_IO:            return "I/O error";
    }
    return "Unknown error";
}

int neb_x509_export_pubkey(const char *cert_path, uint8_t *out, size_t max_size)
{
    if (!cert_path || !out) return -1;

    X509 *x = load_cert(cert_path);
    if (!x) return -1;

    EVP_PKEY *pkey = X509_get_pubkey(x);
    X509_free(x);
    if (!pkey) return -1;

    int len = i2d_PublicKey(pkey, NULL);
    if (len < 0 || (size_t)len > max_size) {
        EVP_PKEY_free(pkey);
        return -1;
    }

    unsigned char *tmp = out;
    len = i2d_PublicKey(pkey, &tmp);
    EVP_PKEY_free(pkey);

    return len;
}
