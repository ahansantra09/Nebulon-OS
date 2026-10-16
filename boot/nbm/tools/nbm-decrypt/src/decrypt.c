/*
 * decrypt.c - decryption operations for nbm-decrypt.
 *
 * Policy layer on top of the shared host encryption library:
 *   - NBM-specific input gate (*.nbm.enc only)
 *   - proof that the plaintext really is an NBM (the 4-byte NBM0
 *     magic is re-checked after GCM authentication succeeds, so a
 *     file encrypted with this key but with some other payload is
 *     reported instead of silently renamed)
 *   - single-file / batch dispatch
 *
 * Authentication note: neb_enc_decrypt_buffer verifies the GCM tag
 * BEFORE any plaintext exists, so a tampered ciphertext fails closed.
 */

#include "decrypt.h"
#include "hostfile.h"
#include "keyfile.h"

#include "neb_encryption.h"
#include "nbm.h"

#include <stdio.h>


static int
decrypt_one(const NEB_ENC_CTX *ctx, const char *input, const char *output)
{
    char auto_output[NEB_ENC_MAX_PATH];
    uint32_t magic;

    if (!neb_host_has_ext(input, ".nbm.enc")) {
        fprintf(stderr,
                "error: '%s' is not a .nbm.enc file - nbm-decrypt "
                "decrypts encrypted NBM images only\n", input);
        return 1;
    }

    if (output == NULL) {
        if (neb_host_drop_ext(input, NEB_ENC_EXTENSION,
                              auto_output, sizeof(auto_output)) != 0) {
            fprintf(stderr, "error: cannot derive output path for '%s'\n",
                    input);
            return 1;
        }
        output = auto_output;
    }

    if (neb_enc_decrypt_file(ctx, input, output) != 0) {
        fprintf(stderr, "error: failed to decrypt '%s'\n", input);
        return 1;
    }

    if (ctx->dry_run) {
        printf("dry run: %s authenticated, nothing written\n", input);
        return 0;
    }

    /*
     * GCM already proved authenticity; this proves the plaintext is
     * the thing this tool claims to handle.
     */
    if (neb_host_read_head(output, &magic, sizeof(magic)) != 0) {
        return 1;
    }

    if (magic != NBM_MAGIC) {
        fprintf(stderr,
                "error: decrypted payload of '%s' is not an NBM image "
                "(magic 0x%08x, expected 0x%08x \"NBM0\")\n",
                input, magic, (uint32_t)NBM_MAGIC);
        return 1;
    }

    if (!ctx->verbose) {
        printf("decrypted: %s -> %s\n", input, output);
    }

    return 0;
}


int
nbmdecrypt_run(const NBMDECRYPT_ARGS *args)
{
    NEB_ENC_CTX ctx;
    char key_id[17];
    int count;

    if (neb_host_key_open(&ctx, args->keyfile,
                          args->verbose, args->dry_run) != 0) {
        return 1;
    }

    neb_host_key_id_hex(&ctx, key_id);

    if (args->batch_dir != NULL) {
        printf("batch: decrypting *.nbm.enc under %s%s%s\n",
               args->batch_dir,
               args->recursive ? " (recursive)" : "",
               args->dry_run ? " [dry run]" : "");

        count = neb_enc_batch_decrypt(&ctx, args->batch_dir,
                                      args->recursive);
        if (count < 0) {
            fprintf(stderr, "error: batch decryption failed\n");
            return 1;
        }

        printf("decrypted %d file(s)  key_id=%s\n", count, key_id);
        return 0;
    }

    return decrypt_one(&ctx, args->input, args->output);
}
