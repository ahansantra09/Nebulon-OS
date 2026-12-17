/*
 * Independent cross-implementation checks for Nebulon's freestanding AES/GCM.
 * OpenSSL is the host-side reference implementation; it is never linked into
 * UEFI runtime artifacts.
 */
#include "aes256.h"
#include "gcm.h"

#include <openssl/evp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int test_aes256_against_openssl(void)
{
    uint8_t key[32], plain[16], expected[32], actual[16];
    uint8_t expanded[AES256_EXP_KEY_SIZE];
    EVP_CIPHER_CTX *ctx = NULL;
    int out_len = 0, final_len = 0;
    size_t i;
    int ok = 0;

    for (i = 0; i < sizeof(key); ++i) key[i] = (uint8_t)(i * 7U + 3U);
    for (i = 0; i < sizeof(plain); ++i) plain[i] = (uint8_t)(i * 11U + 1U);

    memcpy(actual, plain, sizeof(actual));
    aes256_expand_key(key, expanded);
    aes256_encrypt_block(actual, expanded);

    ctx = EVP_CIPHER_CTX_new();
    if (ctx == NULL) goto done;
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_ecb(), NULL, key, NULL) != 1)
        goto done;
    if (EVP_CIPHER_CTX_set_padding(ctx, 0) != 1) goto done;
    if (EVP_EncryptUpdate(ctx, expected, &out_len, plain, sizeof(plain)) != 1)
        goto done;
    if (EVP_EncryptFinal_ex(ctx, expected + out_len, &final_len) != 1)
        goto done;
    ok = out_len + final_len == 16 &&
         memcmp(actual, expected, sizeof(actual)) == 0;

done:
    EVP_CIPHER_CTX_free(ctx);
    memset(key, 0, sizeof(key));
    memset(expanded, 0, sizeof(expanded));
    return ok;
}

static int test_gcm_against_openssl(void)
{
    uint8_t key[32], nonce[12], aad[37], plaintext[73];
    uint8_t ciphertext[73], recovered[73], reference[73], tag[16], bad_tag[16];
    EVP_CIPHER_CTX *ctx = NULL;
    int out_len = 0, total = 0, final_len = 0;
    size_t i;
    int ok = 0;

    for (i = 0; i < sizeof(key); ++i) key[i] = (uint8_t)(0xa5U ^ (i * 9U));
    for (i = 0; i < sizeof(nonce); ++i) nonce[i] = (uint8_t)(0x31U + i * 3U);
    for (i = 0; i < sizeof(aad); ++i) aad[i] = (uint8_t)(i * 5U + 7U);
    for (i = 0; i < sizeof(plaintext); ++i) plaintext[i] = (uint8_t)(i * 13U + 11U);

    ctx = EVP_CIPHER_CTX_new();
    if (ctx == NULL) goto done;
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1)
        goto done;
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, sizeof(nonce), NULL) != 1)
        goto done;
    if (EVP_EncryptInit_ex(ctx, NULL, NULL, key, nonce) != 1) goto done;
    if (EVP_EncryptUpdate(ctx, NULL, &out_len, aad, 13) != 1) goto done;
    if (EVP_EncryptUpdate(ctx, NULL, &out_len, aad + 13, sizeof(aad) - 13) != 1)
        goto done;
    if (EVP_EncryptUpdate(ctx, reference, &out_len, plaintext, sizeof(plaintext)) != 1)
        goto done;
    total = out_len;
    if (EVP_EncryptFinal_ex(ctx, reference + total, &final_len) != 1) goto done;
    total += final_len;
    if (total != sizeof(ciphertext)) goto done;
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, sizeof(tag), tag) != 1)
        goto done;
    memcpy(ciphertext, reference, sizeof(ciphertext));

    {
        GCM_CTX gcm;
        gcm_init(&gcm, key, nonce);
        gcm_update_aad(&gcm, aad, 5);
        gcm_update_aad(&gcm, aad + 5, 8);
        gcm_update_aad(&gcm, aad + 13, sizeof(aad) - 13);
        if (gcm_decrypt(&gcm, ciphertext, recovered, sizeof(ciphertext), tag) != 0)
            goto done;
    }
    if (memcmp(recovered, plaintext, sizeof(plaintext)) != 0) goto done;

    memcpy(bad_tag, tag, sizeof(tag));
    bad_tag[0] ^= 0x80U;
    memset(recovered, 0xa5, sizeof(recovered));
    if (gcm_decrypt_one_shot(key, nonce, aad, sizeof(aad), ciphertext,
                             sizeof(ciphertext), recovered, bad_tag) == 0)
        goto done;
    for (i = 0; i < sizeof(recovered); ++i)
        if (recovered[i] != 0) goto done;
    ok = 1;

done:
    EVP_CIPHER_CTX_free(ctx);
    memset(key, 0, sizeof(key));
    memset(recovered, 0, sizeof(recovered));
    return ok;
}

int main(void)
{
    int failures = 0;
    if (test_aes256_against_openssl()) {
        puts("PASS AES-256 block output matches OpenSSL EVP");
    } else {
        puts("FAIL AES-256 block output differs from OpenSSL EVP");
        ++failures;
    }
    if (test_gcm_against_openssl()) {
        puts("PASS AES-256-GCM matches OpenSSL EVP with split AAD and tamper rejection");
    } else {
        puts("FAIL AES-256-GCM cross-implementation check");
        ++failures;
    }
    if (failures != 0) {
        fprintf(stderr, "OpenSSL cross-checks: %d failure(s).\n", failures);
        return 1;
    }
    puts("OpenSSL cross-checks: all passed.");
    return 0;
}
