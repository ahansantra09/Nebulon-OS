/*
 * pemkey.c - Ed25519 PEM key loading for the NBM host tools.
 *
 * See pemkey.h.  Everything here is host-side only: the boot chain
 * verifies raw 32-byte keys, never PEM, so PEM loading lives with the
 * tools that read them.  Key *generation* lives beside the key files
 * themselves, in boot/key-management/security/nbm/tools/keygen.c.
 */

#include "pemkey.h"

#include <stdio.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>


void
neb_pem_print_errors(const char *what)
{
    unsigned long err;

    if (what != NULL) {
        fprintf(stderr, "error: %s\n", what);
    }

    while ((err = ERR_get_error()) != 0) {
        char buf[256];

        ERR_error_string_n(err, buf, sizeof(buf));
        fprintf(stderr, "  openssl: %s\n", buf);
    }
}


static EVP_PKEY *
load_private_pkey(const char *path)
{
    FILE *kf;
    EVP_PKEY *pkey;

    kf = fopen(path, "r");
    if (kf == NULL) {
        fprintf(stderr, "error: cannot open private key '%s'\n", path);
        return NULL;
    }

    pkey = PEM_read_PrivateKey(kf, NULL, NULL, NULL);
    fclose(kf);

    if (pkey == NULL) {
        neb_pem_print_errors(path);
        return NULL;
    }

    if (EVP_PKEY_id(pkey) != EVP_PKEY_ED25519) {
        fprintf(stderr, "error: '%s' is not an Ed25519 private key\n", path);
        EVP_PKEY_free(pkey);
        return NULL;
    }

    return pkey;
}


int
neb_pem_load_privkey(const char *path, uint8_t raw_out[32])
{
    EVP_PKEY *pkey;
    size_t len = 0;
    int rc = -1;

    if (path == NULL || raw_out == NULL) {
        return -1;
    }

    pkey = load_private_pkey(path);
    if (pkey == NULL) {
        return -1;
    }

    if (EVP_PKEY_get_raw_private_key(pkey, NULL, &len) != 1 || len != 32) {
        neb_pem_print_errors("cannot size Ed25519 private key");
        goto out;
    }

    if (EVP_PKEY_get_raw_private_key(pkey, raw_out, &len) != 1 || len != 32) {
        neb_pem_print_errors("cannot extract Ed25519 private key");
        goto out;
    }

    rc = 0;

out:
    EVP_PKEY_free(pkey);
    return rc;
}


int
neb_pem_load_pubkey(const char *path, uint8_t raw_out[32])
{
    FILE *kf;
    EVP_PKEY *pkey;
    size_t len = 0;
    int rc = -1;

    if (path == NULL || raw_out == NULL) {
        return -1;
    }

    kf = fopen(path, "r");
    if (kf == NULL) {
        fprintf(stderr, "error: cannot open public key '%s'\n", path);
        return -1;
    }

    pkey = PEM_read_PUBKEY(kf, NULL, NULL, NULL);
    fclose(kf);

    if (pkey == NULL) {
        neb_pem_print_errors(path);
        return -1;
    }

    if (EVP_PKEY_id(pkey) != EVP_PKEY_ED25519) {
        fprintf(stderr, "error: '%s' is not an Ed25519 public key\n", path);
        EVP_PKEY_free(pkey);
        return -1;
    }

    if (EVP_PKEY_get_raw_public_key(pkey, NULL, &len) != 1 || len != 32) {
        neb_pem_print_errors("cannot size Ed25519 public key");
        EVP_PKEY_free(pkey);
        return -1;
    }

    if (EVP_PKEY_get_raw_public_key(pkey, raw_out, &len) != 1 || len != 32) {
        neb_pem_print_errors("cannot extract Ed25519 public key");
        EVP_PKEY_free(pkey);
        return -1;
    }

    rc = 0;
    EVP_PKEY_free(pkey);
    return rc;
}
