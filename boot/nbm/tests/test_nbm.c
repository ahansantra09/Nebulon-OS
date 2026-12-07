/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * boot/nbm/tests/test_nbm.c
 *
 * Purpose:
 * The single master NBM test suite. One compiled C binary, built by
 * make -C boot/nbm test, that covers the whole NBM surface:
 *
 *   Part A - library checks, run in-process against libnbm.a and
 *            libnbmcrypto.a:
 *              - strict CRC-64 (zero checksum is never a bypass)
 *              - internal Ed25519 seal round-trip and fail-closed
 *              - the external 160-byte trailer staying outside the
 *                signed region
 *              - adversarial headers (integer overflow in table
 *                bounds, out-of-bounds BSS, unterminated names)
 *              - the host signer <-> boot verifier wire contract
 *              - the repo signing key matching the bootloader's
 *                embedded TRUSTED_PUBKEY
 *              - AES-256-GCM round-trip with the repo master key
 *
 *   Part B - tool checks, executed by running the real binaries in
 *            boot/nbm/build/bin as child processes:
 *              - mknbm        build a .nbm from Recovery.elf
 *              - nbm-sign     sign, re-sign, keygen, gate checks
 *              - nbm-verify   boot-anchor pass/fail, explicit key,
 *                             internal mknbm seal
 *              - nbm-encrypt  encrypt + keygen + gate checks
 *              - nbm-decrypt  decrypt round-trip, GCM tamper
 *                             rejection, wrong master key
 *
 * Replaces the old test_nbm / test_signing / test_encryption
 * binaries and the broken tests/test_all script.
 *
 * Build & run:
 *   make -C boot/nbm test
 * ============================================================
 */

/* lstat(), mkdtemp(), etc. are POSIX, not ISO C */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "nbm.h"
#include "neb_sign.h"          /* host signer     */
#include "neb_verify.h"        /* boot verifier   */
#include "neb_encryption.h"
#include "neb_enc_boot.h"
#include "pemkey.h"
#include "keyfile.h"

#ifndef NBM_BINDIR
#error "NBM_BINDIR must be defined (tool binaries directory)"
#endif
#ifndef NBM_SECKEYDIR
#error "NBM_SECKEYDIR must be defined (signing keys directory)"
#endif
#ifndef NBM_ENCKEYDIR
#error "NBM_ENCKEYDIR must be defined (encryption keys directory)"
#endif
#ifndef NBM_ELFPATH
#error "NBM_ELFPATH must be defined (Recovery.elf path)"
#endif
#ifndef NBM_MODULEDIR
#error "NBM_MODULEDIR must be defined (built .nbm modules directory)"
#endif

/* ----------------------------------------------------------------
 * Test harness
 * ---------------------------------------------------------------- */

static int g_failures = 0;
static int g_checks   = 0;

static void
check(const char *Name, int Cond)
{
    g_checks++;

    if(!Cond)
    {
        g_failures++;
    }

    printf("  [%s] %s\n", Cond ? "PASS" : "FAIL", Name);
}

static void
check_eq(const char *Name, long Got, long Want)
{
    g_checks++;

    if(Got != Want)
    {
        g_failures++;
        printf("  [FAIL] %s (got %ld, want %ld)\n", Name, Got, Want);
    }
    else
    {
        printf("  [PASS] %s\n", Name);
    }
}

/* ----------------------------------------------------------------
 * Synthetic image construction
 *
 * Layout follows boot/spec.md 3.1:
 *
 *   header            @ 0     256 B
 *   section table     @ 256   3 x 112 B   (TEXT, METADATA, SIGNATURE)
 *   metadata block    @ 592   512 B
 *   signature block   @ 1104  520 B
 *   -- align 4096 --
 *   TEXT payload      @ 4096  16 B
 * ---------------------------------------------------------------- */

#define HDR_OFF         0
#define SECTAB_OFF      sizeof(NBM_HEADER)                      /* 256  */
#define META_OFF        (SECTAB_OFF + 3 * sizeof(NBM_SECTION))  /* 592  */
#define SIG_OFF         (META_OFF + NBM_METADATA_SIZE)          /* 1104 */
#define TEXT_OFF        4096
#define TEXT_LEN        16
#define IMAGE_SIZE      (TEXT_OFF + TEXT_LEN)                   /* 4112 */

static const uint8_t SEED[32] = {
    0x9d,0x61,0xb1,0x9d,0xef,0xfd,0x5a,0x60,
    0xba,0x84,0x4a,0xf4,0x92,0xec,0x2c,0xc4,
    0x44,0x49,0xc5,0x69,0x7b,0x32,0x69,0x19,
    0x70,0x3b,0xac,0x03,0x1c,0xae,0x7f,0x60
};

static const uint8_t PUBKEY[32] = {
    0xd7,0x5a,0x98,0x01,0x82,0xb1,0x0a,0xb7,
    0xd5,0x4b,0xfe,0xd3,0xc9,0x64,0x07,0x3a,
    0x0e,0xe1,0x72,0xf3,0xda,0xa6,0x23,0x25,
    0xaf,0x02,0x1a,0x68,0xf7,0x07,0x51,0x1a
};

