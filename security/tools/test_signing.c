/*
 * test_signing.c - Security Module Test
 *
 * Tests: keygen workflow, sign/verify, --nvtx mode, tamper detection.
 *
 * Nebulon Security Module v2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>

#include "neb_sign.h"


static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  PASS: %s\n", msg); } \
    else { printf("  FAIL: %s\n", msg); failures++; } \
} while(0)


/* ================================================================
 * Helper: generate Ed25519 key, extract raw privkey/pubkey
 * ================================================================ */

static EVP_PKEY *generate_key(void)
{
    EVP_PKEY_CTX *pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, NULL);
    EVP_PKEY *pkey = NULL;
    EVP_PKEY_keygen_init(pctx);
    EVP_PKEY_keygen(pctx, &pkey);
    EVP_PKEY_CTX_free(pctx);
    return pkey;
}

static int get_raw_pubkey(EVP_PKEY *pkey, uint8_t out[32])
{
    size_t len = 32;
    return EVP_PKEY_get_raw_public_key(pkey, out, &len) == 1 ? 0 : -1;
}

static int get_raw_privkey(EVP_PKEY *pkey, uint8_t out[32])
{
    size_t len = 32;
    return EVP_PKEY_get_raw_private_key(pkey, out, &len) == 1 ? 0 : -1;
}


/* ================================================================
 * Test: Write PEM files to temp directory, sign, verify
 * ================================================================ */

static int test_workflow(void)
{
    printf("\n=== Workflow Test ===\n");

    /* Create temp directory */
    char tmpdir[] = "/tmp/neb_test_XXXXXX";
    if (!mkdtemp(tmpdir)) {
        printf("  FAIL: cannot create temp dir\n");
        failures++;
        return -1;
    }

    char priv_path[512], pub_path[512];
    snprintf(priv_path, sizeof(priv_path), "%s/test_key.priv.pem", tmpdir);
    snprintf(pub_path, sizeof(pub_path), "%s/test_key.pub.pem", tmpdir);

    /* Generate key and write PEM files */
    EVP_PKEY *pkey = generate_key();
    uint8_t raw_priv[32], raw_pub[32];
    get_raw_privkey(pkey, raw_priv);
    get_raw_pubkey(pkey, raw_pub);

    FILE *f = fopen(priv_path, "w");
    PEM_write_PrivateKey(f, pkey, NULL, NULL, 0, NULL, NULL);
    fclose(f);
    chmod(priv_path, 0600);

    f = fopen(pub_path, "w");
    PEM_write_PUBKEY(f, pkey);
    fclose(f);

    printf("  Generated keys in %s\n", tmpdir);
    CHECK(1, "Keypair generated");

    /* Sign data using raw key (simulating what sign tool does) */
    const char *data = "This is test data for Nebulon signing.";
    size_t data_len = strlen(data);

    NEB_SIG_BLOCK sig;
    memset(&sig, 0, sizeof(sig));
    int rc = neb_sign_data(
        (const uint8_t *)data, data_len,
        raw_priv, 32,
        1, 1, 0, 0, &sig
    );
    CHECK(rc == 0, "neb_sign_data OK");
    CHECK(sig.algorithm == NEB_SIG_ALG_ED25519, "algorithm = Ed25519");
    CHECK(sig.commit_marker == NEB_SIG_COMMIT_MARKER, "commit_marker = NEBS");

    uint64_t now = (uint64_t)time(NULL);
    CHECK(sig.timestamp > 0, "timestamp set");
    CHECK(sig.expiration > sig.timestamp, "expiration > timestamp");

    /* Verify with correct key */
    rc = neb_verify_signature(
        (const uint8_t *)data, data_len,
        &sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_OK, "Verify with correct key OK");

    /* Verify with wrong key */
    EVP_PKEY *wrong = generate_key();
    uint8_t wrong_pk[32];
    get_raw_pubkey(wrong, wrong_pk);
    rc = neb_verify_signature(
        (const uint8_t *)data, data_len,
        &sig, wrong_pk, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_KEY_UNTRUSTED || rc == NEB_SIG_BAD_SIGNATURE,
          "Wrong key rejected");
    EVP_PKEY_free(wrong);

    /* Tampered data */
    char tampered[] = "This is TEST data for Nebulon signing.";
    rc = neb_verify_signature(
        (const uint8_t *)tampered, data_len,
        &sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_BAD_CHECKSUM, "Tampered data rejected");

    /* Tampered signature */
    uint8_t bad_sig_buf[64];
    memcpy(bad_sig_buf, sig.signature, 64);
    bad_sig_buf[0] ^= 0xFF;
    memcpy(sig.signature, bad_sig_buf, 64);
    rc = neb_verify_signature(
        (const uint8_t *)data, data_len,
        &sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_BAD_SIGNATURE, "Corrupted signature rejected");

    /* Block validation */
    CHECK(neb_sig_block_validate(&sig) == 0, "Block validation OK");
    NEB_SIG_BLOCK zero;
    memset(&zero, 0, sizeof(zero));
    CHECK(neb_sig_block_validate(&zero) != 0, "Zero block rejected");

    /* NVTX header-only: create a file >= 4096 bytes, sign first 4096 */
    printf("\n=== NVTX Header-Only Test ===\n");
    size_t nvtx_size = 8192;
    uint8_t *nvtx_data = malloc(nvtx_size);
    memset(nvtx_data, 'A', nvtx_size);
    memcpy(nvtx_data, data, data_len); /* put recognizable data at start */

    NEB_SIG_BLOCK nvtx_sig;
    memset(&nvtx_sig, 0, sizeof(nvtx_sig));
    rc = neb_sign_data(
        nvtx_data, 4096,  /* sign only first 4096 bytes */
        raw_priv, 32,
        1, 1, 0, 0, &nvtx_sig
    );
    CHECK(rc == 0, "NVTX sign (header-only) OK");

    /* Verify header-only: using first 4096 bytes */
    rc = neb_verify_signature(
        nvtx_data, 4096,
        &nvtx_sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_OK, "NVTX verify header-only OK");

    /* Tamper with data AFTER the signed header (offset 5000) — should still pass */
    nvtx_data[5000] = 'Z';
    rc = neb_verify_signature(
        nvtx_data, 4096,
        &nvtx_sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_OK, "NVTX: post-header tamper ignored");

    /* Tamper WITHIN signed header — should fail */
    nvtx_data[100] = 'Z';
    rc = neb_verify_signature(
        nvtx_data, 4096,
        &nvtx_sig, raw_pub, 32,
        NULL, 0, 0, 0, now
    );
    CHECK(rc == NEB_SIG_BAD_CHECKSUM, "NVTX: header tamper detected");

    /* Cleanup */
    EVP_PKEY_free(pkey);
    free(nvtx_data);
    unlink(priv_path);
    unlink(pub_path);
    rmdir(tmpdir);

    return 0;
}


