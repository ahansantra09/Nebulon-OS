/*
 * neb_encryption.c - Nebulon Proprietary Code Encryption
 *
 * AES-256-GCM authenticated encryption for .nbm files.
 * Uses OpenSSL for cryptographic operations.
 *
 * Key hierarchy:
 *   Master Key (32 bytes)
 *     -> HKDF-SHA256("NBE-FILE-KEY", file_id)
 *     -> File Key (32 bytes)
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

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/hmac.h>
#include <openssl/err.h>


/* ================================================================
 * HKDF-SHA256 (local implementation — extract then expand)
 * ================================================================ */

static int
hkdf_sha256_extract(
    const uint8_t *salt, size_t salt_len,
    const uint8_t *ikm, size_t ikm_len,
    uint8_t prk_out[32])
{
    unsigned int md_len = 32;
    const uint8_t *s = (salt_len > 0) ? salt : (const uint8_t *)"\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0";
    size_t sl = (salt_len > 0) ? salt_len : 32;
    HMAC(EVP_sha256(), s, (int)sl, ikm, ikm_len, prk_out, &md_len);
    return 0;
}

static int
hkdf_sha256_expand(
    const uint8_t prk[32],
    const uint8_t *info, size_t info_len,
    uint8_t *okm, size_t okm_len)
{
    uint8_t block[32];
    unsigned int md_len = 32;
    size_t done = 0;
    uint8_t counter = 1;

    while (done < okm_len) {
        /* HMAC(prk, (counter-1) || info) with counter appended */
        uint8_t input[256];
        size_t input_len = 0;

        if (done > 0) {
            memcpy(input, block, 32);
            input_len = 32;
        }
        if (info_len > 0 && input_len + info_len <= sizeof(input)) {
            memcpy(input + input_len, info, info_len);
            input_len += info_len;
        }
        input[input_len] = counter;
        input_len++;

        HMAC(EVP_sha256(), prk, 32, input, input_len, block, &md_len);

        size_t to_copy = okm_len - done;
        if (to_copy > 32) to_copy = 32;
        memcpy(okm + done, block, to_copy);
        done += to_copy;
        counter++;
    }
    return 0;
}

static int
neb_hkdf_sha256(
    const uint8_t *ikm, size_t ikm_len,
    const uint8_t *salt, size_t salt_len,
    const uint8_t *info, size_t info_len,
    uint8_t *okm, size_t okm_len)
{
    uint8_t prk[32];
    hkdf_sha256_extract(salt, salt_len, ikm, ikm_len, prk);
    hkdf_sha256_expand(prk, info, info_len, okm, okm_len);
    /* Secure zeroize PRK */
    OPENSSL_cleanse(prk, sizeof(prk));
    return 0;
}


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
 * File Key Derivation
 * ================================================================ */

void
neb_enc_derive_file_key(
    const NEB_ENC_CTX *ctx,
    const uint8_t *file_id, size_t file_id_len,
    uint8_t file_key_out[32])
{
    neb_hkdf_sha256(
        ctx->master_key, 32,
        ctx->salt, 32,
        file_id, file_id_len,
        file_key_out, 32
    );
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

    /* Derive file key from master key + file type as context */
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
ends_with(const char *str, const char *suffix)
{
    size_t slen = strlen(str);
    size_t suffix_len = strlen(suffix);
    if (slen < suffix_len) return 0;
    return strcasecmp(str + slen - suffix_len, suffix) == 0;
}

static char *
build_output_path(const char *input, const char *suffix)
{
    size_t len = strlen(input) + strlen(suffix) + 1;
    char *out = (char *)malloc(len);
    if (out) {
        snprintf(out, len, "%s%s", input, suffix);
    }
    return out;
}

static int
strip_suffix(const char *input, const char *suffix, char *out, size_t out_size)
{
    size_t slen = strlen(input);
    size_t suffix_len = strlen(suffix);
    if (slen < suffix_len) return -1;
    if (strcasecmp(input + slen - suffix_len, suffix) != 0) return -1;
    size_t copy_len = slen - suffix_len;
    if (copy_len >= out_size) return -1;
    memcpy(out, input, copy_len);
    out[copy_len] = '\0';
    return 0;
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

        /* Skip already encrypted files */
        if (ends_with(entry->d_name, NEB_ENC_EXTENSION)) continue;

        /* NBM-only selection: .nbm and nothing else */
        if (neb_enc_should_encrypt(entry->d_name)) {
            uint16_t file_type = neb_enc_file_type_from_name(entry->d_name);
            char *out_path = build_output_path(full_path, NEB_ENC_EXTENSION);
            if (out_path == NULL) {
                failures++;
            } else {
                if (neb_enc_encrypt_file(ctx, full_path, out_path,
                                         file_type) == 0) {
                    count++;
                } else {
                    failures++;
                }
                free(out_path);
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

        /*
         * NBM-only: decrypt *.nbm.enc. An arbitrary .enc file from
         * another subsystem is left alone, not treated as an error.
         */
        if (ends_with(entry->d_name, ".nbm.enc")) {
            char out_path[NEB_ENC_MAX_PATH];
            if (strip_suffix(full_path, NEB_ENC_EXTENSION,
                             out_path, sizeof(out_path)) != 0) {
                failures++;
            } else if (neb_enc_decrypt_file(ctx, full_path, out_path) == 0) {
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
    if (!master_key_out || !salt_out || !keyfile_path)
        return -1;

    FILE *f = fopen(keyfile_path, "rb");
    if (!f) {
        fprintf(stderr, "neb_enc: cannot open keyfile '%s'\n", keyfile_path);
        return -1;
    }

    NEB_ENC_KEYFILE kf;
    if (fread(&kf, 1, sizeof(kf), f) != sizeof(kf)) {
        fprintf(stderr, "neb_enc: read error on keyfile\n");
        fclose(f);
        return -1;
    }
    fclose(f);

    if (memcmp(kf.magic, NEB_ENC_KEYFILE_MAGIC, 4) != 0) {
        fprintf(stderr, "neb_enc: invalid keyfile magic\n");
        return -1;
    }

    memcpy(master_key_out, kf.master_key, 32);
    memcpy(salt_out, kf.salt, 32);
    return 0;
}
