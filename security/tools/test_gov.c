#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <time.h>

#include "neb_x509.h"
#include "neb_crl.h"
#include "neb_timestamp.h"
#include "neb_audit.h"

static int tests_run = 0;
static int tests_failed = 0;

#define ASSERT_EQ(a, b, msg) do { \
    tests_run++; \
    if ((a) != (b)) { \
        printf("  FAIL: %s (got %d, expected %d)\n", msg, (int)(a), (int)(b)); \
        tests_failed++; \
    } \
} while(0)

#define ASSERT_STR(a, b, msg) do { \
    tests_run++; \
    if (strcmp((a), (b)) != 0) { \
        printf("  FAIL: %s\n", msg); \
        tests_failed++; \
    } \
} while(0)

#define SECTION(name) printf("\n--- %s ---\n", name)

static const char *TMPDIR = "/tmp/neb_gov_test";

static void ensure_tmpdir(void)
{
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "mkdir -p %s", TMPDIR);
    system(cmd);
}

static void cleanup(void)
{
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", TMPDIR);
    system(cmd);
}

static void make_key_id(uint8_t *out, const char *str)
{
    memset(out, 0, 8);
    size_t len = strlen(str);
    if (len > 8) len = 8;
    memcpy(out, str, len);
}

/* ================================================================
 * X.509 Tests
 * ================================================================ */

static void test_x509_ca_generation(void)
{
    SECTION("X.509 CA Generation");
    char ca_key_path[256], ca_cert_path[256];
    snprintf(ca_key_path, sizeof(ca_key_path), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert_path, sizeof(ca_cert_path), "%s/ca_cert.pem", TMPDIR);

    int r = neb_x509_generate_ca("TestOrg", "TestCA", ca_key_path, ca_cert_path);
    ASSERT_EQ(r, NEB_X509_OK, "CA generation");
    if (r == NEB_X509_OK) {
        printf("  CA cert generated: %s\n", ca_cert_path);
    }
}