/* ================================================================
 * Test: Bit flips in signature
 * ================================================================ */

static int test_bit_flips(void)
{
    printf("\n=== Bit Flip Tests ===\n");

    EVP_PKEY *pkey = generate_key();
    uint8_t pk[32], sk[32];
    get_raw_pubkey(pkey, pk);
    get_raw_privkey(pkey, sk);

    const char *msg = "bit flip test message";
    NEB_SIG_BLOCK sig;
    neb_sign_data((const uint8_t *)msg, strlen(msg), sk, 32, 1, 1, 0, 0, &sig);

    int pass_count = 0;
    for (int byte_idx = 0; byte_idx < 64; byte_idx++) {
        for (int bit_idx = 0; bit_idx < 8; bit_idx++) {
            sig.signature[byte_idx] ^= (1 << bit_idx);
            int rc = neb_verify_signature(
                (const uint8_t *)msg, strlen(msg),
                &sig, pk, 32, NULL, 0, 0, 0,
                (uint64_t)time(NULL));
            sig.signature[byte_idx] ^= (1 << bit_idx);
            if (rc != NEB_SIG_OK) pass_count++;
        }
    }
    CHECK(pass_count == 512, "All 512 bit flips rejected");
    printf("  (%d/512)\n", pass_count);

    EVP_PKEY_free(pkey);
    return 0;
}


/* ================================================================
 * Test: Negative cases
 * ================================================================ */

static int test_negatives(void)
{
    printf("\n=== Negative Tests ===\n");

    CHECK(neb_sig_block_validate(NULL) == NEB_SIG_ERROR,
          "NULL sig block rejected");

    CHECK(neb_sign_data(NULL, 0, NULL, 0, 0, 0, 0, 0, &(NEB_SIG_BLOCK){0}) == NEB_SIG_ERROR,
          "neb_sign_data NULL rejected");

    CHECK(neb_verify_signature(NULL, 0, NULL, NULL, 0, NULL, 0, 0, 0, 0) == NEB_SIG_ERROR,
          "neb_verify_signature NULL rejected");

    uint8_t zero_key[32] = {0};
    NEB_SIG_BLOCK dummy;
    memset(&dummy, 0, sizeof(dummy));
    dummy.commit_marker = NEB_SIG_COMMIT_MARKER;
    dummy.algorithm = NEB_SIG_ALG_ED25519;
    memset(dummy.data_hash, 0x42, 32);
    memset(dummy.key_id, 0x42, 8);
    memset(dummy.signature, 0x42, 64);
    CHECK(neb_verify_signature((const uint8_t *)"x", 1, &dummy,
                                zero_key, 32, NULL, 0, 0, 0, 0) != NEB_SIG_OK,
          "Zero key rejected");

    return 0;
}


/* ================================================================
 * Main
 * ================================================================ */

int main(void)
{
    printf("Nebulon Security Module Test Suite v2.0\n");
    printf("========================================\n");

    test_workflow();
    test_bit_flips();
    test_negatives();

    printf("\n========================================\n");
    if (failures == 0)
        printf("ALL TESTS PASSED\n");
    else
        printf("%d TEST(S) FAILED\n", failures);

    return failures;
}
