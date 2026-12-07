/*
 * sign.c - NBM signing operations for nbm-sign.
 *
 * Signing contract
 * ----------------
 * The bootloader verifies the external signature with
 * neb_verify_nbm():  data_hash  = SHA-256(image),  signature over
 * the metadata + hash, checked against the embedded TRUSTED_PUBKEY.
 * So this tool signs the WHOLE image and appends the 160-byte
 * NEB_SIG_BLOCK as the last bytes of the file.
 *
 * That is intentionally the only region nbm-sign knows about. There
 * are no per-format regions here: NBT/NCFG/NVTX images are signed by
 * the tools that own those formats.
 *
 * Re-signing is idempotent: an existing NEB_SIG_BLOCK whose hash
 * matches its payload is replaced rather than stacked.
 */

#include "sign.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_sign.h"
#include "nbm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/sha.h>


/*
 * Length of the signable payload.  If the file ends in a live
 * NEB_SIG_BLOCK (marker + algorithm + hash all consistent with the
 * bytes before it) that block is excluded so re-signing replaces it.
 *
 * A marker-matching block whose hash does NOT match means the image
 * was modified after signing; that is reported through *err and the
 * file is refused instead of silently re-signed.
 */
static size_t
payload_length(const uint8_t *data, size_t size, const char **err)
{
    const NEB_SIG_BLOCK *blk;
    uint8_t digest[32];

    *err = NULL;

    if (size <= NEB_SIG_BLOCK_SIZE) {
        return size;
    }

    blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

    if (blk->commit_marker != NEB_SIG_COMMIT_MARKER) {
        return size;    /* never signed */
    }

    if (blk->algorithm != NEB_SIG_ALG_ED25519 &&
        blk->algorithm != NEB_SIG_ALG_ECDSA_P384) {
        return size;    /* marker coincidence, not a signature block */
    }

    SHA256(data, size - NEB_SIG_BLOCK_SIZE, digest);

    if (memcmp(digest, blk->data_hash, 32) != 0) {
        *err = "carries a NEB_SIG_BLOCK that does not match the image "
               "(modified after signing); rebuild the image before re-signing";
        return size;
    }

    return size - NEB_SIG_BLOCK_SIZE;
}


/*
 * Refuse anything that is not a structurally sound NBM image.
 * Magic first (clear message), then the shared libnbm validator so a
 * signed payload can never disagree with what the loader will accept.
 */
static int
validate_nbm(const uint8_t *data, size_t size, const char *path)
{
    NBM_HANDLE handle;
    NBM_ERROR_CODE rc;
    uint32_t magic;

    if (size < sizeof(NBM_HEADER)) {
        fprintf(stderr, "error: '%s' is smaller than an NBM header\n", path);
        return -1;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBM_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBM image "
                "(magic 0x%08x, expected 0x%08x \"NBM0\")\n",
                path, magic, (uint32_t)NBM_MAGIC);
        return -1;
    }

    memset(&handle, 0, sizeof(handle));

    rc = nbm_open(&handle, (void *)data, size);
    if (rc != NBM_SUCCESS) {
        fprintf(stderr, "error: '%s': nbm_open failed (%d)\n", path, (int)rc);
        return -1;
    }

    rc = nbm_validate(&handle);
    if (rc != NBM_SUCCESS) {
        nbm_close(&handle);
        fprintf(stderr,
                "error: '%s' fails NBM structural validation (%d)\n",
                path, (int)rc);
        return -1;
    }

    /* A new image has exactly one authority: the final trailer.
     * Refuse legacy internally signed images rather than stacking signatures. */
    if ((handle.header->flags & NBM_FLAG_SIGNED) != 0) {
        nbm_close(&handle);
        fprintf(stderr,
                "error: '%s' carries a legacy internal signature; rebuild it unsigned before final signing\n",
                path);
        return -1;
    }

    rc = nbm_checksum(&handle);
    nbm_close(&handle);
    if (rc != NBM_SUCCESS) {
        fprintf(stderr,
                "error: '%s' fails NBM CRC-64 validation (%d)\n",
                path, (int)rc);
        return -1;
    }

    return 0;
}


int
nbmsign_run(const NBMSIGN_ARGS *args)
{
    uint8_t *data = NULL;
    uint8_t *out = NULL;
    uint8_t raw_key[32];
    NEB_SIG_BLOCK blk;
    size_t size = 0;
    size_t payload;
    const char *trailer_err = NULL;
    const char *dest;
    const char *source;
    int sign_rc;
    int rc = 1;
    int i;

    neb_secure_zeroize(raw_key, sizeof(raw_key));
    memset(&blk, 0, sizeof(blk));

    if (!neb_host_has_ext(args->in, ".nbm")) {
        fprintf(stderr,
                "error: '%s' is not a .nbm file - nbm-sign signs "
                "NBM images only\n", args->in);
        return 1;
    }

    data = neb_host_read_file(args->in, &size);
    if (data == NULL) {
        return 1;
    }

    /*
     * Sign the image itself, never a stale signature block.
     */
    payload = payload_length(data, size, &trailer_err);
    if (trailer_err != NULL) {
        fprintf(stderr, "error: '%s' %s\n", args->in, trailer_err);
        goto out;
    }

    if (payload != size) {
        printf("re-sign: replacing existing %zu-byte NEB_SIG_BLOCK\n",
               size - payload);
    }

    if (validate_nbm(data, payload, args->in) != 0) {
        goto out;
    }

    if (neb_pem_load_privkey(args->key, raw_key) != 0) {
        goto out;
    }

    sign_rc = neb_sign_data(data, payload,
                            raw_key, sizeof(raw_key),
                            args->key_version,
                            args->security_version,
                            0,      /* max_lifetime: default policy */
                            0,      /* flags */
                            &blk);

    neb_secure_zeroize(raw_key, sizeof(raw_key));

    if (sign_rc != 0) {
        fprintf(stderr, "error: signing failed: %s\n",
                neb_sig_result_str((NEB_SIG_RESULT)sign_rc));
        goto out;
    }

    out = malloc(payload + NEB_SIG_BLOCK_SIZE);
    if (out == NULL) {
        fprintf(stderr, "error: out of memory building signed image\n");
        goto out;
    }

    memcpy(out, data, payload);
    memcpy(out + payload, &blk, NEB_SIG_BLOCK_SIZE);

    source = args->in;
    dest = (args->out != NULL) ? args->out : args->in;

    if (neb_host_write_file(dest, out, payload + NEB_SIG_BLOCK_SIZE) != 0) {
        goto out;
    }

    printf("signed: %s -> %s\n", source, dest);
    printf("  image:  %zu bytes + %d-byte NEB_SIG_BLOCK = %zu bytes\n",
           payload, NEB_SIG_BLOCK_SIZE, payload + NEB_SIG_BLOCK_SIZE);
    printf("  alg:    ed25519  keyver=%u  secver=%u\n",
           (unsigned)args->key_version, (unsigned)args->security_version);
    printf("  key_id: ");
    for (i = 0; i < 8; i++) {
        printf("%02x", blk.key_id[i]);
    }
    printf("\n");

    if (args->verbose) {
        printf("  signed region: [0..%zu)\n", payload);
        printf("  key:           %s\n", args->key);
        printf("  result:        ok\n");
    }

    rc = 0;

out:
    if (out != NULL) {
        free(out);
    }
    if (data != NULL) {
        free(data);
    }
    neb_secure_zeroize(raw_key, sizeof(raw_key));
    return rc;
}
