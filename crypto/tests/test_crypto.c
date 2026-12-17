#include "aes256.h"
#include "ed25519.h"
#include "gcm.h"
#include "hkdf.h"
#include "sha256.h"
#include "sha512.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int from_hex(const char *hex, uint8_t *out, size_t out_len) {
    size_t i;
    for (i = 0; i < out_len; ++i) {
        unsigned int value;
        if (sscanf(hex + i * 2, "%2x", &value) != 1) return 0;
        out[i] = (uint8_t)value;
    }
    return hex[out_len * 2] == '\0';
}

static int test_sha256(void) {
    static const char expected[] =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    static const uint8_t message[] = "abc";
    uint8_t digest[32], wanted[32];
    neb_sha256(message, 3, digest);
    SHA256_CTX ctx;
    uint8_t streaming[32];
    size_t i;
    if (!from_hex(expected, wanted, sizeof(wanted)) ||
        memcmp(digest, wanted, sizeof(wanted)) != 0) return 0;
    {
        uint8_t data[257];
        for (i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)i;
        sha256_init(&ctx);
        sha256_update(&ctx, data, 1);
        sha256_update(&ctx, data + 1, 63);
        sha256_update(&ctx, data + 64, 128);
        sha256_update(&ctx, data + 192, 65);
        sha256_final(&ctx, streaming);
        neb_sha256(data, sizeof(data), digest);
    }
    return memcmp(streaming, digest, sizeof(digest)) == 0;
}

static int test_sha512(void) {
    static const char expected[] =
        "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
        "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f";
    static const uint8_t message[] = "abc";
    uint8_t digest[64], wanted[64];
    neb_sha512(message, 3, digest);
    SHA512_CTX ctx;
    uint8_t streaming[64], data[513];
    size_t i;
    if (!from_hex(expected, wanted, sizeof(wanted)) ||
        memcmp(digest, wanted, sizeof(wanted)) != 0) return 0;
    for (i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 13U);
    sha512_init(&ctx);
    sha512_update(&ctx, data, 7);
    sha512_update(&ctx, data + 7, 121);
    sha512_update(&ctx, data + 128, 256);
    sha512_update(&ctx, data + 384, 129);
    sha512_final(&ctx, streaming);
    neb_sha512(data, sizeof(data), digest);
    return memcmp(streaming, digest, sizeof(digest)) == 0;
}

static int test_ed25519(void) {
    static const char public_hex[] =
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
    static const char signature_hex[] =
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
        "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b";
    uint8_t public_key[32], signature[64], empty_message = 0;
    if (!from_hex(public_hex, public_key, sizeof(public_key)) ||
        !from_hex(signature_hex, signature, sizeof(signature))) return 0;
    if (!ed25519_verify(signature, public_key, &empty_message, 0)) return 0;
    signature[0] ^= 1;
    if (ed25519_verify(signature, public_key, &empty_message, 0)) return 0;
    signature[0] ^= 1;
    public_key[0] ^= 1;
    return !ed25519_verify(signature, public_key, &empty_message, 0);
}

static int test_aes256_block(void) {
    static const char key_hex[] =
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    static const char plain_hex[] = "00112233445566778899aabbccddeeff";
    static const char cipher_hex[] = "8ea2b7ca516745bfeafc49904b496089";
    uint8_t key[32], block[16], expected[16], expanded[AES256_EXP_KEY_SIZE];
    if (!from_hex(key_hex, key, sizeof(key)) ||
        !from_hex(plain_hex, block, sizeof(block)) ||
        !from_hex(cipher_hex, expected, sizeof(expected))) return 0;
    aes256_expand_key(key, expanded);
    aes256_encrypt_block(block, expanded);
    return memcmp(block, expected, sizeof(block)) == 0;
}

static int test_hkdf_sha256(void) {
    static const char salt_hex[] = "000102030405060708090a0b0c";
    static const char info_hex[] = "f0f1f2f3f4f5f6f7f8f9";
    static const char expected_hex[] =
        "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
        "34007208d5b887185865";
    uint8_t ikm[22], salt[13], info[10], output[42], expected[42];
    memset(ikm, 0x0b, sizeof(ikm));
    if (!from_hex(salt_hex, salt, sizeof(salt)) ||
        !from_hex(info_hex, info, sizeof(info)) ||
        !from_hex(expected_hex, expected, sizeof(expected))) return 0;
    hkdf_sha256(salt, sizeof(salt), ikm, sizeof(ikm),
                info, sizeof(info), output, sizeof(output));
    return memcmp(output, expected, sizeof(output)) == 0;
}

