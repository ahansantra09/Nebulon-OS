/*
 * neb_sign.c - Generic Cryptographic Signing/Verification Implementation
 *
 * Uses OpenSSL for Ed25519/ECDSA P-384 signing and SHA-256 hashing (host-side only).
 * Completely file-type agnostic — operates on arbitrary buffers.
 *
 * Security features:
 *   - Signature covers ALL metadata fields (not just data hash)
 *   - Constant-time verification
 *   - Forward-secure signing (key evolution + erasure)
 *   - ECDSA P-384 (FIPS-approved) support
 *   - Secure zeroization of sensitive material
 *
 * Nebulon Security Module v2.0
 */

#include "neb_sign.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/evp.h>
#include <openssl/err.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <openssl/x509.h>
#include <openssl/core_names.h>
#include <openssl/params.h>
#include <openssl/pem.h>
#include <openssl/provider.h>
#include <openssl/param_build.h>

/* ================================================================
 * Constant-Time Comparison
 * ================================================================ */

int neb_consttime_memcmp(const void *a, const void *b, size_t len)
{
    const volatile uint8_t *x = (const volatile uint8_t *)a;
    const volatile uint8_t *y = (const volatile uint8_t *)b;
    volatile uint8_t d = 0;
    size_t i;
    for (i = 0; i < len; i++)
        d |= x[i] ^ y[i];
    return (int)d;
}

/* ================================================================
 * Secure Zeroization
 * ================================================================ */

void neb_secure_zeroize(void *ptr, size_t len)
{
    if (!ptr || len == 0) return;
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
    explicit_bzero(ptr, len);
#elif defined(__APPLE__)
    explicit_bzero(ptr, len);
#elif defined(__linux__)
    explicit_bzero(ptr, len);
#else
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    size_t i;
    for (i = 0; i < len; i++) p[i] = 0;
#endif
}

/* ================================================================
 * HKDF-SHA256 (OpenSSL 3.x EVP_KDF API)
 * ================================================================ */

int neb_hkdf_sha256(
    const uint8_t *ikm, size_t ikm_len,
    const uint8_t *salt, size_t salt_len,
    const uint8_t *info, size_t info_len,
    uint8_t *okm, size_t okm_len)
{
    EVP_KDF *kdf = NULL;
    EVP_KDF_CTX *kctx = NULL;
    OSSL_PARAM params[5];
    OSSL_PARAM *p = params;
    int ret = -1;

    if (!ikm || ikm_len == 0 || !okm || okm_len == 0)
        return -1;

    kdf = EVP_KDF_fetch(NULL, "HKDF", NULL);
    if (!kdf) return -1;

    kctx = EVP_KDF_CTX_new(kdf);
    if (!kctx) goto fail;

    *p++ = OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST,
                                             "SHA256", 0);
    *p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY,
                                              (void *)ikm, ikm_len);
    if (salt && salt_len > 0) {
        *p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT,
                                                  (void *)salt, salt_len);
    }
    if (info && info_len > 0) {
        *p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO,
                                                  (void *)info, info_len);
    }
    *p = OSSL_PARAM_construct_end();

    if (EVP_KDF_derive(kctx, okm, okm_len, params) <= 0)
        goto fail;

    ret = 0;

fail:
    EVP_KDF_CTX_free(kctx);
    EVP_KDF_free(kdf);
    return ret;
}

/* ================================================================
 * Internal: SHA-256 wrapper
 * ================================================================ */

static void neb_internal_sha256(const void *data, size_t len, uint8_t out[32])
{
    unsigned int md_len = 32;
    EVP_Digest(data, len, out, &md_len, EVP_sha256(), NULL);
}

/* ================================================================
 * Internal: Compute hash over protected metadata fields
 *
 * This is the CRITICAL fix — the signature covers ALL metadata,
 * not just the data hash. Any modification to timestamp, expiration,
 * security_version, or flags invalidates the signature.
 *
 * Hash = SHA-256(algorithm[4] || key_version[2] || security_version[2]
 *              || key_id[8] || timestamp[8] || expiration[8]
 *              || flags[2] || data_hash[32])
 * Total input: 66 bytes
 * ================================================================ */

