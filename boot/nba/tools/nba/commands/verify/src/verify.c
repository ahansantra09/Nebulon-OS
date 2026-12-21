/*
 * verify.c - verification checks for nba-verify.
 *
 * Two independent checks are available:
 *
 *   [boot]    neb_verify_nba() from libnbmcrypto.a - the EXACT
 *             routine nebuloader runs, against the
 *             NBA_TRUSTED_PUBKEY baked into the bootloader.  This is
 *             the default and answers the only question that matters
 *             at boot: will the animation play?
 *
 *   [key]     neb_verify_signature() from the host signing library
 *             against an explicit public key PEM.  Used for
 *             key-rotation review and negative testing (a
 *             deliberately wrong key).
 *
 * NBA signs the whole image: the header's total_size (@0x1E) is the
 * image length, the 160-byte NEB_SIG_BLOCK follows it.  There is no
 * mutable region and no in-file signature state, so unlike nbm-verify
 * there is no -internal mode either.
 */

#include "verify.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_verify.h"     /* boot verifier  */
#include "neb_sign.h"       /* host verifier  */
#include "nba.h"            /* header layout  */
#include "nba_manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>


static void
print_key_id(const uint8_t *key_id)
{
    int i;

    for (i = 0; i < 8; i++) {
        printf("%02x", key_id[i]);
    }
}


/*
 * Image length (the signed region) from the NBA header.  The file
 * must be exactly the image (unsigned) or image + NEB_SIG_BLOCK
 * (signed); anything else is structurally broken.
 * Returns -1 on a malformed header.
 */
static int
signed_region(const uint8_t *data, size_t size, size_t *out)
{
    uint32_t total_size;

    if (size < NBA_HEADER_SIZE) {
        return -1;
    }

    memcpy(&total_size, data + 0x1E, 4);    /* NBA_HEADER.total_size */

    if (total_size < NBA_HEADER_SIZE) {
        return -1;
    }

    if ((size_t)total_size != size &&
        (size_t)total_size + NEB_SIG_BLOCK_SIZE != size) {
        return -1;
    }

    *out = (size_t)total_size;
    return 0;
}


/* ----------------------------------------------------------------
 * External signature, boot trust anchor (the default check).
 * ---------------------------------------------------------------- */

static int
check_external_boot(const uint8_t *data, size_t size, int verbose)
{
    NEB_VERIFY_RESULT result;

    neb_verify_set_time((uint64_t)time(NULL));
    result = neb_verify_nba(data, size);

    printf("  [external/boot ] neb_verify_nba         : %s\n",
           neb_verify_result_str(result));

    if (verbose && result == NEB_VERIFY_OK) {
        size_t region = 0;

        if (signed_region(data, size, &region) == 0) {
            printf("      region=[0..%zu)  trust anchor=embedded NBA_TRUSTED_PUBKEY\n",
                   region);
        }
    }

    return (result == NEB_VERIFY_OK) ? 0 : 1;
}


/* ----------------------------------------------------------------
 * External signature, explicit public key.
 * ---------------------------------------------------------------- */

static int
check_external_key(const uint8_t *data, size_t size,
                   const uint8_t pub[32], int verbose)
{
    const NEB_SIG_BLOCK *blk;
    size_t region = 0;
    int result;

    if (size <= NEB_SIG_BLOCK_SIZE) {
        printf("  [external/key  ] NEB_SIG_BLOCK         : NOT SIGNED\n");
        return 1;
    }

    if (signed_region(data, size, &region) != 0) {
        printf("  [external/key  ] header                : MALFORMED\n");
        return 1;
    }

    blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

    result = neb_verify_signature(
        data, region,
        blk,
        pub, 32,
        NULL, 0,           /* revocation list: none supplied */
        0,                  /* min_security_version: none     */
        0,                  /* max lifetime: library default  */
        (uint64_t)time(NULL)
    );

    printf("  [external/key  ] neb_verify_signature  : %s\n",
           neb_sig_result_str((NEB_SIG_RESULT)result));

    if (verbose && result == NEB_SIG_OK) {
        printf("      region=[0..%zu)  key_id=", region);
        print_key_id(blk->key_id);
        printf("\n");
    }

    return (result == NEB_SIG_OK) ? 0 : 1;
}


/*
 * Verify an optional detached .nbam manifest against the boot trust
 * anchor and every frame. Missing manifests are accepted only for
 * legacy NBA v2 files; a present but invalid manifest is a hard failure.
 */