static int all_zero(const uint8_t *data, size_t length) {
    size_t i;
    for (i = 0; i < length; ++i) if (data[i] != 0) return 0;
    return 1;
}

static int test_aes256_gcm(void) {
    static const uint8_t ciphertext[16] = {
        0xce,0xa7,0x40,0x3d,0x4d,0x60,0x6b,0x6e,
        0x07,0x4e,0xc5,0xd3,0xba,0xf3,0x9d,0x18
    };
    static const uint8_t tag[16] = {
        0xd0,0xd1,0xc8,0xa7,0x99,0x99,0x6b,0xf0,
        0x26,0x5b,0x98,0xb5,0xd4,0x8a,0xb9,0x19
    };
    static const uint8_t zero_plaintext[16] = {0};
    static const uint8_t empty_tag[16] = {0x53,0x0f,0x8a,0xfb,0xc7,0x45,0x36,0xb9,0xa9,0x63,0xb4,0xf1,0xc4,0xcb,0x73,0x8b};
    uint8_t key[32] = {0}, nonce[12] = {0}, plaintext[16];
    uint8_t bad_tag[16], bad_ciphertext[16], aad = 0;

    if (gcm_decrypt_one_shot(key, nonce, NULL, 0, NULL, 0,
                             NULL, empty_tag) != 0) return 0;
    if (gcm_decrypt_one_shot(key, nonce, NULL, 0, ciphertext, 16,
                             plaintext, tag) != 0 ||
        memcmp(plaintext, zero_plaintext, sizeof(plaintext)) != 0) return 0;

    memcpy(bad_tag, tag, sizeof(tag));
    bad_tag[15] ^= 1;
    memset(plaintext, 0xa5, sizeof(plaintext));
    if (gcm_decrypt_one_shot(key, nonce, NULL, 0, ciphertext, 16,
                             plaintext, bad_tag) == 0 ||
        !all_zero(plaintext, sizeof(plaintext))) return 0;

    memcpy(bad_ciphertext, ciphertext, sizeof(ciphertext));
    bad_ciphertext[0] ^= 0x80;
    memset(plaintext, 0xa5, sizeof(plaintext));
    if (gcm_decrypt_one_shot(key, nonce, NULL, 0, bad_ciphertext, 16,
                             plaintext, tag) == 0 ||
        !all_zero(plaintext, sizeof(plaintext))) return 0;

    memset(plaintext, 0xa5, sizeof(plaintext));
    if (gcm_decrypt_one_shot(key, nonce, &aad, 1, ciphertext, 16,
                             plaintext, tag) == 0 ||
        !all_zero(plaintext, sizeof(plaintext))) return 0;
    return 1;
}


static int test_hmac_sha256(void) {
    static const char expected_hex[] =
        "b0344c61d8db38535ca8afceaf0bf12b"
        "881dc200c9833da726e9376c2e32cff7";
    uint8_t key[20], expected[32], digest[32];
    static const uint8_t message[] = "Hi There";
    memset(key, 0x0b, sizeof(key));
    if (!from_hex(expected_hex, expected, sizeof(expected))) return 0;
    hmac_sha256(key, sizeof(key), message, sizeof(message) - 1, digest);
    if (memcmp(digest, expected, sizeof(digest)) != 0) return 0;
    HMAC_SHA256_CTX streaming;
    uint8_t streaming_digest[32];
    hmac_sha256_init(&streaming, key, sizeof(key));
    hmac_sha256_update(&streaming, message, 2);
    hmac_sha256_update(&streaming, message + 2, sizeof(message) - 3);
    hmac_sha256_final(&streaming, streaming_digest);
    if (memcmp(streaming_digest, expected, sizeof(streaming_digest)) != 0) return 0;
    /* Exercise the long-key path (RFC 4231 test case 6). */
    {
        uint8_t long_key[131];
        static const char long_expected_hex[] =
            "60e431591ee0b67f0d8a26aacbf5b77f"
            "8e0bc6213728c5140546040f0ee37f54";
        uint8_t long_expected[32];
        memset(long_key, 0xaa, sizeof(long_key));
        if (!from_hex(long_expected_hex, long_expected, sizeof(long_expected))) return 0;
        hmac_sha256(long_key, sizeof(long_key),
                    (const uint8_t *)"Test Using Larger Than Block-Size Key - Hash Key First",
                    54, digest);
        if (memcmp(digest, long_expected, sizeof(digest)) != 0) return 0;
    }
    return 1;
}