static void neb_compute_metadata_hash(
    const NEB_SIG_BLOCK *sig,
    uint8_t out[32])
{
    uint8_t buf[66];
    unsigned int md_len = 32;
    size_t off = 0;

    memcpy(buf + off, &sig->algorithm, 4);         off += 4;
    memcpy(buf + off, &sig->key_version, 2);       off += 2;
    memcpy(buf + off, &sig->security_version, 2);  off += 2;
    memcpy(buf + off, sig->key_id, 8);              off += 8;
    memcpy(buf + off, &sig->timestamp, 8);          off += 8;
    memcpy(buf + off, &sig->expiration, 8);         off += 8;
    memcpy(buf + off, &sig->flags, 2);              off += 2;
    memcpy(buf + off, sig->data_hash, 32);          off += 32;

    EVP_Digest(buf, off, out, &md_len, EVP_sha256(), NULL);
}

/* ================================================================
 * neb_compute_key_id
 * ================================================================ */

void neb_compute_key_id(
    const uint8_t *public_key, size_t pubkey_len,
    uint8_t key_id_out[NEB_KEY_ID_SIZE])
{
    uint8_t hash[32];
    neb_internal_sha256(public_key, pubkey_len, hash);
    memcpy(key_id_out, hash, NEB_KEY_ID_SIZE);
}

/* ================================================================
 * neb_sign_data
 *
 * Produces a 160-byte NEB_SIG_BLOCK. The Ed25519 signature covers
 * SHA-256(metadata || data_hash), ensuring all fields are protected.
 * ================================================================ */

int neb_sign_data(
    const uint8_t *data, size_t data_len,
    const uint8_t *private_key, size_t privkey_len,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out)
{
    EVP_MD_CTX *mdctx = NULL;
    EVP_PKEY *pkey = NULL;
    unsigned char sig_buf[64];
    size_t sig_len = sizeof(sig_buf);
    uint8_t data_hash[32];
    uint8_t meta_hash[32];
    uint8_t key_id[NEB_KEY_ID_SIZE];
    uint8_t pubkey_raw[32];
    size_t pubkey_raw_len = sizeof(pubkey_raw);
    uint64_t lifetime;

    if (!data || data_len == 0 || !private_key || !sig_out) {
        return NEB_SIG_ERROR;
    }

    if (privkey_len != 32) {
        return NEB_SIG_ERROR;
    }

    /* Compute SHA-256 of the data being signed */
    neb_internal_sha256(data, data_len, data_hash);

    /* Create Ed25519 EVP_PKEY from raw 32-byte seed */
    pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, private_key, privkey_len);
    if (!pkey) {
        ERR_clear_error();
        return NEB_SIG_ERROR;
    }

    /* Extract raw public key for key_id computation */
    if (EVP_PKEY_get_raw_public_key(pkey, pubkey_raw, &pubkey_raw_len) <= 0) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    neb_compute_key_id(pubkey_raw, pubkey_raw_len, key_id);

    /* Populate sig block fields first (needed for metadata hash) */
    memset(sig_out, 0, sizeof(NEB_SIG_BLOCK));
    sig_out->algorithm        = NEB_SIG_ALG_ED25519;
    sig_out->key_version      = key_version;
    sig_out->security_version = security_version;
    memcpy(sig_out->key_id, key_id, NEB_KEY_ID_SIZE);
    sig_out->timestamp        = (uint64_t)time(NULL);

    lifetime = max_lifetime;
    if (lifetime == 0) lifetime = NEB_SIG_MAX_LIFETIME_DEFAULT;
    sig_out->expiration = sig_out->timestamp + lifetime;
    sig_out->flags         = flags;
    sig_out->commit_marker = NEB_SIG_COMMIT_MARKER;

    memcpy(sig_out->data_hash, data_hash, 32);

    /* Compute metadata hash (covers ALL fields except signature) */
    neb_compute_metadata_hash(sig_out, meta_hash);

    /* Sign the metadata hash with Ed25519 */
    mdctx = EVP_MD_CTX_new();
    if (!mdctx) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    if (EVP_DigestSignInit(mdctx, NULL, NULL, NULL, pkey) <= 0 ||
        EVP_DigestSign(mdctx, sig_buf, &sig_len, meta_hash, sizeof(meta_hash)) <= 0)
    {
        EVP_MD_CTX_free(mdctx);
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(pkey);

    if (sig_len != 64) {
        return NEB_SIG_ERROR;
    }

    memcpy(sig_out->signature, sig_buf, 64);

    return 0;
}

