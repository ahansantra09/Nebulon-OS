/*
 * verify.c - verification checks for nbm-verify.
 *
 * Three independent checks are available:
 *
 *   [external / boot]   neb_verify_nbm() from libnbmcrypto.a - the
 *                       EXACT routine nebuloader runs, against the
 *                       TRUSTED_PUBKEY baked into the bootloader.
 *                       This is the default and answers the only
 *                       question that matters at boot: will it load?
 *
 *   [external / key]    neb_verify_signature() from the host signing
 *                       library against an explicit public key PEM.
 *                       Used for key-rotation review and negative
 *                       testing (a deliberately wrong key).
 *
 *   [internal]          libnbm's NBM_FLAG_SIGNED path - the Ed25519
 *                       signature mknbm wrote inside the image header.
 *                       Requires -key because libnbm deliberately has
 *                       no built-in trust anchor (it fails closed
 *                       unless the caller installs one).
 */

#include "verify.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_verify.h"     /* boot verifier  */
#include "neb_sign.h"       /* host verifier  */
#include "nbm.h"            /* internal seal  */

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


/* ----------------------------------------------------------------
 * External signature, boot trust anchor (the default check).
 * ---------------------------------------------------------------- */

static int
check_external_boot(const uint8_t *data, size_t size, int verbose)
{
    NEB_VERIFY_RESULT result;

    neb_verify_set_time((uint64_t)time(NULL));
    result = neb_verify_nbm(data, size);

    printf("  [external/boot ] neb_verify_nbm        : %s\n",
           neb_verify_result_str(result));

    if (verbose && result == NEB_VERIFY_OK) {
        printf("      region=[0..%zu)  trust anchor=embedded TRUSTED_PUBKEY\n",
               size - NEB_VERIFY_SIG_BLOCK_SIZE);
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
    int result;

    if (size <= NEB_SIG_BLOCK_SIZE) {
        printf("  [external/key ] NEB_SIG_BLOCK         : NOT SIGNED\n");
        return 1;
    }

    blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

    result = neb_verify_signature(
        data, size - NEB_SIG_BLOCK_SIZE,
        blk,
        pub, 32,
        NULL, 0,           /* revocation list: none supplied */
        0,                  /* min_security_version: none     */
        0,                  /* max lifetime: library default  */
        (uint64_t)time(NULL));

    printf("  [external/key ] neb_verify_signature  : %s\n",
           neb_sig_result_str((NEB_SIG_RESULT)result));

    if (verbose && result == NEB_SIG_OK) {
        printf("      region=[0..%zu)  key_id=", size - NEB_SIG_BLOCK_SIZE);
        print_key_id(blk->key_id);
        printf("\n");
    }

    return (result == NEB_SIG_OK) ? 0 : 1;
}


/* ----------------------------------------------------------------
 * Internal (mknbm) signature via libnbm.
 * ---------------------------------------------------------------- */

static int
report_step(const char *label, NBM_ERROR_CODE rc, int verbose)
{
    if (verbose || rc != NBM_SUCCESS) {
        printf("      %-28s %s (%d)\n", label,
               (rc == NBM_SUCCESS) ? "ok" : "FAILED", (int)rc);
    }

    return (rc == NBM_SUCCESS) ? 0 : 1;
}


static int
check_internal(const uint8_t *data, size_t size,
               const uint8_t pub[32], int verbose)
{
    NBM_HANDLE handle;
    NBM_ERROR_CODE rc;

    memset(&handle, 0, sizeof(handle));

    rc = nbm_open(&handle, (void *)data, size);
    if (report_step("nbm_open", rc, verbose) != 0) {
        printf("  [internal    ] mknbm signature        : FAILED\n");
        return 1;
    }

    /*
     * libnbm fails closed without a trust anchor - the caller must
     * install one, which is why -internal requires -key.
     */
    nbm_set_trusted_key(&handle, pub);

    if (report_step("nbm_validate", nbm_validate(&handle), verbose) != 0 ||
        report_step("nbm_parse", nbm_parse(&handle), verbose) != 0 ||
        report_step("nbm_checksum", nbm_checksum(&handle), verbose) != 0) {
        nbm_close(&handle);
        printf("  [internal    ] mknbm signature        : FAILED\n");
        return 1;
    }

    /*
     * nbm_verify_signature() returns NBM_SUCCESS for an image that
     * never claimed to be signed.  That is correct for the loader
     * (the external block is authority then), but as an explicit
     * -internal check it must not pass vacuously.
     */
    if ((handle.header->flags & NBM_FLAG_SIGNED) == 0) {
        printf("      %-28s %s\n", "NBM_FLAG_SIGNED", "not set");
        printf("  [internal    ] mknbm signature        : NONE\n");
        nbm_close(&handle);
        return 1;
    }

    rc = nbm_verify_signature(&handle);
    nbm_close(&handle);

    printf("  [internal    ] nbm_verify_signature   : %s (%d)\n",
           (rc == NBM_SUCCESS) ? "ok" : "FAILED", (int)rc);

    return (rc == NBM_SUCCESS) ? 0 : 1;
}


/* ----------------------------------------------------------------
 * Driver.
 * ---------------------------------------------------------------- */

int
nbmverify_run(const NBMVERIFY_ARGS *args)
{
    uint8_t *data = NULL;
    size_t size = 0;
    uint8_t pub[32];
    uint32_t magic;
    int failures = 0;

    memset(pub, 0, sizeof(pub));

    if (!neb_host_has_ext(args->file, ".nbm")) {
        fprintf(stderr,
                "error: '%s' is not a .nbm file - nbm-verify verifies "
                "NBM images only\n", args->file);
        return 2;
    }

    data = neb_host_read_file(args->file, &size);
    if (data == NULL) {
        return 2;
    }

    if (size < sizeof(uint32_t)) {
        fprintf(stderr, "error: '%s' is too small to be an NBM image\n",
                args->file);
        free(data);
        return 2;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBM_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBM image "
                "(magic 0x%08x, expected 0x%08x \"NBM0\")\n",
                args->file, magic, (uint32_t)NBM_MAGIC);
        free(data);
        return 2;
    }

    printf("file:    %s (%zu bytes)\n", args->file, size);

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

    /*
     * -internal switches the tool to the loader's internal (mknbm)
     * seal instead of the external NEB_SIG_BLOCK: an image carries
     * one authority or the other, so checking the wrong one would
     * reject every legitimately built image.
     */
    if (args->internal) {
        if (neb_pem_load_pubkey(args->key, pub) != 0) {
            free(data);
            return 2;
        }
        printf("anchor:  explicit key %s (internal mknbm seal)\n",
               args->key);
        failures += check_internal(data, size, pub, args->verbose);
    } else if (args->key != NULL) {
        if (neb_pem_load_pubkey(args->key, pub) != 0) {
            free(data);
            return 2;
        }
        printf("anchor:  explicit key %s\n", args->key);
        failures += check_external_key(data, size, pub, args->verbose);
    } else {
        printf("anchor:  bootloader TRUSTED_PUBKEY (embedded)\n");
        failures += check_external_boot(data, size, args->verbose);
    }

    printf("result:  %s\n", (failures == 0) ? "PASS" : "FAIL");

    memset(pub, 0, sizeof(pub));
    free(data);

    return (failures == 0) ? 0 : 1;
}
