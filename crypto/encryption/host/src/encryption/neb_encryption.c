/*
 * neb_encryption.c - Nebulon Proprietary Code Encryption
 *
 * AES-256-GCM authenticated encryption for .nbm files.
 * Uses OpenSSL for cryptographic operations.
 *
 * Key hierarchy:
 *   Per-artifact DEK (32 random bytes)
 *     -> AES-256-GCM(nonce, plaintext)
 *     -> ciphertext + 16-byte GCM tag
 *
 * Nebulon Security Module v7.0
 */

#include "neb_encryption.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>   /* strcasecmp() */
#include <dirent.h>
#include <sys/stat.h>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/err.h>


/* ================================================================
 * Key ID Computation
 * ================================================================ */

void
neb_enc_compute_key_id(
    const uint8_t *key, size_t key_len,
    uint8_t key_id_out[8])
{
    uint8_t hash[32];
    unsigned int md_len = 32;
    EVP_Digest(key, key_len, hash, &md_len, EVP_sha256(), NULL);
    memcpy(key_id_out, hash, 8);
    OPENSSL_cleanse(hash, sizeof(hash));
}


/* ================================================================
 * Context Initialization
 * ================================================================ */

void
neb_enc_init_with_salt(NEB_ENC_CTX *ctx, const uint8_t master_key[32],
                       const uint8_t salt[32])
{
    memset(ctx, 0, sizeof(*ctx));
    memcpy(ctx->master_key, master_key, 32);
    neb_enc_compute_key_id(master_key, 32, ctx->key_id);
    memcpy(ctx->salt, salt, 32);
}


/* ================================================================
 * Per-artifact DEK access
 * ================================================================ */

void
neb_enc_derive_file_key(
    const NEB_ENC_CTX *ctx,
    const uint8_t *file_id, size_t file_id_len,
    uint8_t file_key_out[32])
{
    (void)file_id;
    (void)file_id_len;
    /* NBKM contains the random 256-bit DEK for this one artifact.
       No master-key fan-out or deterministic sub-key derivation. */
    memcpy(file_key_out, ctx->master_key, 32);
}


/* ================================================================
 * Header Validation
 * ================================================================ */

int
neb_enc_validate_header(const NEB_ENC_HEADER *header, uint32_t file_size)
{
    if (!header)
        return -1;

    if (memcmp(header->magic, NEB_ENC_MAGIC, 4) != 0)
        return -1;

    if (header->version != NEB_ENC_VERSION)
        return -1;

    if (header->algorithm != NEB_ENC_ALG_AES_256_GCM)
        return -1;

    if (header->tag_size != NEB_ENC_TAG_SIZE)
        return -1;

    uint32_t expected = NEB_ENC_HEADER_SIZE +
                        header->ciphertext_size +
                        header->tag_size;

    if (file_size > 0 && expected != file_size)
        return -1;

    return 0;
}


/* ================================================================
 * Buffer Encryption
 * ================================================================ */