/* ================================================================
 * neb_sign_data_ecdsa_p384
 *
 * ECDSA P-384 signing. Takes a PEM private key file path.
 * Produces a 160-byte NEB_SIG_BLOCK with algorithm = ECDSA_P384.
 * ================================================================ */

int neb_sign_data_ecdsa_p384(
    const uint8_t *data, size_t data_len,
    const char *privkey_pem_path,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out)
{
    FILE *kf;
    EVP_PKEY *pkey = NULL;
    EVP_MD_CTX *mdctx = NULL;
    unsigned char sig_buf[NEB_ECDSA_P384_SIG_MAX_SIZE];
    size_t sig_len = sizeof(sig_buf);
    uint8_t data_hash[32];
    uint8_t meta_hash[32];
    uint8_t key_id[NEB_KEY_ID_SIZE];
    uint8_t pubkey_der[NEB_ECDSA_P384_PUBKEY_SIZE];
    long pubkey_der_len = sizeof(pubkey_der);
    uint64_t lifetime;

    if (!data || data_len == 0 || !privkey_pem_path || !sig_out)
        return NEB_SIG_ERROR;

    /* Load private key from PEM */
    kf = fopen(privkey_pem_path, "r");
    if (!kf) return NEB_SIG_ERROR;
    pkey = PEM_read_PrivateKey(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) return NEB_SIG_ERROR;

    /* Extract public key DER for key_id computation */
    {
        unsigned char *pubkey_ptr = NULL;
        pubkey_der_len = i2d_PUBKEY(pkey, &pubkey_ptr);
        if (pubkey_der_len <= 0 || !pubkey_ptr) {
            EVP_PKEY_free(pkey);
            return NEB_SIG_ERROR;
        }
        if ((size_t)pubkey_der_len > sizeof(pubkey_der)) {
            OPENSSL_cleanse(pubkey_ptr, (size_t)pubkey_der_len);
            OPENSSL_free(pubkey_ptr);
            EVP_PKEY_free(pkey);
            return NEB_SIG_ERROR;
        }
        memcpy(pubkey_der, pubkey_ptr, (size_t)pubkey_der_len);
        OPENSSL_cleanse(pubkey_ptr, (size_t)pubkey_der_len);
        OPENSSL_free(pubkey_ptr);
    }

    neb_compute_key_id(pubkey_der, (size_t)pubkey_der_len, key_id);

    /* Compute data hash */
    neb_internal_sha256(data, data_len, data_hash);

    /* Populate sig block */
    memset(sig_out, 0, sizeof(NEB_SIG_BLOCK));
    sig_out->algorithm        = NEB_SIG_ALG_ECDSA_P384;
    sig_out->key_version      = key_version;
    sig_out->security_version = security_version;
    memcpy(sig_out->key_id, key_id, NEB_KEY_ID_SIZE);
    sig_out->timestamp        = (uint64_t)time(NULL);
    lifetime = max_lifetime;
    if (lifetime == 0) lifetime = NEB_SIG_MAX_LIFETIME_DEFAULT;
    sig_out->expiration = sig_out->timestamp + lifetime;
    sig_out->flags         = flags;
    sig_out->commit_marker = NEB_SIG_COMMIT_MARKER;
    memcpy(sig_out->data_hash, data_hash, 32);

    /* Compute metadata hash */
    neb_compute_metadata_hash(sig_out, meta_hash);

    /* Sign with ECDSA P-384 (SHA-384 digest) */
    mdctx = EVP_MD_CTX_new();
    if (!mdctx) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    if (EVP_DigestSignInit(mdctx, NULL, EVP_sha384(), NULL, pkey) <= 0 ||
        EVP_DigestSign(mdctx, sig_buf, &sig_len, meta_hash, sizeof(meta_hash)) <= 0)
    {
        EVP_MD_CTX_free(mdctx);
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(pkey);

    /* Store DER-encoded signature in sig block (up to 96 bytes) */
    if (sig_len > NEB_ECDSA_P384_SIG_MAX_SIZE) {
        return NEB_SIG_ERROR;
    }
    memcpy(sig_out->signature, sig_buf, sig_len);

    return 0;
}

/* ================================================================
 * neb_verify_signature_ecdsa_p384
 *
 * ECDSA P-384 verification. Takes a PEM public key file path.
 * ================================================================ */

int neb_verify_signature_ecdsa_p384(
    const uint8_t *data, size_t data_len,
    const NEB_SIG_BLOCK *sig,
    const char *pubkey_pem_path,
    const uint8_t revoked_ids[][NEB_KEY_ID_SIZE],
    int revoked_count,
    uint16_t min_security_version,
    uint64_t max_sig_lifetime,
    uint64_t current_time)
{
    FILE *kf;
    EVP_PKEY *pkey = NULL;
    EVP_MD_CTX *mdctx = NULL;
    uint8_t computed_hash[32];
    uint8_t meta_hash[32];
    uint8_t computed_key_id[NEB_KEY_ID_SIZE];
    uint8_t pubkey_der[NEB_ECDSA_P384_PUBKEY_SIZE];
    long pubkey_der_len;
    uint64_t lifetime;
    int i;

    if (!data || data_len == 0 || !sig || !pubkey_pem_path)
        return NEB_SIG_ERROR;

    /* Load public key from PEM */
    kf = fopen(pubkey_pem_path, "r");
    if (!kf) return NEB_SIG_ERROR;
    pkey = PEM_read_PUBKEY(kf, NULL, NULL, NULL);
    fclose(kf);
    if (!pkey) return NEB_SIG_ERROR;

    /* Extract DER for key_id */
    {
        unsigned char *pubkey_ptr = NULL;
        pubkey_der_len = i2d_PUBKEY(pkey, &pubkey_ptr);
        if (pubkey_der_len <= 0 || !pubkey_ptr) {
            EVP_PKEY_free(pkey);
            return NEB_SIG_ERROR;
        }
        if ((size_t)pubkey_der_len > sizeof(pubkey_der)) {
            OPENSSL_cleanse(pubkey_ptr, (size_t)pubkey_der_len);
            OPENSSL_free(pubkey_ptr);
            EVP_PKEY_free(pkey);
            return NEB_SIG_ERROR;
        }
        memcpy(pubkey_der, pubkey_ptr, (size_t)pubkey_der_len);
        OPENSSL_cleanse(pubkey_ptr, (size_t)pubkey_der_len);
        OPENSSL_free(pubkey_ptr);
    }

    /* 1. Check commit marker */
    if (sig->commit_marker != NEB_SIG_COMMIT_MARKER) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_BAD_COMMIT;
    }

    /* 2. Check algorithm */
    if (sig->algorithm != NEB_SIG_ALG_ECDSA_P384) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_BAD_ALGORITHM;
    }

    /* 3. Compute data hash and verify */
    neb_internal_sha256(data, data_len, computed_hash);
    if (neb_consttime_memcmp(sig->data_hash, computed_hash, 32) != 0) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_BAD_CHECKSUM;
    }

    /* 4. Verify key_id */
    neb_compute_key_id(pubkey_der, (size_t)pubkey_der_len, computed_key_id);
    if (neb_consttime_memcmp(sig->key_id, computed_key_id, NEB_KEY_ID_SIZE) != 0) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_KEY_UNTRUSTED;
    }

    /* 5. Check revocation */
    if (revoked_ids && revoked_count > 0) {
        for (i = 0; i < revoked_count; i++) {
            if (neb_consttime_memcmp(revoked_ids[i], sig->key_id, NEB_KEY_ID_SIZE) == 0) {
                EVP_PKEY_free(pkey);
                return NEB_SIG_KEY_REVOKED;
            }
        }
    }

    if (sig->flags & NEB_SIG_FLAG_REVOKED) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_KEY_REVOKED;
    }

    /* 6. Check expiration */
    if (sig->expiration != 0 && current_time > sig->expiration) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_SIG_EXPIRED;
    }

    /* 7. Check max lifetime */
    lifetime = max_sig_lifetime;
    if (lifetime == 0) lifetime = NEB_SIG_MAX_LIFETIME_DEFAULT;
    if (current_time > sig->timestamp + lifetime) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_MAX_LIFETIME;
    }

    /* 8. Anti-rollback */
    if (sig->security_version < min_security_version) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ROLLBACK;
    }

    /* 9. Compute metadata hash and verify ECDSA signature */
    neb_compute_metadata_hash(sig, meta_hash);

    mdctx = EVP_MD_CTX_new();
    if (!mdctx) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    /* Find actual DER signature length */
    const uint8_t *sig_ptr = sig->signature;
    long sig_len = NEB_ECDSA_P384_SIG_MAX_SIZE;
    if (sig_len > 0 && sig_ptr[0] == 0x30) {
        sig_len = sig_ptr[1] + 2;
    }

    if (EVP_DigestVerifyInit(mdctx, NULL, EVP_sha384(), NULL, pkey) <= 0 ||
        EVP_DigestVerify(mdctx, sig_ptr, sig_len, meta_hash, sizeof(meta_hash)) <= 0)
    {
        EVP_MD_CTX_free(mdctx);
        EVP_PKEY_free(pkey);
        return NEB_SIG_BAD_SIGNATURE;
    }

    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(pkey);
    return NEB_SIG_OK;
}