static void
build_image(uint8_t *Img)
{
    NBM_HEADER *Hdr;
    NBM_SECTION *Sec;
    NBM_METADATA *Meta;

    memset(Img, 0, IMAGE_SIZE);

    Hdr = (NBM_HEADER *)Img;

    Hdr->magic                 = NBM_MAGIC;
    Hdr->version_major         = NBM_VERSION_MAJOR;
    Hdr->version_minor         = NBM_VERSION_MINOR;
    Hdr->architecture          = NBM_ARCH_X86_64;
    Hdr->module_type           = NBM_MODULE_DRIVER;
    Hdr->flags                 = 0;
    Hdr->image_size            = IMAGE_SIZE;
    Hdr->entry_point           = TEXT_OFF;
    Hdr->preferred_base        = 0;
    Hdr->section_count         = 3;
    Hdr->relocation_count      = 0;
    Hdr->section_table_offset  = SECTAB_OFF;
    Hdr->relocation_table_offset = 0;
    Hdr->import_table_offset   = 0;
    Hdr->export_table_offset   = 0;
    Hdr->import_count          = 0;
    Hdr->export_count          = 0;
    Hdr->checksum              = 0;
    memcpy(Hdr->module_id.data, "0123456789abcdef", 16);

    Sec = (NBM_SECTION *)(Img + SECTAB_OFF);

    /* [0] TEXT */
    memcpy(Sec[0].name, ".text", 6);
    Sec[0].virtual_address = 0x1000;
    Sec[0].file_offset     = TEXT_OFF;
    Sec[0].file_size       = TEXT_LEN;
    Sec[0].memory_size     = TEXT_LEN;
    Sec[0].flags           = NBM_SECTION_READ | NBM_SECTION_EXECUTE;
    Sec[0].type            = NBM_SECTION_TEXT;
    Sec[0].alignment       = 16;

    /* [1] METADATA */
    memcpy(Sec[1].name, ".nbmmeta", 9);
    Sec[1].virtual_address = 0;
    Sec[1].file_offset     = META_OFF;
    Sec[1].file_size       = NBM_METADATA_SIZE;
    Sec[1].memory_size     = NBM_METADATA_SIZE;
    Sec[1].flags           = NBM_SECTION_READ;
    Sec[1].type            = NBM_SECTION_METADATA;
    Sec[1].alignment       = 8;

    /* [2] SIGNATURE */
    memcpy(Sec[2].name, ".nbmsig", 8);
    Sec[2].virtual_address = 0;
    Sec[2].file_offset     = SIG_OFF;
    Sec[2].file_size       = NBM_SIGNATURE_SIZE;
    Sec[2].memory_size     = NBM_SIGNATURE_SIZE;
    Sec[2].flags           = NBM_SECTION_READ;
    Sec[2].type            = NBM_SECTION_SIGNATURE;
    Sec[2].alignment       = 8;

    Meta = (NBM_METADATA *)(Img + META_OFF);
    memcpy(Meta->module_name,    "TestDriver", 11);
    memcpy(Meta->module_version, "1.0.0", 6);
    memcpy(Meta->compiler,       "gcc", 4);
    memcpy(Meta->build_date,     "2026-01-01", 11);
    memcpy(Meta->build_time,     "00:00:00", 9);
    memcpy(Meta->target_os,      "Nebulon", 8);

    /* A recognisable payload so tampering is obvious. */
    for(uint32_t i = 0; i < TEXT_LEN; i++)
    {
        Img[TEXT_OFF + i] = (uint8_t)(0xA0 + i);
    }
}

static NBM_ERROR_CODE
load_with_key(uint8_t *Img, size_t Size, const uint8_t *Key)
{
    NBM_HANDLE H;
    NBM_ERROR_CODE R;

    memset(&H, 0, sizeof(H));

    R = nbm_open(&H, Img, Size);
    if(R != NBM_SUCCESS) return R;

    if(Key != NULL)
    {
        nbm_set_trusted_key(&H, Key);
    }

    R = nbm_load(&H);
    nbm_close(&H);
    return R;
}

/* ----------------------------------------------------------------
 * Part A: library checks
 * ---------------------------------------------------------------- */