int
neb_enc_encrypt_buffer(
    const NEB_ENC_CTX *ctx,
    const uint8_t *plaintext, size_t plaintext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written,
    uint16_t file_type, uint16_t flags)
{
    if (!ctx || !plaintext || !out || !bytes_written)
        return -1;

    size_t total = NEB_ENC_HEADER_SIZE + plaintext_size + NEB_ENC_TAG_SIZE;
    if (out_size < total) {
        fprintf(stderr, "neb_enc: output buffer too small (%zu < %zu)\n",
                out_size, total);
        return -1;
    }

    /* Generate random nonce */
    uint8_t nonce[NEB_ENC_NONCE_SIZE];
    if (RAND_bytes(nonce, sizeof(nonce)) != 1) {
        fprintf(stderr, "neb_enc: failed to generate nonce\n");
        return -1;
    }

    /* Use the artifact's random DEK directly; NBDE wraps this same DEK per device. */
    uint8_t file_key[32];
    uint8_t file_id[12];
    memcpy(file_id, ctx->key_id, 8);
    file_id[8] = (uint8_t)(file_type & 0xFF);
    file_id[9] = (uint8_t)((file_type >> 8) & 0xFF);
    file_id[10] = (uint8_t)(flags & 0xFF);
    file_id[11] = (uint8_t)((flags >> 8) & 0xFF);
    neb_enc_derive_file_key(ctx, file_id, 12, file_key);

    /* Fill header */
    NEB_ENC_HEADER *hdr = (NEB_ENC_HEADER *)out;
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->magic, NEB_ENC_MAGIC, 4);
    hdr->version = NEB_ENC_VERSION;
    hdr->algorithm = NEB_ENC_ALG_AES_256_GCM;
    memcpy(hdr->key_id, ctx->key_id, 8);
    memcpy(hdr->nonce, nonce, sizeof(nonce));
    hdr->plaintext_size = (uint32_t)plaintext_size;
    /* GCM preserves length; authenticate the final length in the header. */
    hdr->ciphertext_size = (uint32_t)plaintext_size;
    hdr->tag_size = NEB_ENC_TAG_SIZE;
    hdr->file_type = file_type;
    hdr->flags = flags;

    /* Encrypt with AES-256-GCM */
    EVP_CIPHER_CTX *cipher_ctx = EVP_CIPHER_CTX_new();
    if (!cipher_ctx) {
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_EncryptInit_ex(cipher_ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_CIPHER_CTX_ctrl(cipher_ctx, EVP_CTRL_GCM_SET_IVLEN,
                            sizeof(nonce), NULL) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_EncryptInit_ex(cipher_ctx, NULL, NULL, file_key, nonce) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    /* Authenticate the complete fixed-size header as GCM AAD. */
    uint8_t *ciphertext_out = out + NEB_ENC_HEADER_SIZE;
    int ciphertext_len = 0;
    int len = 0;

    if (EVP_EncryptUpdate(cipher_ctx, NULL, &len,
                          (const uint8_t *)hdr, sizeof(*hdr)) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_EncryptUpdate(cipher_ctx, ciphertext_out, &len,
                          plaintext, (int)plaintext_size) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }
    ciphertext_len = len;

    if (EVP_EncryptFinal_ex(cipher_ctx, ciphertext_out + len, &len) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }
    ciphertext_len += len;

    /* Get GCM tag */
    uint8_t *tag_out = ciphertext_out + ciphertext_len;
    if (EVP_CIPHER_CTX_ctrl(cipher_ctx, EVP_CTRL_GCM_GET_TAG,
                            NEB_ENC_TAG_SIZE, tag_out) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    EVP_CIPHER_CTX_free(cipher_ctx);
    OPENSSL_cleanse(file_key, sizeof(file_key));

    hdr->ciphertext_size = (uint32_t)ciphertext_len;
    *bytes_written = NEB_ENC_HEADER_SIZE + ciphertext_len + NEB_ENC_TAG_SIZE;

    return 0;
}


/* ================================================================
 * Buffer Decryption
 * ================================================================ */

int
neb_enc_decrypt_buffer(
    const NEB_ENC_CTX *ctx,
    const uint8_t *ciphertext, size_t ciphertext_size,
    uint8_t *out, size_t out_size,
    size_t *bytes_written)
{
    if (!ctx || !ciphertext || !out || !bytes_written)
        return -1;

    if (ciphertext_size < NEB_ENC_HEADER_SIZE) {
        fprintf(stderr, "neb_enc: input too small for header\n");
        return -1;
    }

    const NEB_ENC_HEADER *hdr = (const NEB_ENC_HEADER *)ciphertext;

    if (neb_enc_validate_header(hdr, (uint32_t)ciphertext_size) != 0) {
        fprintf(stderr, "neb_enc: invalid header\n");
        return -1;
    }

    size_t enc_size = hdr->ciphertext_size + hdr->tag_size;
    if (NEB_ENC_HEADER_SIZE + enc_size > ciphertext_size) {
        fprintf(stderr, "neb_enc: truncated ciphertext\n");
        return -1;
    }

    if (out_size < hdr->plaintext_size) {
        fprintf(stderr, "neb_enc: output buffer too small\n");
        return -1;
    }

    /* Derive file key */
    uint8_t file_key[32];
    uint8_t file_id[12];
    memcpy(file_id, hdr->key_id, 8);
    file_id[8] = (uint8_t)(hdr->file_type & 0xFF);
    file_id[9] = (uint8_t)((hdr->file_type >> 8) & 0xFF);
    file_id[10] = (uint8_t)(hdr->flags & 0xFF);
    file_id[11] = (uint8_t)((hdr->flags >> 8) & 0xFF);
    neb_enc_derive_file_key(ctx, file_id, 12, file_key);

    const uint8_t *enc_data = ciphertext + NEB_ENC_HEADER_SIZE;
    const uint8_t *tag = enc_data + hdr->ciphertext_size;

    /* Decrypt with AES-256-GCM */
    EVP_CIPHER_CTX *cipher_ctx = EVP_CIPHER_CTX_new();
    if (!cipher_ctx) {
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_DecryptInit_ex(cipher_ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_CIPHER_CTX_ctrl(cipher_ctx, EVP_CTRL_GCM_SET_IVLEN,
                            sizeof(hdr->nonce), NULL) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_DecryptInit_ex(cipher_ctx, NULL, NULL, file_key, hdr->nonce) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    int plaintext_len = 0;
    int len = 0;

    if (EVP_DecryptUpdate(cipher_ctx, NULL, &len,
                          (const uint8_t *)hdr, sizeof(*hdr)) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    if (EVP_DecryptUpdate(cipher_ctx, out, &len,
                          enc_data, (int)hdr->ciphertext_size) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }
    plaintext_len = len;

    /* Set expected tag */
    if (EVP_CIPHER_CTX_ctrl(cipher_ctx, EVP_CTRL_GCM_SET_TAG,
                            NEB_ENC_TAG_SIZE, (void *)tag) != 1) {
        EVP_CIPHER_CTX_free(cipher_ctx);
        OPENSSL_cleanse(file_key, sizeof(file_key));
        return -1;
    }

    /* Finalize — will verify GCM tag */
    int ret = EVP_DecryptFinal_ex(cipher_ctx, out + len, &len);
    EVP_CIPHER_CTX_free(cipher_ctx);
    OPENSSL_cleanse(file_key, sizeof(file_key));

    if (ret != 1) {
        fprintf(stderr, "neb_enc: authentication failed (tag mismatch)\n");
        return -1;
    }

    plaintext_len += len;
    *bytes_written = (size_t)plaintext_len;
    return 0;
}


/* ================================================================
 * File Encryption
 * ================================================================ */

int
neb_enc_encrypt_file(
    const NEB_ENC_CTX *ctx,
    const char *input_path,
    const char *output_path,
    uint16_t file_type)
{
    if (!ctx || !input_path || !output_path)
        return -1;

    /* Read input file */
    FILE *fin = fopen(input_path, "rb");
    if (!fin) {
        fprintf(stderr, "neb_enc: cannot open '%s'\n", input_path);
        return -1;
    }

    fseek(fin, 0, SEEK_END);
    long file_size = ftell(fin);
    fseek(fin, 0, SEEK_SET);

    if (file_size <= 0) {
        fprintf(stderr, "neb_enc: empty file '%s'\n", input_path);
        fclose(fin);
        return -1;
    }

    uint8_t *plaintext = (uint8_t *)malloc((size_t)file_size);
    if (!plaintext) {
        fprintf(stderr, "neb_enc: out of memory\n");
        fclose(fin);
        return -1;
    }

    if (fread(plaintext, 1, (size_t)file_size, fin) != (size_t)file_size) {
        fprintf(stderr, "neb_enc: read error on '%s'\n", input_path);
        free(plaintext);
        fclose(fin);
        return -1;
    }
    fclose(fin);

    /* Check if file has NEB_SIG_BLOCK appended (160 bytes at end) */
    uint16_t flags = 0;
    if (file_size >= 160) {
        /* Quick heuristic: check commit marker at offset -4 */
        uint32_t marker = 0;
        memcpy(&marker, plaintext + file_size - 4, 4);
        if (marker == 0x4E454253) /* "NEBS" */
            flags |= NEB_ENC_FLAG_SIGNED;
    }

    /* Allocate output buffer */
    size_t out_size = NEB_ENC_HEADER_SIZE + (size_t)file_size + NEB_ENC_TAG_SIZE;
    uint8_t *ciphertext = (uint8_t *)malloc(out_size);
    if (!ciphertext) {
        fprintf(stderr, "neb_enc: out of memory\n");
        free(plaintext);
        return -1;
    }

    /* Encrypt */
    size_t bytes_written = 0;
    int rc = neb_enc_encrypt_buffer(ctx, plaintext, (size_t)file_size,
                                     ciphertext, out_size, &bytes_written,
                                     file_type, flags);
    free(plaintext);

    if (rc != 0) {
        fprintf(stderr, "neb_enc: encryption failed for '%s'\n", input_path);
        free(ciphertext);
        return -1;
    }

    /* Write output file (skipped in dry-run mode) */
    if (ctx->dry_run) {
        if (ctx->verbose) {
            fprintf(stdout, "  Dry run: would write %s (%zu bytes)\n",
                    output_path, bytes_written);
        }
        free(ciphertext);
        return 0;
    }

    FILE *fout = fopen(output_path, "wb");
    if (!fout) {
        fprintf(stderr, "neb_enc: cannot create '%s'\n", output_path);
        free(ciphertext);
        return -1;
    }

    if (fwrite(ciphertext, 1, bytes_written, fout) != bytes_written) {
        fprintf(stderr, "neb_enc: write error on '%s'\n", output_path);
        fclose(fout);
        free(ciphertext);
        return -1;
    }

    fclose(fout);
    free(ciphertext);

    if (ctx->verbose) {
        fprintf(stdout, "  Encrypted: %s -> %s (%ld -> %zu bytes)\n",
                input_path, output_path, file_size, bytes_written);
    }

    return 0;
}


/* ================================================================
 * File Decryption
 * ================================================================ */

int
neb_enc_decrypt_file(
    const NEB_ENC_CTX *ctx,
    const char *input_path,
    const char *output_path)
{
    if (!ctx || !input_path || !output_path)
        return -1;

    /* Read encrypted file */
    FILE *fin = fopen(input_path, "rb");
    if (!fin) {
        fprintf(stderr, "neb_enc: cannot open '%s'\n", input_path);
        return -1;
    }

    fseek(fin, 0, SEEK_END);
    long file_size = ftell(fin);
    fseek(fin, 0, SEEK_SET);

    if (file_size < NEB_ENC_HEADER_SIZE) {
        fprintf(stderr, "neb_enc: file too small '%s'\n", input_path);
        fclose(fin);
        return -1;
    }

    uint8_t *ciphertext = (uint8_t *)malloc((size_t)file_size);
    if (!ciphertext) {
        fprintf(stderr, "neb_enc: out of memory\n");
        fclose(fin);
        return -1;
    }

    if (fread(ciphertext, 1, (size_t)file_size, fin) != (size_t)file_size) {
        fprintf(stderr, "neb_enc: read error on '%s'\n", input_path);
        free(ciphertext);
        fclose(fin);
        return -1;
    }
    fclose(fin);

    /* Allocate plaintext buffer */
    size_t max_plain = (size_t)file_size;
    uint8_t *plaintext = (uint8_t *)malloc(max_plain);
    if (!plaintext) {
        fprintf(stderr, "neb_enc: out of memory\n");
        free(ciphertext);
        return -1;
    }

    /* Decrypt */
    size_t bytes_written = 0;
    int rc = neb_enc_decrypt_buffer(ctx, ciphertext, (size_t)file_size,
                                     plaintext, max_plain, &bytes_written);
    free(ciphertext);

    if (rc != 0) {
        fprintf(stderr, "neb_enc: decryption failed for '%s'\n", input_path);
        free(plaintext);
        return -1;
    }

    /* Write output file (skipped in dry-run mode) */
    if (ctx->dry_run) {
        if (ctx->verbose) {
            fprintf(stdout, "  Dry run: would write %s (%zu bytes)\n",
                    output_path, bytes_written);
        }
        free(plaintext);
        return 0;
    }

    FILE *fout = fopen(output_path, "wb");
    if (!fout) {
        fprintf(stderr, "neb_enc: cannot create '%s'\n", output_path);
        free(plaintext);
        return -1;
    }

    if (fwrite(plaintext, 1, bytes_written, fout) != bytes_written) {
        fprintf(stderr, "neb_enc: write error on '%s'\n", output_path);
        fclose(fout);
        free(plaintext);
        return -1;
    }

    fclose(fout);
    free(plaintext);

    if (ctx->verbose) {
        fprintf(stdout, "  Decrypted: %s -> %s (%ld -> %zu bytes)\n",
                input_path, output_path, file_size, bytes_written);
    }

    return 0;
}


/* ================================================================
 * File Type Detection
 * ================================================================ */

uint16_t
neb_enc_file_type_from_name(const char *filename)
{
    const char *ext = strrchr(filename, '.');
    if (!ext) return 0;
    ext++; /* skip the dot */

    /* NBM-specific: .nbm is the only plaintext format this tool
     * accepts.  EFI/kernel types are still understood when they
     * appear in an existing NEB_ENC_HEADER during decryption. */
    if (strcasecmp(ext, "nbm") == 0)
        return NEB_ENC_FILE_NBM;

    return 0;
}


int
neb_enc_should_encrypt(const char *filename)
{
    const char *ext = strrchr(filename, '.');
    if (!ext) return 0;
    ext++;

    /* NBM-specific: only Nebulon Binary Modules are encrypted. */
    if (strcasecmp(ext, "nbm") == 0)
        return 1;
    return 0;
}


/* ================================================================
 * Batch Operations
 * ================================================================ */



static int
read_file_magic(const char *path, uint32_t *magic)
{
    FILE *probe;
    size_t got;

    if (path == NULL || magic == NULL) return -1;
    probe = fopen(path, "rb");
    if (probe == NULL) return -1;
    got = fread(magic, 1, sizeof(*magic), probe);
    fclose(probe);
    return got == sizeof(*magic) ? 0 : -1;
}


int
neb_enc_batch_encrypt(
    const NEB_ENC_CTX *ctx,
    const char *directory,
    int recursive)
{
    DIR *dir = opendir(directory);
    if (!dir) {
        fprintf(stderr, "neb_enc: cannot open directory '%s'\n", directory);
        return -1;
    }

    int count = 0;
    int failures = 0;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char full_path[NEB_ENC_MAX_PATH];
        snprintf(full_path, sizeof(full_path), "%s/%s", directory, entry->d_name);

        struct stat st;
        if (stat(full_path, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (recursive) {
                if (neb_enc_batch_encrypt(ctx, full_path, recursive) < 0) {
                    failures++;
                }
            }
            continue;
        }

        if (!S_ISREG(st.st_mode)) continue;

        /* NBM-only selection. Keep the .nbm name and detect state by magic. */
        if (neb_enc_should_encrypt(entry->d_name)) {
            uint32_t magic = 0;
            if (read_file_magic(full_path, &magic) != 0) {
                failures++;
                continue;
            }
            if (magic == NEB_ENC_MAGIC_LE) continue;

            uint16_t file_type = neb_enc_file_type_from_name(entry->d_name);
            if (neb_enc_encrypt_file(ctx, full_path, full_path, file_type) == 0) {
                count++;
            } else {
                failures++;
            }
        }
    }

    closedir(dir);

    /* Any failure is a failed batch: callers must not see 0-fail
     * exit status when a file was silently skipped. */
    if (failures != 0) {
        fprintf(stderr, "neb_enc: batch: %d file(s) encrypted, %d failed\n",
                count, failures);
        return -1;
    }

    return count;
}


int
neb_enc_batch_decrypt(
    const NEB_ENC_CTX *ctx,
    const char *directory,
    int recursive)
{
    DIR *dir = opendir(directory);
    if (!dir) {
        fprintf(stderr, "neb_enc: cannot open directory '%s'\n", directory);
        return -1;
    }

    int count = 0;
    int failures = 0;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char full_path[NEB_ENC_MAX_PATH];
        snprintf(full_path, sizeof(full_path), "%s/%s", directory, entry->d_name);

        struct stat st;
        if (stat(full_path, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (recursive) {
                if (neb_enc_batch_decrypt(ctx, full_path, recursive) < 0) {
                    failures++;
                }
            }
            continue;
        }

        if (!S_ISREG(st.st_mode)) continue;

        /* NBM-only: inspect the NBEN header; keep the .nbm name. */
        if (neb_enc_should_encrypt(entry->d_name)) {
            uint32_t magic = 0;
            if (read_file_magic(full_path, &magic) != 0) {
                failures++;
                continue;
            }
            if (magic != NEB_ENC_MAGIC_LE) continue;

            if (neb_enc_decrypt_file(ctx, full_path, full_path) == 0) {
                count++;
            } else {
                failures++;
            }
        }
    }

    closedir(dir);

    if (failures != 0) {
        fprintf(stderr, "neb_enc: batch: %d file(s) decrypted, %d failed\n",
                count, failures);
        return -1;
    }

    return count;
}


/* ================================================================
 * Key File Management
 * ================================================================ */

int
neb_enc_keyfile_load(uint8_t master_key_out[32], uint8_t salt_out[32],
                     const char *keyfile_path)
{
    FILE *f;
    NEB_ENC_KEYFILE kf;
    uint8_t expected_id[8];
    uint8_t extra;
    int valid = 0;

    if (!master_key_out || !salt_out || !keyfile_path)
        return -1;

    f = fopen(keyfile_path, "rb");
    if (!f) {
        fprintf(stderr, "neb_enc: cannot open keyfile '%s'\\n", keyfile_path);
        return -1;
    }

    memset(&kf, 0, sizeof(kf));
    memset(expected_id, 0, sizeof(expected_id));
    if (fread(&kf, 1, sizeof(kf), f) != sizeof(kf))
        goto done;
    if (fread(&extra, 1, 1, f) != 0 || ferror(f))
        goto done;

    if (memcmp(kf.magic, NEB_ENC_KEYFILE_MAGIC, 4) != 0 ||
        kf.version != NEB_ENC_KEYFILE_VERSION ||
        kf.algorithm != NEB_ENC_ALG_AES_256_GCM ||
        kf.key_size != 32)
        goto done;

    /* NBKM v1 direct-DEK mode reserves salt/tag/tail as all-zero bytes. */
    {
        size_t i;
        for (i = 0; i < sizeof(kf.salt); ++i)
            if (kf.salt[i] != 0) goto done;
        for (i = 0; i < sizeof(kf.tag); ++i)
            if (kf.tag[i] != 0) goto done;
        for (i = 0; i < sizeof(kf.reserved); ++i)
            if (kf.reserved[i] != 0) goto done;
    }

    neb_enc_compute_key_id(kf.master_key, sizeof(kf.master_key), expected_id);
    if (memcmp(expected_id, kf.key_id, sizeof(expected_id)) != 0)
        goto done;

    memcpy(master_key_out, kf.master_key, sizeof(kf.master_key));
    memset(salt_out, 0, 32);
    valid = 1;

done:
    fclose(f);
    OPENSSL_cleanse(expected_id, sizeof(expected_id));
    OPENSSL_cleanse(&kf, sizeof(kf));
    if (!valid) {
        OPENSSL_cleanse(master_key_out, 32);
        OPENSSL_cleanse(salt_out, 32);
        fprintf(stderr, "neb_enc: invalid NBKM DEK record\\n");
        return -1;
    }
    return 0;
}
