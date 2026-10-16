/*
 * encrypt.c - encryption operations for nbm-encrypt.
 *
 * Policy layer on top of the shared host encryption library:
 *   - NBM-specific input gate (.nbm extension AND the NBM0 magic,
 *     so a mislabelled file can never be encrypted as an NBM)
 *   - single-file / batch dispatch
 *   - consistent reporting
 *
 * The AES-256-GCM itself lives in common/src/encryption/neb_encryption.c.
 */

#include "encrypt.h"
#include "hostfile.h"
#include "keyfile.h"

#include "neb_encryption.h"
#include "nbm.h"

#include <stdio.h>
#include <string.h>


/*
 * NBM-only gate: correct extension, then correct magic.  The magic
 * check is what actually proves the payload is a Nebulon Binary
 * Module rather than some other file renamed to .nbm.
 */
static int
nbm_gate(const char *path)
{
    uint32_t magic;

    if (!neb_host_has_ext(path, ".nbm")) {
        fprintf(stderr,
                "error: '%s' is not a .nbm file - nbm-encrypt encrypts "
                "NBM images only\n", path);
        return -1;
    }

    if (neb_host_read_head(path, &magic, sizeof(magic)) != 0) {
        return -1;
    }

    if (magic != NBM_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBM image "
                "(magic 0x%08x, expected 0x%08x \"NBM0\")\n",
                path, magic, (uint32_t)NBM_MAGIC);
        return -1;
    }

    return 0;
}


static int
encrypt_one(const NEB_ENC_CTX *ctx, const char *input, const char *output)
{
    char auto_output[NEB_ENC_MAX_PATH];
    int n;

    if (nbm_gate(input) != 0) {
        return 1;
    }

    if (output == NULL) {
        n = snprintf(auto_output, sizeof(auto_output), "%s%s",
                     input, NEB_ENC_EXTENSION);
        if (n < 0 || (size_t)n >= sizeof(auto_output)) {
            fprintf(stderr, "error: output path too long for '%s'\n", input);
            return 1;
        }
        output = auto_output;
    }

    if (neb_enc_encrypt_file(ctx, input, output, NEB_ENC_FILE_NBM) != 0) {
        fprintf(stderr, "error: failed to encrypt '%s'\n", input);
        return 1;
    }

    if (!ctx->verbose) {
        printf("encrypted: %s -> %s\n", input, output);
    }

    return 0;
}


int
nbmencrypt_run(const NBMENCRYPT_ARGS *args)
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
        printf("batch: encrypting *.nbm under %s%s%s\n",
               args->batch_dir,
               args->recursive ? " (recursive)" : "",
               args->dry_run ? " [dry run]" : "");

        count = neb_enc_batch_encrypt(&ctx, args->batch_dir,
                                      args->recursive);
        if (count < 0) {
            fprintf(stderr, "error: batch encryption failed\n");
            return 1;
        }

        printf("encrypted %d file(s)  key_id=%s\n", count, key_id);
        return 0;
    }

    return encrypt_one(&ctx, args->input, args->output);
}
