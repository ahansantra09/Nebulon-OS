/*
 * neb_enc_boot.c - Freestanding Boot-Time Decryption
 *
 * Decrypts encrypted NBM/EFI files during UEFI boot.
 * Uses AES-256-GCM + HKDF-SHA256 (freestanding, no OpenSSL).
 *
 * Nebulon Security Module v7.0
 */

#include "neb_enc_boot.h"
#include "gcm.h"
#include "hkdf.h"

/* ============================================================
 * Header Validation
 * ============================================================ */

int neb_enc_boot_validate_header(
    const NEB_ENC_BOOT_HEADER *header,
    uint32_t file_size)
{
    uint32_t i;

    /* Never trust a header pointer or attacker-controlled length. */
    if(header == NULL ||
       file_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE)
        return NEB_ENC_BAD_HEADER;

    /* Check magic */
    for(i = 0; i < 4; i++)
    {
        if(header->magic[i] != NEB_ENC_BOOT_MAGIC[i])
            return NEB_ENC_BAD_HEADER;
    }

    /* Check version */
    if(header->version != NEB_ENC_BOOT_VERSION)
        return NEB_ENC_BAD_HEADER;

    /* Check algorithm */
    if(header->algorithm != 1)  /* AES-256-GCM only */
        return NEB_ENC_BAD_HEADER;

    /* Check tag size */
    if(header->tag_size != NEB_ENC_BOOT_TAG_SIZE)
        return NEB_ENC_BAD_HEADER;

    /* NBM currently uses an uncompressed GCM payload. GCM preserves
       length, so both sizes must agree exactly. Use 64-bit arithmetic
       to prevent wraparound in the total-file calculation. */
    if(header->ciphertext_size == 0 ||
       header->plaintext_size == 0 ||
       header->ciphertext_size != header->plaintext_size)
        return NEB_ENC_BAD_HEADER;

    if(header->plaintext_size > 64U * 1024U * 1024U)
        return NEB_ENC_BAD_HEADER;

    /* This validator is shared by encrypted NBM and EFI Stage-2
       images. Enforce format-specific file_type/flags in the caller,
       not here, so NBM policy cannot break Stage-2 decryption. */
    if(header->reserved != 0)
        return NEB_ENC_BAD_HEADER;

    for(i = 0; i < sizeof(header->reserved2); i++)
    {
        if(header->reserved2[i] != 0)
            return NEB_ENC_BAD_HEADER;
    }

    /* Total file = header + ciphertext + tag; no 32-bit overflow. */
    {
        uint64_t expected_size = (uint64_t)NEB_ENC_BOOT_HEADER_SIZE +
                                 (uint64_t)header->ciphertext_size +
                                 (uint64_t)NEB_ENC_BOOT_TAG_SIZE;
        if(expected_size != (uint64_t)file_size)
            return NEB_ENC_BAD_HEADER;
    }

    return NEB_ENC_OK;
}

/* ============================================================
 * Decryption
 * ============================================================ */

int neb_enc_boot_decrypt(
    const uint8_t master_key[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t salt[NEB_ENC_BOOT_KEY_SIZE],
    const uint8_t *data, uint32_t data_size,
    uint8_t *out, uint32_t out_size,
    uint32_t *bytes_written)
{
    const NEB_ENC_BOOT_HEADER *header;
    uint8_t file_key[NEB_ENC_BOOT_KEY_SIZE];
    int rc;
    size_t i;

    if(master_key == NULL || salt == NULL || data == NULL ||
       out == NULL || bytes_written == NULL)
        return NEB_ENC_BAD_KEY;

    *bytes_written = 0;

    /* Validate minimum size */
    if(data_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE)
        return NEB_ENC_BAD_HEADER;

    /* Parse header */
    header = (const NEB_ENC_BOOT_HEADER *)data;

    /* Validate header */
    rc = neb_enc_boot_validate_header(header, data_size);
    if(rc != NEB_ENC_OK)
        return rc;

    /* Check output buffer size */
    if(out_size < header->plaintext_size)
        return NEB_ENC_ALLOC_FAILED;

    /* Derive file key: HKDF(salt=keyfile_salt, ikm=master_key, info=file_id)
     * file_id = header->key_id(8) || file_type(2) || flags(2) = 12 bytes
     * This matches the host-side neb_encryption.c key derivation. */
    {
        uint8_t file_id[12];
        for(i = 0; i < 8; i++)
            file_id[i] = header->key_id[i];
        file_id[8] = (uint8_t)(header->file_type & 0xFF);
        file_id[9] = (uint8_t)((header->file_type >> 8) & 0xFF);
        file_id[10] = (uint8_t)(header->flags & 0xFF);
        file_id[11] = (uint8_t)((header->flags >> 8) & 0xFF);

        hkdf_sha256(salt, NEB_ENC_BOOT_KEY_SIZE, master_key, NEB_ENC_BOOT_KEY_SIZE,
                    file_id, 12, file_key, NEB_ENC_BOOT_KEY_SIZE);
    }

    /* Decrypt: AES-256-GCM */
    {
        const uint8_t *ciphertext = data + NEB_ENC_BOOT_HEADER_SIZE;
        const uint8_t *tag = ciphertext + header->ciphertext_size;

        rc = gcm_decrypt_one_shot(
            file_key, header->nonce,
            data, NEB_ENC_BOOT_HEADER_SIZE, /* Authenticate the complete NBEN header. */
            ciphertext, header->ciphertext_size,
            out, tag
        );
    }

    /* Volatile stores prevent the compiler from eliding secret erasure. */
    for(i = 0; i < NEB_ENC_BOOT_KEY_SIZE; i++)
        ((volatile uint8_t *)file_key)[i] = 0;

    if(rc != 0)
    {
        /* Zero output on authentication failure, even under optimization. */
        for(i = 0; i < out_size; i++)
            ((volatile uint8_t *)out)[i] = 0;
        return NEB_ENC_AUTH_FAILED;
    }

    *bytes_written = header->plaintext_size;
    return NEB_ENC_OK;
}