/* ================================================================
 * Forward-Secure Signing
 *
 * Implements Bellare-Yee forward-secure signing:
 *   1. Derive signing_key = HKDF-SHA256(master_key, counter)
 *   2. Sign with signing_key
 *   3. Evolve master_key = SHA-256(master_key)
 *   4. Erase signing_key
 *   5. Increment counter
 * ================================================================ */

void neb_forward_secure_init(
    NEB_FORWARD_SECURE_STATE *state,
    const uint8_t seed[32],
    uint32_t max_signatures)
{
    if (!state || !seed) return;
    memcpy(state->master_key, seed, 32);
    state->sign_count = 0;
    state->max_signatures = max_signatures;
    state->initialized = 1;
}

int neb_forward_secure_save(
    const NEB_FORWARD_SECURE_STATE *state,
    uint8_t *out, size_t max_size)
{
    if (!state || !out || max_size < 44) return -1;
    memcpy(out, state->master_key, 32);
    memcpy(out + 32, &state->sign_count, 4);
    memcpy(out + 36, &state->max_signatures, 4);
    out[40] = state->initialized;
    memset(out + 41, 0, 3); /* pad */
    return 0;
}

int neb_forward_secure_load(
    NEB_FORWARD_SECURE_STATE *state,
    const uint8_t *data, size_t data_size)
{
    if (!state || !data || data_size < 44) return -1;
    memcpy(state->master_key, data, 32);
    memcpy(&state->sign_count, data + 32, 4);
    memcpy(&state->max_signatures, data + 36, 4);
    state->initialized = data[40];
    return 0;
}

