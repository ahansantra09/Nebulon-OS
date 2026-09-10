#include "neb_timestamp.h"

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

#define NEB_TS_MAGIC 0x4E425453
#define NEB_TS_VERSION 1

static NEB_TS_POLICY g_default_policy = {
    .max_data_size = NEB_TS_MAX_DATA_SIZE,
    .token_lifetime = 0,
    .require_tsa_cert = 1
};

static void neb_ts_sha256(const void *data, size_t len, uint8_t out[32])
{
    unsigned int md_len = 32;
    EVP_Digest(data, len, out, &md_len, EVP_sha256(), NULL);
}

static void neb_ts_secure_zero(void *ptr, size_t len)
{
    if (!ptr || len == 0) return;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    size_t i;
    for (i = 0; i < len; i++) p[i] = 0;
}

static int neb_ts_generate_serial(ASN1_INTEGER *serial)
{
    BIGNUM *bn = BN_new();
    if (!bn) return 0;
    if (BN_pseudo_rand(bn, 160, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY) <= 0) {
        BN_free(bn);
        return 0;
    }
    BN_to_ASN1_INTEGER(bn, serial);
    BN_free(bn);
    return 1;
}

int neb_ts_create(
    const uint8_t *data, size_t data_len,
    const char *tsa_key_path,
    const char *tsa_cert_path,
    NEB_TS_TOKEN *token_out)
{
    FILE *kf;
    EVP_PKEY *pkey = NULL;
    EVP_MD_CTX *mdctx = NULL;
    X509 *cert = NULL;
    FILE *cf = NULL;
    uint8_t sig_buf[256];
    size_t sig_len = sizeof(sig_buf);
    uint8_t to_sign[40];
    int ret = -1;

    if (!data || data_len == 0 || !tsa_key_path || !tsa_cert_path || !token_out)
        return NEB_TS_ERR_INVALID;

    if (data_len > g_default_policy.max_data_size)
        return NEB_TS_ERR_TOO_LARGE;

    memset(token_out, 0, sizeof(NEB_TS_TOKEN));

    kf = fopen(tsa_key_path, "r");
    if (!kf) return NEB_TS_ERR_IO;
    pkey = PEM_read_PrivateKey(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) return NEB_TS_ERR_SIGNATURE;

    cf = fopen(tsa_cert_path, "r");
    if (!cf) { EVP_PKEY_free(pkey); return NEB_TS_ERR_IO; }
    cert = PEM_read_X509(cf, NULL, NULL, NULL);
    fclose(cf);
    if (!cert) { EVP_PKEY_free(pkey); return NEB_TS_ERR_IO; }

    neb_ts_sha256(data, data_len, token_out->message_imprint);
    token_out->timestamp_time = (uint64_t)time(NULL);

    {
        const ASN1_INTEGER *sn = X509_get0_serialNumber(cert);
        int slen = ASN1_STRING_length(sn);
        if (slen > 20) slen = 20;
        memcpy(token_out->tsa_cert_serial,
               ASN1_STRING_get0_data(sn), slen);
        token_out->tsa_cert_serial_len = slen;
    }

    {
        unsigned char *cert_der = NULL;
        int cert_der_len = i2d_X509(cert, &cert_der);
        if (cert_der_len > 0) {
            neb_ts_sha256(cert_der, cert_der_len, token_out->tsa_cert_hash);
            OPENSSL_free(cert_der);
        }
    }

    memcpy(to_sign, token_out->message_imprint, 32);
    memcpy(to_sign + 32, &token_out->timestamp_time, 8);

    mdctx = EVP_MD_CTX_new();
    if (!mdctx) goto cleanup;

    if (EVP_DigestSignInit(mdctx, NULL, EVP_sha256(), NULL, pkey) <= 0)
        goto cleanup;

    if (EVP_DigestSign(mdctx, sig_buf, &sig_len, to_sign, sizeof(to_sign)) <= 0)
        goto cleanup;

    if (sig_len > sizeof(token_out->signature)) {
        ret = NEB_TS_ERR_SIGNATURE;
        goto cleanup;
    }

    memcpy(token_out->signature, sig_buf, sig_len);
    token_out->sig_len = (int)sig_len;

    ret = NEB_TS_OK;

cleanup:
    EVP_PKEY_free(pkey);
    X509_free(cert);
    EVP_MD_CTX_free(mdctx);
    return ret;
}

