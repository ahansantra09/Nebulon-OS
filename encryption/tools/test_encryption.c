/*
 * test_encryption.c - Encryption Module Test Suite
 *
 * Tests AES-256-GCM encryption/decryption, key management,
 * and file operations.
 *
 * Nebulon Security Module v7.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "neb_encryption.h"

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) do { \
    fprintf(stdout, "  %-40s ", name); \
    } while(0)

#define PASS() do { \
    fprintf(stdout, "PASS\n"); \
    tests_passed++; \
    } while(0)

#define FAIL(msg) do { \
    fprintf(stdout, "FAIL: %s\n", msg); \
    tests_failed++; \
    } while(0)

static void
test_key_id(void)
{
    TEST("Key ID computation");
    uint8_t key[32];
    memset(key, 0x42, 32);

    uint8_t id1[8], id2[8];
    neb_enc_compute_key_id(key, 32, id1);
    neb_enc_compute_key_id(key, 32, id2);

    if (memcmp(id1, id2, 8) == 0)
        PASS();
    else
        FAIL("deterministic key IDs differ");

    /* Different key -> different ID */
    uint8_t key2[32];
    memset(key2, 0x43, 32);
    uint8_t id3[8];
    neb_enc_compute_key_id(key2, 32, id3);
    TEST("Key ID uniqueness");
    if (memcmp(id1, id3, 8) != 0)
        PASS();
    else
        FAIL("different keys produced same ID");
}

static void
test_header_validation(void)
{
    TEST("Header validation (valid)");
    NEB_ENC_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, NEB_ENC_MAGIC, 4);
    hdr.version = NEB_ENC_VERSION;
    hdr.algorithm = NEB_ENC_ALG_AES_256_GCM;
    hdr.tag_size = NEB_ENC_TAG_SIZE;
    hdr.ciphertext_size = 100;

    uint32_t expected_size = NEB_ENC_HEADER_SIZE + 100 + NEB_ENC_TAG_SIZE;
    if (neb_enc_validate_header(&hdr, expected_size) == 0)
        PASS();
    else
        FAIL("valid header rejected");

    TEST("Header validation (bad magic)");
    hdr.magic[0] = 'X';
    if (neb_enc_validate_header(&hdr, expected_size) != 0)
        PASS();
    else
        FAIL("bad magic accepted");

    memcpy(hdr.magic, NEB_ENC_MAGIC, 4);

    TEST("Header validation (wrong size)");
    if (neb_enc_validate_header(&hdr, 999) != 0)
        PASS();
    else
        FAIL("wrong size accepted");

    TEST("Header validation (NULL)");
    if (neb_enc_validate_header(NULL, 0) != 0)
        PASS();
    else
        FAIL("NULL accepted");
}