int neb_sign_data_forward_secure(
    const uint8_t *data, size_t data_len,
    NEB_FORWARD_SECURE_STATE *state,
    uint16_t key_version,
    uint16_t security_version,
    uint64_t max_lifetime,
    uint16_t flags,
    NEB_SIG_BLOCK *sig_out)
{
    uint8_t signing_key[32];
    uint8_t counter_be[4];
    uint8_t new_master[32];
    uint8_t key_id[NEB_KEY_ID_SIZE];
    int rc;

    if (!data || data_len == 0 || !state || !sig_out)
        return NEB_SIG_ERROR;

    if (!state->initialized)
        return NEB_SIG_ERROR;

    if (state->sign_count >= state->max_signatures)
        return NEB_SIG_ERROR;

    /* 1. Derive per-signature key: signing_key = HKDF(master_key, counter) */
    counter_be[0] = (state->sign_count >> 24) & 0xFF;
    counter_be[1] = (state->sign_count >> 16) & 0xFF;
    counter_be[2] = (state->sign_count >> 8) & 0xFF;
    counter_be[3] = state->sign_count & 0xFF;

    if (neb_hkdf_sha256(state->master_key, 32,
                        (const uint8_t *)"neb-fs-sign", 11,
                        counter_be, 4,
                        signing_key, 32) != 0) {
        return NEB_SIG_ERROR;
    }

    /* 2. Compute key_id from the derived signing key's public counterpart.
     *    For Ed25519, we derive the public key from the signing key. */
    {
        EVP_PKEY *pkey = EVP_PKEY_new_raw_private_key(
            EVP_PKEY_ED25519, NULL, signing_key, 32);
        if (!pkey) {
            neb_secure_zeroize(signing_key, 32);
            return NEB_SIG_ERROR;
        }
        uint8_t pubkey[32];
        size_t pubkey_len = 32;
        if (EVP_PKEY_get_raw_public_key(pkey, pubkey, &pubkey_len) <= 0) {
            EVP_PKEY_free(pkey);
            neb_secure_zeroize(signing_key, 32);
            return NEB_SIG_ERROR;
        }
        EVP_PKEY_free(pkey);
        neb_compute_key_id(pubkey, pubkey_len, key_id);
    }

    /* 3. Sign using the derived key */
    rc = neb_sign_data(data, data_len,
                       signing_key, 32,
                       key_version, security_version,
                       max_lifetime,
                       flags | NEB_SIG_FLAG_FORWARD_SECURE,
                       sig_out);

    /* Erase signing key immediately */
    neb_secure_zeroize(signing_key, 32);

    if (rc != 0) return rc;

    /* 4. Evolve master_key: master_key = SHA-256(master_key) */
    memcpy(new_master, state->master_key, 32);
    neb_internal_sha256(new_master, 32, state->master_key);
    neb_secure_zeroize(new_master, 32);

    /* 5. Increment counter */
    state->sign_count++;

    return 0;
}