static int test_aes256_ctr(void) {
    static const char key_hex[] =
        "603deb1015ca71be2b73aef0857d7781"
        "1f352c073b6108d72d9810a30914dff4";
    static const char nonce_hex[] = "f0f1f2f3f4f5f6f7f8f9fafb";
    static const char plain_hex[] = "6bc1bee22e409f96e93d7e117393172a";
    static const char cipher_hex[] = "601ec313775789a5b7a7f504bbf3d228";
    uint8_t key[32], nonce[16] = {0}, plain[16], cipher[16], expected[16], recovered[16];
    if (!from_hex(key_hex, key, sizeof(key)) ||
        !from_hex(nonce_hex, nonce, 12) ||
        !from_hex(plain_hex, plain, sizeof(plain)) ||
        !from_hex(cipher_hex, expected, sizeof(expected))) return 0;
    aes256_ctr_crypt(key, nonce, UINT64_C(0xfcfdfeff), plain, cipher, sizeof(plain));
    if (memcmp(cipher, expected, sizeof(cipher)) != 0) return 0;
    aes256_ctr_crypt(key, nonce, UINT64_C(0xfcfdfeff), cipher, recovered, sizeof(cipher));
    return memcmp(recovered, plain, sizeof(plain)) == 0;
}

static int test_hkdf_long_info(void) {
    static const char expected_hex[] =
        "2f2546d39643b2effd9e397a2e02acd2f05b626c9df7b1ad8f6d5d6ccc2fb942"
        "343e788ae959ab2d3a20";
    uint8_t ikm[22], salt[13], info[300], output[42], expected[42];
    size_t i;
    memset(ikm, 0x0b, sizeof(ikm));
    if (!from_hex("000102030405060708090a0b0c", salt, sizeof(salt)) ||
        !from_hex(expected_hex, expected, sizeof(expected))) return 0;
    for (i = 0; i < sizeof(info); ++i) info[i] = (uint8_t)(i * 7U + 3U);
    hkdf_sha256(salt, sizeof(salt), ikm, sizeof(ikm),
                info, sizeof(info), output, sizeof(output));
    return memcmp(output, expected, sizeof(output)) == 0;
}


static int test_hkdf_output_limit(void) {
    uint8_t ikm[22], output[8161];
    size_t i;
    memset(ikm, 0x0b, sizeof(ikm));
    memset(output, 0xa5, sizeof(output));
    hkdf_sha256(NULL, 0, ikm, sizeof(ikm), NULL, 0,
                output, sizeof(output));
    for (i = 0; i < sizeof(output); ++i)
        if (output[i] != 0xa5) return 0;
    return 1;
}

static int run_test(const char *name, int (*test)(void)) {
    if (!test()) {
        fprintf(stderr, "FAIL %s\n", name);
        return 1;
    }
    printf("PASS %s\n", name);
    return 0;
}

int main(void) {
    int failures = 0;
    failures += run_test("SHA-256 known-answer vector", test_sha256);
    failures += run_test("SHA-512 known-answer vector", test_sha512);
    failures += run_test("Ed25519 RFC 8032 verify and tamper rejection", test_ed25519);
    failures += run_test("AES-256 block known-answer vector", test_aes256_block);
    failures += run_test("AES-256-CTR NIST vector and round-trip", test_aes256_ctr);
    failures += run_test("HMAC-SHA256 RFC 4231 short/long-key vectors", test_hmac_sha256);
    failures += run_test("HKDF-SHA256 RFC 5869 test case 1", test_hkdf_sha256);
    failures += run_test("HKDF-SHA256 long info input", test_hkdf_long_info);
    failures += run_test("HKDF-SHA256 rejects output beyond RFC 5869 limit", test_hkdf_output_limit);
    failures += run_test("AES-256-GCM vector and tamper rejection", test_aes256_gcm);
    if (failures != 0) {
        fprintf(stderr, "Crypto test suite: %d failure(s).\n", failures);
        return 1;
    }
    puts("Crypto test suite: all 10 test groups passed.");
    return 0;
}