static int
check_frame_manifest(const uint8_t *data, size_t image_size,
                     const char *image_path)
{
    char manifest_path[4096];
    size_t path_len = strlen(image_path);
    uint8_t *manifest;
    size_t manifest_size = 0;
    const NBA_HEADER *hdr = (const NBA_HEADER *)data;

    if (path_len + 2 > sizeof(manifest_path)) {
        printf("  [manifest] path too long\n");
        return 1;
    }
    memcpy(manifest_path, image_path, path_len);
    manifest_path[path_len] = 'm';
    manifest_path[path_len + 1] = '\0';

    manifest = neb_host_read_file(manifest_path, &manifest_size);
    if (manifest == NULL) {
        printf("  [manifest] absent (legacy whole-image verification)\n");
        return 0;
    }

    if (nba_manifest_verify_header(data, image_size,
                                   manifest, manifest_size) != 0) {
        printf("  [manifest] INVALID (signature or image binding)\n");
        free(manifest);
        return 1;
    }

    for (uint32_t i = 0; i < hdr->frame_count; ++i) {
        if (nba_manifest_verify_frame(data, image_size,
                                      manifest, manifest_size, i) != 0) {
            printf("  [manifest] frame %u INVALID\n", (unsigned)i);
            free(manifest);
            return 1;
        }
    }
    printf("  [manifest] PASS (%u authenticated frames)\n",
           (unsigned)hdr->frame_count);
    free(manifest);
    return 0;
}

/* ----------------------------------------------------------------
 * Driver.
 * ---------------------------------------------------------------- */

int
nbaverify_run(const NBAVERIFY_ARGS *args)
{
    uint8_t *data = NULL;
    size_t size = 0;
    size_t region = 0;
    const NBA_HEADER *hdr;
    uint8_t pub[32];
    uint32_t magic;
    int failures = 0;

    memset(pub, 0, sizeof(pub));

    if (!neb_host_has_ext(args->file, ".nba")) {
        fprintf(stderr,
                "error: '%s' is not a .nba file - nba-verify verifies "
                "animations only\n", args->file);
        return 2;
    }

    data = neb_host_read_file(args->file, &size);
    if (data == NULL) {
        return 2;
    }

    if (size < NBA_HEADER_SIZE) {
        fprintf(stderr, "error: '%s' is too small to be an NBA file\n",
                args->file);
        free(data);
        return 2;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBA_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBA image "
                "(magic 0x%08X, expected 0x%08X \"NBA2\")\n",
                args->file, magic, (uint32_t)NBA_MAGIC);
        free(data);
        return 2;
    }

    hdr = (const NBA_HEADER *)data;

    printf("file:    %s (%zu bytes)\n", args->file, size);
    printf("layout:  %ux%u, %u frames @%u fps, total_size=%u\n",
           (unsigned)hdr->width, (unsigned)hdr->height,
           (unsigned)hdr->frame_count, (unsigned)hdr->fps,
           (unsigned)hdr->total_size);

    if (signed_region(data, size, &region) != 0) {
        fprintf(stderr,
                "error: '%s' is structurally broken: total_size=%u does "
                "not match the file (%zu bytes; signed files are "
                "total_size + %d)\n",
                args->file, (unsigned)hdr->total_size, size,
                NEB_SIG_BLOCK_SIZE);
        free(data);
        return 2;
    }

    printf("region:  [0..%zu)  whole image (NBA has no mutable region)\n",
           region);

    if (size > NEB_SIG_BLOCK_SIZE) {
        const NEB_SIG_BLOCK *blk =
            (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

        if (blk->commit_marker == NEB_SIG_COMMIT_MARKER) {
            printf("key_id:  ");
            print_key_id(blk->key_id);
            printf("  alg=%s  keyver=%u  secver=%u\n",
                   (blk->algorithm == NEB_SIG_ALG_ED25519) ? "ed25519"
                                                           : "other",
                   (unsigned)blk->key_version,
                   (unsigned)blk->security_version);
        } else {
            printf("key_id:  no NEB_SIG_BLOCK trailer present\n");
        }
    }

    printf("checks:\n");

    if (args->key != NULL) {
        if (neb_pem_load_pubkey(args->key, pub) != 0) {
            free(data);
            return 2;
        }
        printf("anchor:  explicit key %s\n", args->key);
        failures += check_external_key(data, size, pub, args->verbose);
    } else {
        printf("anchor:  bootloader NBA_TRUSTED_PUBKEY (embedded)\n");
        failures += check_external_boot(data, size, args->verbose);
        failures += check_frame_manifest(data, region, args->file);
    }

    printf("result:  %s\n", (failures == 0) ? "PASS" : "FAIL");

    memset(pub, 0, sizeof(pub));
    free(data);

    return (failures == 0) ? 0 : 1;
}