static void test_x509_cert_generation(void)
{
    SECTION("X.509 End-Entity Cert Generation");
    char ca_key[256], ca_cert[256], ee_key[256], ee_cert[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(ee_key, sizeof(ee_key), "%s/ee_key.pem", TMPDIR);
    snprintf(ee_cert, sizeof(ee_cert), "%s/ee_cert.pem", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);

    int r = neb_x509_generate_cert(
        ca_key, ca_cert, "TestOrg", "TestEE",
        ee_key, ee_cert, NEB_X509_PURPOSE_SIGNING | NEB_X509_PURPOSE_VERIFYING, 365
    );
    ASSERT_EQ(r, NEB_X509_OK, "EE cert generation");
    if (r == NEB_X509_OK) {
        printf("  EE cert generated: %s\n", ee_cert);
    }
}

static void test_x509_chain_validation(void)
{
    SECTION("X.509 Chain Validation");
    char ca_key[256], ca_cert[256], ee_key[256], ee_cert[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(ee_key, sizeof(ee_key), "%s/ee_key.pem", TMPDIR);
    snprintf(ee_cert, sizeof(ee_cert), "%s/ee_cert.pem", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);
    neb_x509_generate_cert(ca_key, ca_cert, "TestOrg", "TestEE", ee_key, ee_cert,
                           NEB_X509_PURPOSE_SIGNING | NEB_X509_PURPOSE_VERIFYING, 365);

    const char *anchors[] = { ca_cert };
    int r = neb_x509_validate_chain(ee_cert, anchors, 1);
    ASSERT_EQ(r, NEB_X509_OK, "Chain validation");

    r = neb_x509_validate_cert(ee_cert, ca_cert);
    ASSERT_EQ(r, NEB_X509_OK, "Single cert validation");
}

static void test_x509_info(void)
{
    SECTION("X.509 Certificate Info");
    char ca_key[256], ca_cert[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);

    NEB_X509_INFO info;
    int r = neb_x509_get_info(ca_cert, &info);
    ASSERT_EQ(r, NEB_X509_OK, "get_info");
    if (r == NEB_X509_OK) {
        printf("  Subject: %s\n", info.subject);
        printf("  Issuer:  %s\n", info.issuer);
        printf("  Is CA:    %d\n", info.is_ca);
    }
}

static void test_x509_validity(void)
{
    SECTION("X.509 Validity Check");
    char ca_key[256], ca_cert[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);

    int r = neb_x509_check_validity(ca_cert);
    ASSERT_EQ(r, NEB_X509_OK, "Validity check");
}

/* ================================================================
 * CRL Tests
 * ================================================================ */

static void test_crl_create(void)
{
    SECTION("CRL Creation");
    char ca_key[256], ca_cert[256], crl_path[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(crl_path, sizeof(crl_path), "%s/test.crl", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);

    int r = neb_crl_create(ca_cert, ca_key, crl_path, 365);
    ASSERT_EQ(r, NEB_CRL_OK, "CRL creation");
    if (r == NEB_CRL_OK) {
        printf("  CRL created: %s\n", crl_path);
    }
}

static void test_crl_revoke_and_check(void)
{
    SECTION("CRL Revocation and Check");
    char ca_key[256], ca_cert[256], crl_path[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(crl_path, sizeof(crl_path), "%s/test.crl", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);
    neb_crl_create(ca_cert, ca_key, crl_path, 365);

    uint8_t serial1[] = {0x00, 0x01};
    uint8_t serial2[] = {0x00, 0x02};

    int r = neb_crl_revoke(crl_path, ca_cert, ca_key,
                           serial1, sizeof(serial1),
                           NEB_CRL_KEY_COMPROMISE, 0);
    ASSERT_EQ(r, NEB_CRL_OK, "Revoke serial 1");

    r = neb_crl_revoke(crl_path, ca_cert, ca_key,
                       serial2, sizeof(serial2),
                       NEB_CRL_REASONAFFILIATION_CHANGED, 0);
    ASSERT_EQ(r, NEB_CRL_OK, "Revoke serial 2");

    r = neb_crl_check(crl_path, serial1, sizeof(serial1));
    ASSERT_EQ(r, NEB_CRL_ERR_REVOKED, "Check serial 1 revoked");

    r = neb_crl_check(crl_path, serial2, sizeof(serial2));
    ASSERT_EQ(r, NEB_CRL_ERR_REVOKED, "Check serial 2 revoked");

    uint8_t serial99[] = {0x00, 0x63};
    r = neb_crl_check(crl_path, serial99, sizeof(serial99));
    ASSERT_EQ(r, NEB_CRL_ERR_NOT_FOUND, "Check serial 99 not revoked");
}

static void test_crl_unrevoke(void)
{
    SECTION("CRL Unrevoke");
    char ca_key[256], ca_cert[256], crl_path[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(crl_path, sizeof(crl_path), "%s/test.crl", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);
    neb_crl_create(ca_cert, ca_key, crl_path, 365);

    uint8_t serial1[] = {0x00, 0x01};
    neb_crl_revoke(crl_path, ca_cert, ca_key,
                   serial1, sizeof(serial1), NEB_CRL_KEY_COMPROMISE, 0);

    int r = neb_crl_unrevoke(crl_path, ca_cert, ca_key,
                             serial1, sizeof(serial1));
    ASSERT_EQ(r, NEB_CRL_OK, "Unrevoke serial 1");

    r = neb_crl_check(crl_path, serial1, sizeof(serial1));
    ASSERT_EQ(r, NEB_CRL_ERR_NOT_FOUND, "Serial 1 no longer revoked");
}

static void test_crl_verify_signature(void)
{
    SECTION("CRL Signature Verification");
    char ca_key[256], ca_cert[256], crl_path[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(crl_path, sizeof(crl_path), "%s/test.crl", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);
    neb_crl_create(ca_cert, ca_key, crl_path, 365);

    int r = neb_crl_verify_signature(crl_path, ca_cert);
    ASSERT_EQ(r, NEB_CRL_OK, "CRL signature valid");
}

static void test_crl_info(void)
{
    SECTION("CRL Info");
    char ca_key[256], ca_cert[256], crl_path[256];
    snprintf(ca_key, sizeof(ca_key), "%s/ca_key.pem", TMPDIR);
    snprintf(ca_cert, sizeof(ca_cert), "%s/ca_cert.pem", TMPDIR);
    snprintf(crl_path, sizeof(crl_path), "%s/test.crl", TMPDIR);

    neb_x509_generate_ca("TestOrg", "TestCA", ca_key, ca_cert);
    neb_crl_create(ca_cert, ca_key, crl_path, 365);

    uint8_t serial1[] = {0x00, 0x01};
    neb_crl_revoke(crl_path, ca_cert, ca_key,
                   serial1, sizeof(serial1), NEB_CRL_KEY_COMPROMISE, 0);

    NEB_CRL_INFO info;
    int r = neb_crl_get_info(crl_path, &info);
    ASSERT_EQ(r, NEB_CRL_OK, "CRL get_info");
    if (r == NEB_CRL_OK) {
        printf("  Issuer: %s\n", info.issuer);
        printf("  Entries: %d\n", info.entry_count);
    }
}

/* ================================================================
 * Timestamp Tests
 * ================================================================ */

static void test_timestamp_create_verify(void)
{
    SECTION("Timestamp Create and Verify");
    char tsa_key[256], tsa_cert[256], token_path[256], data_path[256];
    snprintf(tsa_key, sizeof(tsa_key), "%s/tsa_key.pem", TMPDIR);
    snprintf(tsa_cert, sizeof(tsa_cert), "%s/tsa_cert.pem", TMPDIR);
    snprintf(token_path, sizeof(token_path), "%s/test.ts.bin", TMPDIR);
    snprintf(data_path, sizeof(data_path), "%s/test_data.bin", TMPDIR);

    FILE *f = fopen(data_path, "wb");
    assert(f);
    fwrite("Hello, Nebulon!", 1, 14, f);
    fclose(f);

    int r = neb_ts_generate_tsa_cert("Test TSA", tsa_cert, tsa_key, 365);
    ASSERT_EQ(r, NEB_TS_OK, "TSA cert generation");

    r = neb_ts_create_file(data_path, tsa_key, tsa_cert, token_path);
    ASSERT_EQ(r, NEB_TS_OK, "Timestamp creation");
    if (r == NEB_TS_OK) {
        printf("  Token written: %s\n", token_path);
    }

    r = neb_ts_verify_file(data_path, token_path, tsa_cert);
    ASSERT_EQ(r, NEB_TS_OK, "Timestamp verification");

    FILE *f2 = fopen(data_path, "wb");
    assert(f2);
    fwrite("Tampered data!", 1, 13, f2);
    fclose(f2);
    r = neb_ts_verify_file(data_path, token_path, tsa_cert);
    ASSERT_EQ(r, NEB_TS_ERR_SIGNATURE, "Tampered data detected");
}

static void test_timestamp_policy(void)
{
    SECTION("Timestamp Policy");
    NEB_TS_POLICY policy;
    neb_ts_get_policy(&policy);
    printf("  Default max data size:  %u bytes\n", policy.max_data_size);
    printf("  Default token lifetime: %u seconds\n", policy.token_lifetime);

    policy.token_lifetime = 7200;
    policy.max_data_size = 512 * 1024;
    neb_ts_set_policy(&policy);

    NEB_TS_POLICY check;
    neb_ts_get_policy(&check);
    ASSERT_EQ(check.token_lifetime, 7200, "Token lifetime updated");
    ASSERT_EQ(check.max_data_size, 512 * 1024, "Max data size updated");
}

static void test_timestamp_serialize(void)
{
    SECTION("Timestamp Serialization");
    NEB_TS_TOKEN tok;
    memset(&tok, 0, sizeof(tok));
    tok.timestamp_time = time(NULL);
    tok.tsa_cert_serial_len = 5;
    memcpy(tok.tsa_cert_serial, "\x00\x00\x00\x01\x02", 5);
    memcpy(tok.message_imprint, "\xaa\xbb\xcc\xdd", 4);
    tok.sig_len = 64;
    memset(tok.signature, 0x55, 64);
    memcpy(tok.tsa_cert_hash, "\x11\x22\x33\x44", 4);

    uint8_t buf[4096];
    int size = neb_ts_token_serialize(&tok, buf, sizeof(buf));
    ASSERT_EQ(size > 0, 1, "Serialize returns positive");
    printf("  Serialized: %d bytes\n", size);

    NEB_TS_TOKEN tok2;
    int r = neb_ts_token_deserialize(&tok2, buf, size);
    ASSERT_EQ(r, 0, "Deserialize succeeds");
    ASSERT_EQ(tok2.timestamp_time, tok.timestamp_time, "Timestamp round-trip");
    ASSERT_EQ(tok2.tsa_cert_serial_len, tok.tsa_cert_serial_len, "Serial len round-trip");
    ASSERT_EQ(tok2.sig_len, tok.sig_len, "Sig len round-trip");
}

/* ================================================================
 * Audit Trail Tests
 * ================================================================ */

static void test_audit_init_and_log(void)
{
    SECTION("Audit Init and Log");
    char log_path[256];
    snprintf(log_path, sizeof(log_path), "%s/audit.log", TMPDIR);

    NEB_AUDIT_STATE state;
    neb_audit_init(&state);

    uint8_t key_id[8];
    make_key_id(key_id, "key001");

    int r = neb_audit_log(&state, log_path, NEB_AUDIT_FILE_SIGNED,
                          key_id, NULL, 0, "Boot.nvtx signed");
    ASSERT_EQ(r, NEB_AUDIT_OK, "Audit log (sign)");

    r = neb_audit_log(&state, log_path, NEB_AUDIT_FILE_VERIFIED,
                      key_id, NULL, 0, "Boot.nvtx verified OK");
    ASSERT_EQ(r, NEB_AUDIT_OK, "Audit log (verify)");

    uint8_t key_id2[8];
    make_key_id(key_id2, "key002");

    r = neb_audit_log(&state, log_path, NEB_AUDIT_KEY_GENERATED,
                      key_id2, NULL, 0, "New key generated");
    ASSERT_EQ(r, NEB_AUDIT_OK, "Audit log (key gen)");

    printf("  Logged 3 entries\n");
}

static void test_audit_read_and_count(void)
{
    SECTION("Audit Read and Count");
    char log_path[256];
    snprintf(log_path, sizeof(log_path), "%s/audit_read.log", TMPDIR);

    NEB_AUDIT_STATE state;
    neb_audit_init(&state);

    uint8_t key_id[8];
    make_key_id(key_id, "key001");

    for (int i = 0; i < 10; i++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Entry %d", i);
        neb_audit_log(&state, log_path, NEB_AUDIT_FILE_SIGNED,
                      key_id, NULL, 0, msg);
    }

    int count = neb_audit_count(log_path);
    ASSERT_EQ(count, 10, "Audit count");
    printf("  Count: %d entries\n", count);

    NEB_AUDIT_ENTRY entries[10];
    int n = neb_audit_read(log_path, entries, 10);
    ASSERT_EQ(n, 10, "Audit read");
    printf("  Read: %d entries\n", n);
}

static void test_audit_verify(void)
{
    SECTION("Audit Verify (integrity)");
    char log_path[256];
    snprintf(log_path, sizeof(log_path), "%s/audit_verify.log", TMPDIR);

    NEB_AUDIT_STATE state;
    neb_audit_init(&state);

    uint8_t key_id[8];
    make_key_id(key_id, "key001");

    for (int i = 0; i < 5; i++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Event %d", i);
        neb_audit_log(&state, log_path, NEB_AUDIT_FILE_VERIFIED,
                      key_id, NULL, 0, msg);
    }

    int count = neb_audit_verify(log_path);
    ASSERT_EQ(count, 5, "Audit verify");
    printf("  Verified %d entries\n", count);
}

static void test_audit_export(void)
{
    SECTION("Audit Export");
    char log_path[256], export_path[256];
    snprintf(log_path, sizeof(log_path), "%s/audit_export.log", TMPDIR);
    snprintf(export_path, sizeof(export_path), "%s/audit_export.txt", TMPDIR);

    NEB_AUDIT_STATE state;
    neb_audit_init(&state);

    uint8_t key_id[8];
    make_key_id(key_id, "key001");

    neb_audit_log(&state, log_path, NEB_AUDIT_FILE_SIGNED,
                  key_id, NULL, 0, "Signed Boot.nvtx");
    neb_audit_log(&state, log_path, NEB_AUDIT_FILE_VERIFIED,
                  key_id, NULL, 0, "Verified OK");

    uint8_t key_id2[8];
    make_key_id(key_id2, "key002");

    neb_audit_log(&state, log_path, NEB_AUDIT_KEY_GENERATED,
                  key_id2, NULL, 0, "Key rotated");

    int r = neb_audit_export_text(log_path, export_path);
    ASSERT_EQ(r, NEB_AUDIT_OK, "Export to text");
    printf("  Exported to: %s\n", export_path);
}

static void test_audit_tamper_detection(void)
{
    SECTION("Audit Tamper Detection");
    char log_path[256];
    snprintf(log_path, sizeof(log_path), "%s/audit_tamper.log", TMPDIR);

    NEB_AUDIT_STATE state;
    neb_audit_init(&state);

    uint8_t key_id[8];
    make_key_id(key_id, "key001");

    neb_audit_log(&state, log_path, NEB_AUDIT_FILE_SIGNED,
                  key_id, NULL, 0, "Legit event");
    neb_audit_log(&state, log_path, NEB_AUDIT_FILE_VERIFIED,
                  key_id, NULL, 0, "Another legit event");

    int count = neb_audit_verify(log_path);
    ASSERT_EQ(count, 2, "Verify before tamper");

    FILE *f = fopen(log_path, "r+b");
    if (f) {
        fseek(f, NEB_AUDIT_ENTRY_SIZE + 50, SEEK_SET);
        uint8_t bit = 0xFF;
        fwrite(&bit, 1, 1, f);
        fclose(f);

        count = neb_audit_verify(log_path);
        ASSERT_EQ(count, -1, "Verify after tamper detects corruption");
    }
}

/* ================================================================
 * Main
 * ================================================================ */

int main(void)
{
    printf("================================================\n");
    printf("  Nebulon Gov-Grade Security Module Tests\n");
    printf("================================================\n");

    ensure_tmpdir();

    test_x509_ca_generation();
    test_x509_cert_generation();
    test_x509_chain_validation();
    test_x509_info();
    test_x509_validity();

    test_crl_create();
    test_crl_revoke_and_check();
    test_crl_unrevoke();
    test_crl_verify_signature();
    test_crl_info();

    test_timestamp_create_verify();
    test_timestamp_policy();
    test_timestamp_serialize();

    test_audit_init_and_log();
    test_audit_read_and_count();
    test_audit_verify();
    test_audit_export();
    test_audit_tamper_detection();

    cleanup();

    printf("\n================================================\n");
    printf("  Results: %d/%d passed\n", tests_run - tests_failed, tests_run);
    printf("================================================\n");

    return tests_failed ? 1 : 0;
}
