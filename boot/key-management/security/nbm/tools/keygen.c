/*
 * keygen.c - Ed25519 signing-key generation for the .nbm format.
 *
 * Lives under boot/key-management/security/nbm/, beside the keys it
 * produces: keys are managed per file format, so this folder owns the
 * one Ed25519 pair that every .nbm is signed with.  boot/nbm/tools
 * holds no key material and no keygen code - nbm-sign links this
 * object and exposes it as `-keygen`.
 */

#include "keygen.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>   /* chmod() */
#include <unistd.h>     /* unlink() */

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>


/*
 * Generate <basename>.priv.pem (0600) + <basename>.pub.pem and print
 * the raw public key so it can be compared with the bootloader's
 * baked-in trust anchor (TRUSTED_PUBKEY).
 */
int
nbmsign_keygen(const char *basename)
{
    if (basename == NULL) {
        return 1;
    }

    return neb_pem_generate_keypair(basename) == 0 ? 0 : 1;
}


static void
print_errors(const char *what)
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


static int
build_key_paths(const char *basename, char *priv, size_t priv_len,
                char *pub, size_t pub_len)
{
    int n;

    n = snprintf(priv, priv_len, "%s.priv.pem", basename);
    if (n < 0 || (size_t)n >= priv_len) {
        fprintf(stderr, "error: key path too long: '%s'\n", basename);
        return -1;
    }

    n = snprintf(pub, pub_len, "%s.pub.pem", basename);
    if (n < 0 || (size_t)n >= pub_len) {
        fprintf(stderr, "error: key path too long: '%s'\n", basename);
        return -1;
    }

    return 0;
}


int
neb_pem_generate_keypair(const char *basename)
{
    char priv_path[512];
    char pub_path[512];
    EVP_PKEY_CTX *kctx = NULL;
    EVP_PKEY *pkey = NULL;
    FILE *kf = NULL;
    uint8_t raw_pub[32];
    size_t raw_len = sizeof(raw_pub);
    int rc = -1;
    int i;

    if (basename == NULL) {
        return -1;
    }

    if (build_key_paths(basename, priv_path, sizeof(priv_path),
                        pub_path, sizeof(pub_path)) != 0) {
        return -1;
    }

    kctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, NULL);
    if (kctx == NULL || EVP_PKEY_keygen_init(kctx) <= 0 ||
        EVP_PKEY_keygen(kctx, &pkey) <= 0 || pkey == NULL) {
        print_errors("Ed25519 key generation failed");
        goto out;
    }

    /* Private key: 0600, never world-readable. */
    kf = fopen(priv_path, "w");
    if (kf == NULL) {
        fprintf(stderr, "error: cannot create '%s'\n", priv_path);
        goto out;
    }
    if (PEM_write_PrivateKey(kf, pkey, NULL, NULL, 0, NULL, NULL) != 1) {
        print_errors("cannot write private key");
        fclose(kf);
        kf = NULL;
        unlink(priv_path);
        goto out;
    }
    fclose(kf);
    kf = NULL;
    if (chmod(priv_path, S_IRUSR | S_IWUSR) != 0) {
        fprintf(stderr, "error: cannot restrict permissions on '%s'\n",
                priv_path);
        unlink(priv_path);
        goto out;
    }

    /* Public key: 0644. */
    kf = fopen(pub_path, "w");
    if (kf == NULL) {
        fprintf(stderr, "error: cannot create '%s'\n", pub_path);
        unlink(priv_path);
        goto out;
    }
    if (PEM_write_PUBKEY(kf, pkey) != 1) {
        print_errors("cannot write public key");
        fclose(kf);
        kf = NULL;
        unlink(priv_path);
        unlink(pub_path);
        goto out;
    }
    fclose(kf);
    kf = NULL;

    if (EVP_PKEY_get_raw_public_key(pkey, raw_pub, &raw_len) != 1 ||
        raw_len != 32) {
        print_errors("cannot extract public key");
        unlink(priv_path);
        unlink(pub_path);
        goto out;
    }

    printf("generated ed25519 key pair:\n");
    printf("  private: %s (mode 0600)\n", priv_path);
    printf("  public : %s\n", pub_path);
    printf("  pubkey : ");
    for (i = 0; i < 32; i++) {
        printf("%02x", raw_pub[i]);
    }
    printf("\n");
    printf("note: the bootloader only trusts its embedded TRUSTED_PUBKEY;\n"
           "      a new key pair is honoured only after you re-anchor it\n"
           "      in boot/nbm/security/src/neb_verify.c.\n");

    rc = 0;

out:
    if (kf != NULL) {
        fclose(kf);
    }
    if (pkey != NULL) {
        EVP_PKEY_free(pkey);
    }
    if (kctx != NULL) {
        EVP_PKEY_CTX_free(kctx);
    }
    return rc;
}
