/*
 * verify.c - verification checks for nbt-verify.
 *
 * Two independent checks are available:
 *
 *   [boot]    neb_verify_nbt() from libnbmcrypto.a - the EXACT
 *             routine nebuloader runs, against the
 *             NBT_TRUSTED_PUBKEY baked into the bootloader.  This is
 *             the default and answers the only question that matters
 *             at boot: will the table load?
 *
 *   [key]     neb_verify_signature() from the host signing library
 *             against an explicit public key PEM.  Used for
 *             key-rotation review and negative testing (a
 *             deliberately wrong key).
 *
 * NBT has no internal in-file seal: the NBT_SECURITY signature field
 * is reserved, so unlike nbm-verify there is no -internal mode.
 */

#include "verify.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_verify.h"     /* boot verifier  */
#include "neb_sign.h"       /* host verifier  */
#include "nbt.h"            /* magic + format */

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
    result = neb_verify_nbt(data, size);

    printf("  [external/boot ] neb_verify_nbt        : %s\n",
           neb_verify_result_str(result));

    if (verbose && result == NEB_VERIFY_OK) {
        printf("      region=[0..%zu)  trust anchor=embedded NBT_TRUSTED_PUBKEY\n",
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
        printf("  [external/key  ] NEB_SIG_BLOCK         : NOT SIGNED\n");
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

    printf("  [external/key  ] neb_verify_signature  : %s\n",
           neb_sig_result_str((NEB_SIG_RESULT)result));

    if (verbose && result == NEB_SIG_OK) {
        printf("      region=[0..%zu)  key_id=", size - NEB_SIG_BLOCK_SIZE);
        print_key_id(blk->key_id);
        printf("\n");
    }

    return (result == NEB_SIG_OK) ? 0 : 1;
}


/* ----------------------------------------------------------------
 * Driver.
 * ---------------------------------------------------------------- */

int
nbtverify_run(const NBTVERIFY_ARGS *args)
{
    uint8_t *data = NULL;
    size_t size = 0;
    uint8_t pub[32];
    uint32_t magic;
    int failures = 0;

    memset(pub, 0, sizeof(pub));

    if (!neb_host_has_ext(args->file, ".nbt")) {
        fprintf(stderr,
                "error: '%s' is not a .nbt file - nbt-verify verifies "
                "boot tables only\n", args->file);
        return 2;
    }

    data = neb_host_read_file(args->file, &size);
    if (data == NULL) {
        return 2;
    }

    if (size < sizeof(uint32_t)) {
        fprintf(stderr, "error: '%s' is too small to be an NBT file\n",
                args->file);
        free(data);
        return 2;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NBT_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NBT image "
                "(magic 0x%08X, expected 0x%08X \"NBTT\")\n",
                args->file, magic, (uint32_t)NBT_MAGIC);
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

    if (args->key != NULL) {
        if (neb_pem_load_pubkey(args->key, pub) != 0) {
            free(data);
            return 2;
        }
        printf("anchor:  explicit key %s\n", args->key);
        failures += check_external_key(data, size, pub, args->verbose);
    } else {
        printf("anchor:  bootloader NBT_TRUSTED_PUBKEY (embedded)\n");
        failures += check_external_boot(data, size, args->verbose);
    }

    printf("result:  %s\n", (failures == 0) ? "PASS" : "FAIL");

    memset(pub, 0, sizeof(pub));
    free(data);

    return (failures == 0) ? 0 : 1;
}
