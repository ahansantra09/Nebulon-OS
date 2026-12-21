/*
 * sign.c - NBA signing operations for nba-sign.
 *
 * Signing contract
 * ----------------
 * The bootloader verifies the external signature with
 * neb_verify_nba():  data_hash = SHA-256(the image, everything
 * before the trailer), signature over the metadata + hash, checked
 * against the embedded NBA_TRUSTED_PUBKEY.  So this tool signs the
 * WHOLE image and appends the 160-byte NEB_SIG_BLOCK as its last
 * bytes - one mechanism, one verifier, exactly like .nbt and .ncfg.
 *
 * The header's total_size (@0x1E) is the authoritative image
 * length: an unsigned file is exactly total_size bytes, a signed
 * one total_size + 160.  Structural validation enforces that, so a
 * signed payload can never disagree with what neb_verify_nba()
 * hashes.
 *
 * NBA has no mutable region, no in-file signature fields and no
 * CRC-32: the header's reserved bytes stay zero and signing lives
 * entirely in the external trailer.
 *
 * Re-signing is idempotent: an existing NEB_SIG_BLOCK whose hash
 * matches its payload is replaced rather than stacked.  An edit
 * drops the trailer entirely (mknba always writes unsigned output),
 * so deploy signs after the last rebuild.
 */

#include "sign.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_sign.h"
#include "nba.h"
#include "nba_manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/sha.h>


/*
 * Length of the signable payload.  If the file ends in a live
 * NEB_SIG_BLOCK (marker + algorithm + hash all consistent with the
 * bytes before it) that block is excluded so re-signing replaces it.
 *
 * A marker-matching block whose hash does NOT match means the file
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
        *err = "carries a NEB_SIG_BLOCK that does not match the file "
               "(modified after signing); rebuild the animation with "
               "mknba before re-signing";
        return size;
    }

    return size - NEB_SIG_BLOCK_SIZE;
}


/*
 * Refuse anything that is not a structurally sound NBA image.
 * Magic first (clear message), then the shared libnba validator so
 * a signed payload can never disagree with what the loader will
 * accept.  Called with the payload only - header.total_size must
 * equal the payload exactly, so trailing garbage is refused too.
 */
static int
validate_image(const uint8_t *data, size_t size, const char *path)
{
    const char *reason = NULL;
    uint32_t magic;

    if (size < NBA_HEADER_SIZE) {
        fprintf(stderr, "error: '%s' is smaller than an NBA header\n",
                path);
        return -1;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBA_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBA image "
                "(magic 0x%08X, expected 0x%08X \"NBA2\")\n",
                path, magic, (uint32_t)NBA_MAGIC);
        return -1;
    }

    if (nba_validate(data, size, &reason) != NBA_SUCCESS) {
        fprintf(stderr,
                "error: '%s' fails NBA structural validation: %s\n",
                path, (reason != NULL) ? reason : "invalid image");
        return -1;
    }

    return 0;
}