int neb_ts_create_file(
    const char *data_path,
    const char *tsa_key_path,
    const char *tsa_cert_path,
    const char *token_path)
{
    FILE *df, *tf;
    uint8_t *data = NULL;
    long data_len;
    NEB_TS_TOKEN token;
    int ret;

    if (!data_path || !tsa_key_path || !tsa_cert_path || !token_path)
        return NEB_TS_ERR_INVALID;

    df = fopen(data_path, "rb");
    if (!df) return NEB_TS_ERR_IO;

    fseek(df, 0, SEEK_END);
    data_len = ftell(df);
    fseek(df, 0, SEEK_SET);

    if (data_len <= 0 || data_len > g_default_policy.max_data_size) {
        fclose(df);
        return NEB_TS_ERR_TOO_LARGE;
    }

    data = (uint8_t *)malloc((size_t)data_len);
    if (!data) { fclose(df); return NEB_TS_ERR_INVALID; }

    if ((long)fread(data, 1, (size_t)data_len, df) != data_len) {
        free(data); fclose(df);
        return NEB_TS_ERR_IO;
    }
    fclose(df);

    ret = neb_ts_create(data, (size_t)data_len, tsa_key_path, tsa_cert_path, &token);
    free(data);

    if (ret != NEB_TS_OK) return ret;

    tf = fopen(token_path, "wb");
    if (!tf) return NEB_TS_ERR_IO;

    {
        uint8_t buf[NEB_TS_MAX_TOKEN_SIZE];
        int sz = neb_ts_token_serialize(&token, buf, sizeof(buf));
        if (sz > 0 && (long)fwrite(buf, 1, (size_t)sz, tf) == sz)
            ret = NEB_TS_OK;
        else
            ret = NEB_TS_ERR_IO;
    }

    fclose(tf);
    return ret;
}

int neb_ts_verify(
    const uint8_t *data, size_t data_len,
    const NEB_TS_TOKEN *token,
    const char *tsa_cert_path)
{
    FILE *cf;
    X509 *cert = NULL;
    EVP_PKEY *pkey = NULL;
    EVP_MD_CTX *mdctx = NULL;
    uint8_t computed_imprint[32];
    uint8_t to_verify[40];
    time_t now;
    int ret = NEB_TS_ERR_SIGNATURE;

    if (!data || data_len == 0 || !token || !tsa_cert_path)
        return NEB_TS_ERR_INVALID;

    if (data_len > g_default_policy.max_data_size)
        return NEB_TS_ERR_TOO_LARGE;

    neb_ts_sha256(data, data_len, computed_imprint);
    if (memcmp(computed_imprint, token->message_imprint, 32) != 0)
        return NEB_TS_ERR_SIGNATURE;

    now = time(NULL);
    if (token->timestamp_time > (uint64_t)now + 300)
        return NEB_TS_ERR_EXPIRED;

    if (g_default_policy.token_lifetime > 0) {
        if ((uint64_t)now > token->timestamp_time + g_default_policy.token_lifetime)
            return NEB_TS_ERR_EXPIRED;
    }

    cf = fopen(tsa_cert_path, "r");
    if (!cf) return NEB_TS_ERR_IO;
    cert = PEM_read_X509(cf, NULL, NULL, NULL);
    fclose(cf);
    if (!cert) return NEB_TS_ERR_UNTRUSTED;

    {
        uint8_t cert_der[4096];
        int cert_der_len;
        uint8_t computed_cert_hash[32];
        unsigned char *p = cert_der;

        cert_der_len = i2d_X509(cert, NULL);
        if (cert_der_len <= 0 || cert_der_len > (int)sizeof(cert_der)) {
            X509_free(cert);
            return NEB_TS_ERR_UNTRUSTED;
        }

        i2d_X509(cert, &p);
        neb_ts_sha256(cert_der, cert_der_len, computed_cert_hash);

        if (memcmp(computed_cert_hash, token->tsa_cert_hash, 32) != 0) {
            X509_free(cert);
            return NEB_TS_ERR_UNTRUSTED;
        }
    }

    pkey = X509_get_pubkey(cert);
    if (!pkey) {
        X509_free(cert);
        return NEB_TS_ERR_UNTRUSTED;
    }

    memcpy(to_verify, token->message_imprint, 32);
    memcpy(to_verify + 32, &token->timestamp_time, 8);

    mdctx = EVP_MD_CTX_new();
    if (!mdctx) {
        EVP_PKEY_free(pkey);
        X509_free(cert);
        return NEB_TS_ERR_SIGNATURE;
    }

    if (EVP_DigestVerifyInit(mdctx, NULL, EVP_sha256(), NULL, pkey) > 0) {
        if (EVP_DigestVerify(mdctx, token->signature, token->sig_len,
                             to_verify, sizeof(to_verify)) > 0) {
            ret = NEB_TS_OK;
        }
    }

    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(pkey);
    X509_free(cert);

    return ret;
}

