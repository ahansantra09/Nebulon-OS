/*
 * sign.c - NCFG signing operations for ncfg-sign.
 *
 * Signing contract
 * ----------------
 * The bootloader verifies the external signature with
 * neb_verify_ncfg():  signed region = [0..mutable_offset), or
 * [0..security_offset) when mutable_offset == 0;  data_hash =
 * SHA-256(signed region), signature over metadata + hash, checked
 * against the embedded NCFG_TRUSTED_PUBKEY.  This tool therefore
 * signs the SIGNED REGION (never the mutable tail or the security
 * block) and appends the 160-byte NEB_SIG_BLOCK as the last bytes
 * of the file.
 *
 * Before hashing it stamps NCFG_FLAG_SIGNED into the header and
 * refreshes the CRC-32 over [0..security_offset) - both live inside
 * the covered bytes, so they must be final first.  The in-file
 * NCFG_SECURITY signature fields stay reserved (see spec.md):
 * signing lives entirely in the external trailer, exactly like
 * .nbt and .nbm - one mechanism, one verifier.
 *
 * Re-signing is idempotent: an existing NEB_SIG_BLOCK whose hash
 * matches the signed region is replaced rather than stacked.  An
 * edit (ncfg-edit save, mkncfg rebuild) drops the trailer entirely,
 * so deploy always signs after the last edit.
 */

#include "sign.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_sign.h"
#include "ncfg.h"
#include "ncfg_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/sha.h>


/*
 * Derive the signed region from the NCFG header.  Returns 0 on
 * success, -1 if the header cannot describe a signable region.
 *
 * Must apply the SAME rule as neb_verify_ncfg() - if the two ever
 * disagree the boot chain rejects every file this tool signs.
 */
static int
ncfg_signed_region(const uint8_t *data, size_t size, size_t *out_signed,
                   uint32_t *out_security)
{
    uint32_t mutable_off;
    uint32_t security_off;
    uint32_t string_off;

    if (size < NCFG_HEADER_SIZE) {
        return -1;
    }

    memcpy(&string_off,  data + 0x1C, 4);   /* string_offset */
    memcpy(&security_off, data + 0x24, 4);  /* security_offset */
    memcpy(&mutable_off,  data + 0x28, 4);  /* mutable_offset */

    if (security_off < NCFG_HEADER_SIZE ||
        (uint64_t)security_off + NCFG_SECURITY_SIZE > size) {
        return -1;
    }

    if (mutable_off != 0) {
        if (mutable_off < string_off || mutable_off > security_off) {
            return -1;
        }
        *out_signed = (size_t)mutable_off;
    } else {
        *out_signed = (size_t)security_off;
    }

    *out_security = security_off;
    return 0;
}


/*
 * Length of the signable payload.  If the file ends in a live
 * NEB_SIG_BLOCK (marker + algorithm + hash all consistent with the
 * file's signed region) that block is excluded so re-signing
 * replaces it.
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
    size_t signed_len;
    uint32_t security_off;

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

    if (ncfg_signed_region(data, size - NEB_SIG_BLOCK_SIZE,
                           &signed_len, &security_off) != 0) {
        return size;    /* malformed header: let validate_ncfg report it */
    }

    SHA256(data, signed_len, digest);

    if (memcmp(digest, blk->data_hash, 32) != 0) {
        *err = "carries a NEB_SIG_BLOCK that does not match the file "
               "(modified after signing); rebuild the configuration "
               "before re-signing";
        return size;
    }

    return size - NEB_SIG_BLOCK_SIZE;
}


/*
 * Refuse anything that is not a structurally sound NCFG file.
 * Magic first (clear message), then the shared libncfg validator so
 * a signed payload can never disagree with what the loader will
 * accept.
 */
static int
validate_ncfg(const uint8_t *data, size_t size, const char *path)
{
    NCFG_HANDLE *handle = NULL;
    NCFG_ERROR_CODE rc;
    uint32_t magic;

    if (size < sizeof(NCFG_HEADER)) {
        fprintf(stderr, "error: '%s' is smaller than an NCFG header\n", path);
        return -1;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NCFG_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NCFG image "
                "(magic 0x%08X, expected 0x%08X \"NCFG\")\n",
                path, magic, (uint32_t)NCFG_MAGIC);
        return -1;
    }

    rc = ncfg_open(&handle, (void *)data, size);
    if (rc != NCFG_SUCCESS) {
        fprintf(stderr, "error: '%s': ncfg_open failed (%d)\n",
                path, (int)rc);
        return -1;
    }

    rc = ncfg_validate(handle);

    if (rc != NCFG_SUCCESS) {
        fprintf(stderr,
                "error: '%s' fails NCFG structural validation (%d)\n",
                path, (int)rc);
        ncfg_close(handle);
        return -1;
    }

    ncfg_close(handle);
    return 0;
}


int
ncfgsign_run(const NCFGSIGN_ARGS *args)
{
    uint8_t *data = NULL;
    uint8_t *out = NULL;
    uint8_t raw_key[32];
    NEB_SIG_BLOCK blk;
    NCFG_HEADER *hdr;
    NCFG_SECURITY *sec;
    size_t size = 0;
    size_t payload;
    size_t signed_len = 0;
    uint32_t security_off = 0;
    const char *trailer_err = NULL;
    const char *dest;
    const char *source;
    int sign_rc;
    int rc = 1;
    int i;

    neb_secure_zeroize(raw_key, sizeof(raw_key));
    memset(&blk, 0, sizeof(blk));

    if (!neb_host_has_ext(args->in, ".ncfg")) {
        fprintf(stderr,
                "error: '%s' is not a .ncfg file - ncfg-sign signs "
                "configurations only\n", args->in);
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

    if (validate_ncfg(data, payload, args->in) != 0) {
        goto out;
    }

    if (ncfg_signed_region(data, payload, &signed_len, &security_off) != 0) {
        fprintf(stderr,
                "error: '%s': header does not describe a signable region\n",
                args->in);
        goto out;
    }

    /*
     * Stamp SIGNED and refresh the CRC before anything is hashed:
     * header flags and checksum are covered bytes.
     */
    hdr = (NCFG_HEADER *)data;
    hdr->flags |= NCFG_FLAG_SIGNED;

    sec = (NCFG_SECURITY *)(data + security_off);
    sec->checksum = ncfg_compute_crc32(data, security_off);

    if (neb_pem_load_privkey(args->key, raw_key) != 0) {
        goto out;
    }

    sign_rc = neb_sign_data(data, signed_len,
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
    printf("  region: [0..%zu)  security block @%u\n",
           signed_len, (unsigned)security_off);
    printf("  alg:   ed25519  keyver=%u  secver=%u\n",
           (unsigned)args->key_version, (unsigned)args->security_version);
    printf("  key_id: ");
    for (i = 0; i < 8; i++) {
        printf("%02x", blk.key_id[i]);
    }
    printf("\n");

    if (args->verbose) {
        if (hdr->mutable_offset != 0) {
            printf("  mutable region: [%u..%u)  CRC32-only\n",
                   (unsigned)hdr->mutable_offset, (unsigned)security_off);
        } else {
            printf("  mutable region: none (whole file signed)\n");
        }
        printf("  key:            %s\n", args->key);
        printf("  result:         ok\n");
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
