/*
 * nba_aes.h - AES-256-CBC for NBA Bundle Encryption
 *
 * Self-contained AES-256 implementation. No external dependencies.
 */

#ifndef NBA_AES_H
#define NBA_AES_H

#include <stdint.h>
#include <stddef.h>

#define NBA_AES_KEY_SIZE    32
#define NBA_AES_BLOCK_SIZE  16

/*
 * Encrypt data using AES-256-CBC with PKCS#7 padding.
 *
 * @param key       32-byte encryption key
 * @param iv        16-byte initialization vector
 * @param plaintext Input data
 * @param pt_len    Input data length in bytes
 * @param ciphertext Output buffer (must be large enough for padded output)
 * @param ct_len    Output: actual ciphertext length (always multiple of 16)
 * @return 0 on success, -1 on error
 */
int
nba_aes_cbc_encrypt(
    const uint8_t *key,
    const uint8_t *iv,
    const uint8_t *plaintext,
    size_t pt_len,
    uint8_t *ciphertext,
    size_t *ct_len
);

/*
 * Decrypt data using AES-256-CBC with PKCS#7 unpadding.
 *
 * @param key       32-byte decryption key
 * @param iv        16-byte initialization vector
 * @param ciphertext Input data
 * @param ct_len    Input data length in bytes (must be multiple of 16)
 * @param plaintext Output buffer
 * @param pt_len    Output: actual plaintext length
 * @return 0 on success, -1 on error
 */
int
nba_aes_cbc_decrypt(
    const uint8_t *key,
    const uint8_t *iv,
    const uint8_t *ciphertext,
    size_t ct_len,
    uint8_t *plaintext,
    size_t *pt_len
);

#endif /* NBA_AES_H */