int neb_ts_verify_file(
    const char *data_path,
    const char *token_path,
    const char *tsa_cert_path)
{
    FILE *df, *tf;
    uint8_t *data = NULL;
    long data_len;
    NEB_TS_TOKEN token;
    int ret;

    if (!data_path || !token_path || !tsa_cert_path)
        return NEB_TS_ERR_INVALID;

    df = fopen(data_path, "rb");
    if (!df) return NEB_TS_ERR_IO;

    fseek(df, 0, SEEK_END);
    data_len = ftell(df);
    fseek(df, 0, SEEK_SET);

    if (data_len <= 0) {
        fclose(df);
        return NEB_TS_ERR_IO;
    }

    data = (uint8_t *)malloc(data_len);
    if (!data) {
        fclose(df);
        return NEB_TS_ERR_IO;
    }

    if (fread(data, 1, data_len, df) != (size_t)data_len) {
        free(data);
        fclose(df);
        return NEB_TS_ERR_IO;
    }
    fclose(df);

    tf = fopen(token_path, "rb");
    if (!tf) {
        free(data);
        return NEB_TS_ERR_IO;
    }

    {
        uint8_t token_buf[NEB_TS_MAX_TOKEN_SIZE];
        long token_len;
        fseek(tf, 0, SEEK_END);
        token_len = ftell(tf);
        fseek(tf, 0, SEEK_SET);

        if (token_len <= 0 || token_len > (long)sizeof(token_buf)) {
            free(data);
            fclose(tf);
            return NEB_TS_ERR_IO;
        }

        if (fread(token_buf, 1, (size_t)token_len, tf) != (size_t)token_len) {
            free(data);
            fclose(tf);
            return NEB_TS_ERR_IO;
        }
        fclose(tf);

        if (neb_ts_token_deserialize(&token, token_buf, (size_t)token_len) < 0) {
            free(data);
            return NEB_TS_ERR_IO;
        }
    }

    ret = neb_ts_verify(data, data_len, &token, tsa_cert_path);
    free(data);

    return ret;
}

void neb_ts_set_policy(const NEB_TS_POLICY *policy)
{
    if (!policy) return;
    g_default_policy = *policy;
}

void neb_ts_get_policy(NEB_TS_POLICY *policy)
{
    if (!policy) return;
    *policy = g_default_policy;
}

int neb_ts_generate_tsa_cert(
    const char *subject,
    const char *cert_path,
    const char *key_path,
    uint32_t validity_days)
{
    EVP_PKEY *pkey = NULL;
    EVP_PKEY_CTX *pctx = NULL;
    X509 *cert = NULL;
    X509_NAME *name;
    FILE *cf, *kf;
    int ret = -1;

    if (!subject || !cert_path || !key_path || validity_days == 0)
        return NEB_TS_ERR_INVALID;

    pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, NULL);
    if (!pctx) return NEB_TS_ERR_SIGNATURE;

    if (EVP_PKEY_keygen_init(pctx) <= 0)
        goto cleanup;

    if (EVP_PKEY_CTX_set_ec_paramgen_curve_nid(pctx, NID_X9_62_prime256v1) <= 0)
        goto cleanup;

    if (EVP_PKEY_keygen(pctx, &pkey) <= 0)
        goto cleanup;

    kf = fopen(key_path, "wb");
    if (!kf) goto cleanup;
    PEM_write_PrivateKey(kf, pkey, NULL, NULL, 0, NULL, NULL);
    fclose(kf);

    cert = X509_new();
    if (!cert) goto cleanup;

    X509_set_version(cert, 2);

    if (!neb_ts_generate_serial(X509_get_serialNumber(cert)))
        goto cleanup;

    name = X509_get_subject_name(cert);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               (unsigned char *)subject, -1, -1, 0);
    X509_set_issuer_name(cert, name);

    X509_gmtime_adj(X509_getm_notBefore(cert), -3600);
    X509_gmtime_adj(X509_getm_notAfter(cert),
                    (long)validity_days * 86400L);

    if (!X509_set_pubkey(cert, pkey))
        goto cleanup;

    {
        X509_EXTENSION *ext;

        ext = X509V3_EXT_conf_nid(NULL, NULL, NID_basic_constraints,
                                   "critical,CA:FALSE");
        if (ext) {
            X509_add_ext(cert, ext, -1);
            X509_EXTENSION_free(ext);
        }

        ext = X509V3_EXT_conf_nid(NULL, NULL, NID_key_usage,
                                   "critical,digitalSignature");
        if (ext) {
            X509_add_ext(cert, ext, -1);
            X509_EXTENSION_free(ext);
        }

        ext = X509V3_EXT_conf_nid(NULL, NULL, NID_ext_key_usage,
                                   "critical,timeStamping");
        if (ext) {
            X509_add_ext(cert, ext, -1);
            X509_EXTENSION_free(ext);
        }
    }

    if (!X509_sign(cert, pkey, EVP_sha256()))
        goto cleanup;

    cf = fopen(cert_path, "wb");
    if (!cf) goto cleanup;
    PEM_write_X509(cf, cert);
    fclose(cf);

    ret = 0;

