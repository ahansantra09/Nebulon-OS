/*
 * sign.c - NBT signing operations for nbt-sign.
 *
 * Signing contract
 * ----------------
 * The bootloader verifies the external signature with
 * neb_verify_nbt():  data_hash  = SHA-256(file),  signature over
 * the metadata + hash, checked against the embedded
 * NBT_TRUSTED_PUBKEY.  So this tool signs the WHOLE file and
 * appends the 160-byte NEB_SIG_BLOCK as its last bytes.
 *
 * The in-file NBT_SECURITY signature field stays reserved (see
 * spec.md): signing lives entirely in the external trailer, exactly
 * like .nbm - one mechanism, one verifier.
 *
 * Re-signing is idempotent: an existing NEB_SIG_BLOCK whose hash
 * matches its payload is replaced rather than stacked.
 */

#include "sign.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_sign.h"
#include "nbt.h"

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
               "(modified after signing); rebuild the table before re-signing";
        return size;
    }

    return size - NEB_SIG_BLOCK_SIZE;
}


/*
 * Refuse anything that is not a structurally sound NBT file.
 * Magic first (clear message), then the shared libnbt validator so
 * a signed payload can never disagree with what the loader will
 * accept.
 */
static int
validate_nbt(const uint8_t *data, size_t size, const char *path)
{
    NBT_HANDLE handle;
    NBT_ERROR_CODE rc;
    uint32_t magic;

    if (size < sizeof(NBT_HEADER)) {
        fprintf(stderr, "error: '%s' is smaller than an NBT header\n", path);
        return -1;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBT_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBT image "
                "(magic 0x%08X, expected 0x%08X \"NBTT\")\n",
                path, magic, (uint32_t)NBT_MAGIC);
        return -1;
    }

    memset(&handle, 0, sizeof(handle));

    rc = nbt_open(&handle, (void *)data, size);
    if (rc != NBT_SUCCESS) {
        fprintf(stderr, "error: '%s': nbt_open failed (%d)\n", path, (int)rc);
        return -1;
    }

    rc = nbt_parse(&handle);
    if (rc != NBT_SUCCESS) {
        fprintf(stderr, "error: '%s': nbt_parse failed (%d)\n", path, (int)rc);
        return -1;
    }

    rc = nbt_validate(&handle);

    if (rc != NBT_SUCCESS) {
        fprintf(stderr,
                "error: '%s' fails NBT structural validation (%d)\n",
                path, (int)rc);
        return -1;
    }

    return 0;
}


int
nbtsign_run(const NBTSIGN_ARGS *args)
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

    if (!neb_host_has_ext(args->in, ".nbt")) {
        fprintf(stderr,
                "error: '%s' is not a .nbt file - nbt-sign signs "
                "boot tables only\n", args->in);
        return 1;
    }

    data = neb_host_read_file(args->in, &size);
    if (data == NULL) {
        return 1;
    }

    /*
     * Sign the file itself, never a stale signature block.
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

    if (validate_nbt(data, payload, args->in) != 0) {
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

    printf("signed: %s -> %s\n", source, dest);
    printf("  file:  %zu bytes + %d-byte NEB_SIG_BLOCK = %zu bytes\n",
           payload, NEB_SIG_BLOCK_SIZE, payload + NEB_SIG_BLOCK_SIZE);
    printf("  alg:   ed25519  keyver=%u  secver=%u\n",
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