int
nbasign_run(const NBASIGN_ARGS *args)
{
    uint8_t *data = NULL;
    uint8_t *out = NULL;
    uint8_t *manifest = NULL;
    uint8_t *manifest_out = NULL;
    uint8_t raw_key[32];
    NEB_SIG_BLOCK blk;
    size_t size = 0;
    size_t payload;
    size_t manifest_body_size = 0;
    size_t manifest_out_size = 0;
    const char *trailer_err = NULL;
    const char *dest;
    const char *source;
    char manifest_dest[4096];
    const NBA_HEADER *hdr;
    int sign_rc;
    int rc = 1;
    int i;

    neb_secure_zeroize(raw_key, sizeof(raw_key));
    memset(&blk, 0, sizeof(blk));

    if (!neb_host_has_ext(args->in, ".nba")) {
        fprintf(stderr,
                "error: '%s' is not a .nba file - nba-sign signs "
                "animations only\n", args->in);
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

    if (validate_image(data, payload, args->in) != 0) {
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
        fprintf(stderr, "error: out of memory building signed file\n");
        goto out;
    }

    memcpy(out, data, payload);
    memcpy(out + payload, &blk, NEB_SIG_BLOCK_SIZE);

    source = args->in;
    dest = (args->out != NULL) ? args->out : args->in;

    if (neb_host_write_file(dest, out, payload + NEB_SIG_BLOCK_SIZE) != 0) {
        goto out;
    }

    hdr = (const NBA_HEADER *)data;

    /* Create a detached signed table of per-frame hashes. */
    if (nba_manifest_size(hdr->frame_count, &manifest_body_size) != 0 ||
        manifest_body_size > SIZE_MAX - NBA_MANIFEST_SIG_SIZE) {
        fprintf(stderr, "error: invalid NBA frame count for manifest\n");
        goto out;
    }
    manifest_out_size = manifest_body_size + NBA_MANIFEST_SIG_SIZE;
    manifest = malloc(manifest_body_size);
    manifest_out = malloc(manifest_out_size);
    if (manifest == NULL || manifest_out == NULL) {
        fprintf(stderr, "error: out of memory building NBA manifest\n");
        goto out;
    }
    if (nba_manifest_build(data, payload, manifest, manifest_body_size) != 0) {
        fprintf(stderr, "error: could not build NBA frame manifest\n");
        goto out;
    }
    sign_rc = neb_sign_data(manifest, manifest_body_size,
                            raw_key, sizeof(raw_key),
                            args->key_version, args->security_version,
                            0, 0, &blk);
    neb_secure_zeroize(raw_key, sizeof(raw_key));
    if (sign_rc != 0) {
        fprintf(stderr, "error: NBA manifest signing failed: %s\n",
                neb_sig_result_str((NEB_SIG_RESULT)sign_rc));
        goto out;
    }
    memcpy(manifest_out, manifest, manifest_body_size);
    memcpy(manifest_out + manifest_body_size, &blk, NBA_MANIFEST_SIG_SIZE);
    {
        size_t dest_len = strlen(dest);
        if (dest_len < 4 || strcmp(dest + dest_len - 4, ".nba") != 0 ||
            dest_len + 1 >= sizeof(manifest_dest)) {
            fprintf(stderr, "error: cannot derive .nbam path from output\n");
            goto out;
        }
        memcpy(manifest_dest, dest, dest_len);
        manifest_dest[dest_len] = 'm';
        manifest_dest[dest_len + 1] = '\0';
    }
    if (neb_host_write_file(manifest_dest, manifest_out, manifest_out_size) != 0) {
        fprintf(stderr, "error: failed to write signed frame manifest: %s\n",
                manifest_dest);
        goto out;
    }

    printf("signed: %s -> %s\n", source, dest);
    printf("  manifest: %s (%zu bytes)\n", manifest_dest, manifest_out_size);
    printf("  file:  %zu bytes + %d-byte NEB_SIG_BLOCK = %zu bytes\n",
           payload, NEB_SIG_BLOCK_SIZE, payload + NEB_SIG_BLOCK_SIZE);
    printf("  region: [0..%zu)  whole image (%ux%u, %u frames)\n",
           payload, (unsigned)hdr->width, (unsigned)hdr->height,
           (unsigned)hdr->frame_count);
    printf("  alg:   ed25519  keyver=%u  secver=%u\n",
           (unsigned)args->key_version, (unsigned)args->security_version);
    printf("  key_id: ");
    for (i = 0; i < 8; i++) {
        printf("%02x", blk.key_id[i]);
    }
    printf("\n");

    if (args->verbose) {
        printf("  key:            %s\n", args->key);
        printf("  result:         ok\n");
    }

    rc = 0;

out:
    if (out != NULL) {
        free(out);
    }
    if (manifest != NULL) free(manifest);
    if (manifest_out != NULL) free(manifest_out);
    if (data != NULL) {
        free(data);
    }
    neb_secure_zeroize(raw_key, sizeof(raw_key));
    return rc;
}