/* ================================================================
 * neb_verify_signature
 *
 * Verification order:
 *   1. Commit marker
 *   2. Algorithm
 *   3. Data hash match
 *   4. Key ID match
 *   5. Revocation status
 *   6. Signature expiration
 *   7. Maximum lifetime
 *   8. Security version (anti-rollback)
 *   9. Cryptographic verification (metadata-covered signature)
 * ================================================================ */

int neb_verify_signature(
    const uint8_t *data, size_t data_len,
    const NEB_SIG_BLOCK *sig,
    const uint8_t *public_key, size_t pubkey_len,
    const uint8_t revoked_ids[][NEB_KEY_ID_SIZE],
    int revoked_count,
    uint16_t min_security_version,
    uint64_t max_sig_lifetime,
    uint64_t current_time)
{
    EVP_MD_CTX *mdctx = NULL;
    EVP_PKEY *pkey = NULL;
    uint8_t computed_hash[32];
    uint8_t meta_hash[32];
    uint8_t computed_key_id[NEB_KEY_ID_SIZE];
    uint64_t lifetime;
    int i;

    if (!data || data_len == 0 || !sig || !public_key) {
        return NEB_SIG_ERROR;
    }

    if (pubkey_len != 32) {
        return NEB_SIG_ERROR;
    }

    /* 1. Check commit marker */
    if (sig->commit_marker != NEB_SIG_COMMIT_MARKER) {
        return NEB_SIG_BAD_COMMIT;
    }

    /* 2. Check algorithm */
    if (sig->algorithm != NEB_SIG_ALG_ED25519 &&
        sig->algorithm != NEB_SIG_ALG_ECDSA_P384) {
        return NEB_SIG_BAD_ALGORITHM;
    }

    /* 3. Compute data hash and verify match (constant-time) */
    neb_internal_sha256(data, data_len, computed_hash);
    if (neb_consttime_memcmp(sig->data_hash, computed_hash, 32) != 0) {
        return NEB_SIG_BAD_CHECKSUM;
    }

    /* 4. Compute key_id and verify match (constant-time) */
    neb_compute_key_id(public_key, pubkey_len, computed_key_id);
    if (neb_consttime_memcmp(sig->key_id, computed_key_id, NEB_KEY_ID_SIZE) != 0) {
        return NEB_SIG_KEY_UNTRUSTED;
    }

    /* 5. Check revocation (constant-time comparison) */
    if (revoked_ids && revoked_count > 0) {
        for (i = 0; i < revoked_count; i++) {
            if (neb_consttime_memcmp(revoked_ids[i], sig->key_id, NEB_KEY_ID_SIZE) == 0) {
                return NEB_SIG_KEY_REVOKED;
            }
        }
    }

    if (sig->flags & NEB_SIG_FLAG_REVOKED) {
        return NEB_SIG_KEY_REVOKED;
    }

    /* 6. Check signature expiration */
    if (sig->expiration != 0 && current_time > sig->expiration) {
        return NEB_SIG_SIG_EXPIRED;
    }

    /* 7. Check maximum signature lifetime */
    lifetime = max_sig_lifetime;
    if (lifetime == 0) lifetime = NEB_SIG_MAX_LIFETIME_DEFAULT;
    if (current_time > sig->timestamp + lifetime) {
        return NEB_SIG_MAX_LIFETIME;
    }

    /* 8. Anti-rollback */
    if (sig->security_version < min_security_version) {
        return NEB_SIG_ROLLBACK;
    }

    /* 9. Compute metadata hash (same as signing) */
    neb_compute_metadata_hash(sig, meta_hash);

    /* 10. Import public key and verify signature */
    if (sig->algorithm == NEB_SIG_ALG_ED25519) {
        pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, public_key, pubkey_len);
    } else {
        /* ECDSA P-384: public_key is the full SubjectPublicKeyInfo (97 bytes) */
        const uint8_t *p = public_key;
        pkey = d2i_PUBKEY(NULL, &p, (long)pubkey_len);
    }

    if (!pkey) {
        return NEB_SIG_ERROR;
    }

    mdctx = EVP_MD_CTX_new();
    if (!mdctx) {
        EVP_PKEY_free(pkey);
        return NEB_SIG_ERROR;
    }

    if (sig->algorithm == NEB_SIG_ALG_ED25519) {
        /* Ed25519: signature is raw 64 bytes */
        if (EVP_DigestVerifyInit(mdctx, NULL, NULL, NULL, pkey) <= 0 ||
            EVP_DigestVerify(mdctx, sig->signature, 64, meta_hash, sizeof(meta_hash)) <= 0)
        {
            EVP_MD_CTX_free(mdctx);
            EVP_PKEY_free(pkey);
            return NEB_SIG_BAD_SIGNATURE;
        }
    } else {
        /* ECDSA P-384: signature is DER-encoded in first ~96 bytes of signature field */
        const uint8_t *sig_ptr = sig->signature;
        long sig_len = NEB_ECDSA_P384_SIG_MAX_SIZE;
        /* Find actual DER length */
        if (sig_len > 0 && sig_ptr[0] == 0x30) {
            sig_len = sig_ptr[1] + 2;
        }
        if (EVP_DigestVerifyInit(mdctx, NULL, NULL, NULL, pkey) <= 0 ||
            EVP_DigestVerify(mdctx, sig_ptr, sig_len, meta_hash, sizeof(meta_hash)) <= 0)
        {
            EVP_MD_CTX_free(mdctx);
            EVP_PKEY_free(pkey);
            return NEB_SIG_BAD_SIGNATURE;
        }
    }

    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(pkey);

    return NEB_SIG_OK;
}