static void
test_encrypt_decrypt_buffer(void)
{
    uint8_t master_key[32];
    memset(master_key, 0xAB, 32);
    NEB_ENC_CTX ctx;
    neb_enc_init(&ctx, master_key);

    const char *plaintext = "Hello, Nebulon! This is a test message for AES-256-GCM.";
    size_t pt_len = strlen(plaintext);

    TEST("Buffer encrypt/decrypt");
    uint8_t ciphertext[256];
    size_t ct_len = 0;
    int rc = neb_enc_encrypt_buffer(&ctx, (const uint8_t *)plaintext, pt_len,
                                     ciphertext, sizeof(ciphertext), &ct_len,
                                     NEB_ENC_FILE_NBM, 0);
    if (rc != 0) {
        FAIL("encrypt failed");
        return;
    }

    /* Verify header */
    NEB_ENC_HEADER *hdr = (NEB_ENC_HEADER *)ciphertext;
    if (memcmp(hdr->magic, NEB_ENC_MAGIC, 4) != 0) {
        FAIL("bad magic in encrypted buffer");
        return;
    }
    if (hdr->plaintext_size != (uint32_t)pt_len) {
        FAIL("wrong plaintext_size in header");
        return;
    }

    /* Decrypt */
    uint8_t decrypted[256];
    size_t dec_len = 0;
    rc = neb_enc_decrypt_buffer(&ctx, ciphertext, ct_len,
                                 decrypted, sizeof(decrypted), &dec_len);
    if (rc != 0) {
        FAIL("decrypt failed");
        return;
    }

    if (dec_len != pt_len || memcmp(decrypted, plaintext, pt_len) != 0) {
        FAIL("decrypted data mismatch");
        return;
    }
    PASS();

    /* Tamper test */
    TEST("Tampered ciphertext rejected");
    ciphertext[NEB_ENC_HEADER_SIZE + 5] ^= 0xff;
    rc = neb_enc_decrypt_buffer(&ctx, ciphertext, ct_len,
                                 decrypted, sizeof(decrypted), &dec_len);
    if (rc != 0)
        PASS();
    else
        FAIL("tampered ciphertext accepted");

    /* Wrong key test */
    TEST("Wrong key rejected");
    rc = neb_enc_encrypt_buffer(&ctx, (const uint8_t *)plaintext, pt_len,
                                 ciphertext, sizeof(ciphertext), &ct_len,
                                 NEB_ENC_FILE_NBM, 0);
    uint8_t wrong_key[32];
    memset(wrong_key, 0xFF, 32);
    NEB_ENC_CTX wrong_ctx;
    neb_enc_init(&wrong_ctx, wrong_key);
    rc = neb_enc_decrypt_buffer(&wrong_ctx, ciphertext, ct_len,
                                 decrypted, sizeof(decrypted), &dec_len);
    if (rc != 0)
        PASS();
    else
        FAIL("wrong key accepted");

    /* Different file types produce different ciphertext */
    TEST("File type affects key derivation");
    uint8_t ct_nbm[256], ct_efi[256];
    size_t ct_nbm_len, ct_efi_len;
    neb_enc_encrypt_buffer(&ctx, (const uint8_t *)plaintext, pt_len,
                            ct_nbm, sizeof(ct_nbm), &ct_nbm_len,
                            NEB_ENC_FILE_NBM, 0);
    neb_enc_encrypt_buffer(&ctx, (const uint8_t *)plaintext, pt_len,
                            ct_efi, sizeof(ct_efi), &ct_efi_len,
                            NEB_ENC_FILE_EFI, 0);
    if (memcmp(ct_nbm + NEB_ENC_HEADER_SIZE, ct_efi + NEB_ENC_HEADER_SIZE,
               ct_nbm_len - NEB_ENC_HEADER_SIZE) != 0)
        PASS();
    else
        FAIL("NBM and EFI ciphertext identical");
}

static void
test_file_encrypt_decrypt(void)
{
    uint8_t master_key[32];
    memset(master_key, 0xCD, 32);
    NEB_ENC_CTX ctx;
    neb_enc_init(&ctx, master_key);

    /* Create test input file */
    const char *test_data = "Nebulon NBM test binary data\n"
                            "This simulates a proprietary boot module.\n";
    size_t data_len = strlen(test_data);

    const char *input_path = "/tmp/neb_enc_test_input.nbm";
    const char *encrypted_path = "/tmp/neb_enc_test_input.nbm.enc";
    const char *decrypted_path = "/tmp/neb_enc_test_output.nbm";

    FILE *f = fopen(input_path, "wb");
    if (!f) { FAIL("cannot create test file"); return; }
    fwrite(test_data, 1, data_len, f);
    fclose(f);

    TEST("File encrypt/decrypt roundtrip");
    if (neb_enc_encrypt_file(&ctx, input_path, encrypted_path, NEB_ENC_FILE_NBM) != 0) {
        FAIL("file encrypt failed");
        return;
    }
    if (neb_enc_decrypt_file(&ctx, encrypted_path, decrypted_path) != 0) {
        FAIL("file decrypt failed");
        return;
    }

    /* Verify output matches input */
    FILE *fout = fopen(decrypted_path, "rb");
    if (!fout) { FAIL("cannot open decrypted file"); return; }
    fseek(fout, 0, SEEK_END);
    long out_size = ftell(fout);
    fseek(fout, 0, SEEK_SET);
    char *out_buf = (char *)malloc((size_t)out_size);
    fread(out_buf, 1, (size_t)out_size, fout);
    fclose(fout);

    if ((size_t)out_size == data_len && memcmp(out_buf, test_data, data_len) == 0)
        PASS();
    else
        FAIL("decrypted file content mismatch");
    free(out_buf);

    /* File size verification */
    TEST("Encrypted file size correctness");
    FILE *fenc = fopen(encrypted_path, "rb");
    if (!fenc) { FAIL("cannot open encrypted file"); return; }
    fseek(fenc, 0, SEEK_END);
    long enc_size = ftell(fenc);
    fclose(fenc);

    uint32_t expected = NEB_ENC_HEADER_SIZE + (uint32_t)data_len + NEB_ENC_TAG_SIZE;
    if ((uint32_t)enc_size == expected)
        PASS();
    else {
        char msg[64];
        snprintf(msg, sizeof(msg), "expected %u, got %ld", expected, enc_size);
        FAIL(msg);
    }

    /* Tampered file test */
    TEST("Tampered file rejected");
    f = fopen(encrypted_path, "r+b");
    if (f) {
        fseek(f, NEB_ENC_HEADER_SIZE + 10, SEEK_SET);
        uint8_t byte;
        fread(&byte, 1, 1, f);
        byte ^= 0xff;
        fseek(f, -1, SEEK_CUR);
        fwrite(&byte, 1, 1, f);
        fclose(f);
    }
    if (neb_enc_decrypt_file(&ctx, encrypted_path, "/tmp/neb_enc_tampered.nbm") != 0)
        PASS();
    else
        FAIL("tampered file accepted");

    /* Cleanup */
    remove(input_path);
    remove(encrypted_path);
    remove(decrypted_path);
    remove("/tmp/neb_enc_tampered.nbm");
}