cleanup:
    if (pctx) EVP_PKEY_CTX_free(pctx);
    if (pkey) EVP_PKEY_free(pkey);
    if (cert) X509_free(cert);
    return ret;
}

const char *neb_ts_result_str(NEB_TS_RESULT result)
{
    switch (result) {
        case NEB_TS_OK:             return "Timestamp valid";
        case NEB_TS_ERR_INVALID:    return "Invalid parameters";
        case NEB_TS_ERR_EXPIRED:    return "Timestamp expired";
        case NEB_TS_ERR_UNTRUSTED:  return "TSA certificate not trusted";
        case NEB_TS_ERR_IO:         return "I/O error";
        case NEB_TS_ERR_SIGNATURE:  return "Signature verification failed";
        case NEB_TS_ERR_TOO_LARGE:  return "Data exceeds maximum size";
        case NEB_TS_ERR_POLICY:     return "Policy violation";
        default:                    return "Unknown result code";
    }
}

int neb_ts_token_serialize(const NEB_TS_TOKEN *token, uint8_t *out, size_t max_size)
{
    size_t offset = 0;
    uint32_t magic = NEB_TS_MAGIC;
    uint32_t version = NEB_TS_VERSION;

    if (!token || !out || max_size < 512)
        return -1;

    memcpy(out + offset, &magic, 4);                  offset += 4;
    memcpy(out + offset, &version, 4);                offset += 4;
    memcpy(out + offset, token->message_imprint, 32); offset += 32;
    memcpy(out + offset, &token->timestamp_time, 8);  offset += 8;
    memcpy(out + offset, &token->tsa_cert_serial_len, 4); offset += 4;

    if (token->tsa_cert_serial_len > 0 && token->tsa_cert_serial_len <= 20) {
        memcpy(out + offset, token->tsa_cert_serial,
               token->tsa_cert_serial_len);
        offset += token->tsa_cert_serial_len;
    }

    memcpy(out + offset, &token->sig_len, 4); offset += 4;

    if (token->sig_len > 0 && token->sig_len <= 96) {
        memcpy(out + offset, token->signature, token->sig_len);
        offset += token->sig_len;
    }

    memcpy(out + offset, token->tsa_cert_hash, 32); offset += 32;

    return (int)offset;
}

int neb_ts_token_deserialize(NEB_TS_TOKEN *token, const uint8_t *data, size_t data_size)
{
    size_t offset = 0;
    uint32_t magic, version;

    if (!token || !data || data_size < 100)
        return -1;

    memcpy(&magic, data + offset, 4);  offset += 4;
    memcpy(&version, data + offset, 4); offset += 4;

    if (magic != NEB_TS_MAGIC || version != NEB_TS_VERSION)
        return -1;

    memset(token, 0, sizeof(NEB_TS_TOKEN));

    memcpy(token->message_imprint, data + offset, 32);    offset += 32;
    memcpy(&token->timestamp_time, data + offset, 8);     offset += 8;
    memcpy(&token->tsa_cert_serial_len, data + offset, 4); offset += 4;

    if (token->tsa_cert_serial_len < 0 || token->tsa_cert_serial_len > 20)
        return -1;

    if (token->tsa_cert_serial_len > 0) {
        memcpy(token->tsa_cert_serial, data + offset,
               token->tsa_cert_serial_len);
        offset += token->tsa_cert_serial_len;
    }

    memcpy(&token->sig_len, data + offset, 4); offset += 4;

    if (token->sig_len < 0 || token->sig_len > 96)
        return -1;

    if (token->sig_len > 0) {
        memcpy(token->signature, data + offset, token->sig_len);
        offset += token->sig_len;
    }

    memcpy(token->tsa_cert_hash, data + offset, 32); offset += 32;

    return 0;
}