/* ================================================================
 * neb_sig_block_validate - Structural validation only
 * ================================================================ */

int neb_sig_block_validate(const NEB_SIG_BLOCK *sig)
{
    int i, all_zero;

    if (!sig) return NEB_SIG_ERROR;

    if (sig->commit_marker != NEB_SIG_COMMIT_MARKER) return NEB_SIG_BAD_COMMIT;
    if (sig->algorithm != NEB_SIG_ALG_ED25519 &&
        sig->algorithm != NEB_SIG_ALG_ECDSA_P384) return NEB_SIG_BAD_ALGORITHM;

    /* reserved must be zero */
    if (sig->reserved != 0) return NEB_SIG_ERROR;
    for (i = 0; i < 24; i++) {
        if (sig->reserved2[i] != 0) return NEB_SIG_ERROR;
    }

    /* data_hash must not be all zeros */
    all_zero = 1;
    for (i = 0; i < 32; i++) {
        if (sig->data_hash[i] != 0) { all_zero = 0; break; }
    }
    if (all_zero) return NEB_SIG_ERROR;

    /* key_id must not be all zeros */
    all_zero = 1;
    for (i = 0; i < NEB_KEY_ID_SIZE; i++) {
        if (sig->key_id[i] != 0) { all_zero = 0; break; }
    }
    if (all_zero) return NEB_SIG_ERROR;

    /* signature must not be all zeros */
    all_zero = 1;
    for (i = 0; i < 64; i++) {
        if (sig->signature[i] != 0) { all_zero = 0; break; }
    }
    if (all_zero) return NEB_SIG_NOT_SIGNED;

    return 0;
}

/* ================================================================
 * neb_sig_result_str
 * ================================================================ */