static void
test_keyfile(void)
{
    const char *keyfile_path = "/tmp/neb_enc_test.key";

    uint8_t master_key[32];
    memset(master_key, 0xEF, 32);

    TEST("Keyfile generate/load");
    if (neb_enc_keyfile_generate(keyfile_path, master_key) != 0) {
        FAIL("keyfile generate failed");
        return;
    }

    uint8_t loaded_key[32];
    uint8_t loaded_salt[32];
    if (neb_enc_keyfile_load(loaded_key, loaded_salt, keyfile_path) != 0) {
        FAIL("keyfile load failed");
        return;
    }

    if (memcmp(master_key, loaded_key, 32) == 0)
        PASS();
    else
        FAIL("loaded key mismatch");

    TEST("Keyfile invalid magic");
    /* Corrupt the magic */
    FILE *f = fopen(keyfile_path, "r+b");
    if (f) {
        fwrite("XXXX", 1, 4, f);
        fclose(f);
    }
    uint8_t bad_key[32];
    uint8_t bad_salt[32];
    if (neb_enc_keyfile_load(bad_key, bad_salt, keyfile_path) != 0)
        PASS();
    else
        FAIL("bad keyfile magic accepted");

    TEST("Random keyfile generation");
    uint8_t rand_key[32];
    if (neb_enc_keyfile_generate_random(rand_key) == 0)
        PASS();
    else
        FAIL("random key generation failed");

    remove(keyfile_path);
}

static void
test_file_type_detection(void)
{
    TEST("File type detection");
    uint16_t t1 = neb_enc_file_type_from_name("module.nbm");
    uint16_t t2 = neb_enc_file_type_from_name("nebuloader.efi");
    uint16_t t3 = neb_enc_file_type_from_name("kernel.nkrn");
    uint16_t t4 = neb_enc_file_type_from_name("readme.txt");

    if (t1 == NEB_ENC_FILE_NBM && t2 == NEB_ENC_FILE_EFI &&
        t3 == NEB_ENC_FILE_KERNEL && t4 == 0)
        PASS();
    else
        FAIL("incorrect file type detection");

    TEST("Should-encrypt filter");
    if (neb_enc_should_encrypt("module.nbm") == 1 &&
        neb_enc_should_encrypt("nebuloader.efi") == 1 &&
        neb_enc_should_encrypt("BOOTX64.EFI") == 0 &&
        neb_enc_should_encrypt("readme.txt") == 0)
        PASS();
    else
        FAIL("incorrect should-encrypt filter");
}


int
main(void)
{
    fprintf(stdout, "=== Nebulon Encryption Module Tests ===\n\n");

    test_key_id();
    test_header_validation();
    test_encrypt_decrypt_buffer();
    test_file_encrypt_decrypt();
    test_keyfile();
    test_file_type_detection();

    fprintf(stdout, "\n=== Results: %d passed, %d failed ===\n",
            tests_passed, tests_failed);

    return tests_failed > 0 ? 1 : 0;
}
