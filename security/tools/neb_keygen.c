/*
 * neb_keygen.c - Keypair Generation Tool
 *
 * Generates an Ed25519 key pair for signing/verification.
 * Outputs PEM files for the sign and verify tools.
 *
 * Default output (no -out): SECURITY_DIR/keys/signing.{priv,pub}.pem
 *
 * Usage:
 *   neb_keygen                  (deploys to security/keys/)
 *   neb_keygen -out <basename>  (custom location)
 *
 * Nebulon Security Module v2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <sys/stat.h>
#include <libgen.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>

/* Default key location: security/keys/signing.* */
#ifndef SECURITY_DIR
#define SECURITY_DIR "/home/ahansantra09/Nebulon-OS/security"
#endif
#define DEFAULT_KEY_BASE SECURITY_DIR "/keys/signing"


static void
print_openssl_errors(void)
{
    unsigned long err;
    while ((err = ERR_get_error()) != 0) {
        char buf[256];
        ERR_error_string_n(err, buf, sizeof(buf));
        fprintf(stderr, "  OpenSSL: %s\n", buf);
    }
}


static void
usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [-out <basename>]\n"
        "\n"
        "Generates an Ed25519 key pair for signing.\n"
        "\n"
        "Default: deploys to " SECURITY_DIR "/keys/signing.{priv,pub}.pem\n"
        "Custom:  -out <basename> writes <basename>.priv.pem and <basename>.pub.pem\n",
        prog);
}


int
main(int argc, char **argv)
{
    const char *basename = DEFAULT_KEY_BASE;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-out") == 0 && i + 1 < argc) {
            basename = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    /* Ensure keys/ directory exists */
    char dir_path[512];
    snprintf(dir_path, sizeof(dir_path), "%s", basename);
    /* Find last '/' to get directory part */
    char *last_slash = strrchr(dir_path, '/');
    if (last_slash) {
        *last_slash = '\0';
        mkdir(dir_path, 0700);
    }

    /* Generate Ed25519 key pair */
    EVP_PKEY_CTX *pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, NULL);
    if (!pctx) {
        fprintf(stderr, "Error: failed to create key context\n");
        print_openssl_errors();
        return 1;
    }

    EVP_PKEY *pkey = NULL;
    if (EVP_PKEY_keygen_init(pctx) <= 0 ||
        EVP_PKEY_keygen(pctx, &pkey) <= 0)
    {
        fprintf(stderr, "Error: Ed25519 key generation failed\n");
        print_openssl_errors();
        EVP_PKEY_CTX_free(pctx);
        return 1;
    }
    EVP_PKEY_CTX_free(pctx);

    /* Write private key PEM */
    char path[512];
    snprintf(path, sizeof(path), "%s.priv.pem", basename);
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "Error: cannot create '%s'\n", path);
        EVP_PKEY_free(pkey);
        return 1;
    }
    PEM_write_PrivateKey(f, pkey, NULL, NULL, 0, NULL, NULL);
    fclose(f);
    chmod(path, 0600);
    printf("Private key: %s\n", path);

    /* Write public key PEM */
    snprintf(path, sizeof(path), "%s.pub.pem", basename);
    f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "Error: cannot create '%s'\n", path);
        EVP_PKEY_free(pkey);
        return 1;
    }
    PEM_write_PUBKEY(f, pkey);
    fclose(f);
    printf("Public key:  %s\n", path);

    /* Compute and print key_id */
    size_t raw_len = 0;
    EVP_PKEY_get_raw_public_key(pkey, NULL, &raw_len);
    uint8_t *raw_pub = malloc(raw_len);
    EVP_PKEY_get_raw_public_key(pkey, raw_pub, &raw_len);

    uint8_t hash[32];
    unsigned int md_len = 32;
    EVP_Digest(raw_pub, raw_len, hash, &md_len, EVP_sha256(), NULL);

    printf("key_id:      ");
    for (int i = 0; i < 8; i++)
        printf("%02x", hash[i]);
    printf("\n");

    free(raw_pub);
    EVP_PKEY_free(pkey);
    return 0;
}