const char *neb_sig_result_str(NEB_SIG_RESULT result)
{
    switch (result) {
        case NEB_SIG_OK:               return "Signature valid";
        case NEB_SIG_ERROR:            return "Internal error";
        case NEB_SIG_BAD_COMMIT:       return "Missing NEBS commit marker";
        case NEB_SIG_BAD_ALGORITHM:    return "Unknown signing algorithm";
        case NEB_SIG_BAD_CHECKSUM:     return "Data hash mismatch (data tampered)";
        case NEB_SIG_KEY_REVOKED:      return "Signing key is revoked";
        case NEB_SIG_KEY_UNTRUSTED:    return "Key not in trusted table";
        case NEB_SIG_KEY_EXPIRED:      return "Key past expiration";
        case NEB_SIG_SIG_EXPIRED:      return "Signature past expiration";
        case NEB_SIG_ROLLBACK:         return "Security version rollback detected";
        case NEB_SIG_BAD_SIGNATURE:    return "Cryptographic signature verification failed";
        case NEB_SIG_NOT_SIGNED:       return "No signature present";
        case NEB_SIG_TAMPERED:         return "Data modified after signing";
        case NEB_SIG_VERSION_MISMATCH: return "Key version mismatch";
        case NEB_SIG_MAX_LIFETIME:     return "Signature exceeds maximum lifetime";
        default:                       return "Unknown result code";
    }
}

/* ================================================================
 * FIPS Mode Initialization
 *
 * Attempts to enable OpenSSL FIPS provider if available.
 * Falls back to non-FIPS mode gracefully.
 * Should be called once at module startup.
 * ================================================================ */

int neb_fips_init(void)
{
    OSSL_PROVIDER *fips = NULL;
    OSSL_PROVIDER *defprov = NULL;

    /* Try to load FIPS provider (may not be available) */
    fips = OSSL_PROVIDER_load(NULL, "fips");
    if (fips) {
        defprov = OSSL_PROVIDER_load(NULL, "default");
        if (!defprov) {
            OSSL_PROVIDER_unload(fips);
            return -1;
        }
        /* Run FIPS self-tests */
        if (!OSSL_PROVIDER_self_test(fips)) {
            OSSL_PROVIDER_unload(defprov);
            OSSL_PROVIDER_unload(fips);
            return -1;
        }
        return 0; /* FIPS mode active */
    }

    /* FIPS provider not available — run our own KAT tests */
    return neb_fips_self_test();
}

/* ================================================================
 * FIPS Self-Tests (Known Answer Tests)
 * ================================================================ */

int neb_fips_self_test(void)
{
    /* SHA-256 KAT: SHA-256("") = e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 */
    {
        uint8_t hash[32];
        const uint8_t expected[32] = {
            0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14,
            0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
            0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c,
            0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55
        };
        neb_internal_sha256("", 0, hash);
        if (neb_consttime_memcmp(hash, expected, 32) != 0) return -1;
    }

    /* SHA-256 KAT: SHA-256("abc") */
    {
        uint8_t hash[32];
        const uint8_t expected[32] = {
            0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
            0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
            0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
            0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
        };
        neb_internal_sha256("abc", 3, hash);
        if (neb_consttime_memcmp(hash, expected, 32) != 0) return -1;
    }

    /* HKDF-SHA256 KAT (RFC 5869 Test Case 1) */
    {
        uint8_t ikm[22] = {
            0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
            0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
            0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b
        };
        uint8_t salt[13] = {
            0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
            0x08, 0x09, 0x0a, 0x0b, 0x0c
        };
        uint8_t info[10] = {
            0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
            0xf8, 0xf9
        };
        uint8_t okm[42];
        const uint8_t expected[42] = {
            0x3c, 0xb2, 0x5f, 0x25, 0xfa, 0xac, 0xd5, 0x7a,
            0x90, 0x43, 0x4f, 0x64, 0xd0, 0x36, 0x2f, 0x2a,
            0x2d, 0x2d, 0x0a, 0x90, 0xcf, 0x1a, 0x5a, 0x4c,
            0x5d, 0xb0, 0x2d, 0x56, 0xec, 0xc4, 0xc5, 0xbf,
            0x34, 0x00, 0x72, 0x08, 0xd5, 0xb8, 0x87, 0x18,
            0x58, 0x65
        };
        if (neb_hkdf_sha256(ikm, 22, salt, 13, info, 10, okm, 42) != 0) return -1;
        if (neb_consttime_memcmp(okm, expected, 42) != 0) return -1;
    }

    return 0;
}
