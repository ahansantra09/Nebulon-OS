/*
 * verify.c - verification checks for ncfg-verify.
 *
 * Two independent checks are available:
 *
 *   [boot]    neb_verify_ncfg() from libnbmcrypto.a - the EXACT
 *             routine nebuloader runs, against the
 *             NCFG_TRUSTED_PUBKEY baked into the bootloader.  This is
 *             the default and answers the only question that matters
 *             at boot: will the configuration load?
 *
 *   [key]     neb_verify_signature() from the host signing library
 *             against an explicit public key PEM.  Used for
 *             key-rotation review and negative testing (a
 *             deliberately wrong key).
 *
 * NCFG has no internal in-file seal: the NCFG_SECURITY signature
 * fields are reserved, so unlike nbm-verify there is no -internal
 * mode.  The mutable region [mutable_offset..security_offset) is
 * deliberately NOT signed - it is CRC32-only so the loader can
 * rewrite it (Boot.fail).
 */

#include "verify.h"
#include "hostfile.h"
#include "pemkey.h"

#include "neb_verify.h"     /* boot verifier  */
#include "neb_sign.h"       /* host verifier  */
#include "ncfg_types.h"     /* header layout  */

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
 * Signed region of the payload - the same rule neb_verify_ncfg()
 * applies (see ncfg-sign/src/sign.c).  Returns -1 on a malformed
 * header.
 */
static int
signed_region(const uint8_t *data, size_t size, size_t *out)
{
    uint32_t string_off;
    uint32_t security_off;
    uint32_t mutable_off;

    if (size < NCFG_HEADER_SIZE) {
        return -1;
    }

    memcpy(&string_off,   data + 0x1C, 4);
    memcpy(&security_off, data + 0x24, 4);
    memcpy(&mutable_off,  data + 0x28, 4);

    if (security_off < NCFG_HEADER_SIZE ||
        (uint64_t)security_off + NCFG_SECURITY_SIZE > size) {
        return -1;
    }

    if (mutable_off != 0) {
        if (mutable_off < string_off || mutable_off > security_off) {
            return -1;
        }
        *out = (size_t)mutable_off;
    } else {
        *out = (size_t)security_off;
    }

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
    result = neb_verify_ncfg(data, size);

    printf("  [external/boot ] neb_verify_ncfg       : %s\n",
           neb_verify_result_str(result));

    if (verbose && result == NEB_VERIFY_OK) {
        size_t region = 0;

        if (signed_region(data, size, &region) == 0) {
            printf("      region=[0..%zu)  trust anchor=embedded NCFG_TRUSTED_PUBKEY\n",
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


/* ----------------------------------------------------------------
 * Driver.
 * ---------------------------------------------------------------- */

int
ncfgverify_run(const NCFGVERIFY_ARGS *args)
{
    uint8_t *data = NULL;
    size_t size = 0;
    size_t region = 0;
    const NCFG_HEADER *hdr;
    uint8_t pub[32];
    uint32_t magic;
    int failures = 0;

    memset(pub, 0, sizeof(pub));

    if (!neb_host_has_ext(args->file, ".ncfg")) {
        fprintf(stderr,
                "error: '%s' is not a .ncfg file - ncfg-verify verifies "
                "configurations only\n", args->file);
        return 2;
    }

    data = neb_host_read_file(args->file, &size);
    if (data == NULL) {
        return 2;
    }

    if (size < sizeof(NCFG_HEADER)) {
        fprintf(stderr, "error: '%s' is too small to be an NCFG file\n",
                args->file);
        free(data);
        return 2;
    }

    memcpy(&magic, data, sizeof(magic));
    if (magic != NCFG_MAGIC) {
        fprintf(stderr,
                "error: '%s' is not an NCFG image "
                "(magic 0x%08X, expected 0x%08X \"NCFG\")\n",
                args->file, magic, (uint32_t)NCFG_MAGIC);
        free(data);
        return 2;
    }

    hdr = (const NCFG_HEADER *)data;

    printf("file:    %s (%zu bytes)\n", args->file, size);
    printf("layout:  %u sections, %u keys, security block @%u\n",
           (unsigned)hdr->section_count, (unsigned)hdr->key_count,
           (unsigned)hdr->security_offset);

    if (signed_region(data, size, &region) != 0) {
        fprintf(stderr, "error: '%s': malformed NCFG header\n", args->file);
        free(data);
        return 2;
    }

    printf("region:  [0..%zu)%s\n", region,
           (hdr->mutable_offset != 0)
               ? "  (mutable tail is CRC32-only)"
               : "  (no mutable region)");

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
        printf("anchor:  bootloader NCFG_TRUSTED_PUBKEY (embedded)\n");
        failures += check_external_boot(data, size, args->verbose);
    }

    printf("result:  %s\n", (failures == 0) ? "PASS" : "FAIL");

    memset(pub, 0, sizeof(pub));
    free(data);

    return (failures == 0) ? 0 : 1;
}