static void
test_checksum_is_mandatory(void)
{
    uint8_t img[IMAGE_SIZE];

    printf("\nCHECKSUM: strict, no zero bypass\n");

    build_image(img);

    /* Header checksum left at 0 -> must fail. */
    check_eq("zero checksum rejected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CHECKSUM);

    check_eq("nbm_update_checksum succeeds",
             nbm_update_checksum(img, IMAGE_SIZE), NBM_SUCCESS);

    check_eq("checksummed image loads",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_SUCCESS);

    /* Tamper one payload byte. */
    img[TEXT_OFF] ^= 0x01;
    check_eq("single-byte tamper detected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CHECKSUM);

    /* Tamper inside the header (flags). */
    img[TEXT_OFF] ^= 0x01;
    img[offsetof(NBM_HEADER, module_type)] ^= 0x01;
    check_eq("header-field tamper detected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CHECKSUM);
}

static void
test_signature_roundtrip(void)
{
    uint8_t img[IMAGE_SIZE];
    uint8_t scratch[IMAGE_SIZE];

    printf("\nSIGNATURE: internal Ed25519 round-trip and fail-closed\n");

    build_image(img);
    check_eq("nbm_sign_image succeeds",
             nbm_sign_image(img, IMAGE_SIZE, SEED), NBM_SUCCESS);

    check_eq("signed image loads with trusted key",
             load_with_key(img, IMAGE_SIZE, PUBKEY), NBM_SUCCESS);

    check_eq("signed image WITHOUT trusted key fails closed",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_SIGNATURE);

    /* Wrong public key. */
    {
        uint8_t wrong[32];
        memcpy(wrong, PUBKEY, 32);
        wrong[5] ^= 0xFF;
        check_eq("wrong public key rejected",
                 load_with_key(img, IMAGE_SIZE, wrong),
                 NBM_ERROR_SIGNATURE);
    }

    /* Corrupt the signature bytes. */
    memcpy(scratch, img, IMAGE_SIZE);
    scratch[SIG_OFF + 8] ^= 0x01;
    check_eq("corrupt signature rejected",
             load_with_key(scratch, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_SIGNATURE);

    /* Corrupt a payload byte -> signature must catch what the
     * checksum also catches. */
    memcpy(scratch, img, IMAGE_SIZE);
    scratch[TEXT_OFF] ^= 0x01;
    check_eq("payload tamper rejected by signature path",
             load_with_key(scratch, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_CHECKSUM);

    /* Corrupt algorithm field. The explicit algorithm check fires
     * first (defence in depth); the field is also bound by the
     * digest. Re-seat the checksum to isolate it. */
    memcpy(scratch, img, IMAGE_SIZE);
    scratch[SIG_OFF + 0] ^= 0x01;
    nbm_update_checksum(scratch, IMAGE_SIZE);
    check_eq("algorithm field tamper rejected",
             load_with_key(scratch, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_UNSUPPORTED_FORMAT);

    /* Corrupt signature_size: still ED25519, but wrong length. */
    memcpy(scratch, img, IMAGE_SIZE);
    scratch[SIG_OFF + 4] ^= 0x01;
    nbm_update_checksum(scratch, IMAGE_SIZE);
    check_eq("signature_size tamper rejected",
             load_with_key(scratch, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_SIGNATURE);

    /* SIGNED flag cleared -> no internal signature expected. */
    memcpy(scratch, img, IMAGE_SIZE);
    ((NBM_HEADER *)scratch)->flags &= ~NBM_FLAG_SIGNED;
    /* checksum no longer matches flags, so re-seal the checksum */
    check_eq("re-checksum after clearing SIGNED",
             nbm_update_checksum(scratch, IMAGE_SIZE), NBM_SUCCESS);
    check("unsigned image loads without key",
          load_with_key(scratch, IMAGE_SIZE, NULL) == NBM_SUCCESS);
}

static void
test_metadata_and_info(void)
{
    uint8_t img[IMAGE_SIZE];
    NBM_HANDLE h;
    NBM_MODULE_INFO info;

    printf("\nMETADATA: nbm_get_module_info\n");

    build_image(img);
    nbm_update_checksum(img, IMAGE_SIZE);

    memset(&h, 0, sizeof(h));
    check_eq("open", nbm_open(&h, img, IMAGE_SIZE), NBM_SUCCESS);
    check_eq("load", nbm_load(&h), NBM_SUCCESS);
    check_eq("get_module_info",
             nbm_get_module_info(&h, &info), NBM_SUCCESS);
    check("module_name read",
          strcmp(info.module_name, "TestDriver") == 0);
    check("module_version read",
          strcmp(info.module_version, "1.0.0") == 0);
    nbm_close(&h);
}

static void
test_external_trailer_ignored(void)
{
    enum { TRAILER = NBM_EXTERNAL_SIG_SIZE };
    uint8_t img[IMAGE_SIZE + TRAILER];
    NBM_HEADER *hdr;

    printf("\nTRAILER: external 160-byte block is outside the region\n");

    build_image(img);

    /* Fabricate an external trailer appended after image_size. */
    memset(img + IMAGE_SIZE, 0xEE, TRAILER);
    /* commit marker "NEBS" in the last 4 bytes */
    img[IMAGE_SIZE + TRAILER - 4] = 'N';
    img[IMAGE_SIZE + TRAILER - 3] = 'E';
    img[IMAGE_SIZE + TRAILER - 2] = 'B';
    img[IMAGE_SIZE + TRAILER - 1] = 'S';

    hdr = (NBM_HEADER *)img;
    check_eq("region excludes trailer",
             (long)nbm_image_region_size(img, IMAGE_SIZE + TRAILER),
             IMAGE_SIZE);
    check_eq("region == image_size",
             (long)hdr->image_size, IMAGE_SIZE);

    nbm_sign_image(img, IMAGE_SIZE, SEED);

    check_eq("image with external trailer loads",
             load_with_key(img, IMAGE_SIZE + TRAILER, PUBKEY),
             NBM_SUCCESS);
}

static void
test_overflow_attacks(void)
{
    uint8_t img[IMAGE_SIZE];
    NBM_HEADER *hdr;

    printf("\nADVERSARIAL: integer overflow and OOB writes\n");

    /* --- huge image_size ------------------------------------- */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    hdr->image_size = 0xFFFFFFFFFFFFULL;
    check_eq("huge image_size rejected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CORRUPTED);

    /* --- section table offset near 2^64 ---------------------- */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    hdr->section_table_offset = 0xFFFFFFFFFFFFFF00ULL;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("overflowing section table offset rejected",
             load_with_key(img, IMAGE_SIZE, NULL),
             NBM_ERROR_INVALID_SECTION);

    /* --- relocation table overflow --------------------------- */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    hdr->relocation_count      = 1;
    hdr->relocation_table_offset = 0xFFFFFFFFFFFFFFF0ULL;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("overflowing relocation table rejected",
             load_with_key(img, IMAGE_SIZE, NULL),
             NBM_ERROR_INVALID_RELOCATION);

    /* --- import table overflow ------------------------------- */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    hdr->import_count          = 1;
    hdr->import_table_offset   = 0xFFFFFFFFFFFFFF00ULL;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("overflowing import table rejected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CORRUPTED);

    /* --- export table overflow ------------------------------- */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    hdr->export_count          = 1;
    hdr->export_table_offset   = 0xFFFFFFFFFFFFFF00ULL;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("overflowing export table rejected",
             load_with_key(img, IMAGE_SIZE, NULL), NBM_ERROR_CORRUPTED);

    /* --- BSS memory_size would run off the buffer ------------ */
    build_image(img);
    hdr = (NBM_HEADER *)img;
    {
        NBM_SECTION *sec = (NBM_SECTION *)(img + SECTAB_OFF);
        sec[0].type        = NBM_SECTION_BSS;
        sec[0].file_size   = 0;
        sec[0].memory_size = 0xFFFFFFFFFFFFULL;
    }
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("OOB BSS memory_size rejected",
             load_with_key(img, IMAGE_SIZE, NULL),
             NBM_ERROR_INVALID_SECTION);

    /* --- section file_offset + file_size overflow ------------ */
    build_image(img);
    {
        NBM_SECTION *sec = (NBM_SECTION *)(img + SECTAB_OFF);
        sec[0].file_offset = 0xFFFFFFFFFFFFFF00ULL;
        sec[0].file_size   = 0x200;
    }
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("overflowing section payload rejected",
             load_with_key(img, IMAGE_SIZE, NULL),
             NBM_ERROR_INVALID_SECTION);

    /* --- unterminated section name --------------------------- */
    build_image(img);
    {
        NBM_SECTION *sec = (NBM_SECTION *)(img + SECTAB_OFF);
        memset(sec[0].name, 'A', sizeof(sec[0].name));
    }
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("unterminated section name rejected",
             load_with_key(img, IMAGE_SIZE, NULL),
             NBM_ERROR_INVALID_SECTION);

    /* --- too-small buffer ------------------------------------ */
    {
        uint8_t tiny[8] = { 0 };
        check_eq("undersized buffer rejected",
                 load_with_key(tiny, sizeof(tiny), NULL),
                 NBM_ERROR_INVALID_PARAMETER);
    }
}

static void
test_signature_bounds(void)
{
    uint8_t img[IMAGE_SIZE];
    NBM_SECTION *sec;

    printf("\nSIGNATURE: section bounds\n");

    /* Signature section pointing past the image: nbm_validate()
     * rejects the section outright. */
    build_image(img);
    sec = (NBM_SECTION *)(img + SECTAB_OFF);
    sec[2].file_offset = IMAGE_SIZE - 8;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("signature block past end rejected",
             load_with_key(img, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_INVALID_SECTION);

    /* Signature section overlapping the header: nbm_signature_offset()
     * refuses it, so verification fails closed. */
    build_image(img);
    sec = (NBM_SECTION *)(img + SECTAB_OFF);
    sec[2].file_offset = 0;
    ((NBM_HEADER *)img)->flags |= NBM_FLAG_SIGNED;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("signature block overlapping header rejected",
             load_with_key(img, IMAGE_SIZE, PUBKEY), NBM_ERROR_SIGNATURE);

    /* SIGNED flag set but no signature section at all. */
    build_image(img);
    sec = (NBM_SECTION *)(img + SECTAB_OFF);
    sec[2].type = NBM_SECTION_RODATA;      /* no SIGNATURE entry */
    ((NBM_HEADER *)img)->flags |= NBM_FLAG_SIGNED;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("SIGNED without signature section rejected",
             load_with_key(img, IMAGE_SIZE, PUBKEY), NBM_ERROR_SIGNATURE);

    /* SIGNED flag set, signature block present but all zeros. */
    build_image(img);
    ((NBM_HEADER *)img)->flags |= NBM_FLAG_SIGNED;
    nbm_update_checksum(img, IMAGE_SIZE);
    check_eq("SIGNED with zeroed signature rejected",
             load_with_key(img, IMAGE_SIZE, PUBKEY),
             NBM_ERROR_UNSUPPORTED_FORMAT);
}

/*
 * The contract nbm-sign depends on: the host signer writes exactly
 * what the bootloader's verifier reads back. Signed with the repo
 * key so the positive case exercises the real TRUSTED_PUBKEY path.
 */
static void
test_signer_verifier_wire_contract(void)
{
    uint8_t img[IMAGE_SIZE];
    uint8_t signed_img[IMAGE_SIZE + NEB_SIG_BLOCK_SIZE];
    uint8_t repo_seed[32];
    uint8_t foreign_seed[32];
    NEB_SIG_BLOCK blk;

    printf("\nWIRE CONTRACT: host signer <-> boot verifier\n");

    memset(repo_seed, 0, sizeof(repo_seed));

    check_eq("load the repo signing seed",
             neb_pem_load_privkey(NBM_SECKEYDIR "/signing.priv.pem",
                                  repo_seed), 0);

    build_image(img);
    memset(&blk, 0, sizeof(blk));

    check("NEB_SIG_BLOCK is 160 bytes like NEB_VERIFY_SIG_BLOCK",
          sizeof(blk) == 160 &&
          (long)NEB_SIG_BLOCK_SIZE == (long)NEB_VERIFY_SIG_BLOCK_SIZE);

    check_eq("neb_sign_data succeeds",
             neb_sign_data(img, IMAGE_SIZE, repo_seed, sizeof(repo_seed),
                           1, 1, 0, 0, &blk), 0);
    memset(repo_seed, 0, sizeof(repo_seed));
    check_eq("commit marker is NEBS",
             (long)blk.commit_marker, (long)NEB_SIG_COMMIT_MARKER);
    check_eq("algorithm is ed25519",
             (long)blk.algorithm, (long)NEB_SIG_ALG_ED25519);

    memcpy(signed_img, img, IMAGE_SIZE);
    memcpy(signed_img + IMAGE_SIZE, &blk, sizeof(blk));

    check("boot neb_verify_nbm accepts the signed image",
          neb_verify_nbm(signed_img, IMAGE_SIZE + sizeof(blk))
              == NEB_VERIFY_OK);

    /* Payload tamper -> data hash mismatch. */
    signed_img[TEXT_OFF] ^= 0x01;
    check("boot verifier rejects a tampered payload",
          neb_verify_nbm(signed_img, IMAGE_SIZE + sizeof(blk))
              != NEB_VERIFY_OK);
    signed_img[TEXT_OFF] ^= 0x01;

    /* Signature byte tamper -> ed25519 failure. */
    signed_img[IMAGE_SIZE + 40] ^= 0x01;
    check("boot verifier rejects a corrupted signature",
          neb_verify_nbm(signed_img, IMAGE_SIZE + sizeof(blk))
              != NEB_VERIFY_OK);
    signed_img[IMAGE_SIZE + 40] ^= 0x01;

    /* Signed by a different key -> key_id/signature mismatch. */
    memset(foreign_seed, 0x5A, sizeof(foreign_seed));
    check_eq("re-sign with a foreign seed",
             neb_sign_data(img, IMAGE_SIZE, foreign_seed,
                           sizeof(foreign_seed), 1, 1, 0, 0, &blk), 0);
    memcpy(signed_img + IMAGE_SIZE, &blk, sizeof(blk));
    check("boot verifier rejects a foreign signing key",
          neb_verify_nbm(signed_img, IMAGE_SIZE + sizeof(blk))
              != NEB_VERIFY_OK);

    /* No trailer at all -> never a bypass. */
    check("unsigned image is rejected, never accepted",
          neb_verify_nbm(img, IMAGE_SIZE) != NEB_VERIFY_OK);
}

/*
 * Key management invariant: the private key the tools sign with must
 * be the one whose public half is baked into the bootloader as
 * TRUSTED_PUBKEY. If they ever drift, nbm-sign happily produces
 * images the bootloader rejects - so prove it here.
 */
static void
test_repo_key_matches_boot_anchor(void)
{
    uint8_t seed[32];
    uint8_t buf[512];
    uint8_t out[512 + NEB_SIG_BLOCK_SIZE];
    NEB_SIG_BLOCK blk;

    printf("\nKEY MANAGEMENT: repo signing key vs boot TRUSTED_PUBKEY\n");

    memset(seed, 0, sizeof(seed));
    memset(buf, 0, sizeof(buf));
    memset(&blk, 0, sizeof(blk));

    for(size_t i = 0; i < sizeof(buf); i++)
    {
        buf[i] = (uint8_t)(i * 7);
    }

    check_eq("load keys/signing.priv.pem",
             neb_pem_load_privkey(NBM_SECKEYDIR "/signing.priv.pem", seed), 0);

    check_eq("sign a buffer with the repo key",
             neb_sign_data(buf, sizeof(buf), seed, sizeof(seed),
                           1, 1, 0, 0, &blk), 0);
    memset(seed, 0, sizeof(seed));

    memcpy(out, buf, sizeof(buf));
    memcpy(out + sizeof(buf), &blk, sizeof(blk));

    check("repo signing key == bootloader TRUSTED_PUBKEY",
          neb_verify_nbm(out, sizeof(out)) == NEB_VERIFY_OK);
}

/* ----------------------------------------------------------------
 * Part B: file helpers and child-process tool runner
 * ---------------------------------------------------------------- */

static long
file_size(const char *path)
{
    struct stat st;

    if(stat(path, &st) != 0)
    {
        return -1;
    }

    return (long)st.st_size;
}

static int
head_is_nbm(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t magic[4];
    uint32_t value;

    if(f == NULL)
    {
        return 0;
    }

    if(fread(magic, 1, sizeof(magic), f) != sizeof(magic))
    {
        fclose(f);
        return 0;
    }
    fclose(f);

    memcpy(&value, magic, sizeof(value));
    return value == (uint32_t)NBM_MAGIC;
}

static int
write_bytes(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "wb");

    if(f == NULL)
    {
        return -1;
    }

    if(fwrite(data, 1, size, f) != size)
    {
        fclose(f);
        return -1;
    }

    return fclose(f) == 0 ? 0 : -1;
}

static int
write_text(const char *path, const char *text)
{
    return write_bytes(path, (const uint8_t *)text, strlen(text));
}

static int
copy_file(const char *src, const char *dst)
{
    FILE *in;
    FILE *out;
    uint8_t buf[8192];
    size_t got;

    in = fopen(src, "rb");
    if(in == NULL)
    {
        return -1;
    }

    out = fopen(dst, "wb");
    if(out == NULL)
    {
        fclose(in);
        return -1;
    }

    while((got = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        if(fwrite(buf, 1, got, out) != got)
        {
            fclose(in);
            fclose(out);
            return -1;
        }
    }

    fclose(in);
    return fclose(out) == 0 ? 0 : -1;
}

static int
flip_byte(const char *path, long offset)
{
    FILE *f = fopen(path, "r+b");
    int c;

    if(f == NULL)
    {
        return -1;
    }

    if(fseek(f, offset, SEEK_SET) != 0)
    {
        fclose(f);
        return -1;
    }

    c = fgetc(f);
    if(c == EOF)
    {
        fclose(f);
        return -1;
    }

    if(fseek(f, offset, SEEK_SET) != 0)
    {
        fclose(f);
        return -1;
    }

    if(fputc(c ^ 0xFF, f) == EOF)
    {
        fclose(f);
        return -1;
    }

    return fclose(f) == 0 ? 0 : -1;
}

static int
files_equal(const char *a, const char *b)
{
    FILE *fa;
    FILE *fb;
    int ca;
    int cb;
    int same = 1;

    if(file_size(a) != file_size(b))
    {
        return 0;
    }

    fa = fopen(a, "rb");
    fb = fopen(b, "rb");
    if(fa == NULL || fb == NULL)
    {
        if(fa != NULL) fclose(fa);
        if(fb != NULL) fclose(fb);
        return 0;
    }

    do
    {
        ca = fgetc(fa);
        cb = fgetc(fb);
        if(ca != cb)
        {
            same = 0;
        }
    }
    while(same && ca != EOF);

    fclose(fa);
    fclose(fb);
    return same;
}

/*
 * Run a tool binary from boot/nbm/build/bin. Child output is sent to
 * /dev/null unless NBMSHOW is set in the environment; the exit status
 * is what the checks assert on. Returns -1 if the binary is missing
 * or never exits normally.
 */
static int
static int
run_tool(const char *Tool, char *const Argv[])
{
    char path[512];
    char *child_argv[64];
    const char *command;
    pid_t pid;
    int status, i;
    if (strcmp(Tool, "mknbm") == 0) command = "build";
    else if (strcmp(Tool, "nbm-sign") == 0) command = "sign";
    else if (strcmp(Tool, "nbm-verify") == 0) command = "verify";
    else if (strcmp(Tool, "nbm-encrypt") == 0) command = "encrypt";
    else if (strcmp(Tool, "nbm-decrypt") == 0) command = "decrypt";
    else if (strcmp(Tool, "nbm-device-package") == 0) command = "package";
    else return -1;
    if (snprintf(path, sizeof(path), "%s/nbm", NBM_BINDIR) >= (int)sizeof(path) || access(path, X_OK) != 0) return -1;
    child_argv[0] = path; child_argv[1] = (char *)command;
    for (i = 1; Argv[i] != NULL && i < 62; ++i) child_argv[i + 1] = Argv[i];
    child_argv[i + 1] = NULL;
    fflush(stdout); fflush(stderr); pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (getenv("NBMSHOW") == NULL) { int fd = open("/dev/null", O_WRONLY); if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); } }
        execv(path, child_argv); _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void
rm_rf(const char *Path)
{
    struct stat st;

    if(lstat(Path, &st) != 0)
    {
        return;
    }

    if(S_ISDIR(st.st_mode))
    {
        DIR *d = opendir(Path);
        struct dirent *e;
        char child[1024];

        if(d != NULL)
        {
            while((e = readdir(d)) != NULL)
            {
                if(strcmp(e->d_name, ".") == 0 ||
                   strcmp(e->d_name, "..") == 0)
                {
                    continue;
                }

                snprintf(child, sizeof(child), "%s/%s", Path, e->d_name);
                rm_rf(child);
            }
            closedir(d);
        }

        rmdir(Path);
    }
    else
    {
        unlink(Path);
    }
}

/* ----------------------------------------------------------------
 * Part B: library-level encryption round-trip (same keys the tools
 * use, driven directly through the host encryption API)
 * ---------------------------------------------------------------- */

static void
test_encryption_lib_roundtrip(const char *Tmp)
{
    NEB_ENC_CTX ctx;
    char plain[512];
    char cipher[512];
    char back[512];
    uint8_t junk[256];

    printf("\nENCRYPTION LIB: AES-256-GCM round-trip with repo key\n");

    snprintf(plain,  sizeof(plain),  "%s/lib-plain.nbm",     Tmp);
    snprintf(cipher, sizeof(cipher), "%s/lib-plain.nbm.enc", Tmp);
    snprintf(back,   sizeof(back),   "%s/lib-back.nbm",      Tmp);

    for(size_t i = 0; i < sizeof(junk); i++)
    {
        junk[i] = (uint8_t)(i ^ 0xC3);
    }
    check_eq("write a payload", write_bytes(plain, junk, sizeof(junk)), 0);

    check_eq("open the repo master key",
             neb_host_key_open(&ctx, NBM_ENCKEYDIR "/encryption.key", 0, 0), 0);

    check_eq("neb_enc_encrypt_file succeeds",
             neb_enc_encrypt_file(&ctx, plain, cipher, NEB_ENC_FILE_NBM), 0);
    check("ciphertext carries the NBEN header",
          head_is_nbm(cipher) == 0 && file_size(cipher)
              == (long)sizeof(junk) + NEB_ENC_HEADER_SIZE
                                     + NEB_ENC_TAG_SIZE);

    check_eq("neb_enc_decrypt_file succeeds",
             neb_enc_decrypt_file(&ctx, cipher, back), 0);
    check("lib round-trip is byte-identical", files_equal(plain, back));

    /* One flipped ciphertext byte must fail the GCM tag. */
    check_eq("flip a ciphertext byte",
             flip_byte(cipher, NEB_ENC_HEADER_SIZE + 8), 0);
    check("tampered ciphertext fails closed",
          neb_enc_decrypt_file(&ctx, cipher, back) != 0);
}

/* ----------------------------------------------------------------
 * Part B: the real tool binaries
 * ---------------------------------------------------------------- */

static void
test_tools(void)
{
    char tmp[]   = "/tmp/nbm-tools-test.XXXXXX";
    char built[512];
    char signed_img[512];
    char tampered[512];
    char unsigned_img[512];
    char wrong_base[512];
    char wrong_priv[512];
    char wrong_pub[512];
    char wrong_signed[512];
    char cipher[512];
    char cipher_copy[512];
    char roundtrip[512];
    char master_base[512];
    char master_cipher[512];
    char master_back[512];
    char fake_nbm[512];
    char fake_txt[512];
    char seed_file[512];
    char built_signed[512];
    char real_main[512];
    char real_recovery[512];
    uint8_t seed[32];
    long sz_built;
    long sz_signed;

    printf("\n================================================\n");
    printf("TOOL CHECKS: mknbm / nbm-sign / nbm-verify / "
           "nbm-encrypt / nbm-decrypt\n");
    printf("================================================\n");

    if(mkdtemp(tmp) == NULL)
    {
        perror("mkdtemp");
        g_failures++;
        return;
    }

    snprintf(built,        sizeof(built),        "%s/built.nbm",     tmp);
    snprintf(signed_img,   sizeof(signed_img),   "%s/signed.nbm",    tmp);
    snprintf(tampered,     sizeof(tampered),     "%s/tampered.nbm",  tmp);
    snprintf(unsigned_img, sizeof(unsigned_img), "%s/unsigned.nbm",  tmp);
    snprintf(wrong_base,   sizeof(wrong_base),   "%s/wrong",         tmp);
    snprintf(wrong_priv,   sizeof(wrong_priv),   "%s/wrong.priv.pem", tmp);
    snprintf(wrong_pub,    sizeof(wrong_pub),    "%s/wrong.pub.pem", tmp);
    snprintf(wrong_signed, sizeof(wrong_signed), "%s/wrongkey.nbm",  tmp);
    snprintf(cipher,       sizeof(cipher),       "%s/signed.nbm.enc", tmp);
    snprintf(cipher_copy,  sizeof(cipher_copy),  "%s/tampered.nbm.enc", tmp);
    snprintf(roundtrip,    sizeof(roundtrip),    "%s/roundtrip.nbm", tmp);
    snprintf(master_base,  sizeof(master_base),  "%s/master",        tmp);
    snprintf(master_cipher,sizeof(master_cipher),"%s/master.nbm.enc", tmp);
    snprintf(master_back,  sizeof(master_back),  "%s/master.nbm",    tmp);
    snprintf(fake_nbm,     sizeof(fake_nbm),     "%s/fake.nbm",      tmp);
    snprintf(fake_txt,     sizeof(fake_txt),     "%s/notes.txt",     tmp);
    snprintf(seed_file,    sizeof(seed_file),    "%s/seed.bin",      tmp);
    snprintf(built_signed, sizeof(built_signed), "%s/built-signed.nbm", tmp);
    snprintf(real_main,    sizeof(real_main),    "%s/Nebulon_OS.nbm", NBM_MODULEDIR);
    snprintf(real_recovery,sizeof(real_recovery),"%s/Recovery.nbm",  NBM_MODULEDIR);

    /* ------------------------------------------------------------
     * mknbm
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "mknbm", (char *)NBM_ELFPATH, built,
                         "--name", "MasterTest", "--version", "1.0.0",
                         NULL };
        check_eq("mknbm builds a .nbm from Recovery.elf",
                 run_tool("mknbm", argv), 0);
    }

    check("mknbm output carries the NBM0 magic", head_is_nbm(built));
    sz_built = file_size(built);
    check("mknbm output is a real image", sz_built > 4096);

    /* ------------------------------------------------------------
     * nbm-sign + nbm-verify (boot trust anchor)
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbm-sign", "-in", built, "-out", signed_img,
                         "-key", NBM_SECKEYDIR "/signing.priv.pem", NULL };
        check_eq("nbm-sign signs a .nbm",
                 run_tool("nbm-sign", argv), 0);
    }

    sz_signed = file_size(signed_img);
    check("nbm-sign appends exactly one 160-byte NEB_SIG_BLOCK",
          sz_built > 0 && sz_signed == sz_built + NEB_SIG_BLOCK_SIZE);

    {
        char *argv[] = { "nbm-verify", signed_img, NULL };
        check_eq("nbm-verify accepts it against the boot anchor",
                 run_tool("nbm-verify", argv), 0);
    }

    /* The shipped modules must survive the full chain: nbm-sign
     * validates them structurally, signs them, and nbm-verify must
     * then accept them against the boot anchor. Copies are used so
     * the check stays valid whether or not the build directory
     * currently carries an external trailer. */
    if(access(real_main, R_OK) == 0)
    {
        char real_copy[512];

        snprintf(real_copy, sizeof(real_copy), "%s/real-main.nbm", tmp);
        copy_file(real_main, real_copy);

        {
            char *argv[] = { "nbm-sign", "-in", real_copy,
                             "-key", NBM_SECKEYDIR "/signing.priv.pem",
                             NULL };
            check_eq("nbm-sign signs the shipped Nebulon_OS.nbm",
                     run_tool("nbm-sign", argv), 0);
        }
        {
            char *argv[] = { "nbm-verify", real_copy, NULL };
            check_eq("nbm-verify accepts the signed Nebulon_OS.nbm",
                     run_tool("nbm-verify", argv), 0);
        }
    }
    else
    {
        printf("  [SKIP] Nebulon_OS.nbm not built yet\n");
        g_checks += 2;
    }

    if(access(real_recovery, R_OK) == 0)
    {
        char real_copy[512];

        snprintf(real_copy, sizeof(real_copy), "%s/real-recovery.nbm", tmp);
        copy_file(real_recovery, real_copy);

        {
            char *argv[] = { "nbm-sign", "-in", real_copy,
                             "-key", NBM_SECKEYDIR "/signing.priv.pem",
                             NULL };
            check_eq("nbm-sign signs the shipped Recovery.nbm",
                     run_tool("nbm-sign", argv), 0);
        }
        {
            char *argv[] = { "nbm-verify", real_copy, NULL };
            check_eq("nbm-verify accepts the signed Recovery.nbm",
                     run_tool("nbm-verify", argv), 0);
        }
    }
    else
    {
        printf("  [SKIP] Recovery.nbm not built yet\n");
        g_checks += 2;
    }

    /* Re-signing in place must replace the trailer, not stack one. */
    {
        char *argv[] = { "nbm-sign", "-in", signed_img,
                         "-key", NBM_SECKEYDIR "/signing.priv.pem", NULL };
        check_eq("nbm-sign re-signs in place (idempotent)",
                 run_tool("nbm-sign", argv), 0);
    }
    check("re-signing keeps a single 160-byte trailer",
          file_size(signed_img) == sz_built + NEB_SIG_BLOCK_SIZE);
    {
        char *argv[] = { "nbm-verify", signed_img, NULL };
        check_eq("re-signed image still verifies",
                 run_tool("nbm-verify", argv), 0);
    }

    /* Negative: unsigned image. */
    copy_file(built, unsigned_img);
    {
        char *argv[] = { "nbm-verify", unsigned_img, NULL };
        check("nbm-verify rejects an unsigned image",
              run_tool("nbm-verify", argv) != 0);
    }

    /* Negative: tampered payload. */
    copy_file(signed_img, tampered);
    flip_byte(tampered, sz_built / 2);
    {
        char *argv[] = { "nbm-verify", tampered, NULL };
        check("nbm-verify rejects a tampered image",
              run_tool("nbm-verify", argv) != 0);
    }

    /* Negative: tampered signature block (flip a byte inside the
     * 64-byte ed25519 signature itself). */
    copy_file(signed_img, tampered);
    flip_byte(tampered, sz_signed - NEB_SIG_BLOCK_SIZE + 0x50);
    {
        char *argv[] = { "nbm-verify", tampered, NULL };
        check("nbm-verify rejects a corrupted signature block",
              run_tool("nbm-verify", argv) != 0);
    }

    /* ------------------------------------------------------------
     * nbm-sign keygen + wrong-key behaviour
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbm-sign", "-keygen", wrong_base, NULL };
        check_eq("nbm-sign -keygen creates a fresh key pair",
                 run_tool("nbm-sign", argv), 0);
    }
    check("keygen wrote the private key (0600)",
          access(wrong_priv, R_OK) == 0);
    check("keygen wrote the public key",
          access(wrong_pub, R_OK) == 0);
    {
        struct stat st;

        if(stat(wrong_priv, &st) == 0)
        {
            check("keygen private key is mode 0600",
                  (st.st_mode & 0777) == 0600);
        }
        else
        {
            check("keygen private key is mode 0600", 0);
        }
    }

    {
        char *argv[] = { "nbm-sign", "-in", built, "-out", wrong_signed,
                         "-key", wrong_priv, NULL };
        check_eq("nbm-sign signs with the fresh key",
                 run_tool("nbm-sign", argv), 0);
    }
    {
        char *argv[] = { "nbm-verify", wrong_signed, NULL };
        check("boot anchor rejects a foreign signing key",
              run_tool("nbm-verify", argv) != 0);
    }
    {
        char *argv[] = { "nbm-verify", wrong_signed, "-key", wrong_pub,
                         NULL };
        check_eq("explicit key accepts its own signature",
                 run_tool("nbm-verify", argv), 0);
    }
    {
        char *argv[] = { "nbm-verify", wrong_signed, "-key",
                         NBM_SECKEYDIR "/signing.pub.pem", NULL };
        check("explicit wrong key rejects it",
              run_tool("nbm-verify", argv) != 0);
    }

    /* ------------------------------------------------------------
     * NBM-specific gates: no other format gets through
     * ------------------------------------------------------------ */

    write_text(fake_txt, "just some text, not a module\n");
    {
        uint8_t junk[64];

        memset(junk, 0x11, sizeof(junk));
        memcpy(junk, "NOPE", 4);
        write_bytes(fake_nbm, junk, sizeof(junk));
    }

    {
        char *argv[] = { "nbm-sign", "-in", fake_nbm, "-out", fake_nbm,
                         "-key", NBM_SECKEYDIR "/signing.priv.pem", NULL };
        check("nbm-sign rejects a .nbm with bad magic",
              run_tool("nbm-sign", argv) != 0);
    }
    {
        char *argv[] = { "nbm-sign", "-in", fake_txt,
                         "-key", NBM_SECKEYDIR "/signing.priv.pem", NULL };
        check("nbm-sign rejects a non-.nbm file",
              run_tool("nbm-sign", argv) != 0);
    }
    {
        char *argv[] = { "nbm-verify", fake_txt, NULL };
        check("nbm-verify rejects a non-.nbm file",
              run_tool("nbm-verify", argv) != 0);
    }
    {
        char *argv[] = { "nbm-encrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key", fake_txt, NULL };
        check("nbm-encrypt refuses to encrypt a non-.nbm file",
              run_tool("nbm-encrypt", argv) != 0);
    }
    {
        char *argv[] = { "nbm-encrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key", fake_nbm, NULL };
        check("nbm-encrypt rejects bad-magic .nbm input",
              run_tool("nbm-encrypt", argv) != 0);
    }
    {
        char *argv[] = { "nbm-decrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key", fake_txt, NULL };
        check("nbm-decrypt rejects a non-.nbm.enc file",
              run_tool("nbm-decrypt", argv) != 0);
    }

    /* ------------------------------------------------------------
     * nbm-encrypt / nbm-decrypt round-trip with the repo key
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbm-encrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key",
                         signed_img, cipher, NULL };
        check_eq("nbm-encrypt encrypts a .nbm",
                 run_tool("nbm-encrypt", argv), 0);
    }
    check("ciphertext grew by header + GCM tag",
          file_size(cipher)
              == sz_signed + NEB_ENC_HEADER_SIZE + NEB_ENC_TAG_SIZE);

    {
        char *argv[] = { "nbm-decrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key",
                         cipher, roundtrip, NULL };
        check_eq("nbm-decrypt decrypts it",
                 run_tool("nbm-decrypt", argv), 0);
    }
    check("decrypt round-trip is byte-identical",
          files_equal(signed_img, roundtrip));

    /* A still-signed image must still verify after the round trip. */
    {
        char *argv[] = { "nbm-verify", roundtrip, NULL };
        check_eq("round-tripped image still verifies",
                 run_tool("nbm-verify", argv), 0);
    }

    /* Negative: flipped ciphertext byte -> GCM tag failure. */
    copy_file(cipher, cipher_copy);
    flip_byte(cipher_copy, NEB_ENC_HEADER_SIZE + 16);
    {
        char *argv[] = { "nbm-decrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key",
                         cipher_copy, roundtrip, NULL };
        check("nbm-decrypt rejects tampered ciphertext (GCM)",
              run_tool("nbm-decrypt", argv) != 0);
    }

    /* ------------------------------------------------------------
     * nbm-encrypt -keygen, then a full round trip on that key
     * ------------------------------------------------------------ */

    {
        char *argv[] = { "nbm-encrypt", "-keygen", master_base, NULL };
        check_eq("nbm-encrypt -keygen creates a master key",
                 run_tool("nbm-encrypt", argv), 0);
    }
    check("master key file written",
          access(master_base, R_OK) == 0);

    {
        char *argv[] = { "nbm-encrypt", "-key", master_base,
                         signed_img, master_cipher, NULL };
        check_eq("nbm-encrypt works with the generated key",
                 run_tool("nbm-encrypt", argv), 0);
    }
    {
        char *argv[] = { "nbm-decrypt", "-key", master_base,
                         master_cipher, master_back, NULL };
        check_eq("nbm-decrypt works with the generated key",
                 run_tool("nbm-decrypt", argv), 0);
    }
    check("generated-key round-trip is byte-identical",
          files_equal(signed_img, master_back));

    /* Negative: the repo master key must not decrypt it. */
    {
        char *argv[] = { "nbm-decrypt", "-key",
                         NBM_ENCKEYDIR "/encryption.key",
                         master_cipher, master_back, NULL };
        check("a different master key is rejected",
              run_tool("nbm-decrypt", argv) != 0);
    }

    /* ------------------------------------------------------------
     * internal mknbm seal via nbm-verify -internal
     * ------------------------------------------------------------ */

    memset(seed, 0, sizeof(seed));
    check_eq("read the repo seed from its private key",
             neb_pem_load_privkey(NBM_SECKEYDIR "/signing.priv.pem", seed), 0);
    check_eq("write the raw seed for mknbm",
             write_bytes(seed_file, seed, sizeof(seed)), 0);
    memset(seed, 0, sizeof(seed));

    {
        char *argv[] = { "mknbm", (char *)NBM_ELFPATH, built_signed,
                         "--sign-key", seed_file,
                         "--name", "MasterTest", NULL };
        check_eq("mknbm --sign-key writes an internal signature",
                 run_tool("mknbm", argv), 0);
    }
    {
        char *argv[] = { "nbm-verify", built_signed, "-key",
                         NBM_SECKEYDIR "/signing.pub.pem", "-internal",
                         NULL };
        check_eq("nbm-verify -internal accepts the mknbm seal",
                 run_tool("nbm-verify", argv), 0);
    }
    {
        char *argv[] = { "nbm-verify", built_signed, NULL };
        check("no external trailer -> boot-anchor check fails",
              run_tool("nbm-verify", argv) != 0);
    }
    {
        char *argv[] = { "nbm-verify", built_signed, "-internal", NULL };
        check("nbm-verify -internal requires an explicit key",
              run_tool("nbm-verify", argv) != 0);
    }

    /* The externally signed image carries no internal seal: -internal
     * must say so rather than pass vacuously. */
    {
        char *argv[] = { "nbm-verify", signed_img, "-key",
                         NBM_SECKEYDIR "/signing.pub.pem", "-internal",
                         NULL };
        check("nbm-verify -internal reports a missing internal seal",
              run_tool("nbm-verify", argv) != 0);
    }

    test_encryption_lib_roundtrip(tmp);

    rm_rf(tmp);
}

static void
test_boot_encryption_header_validation(void)
{
    NEB_ENC_BOOT_HEADER header;
    uint32_t file_size = NEB_ENC_BOOT_HEADER_SIZE + 16U + NEB_ENC_BOOT_TAG_SIZE;

    printf("\nBOOT ENCRYPTION HEADER: strict bounds and cross-format compatibility\n");
    memset(&header, 0, sizeof(header));
    memcpy(header.magic, "NBEN", 4);
    header.version = NEB_ENC_BOOT_VERSION;
    header.algorithm = 1;
    header.plaintext_size = 16;
    header.ciphertext_size = 16;
    header.tag_size = NEB_ENC_BOOT_TAG_SIZE;
    header.file_type = NEB_ENC_FILE_NBM;
    header.flags = 1;

    check_eq("valid encrypted NBM header accepted",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_OK);

    header.file_type = NEB_ENC_FILE_EFI;
    check_eq("shared validator remains compatible with encrypted EFI Stage-2",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_OK);

    header.file_type = NEB_ENC_FILE_NBM;
    header.ciphertext_size = UINT32_MAX;
    check_eq("overflowing ciphertext length rejected",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_BAD_HEADER);

    header.ciphertext_size = 16;
    header.plaintext_size = 64U * 1024U * 1024U + 1U;
    check_eq("oversized plaintext rejected",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_BAD_HEADER);

    header.plaintext_size = 16;
    header.reserved = 1;
    check_eq("nonzero reserved field rejected",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_BAD_HEADER);

    header.reserved = 0;
    header.reserved2[0] = 1;
    check_eq("nonzero reserved extension rejected",
             neb_enc_boot_validate_header(&header, file_size), NEB_ENC_BAD_HEADER);
}

/* ----------------------------------------------------------------
 * Entry point
 * ---------------------------------------------------------------- */

int
main(void)
{
    printf("================================================\n");
    printf("NBM master test suite\n");
    printf("================================================\n");

    printf("\n---------------- libnbm / libnbmcrypto ----------------\n");

    test_checksum_is_mandatory();
    test_signature_roundtrip();
    test_metadata_and_info();
    test_external_trailer_ignored();
    test_overflow_attacks();
    test_signature_bounds();
    test_signer_verifier_wire_contract();
    test_repo_key_matches_boot_anchor();
    test_boot_encryption_header_validation();

    test_tools();

    printf("\n================================================\n");
    printf("%d checks, %d failures\n", g_checks, g_failures);
    printf("%s\n", g_failures ? "TESTS FAILED" : "ALL TESTS PASSED");
    printf("================================================\n");

    return g_failures ? 1 : 0;
}
