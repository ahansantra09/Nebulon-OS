/*
 * nkrn - NKRN-specific signing and verification utility.
 *
 * This is a format-owned CLI. Cryptographic primitives and PEM/file
 * helpers are shared from crypto and crypto/security/host; no generic
 * file-signing executable is used.
 */
#include "nkrn_types.h"
#include "neb_verify.h"
#include "neb_sign.h"
#include "pemkey.h"
#include "hostfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>

typedef NEB_VERIFY_RESULT (*verify_fn)(const uint8_t *, size_t);

static void
usage(const char *program)
{
    fprintf(stderr,
        "Usage:\n"
        "  %s sign --input FILE [--output FILE] [--key PEM]\n"
        "  %s verify FILE\n", program, program);
}

static int
validate_nkrn(const uint8_t *data, size_t size)
{
    const NKRN_HEADER *h;
    size_t table_bytes;

    if (data == NULL || size < sizeof(NKRN_HEADER)) {
        fprintf(stderr, "error: input is smaller than an NKRN header\n");
        return -1;
    }
    h = (const NKRN_HEADER *)data;
    if (h->magic != NKRN_MAGIC || h->version_major != NKRN_VERSION_MAJOR ||
        h->architecture != NKRN_ARCH_X86_64 ||
        h->module_type != NKRN_MODULE_KERNEL || h->image_size != size ||
        h->section_count == 0 || h->section_count > NKRN_MAX_SECTIONS ||
        h->relocation_count > NKRN_MAX_RELOCATIONS || h->entry_point >= size) {
        fprintf(stderr, "error: NKRN header or declared image size is invalid\n");
        return -1;
    }
    if (h->section_table_offset < sizeof(NKRN_HEADER) ||
        h->section_table_offset > size ||
        h->section_count > (size - (size_t)h->section_table_offset) / sizeof(NKRN_SECTION)) {
        fprintf(stderr, "error: NKRN section table is out of bounds\n");
        return -1;
    }
    table_bytes = (size_t)h->section_count * sizeof(NKRN_SECTION);
    if (table_bytes > size - (size_t)h->section_table_offset) {
        fprintf(stderr, "error: NKRN section table overflows the image\n");
        return -1;
    }
    if (h->relocation_count != 0 &&
        (h->relocation_table_offset < sizeof(NKRN_HEADER) ||
         h->relocation_table_offset > size ||
         h->relocation_count > (size - (size_t)h->relocation_table_offset) / sizeof(NKRN_RELOCATION))) {
        fprintf(stderr, "error: NKRN relocation table is out of bounds\n");
        return -1;
    }
    return 0;
}

/* A valid existing trailer is replaced; a damaged trailer is never silently overwritten. */
static int
payload_length(const uint8_t *data, size_t size, verify_fn verify, size_t *payload)
{
    const NEB_VERIFY_SIG_BLOCK *sig;

    *payload = size;
    if (size < NEB_VERIFY_SIG_BLOCK_SIZE)
        return 0;
    sig = (const NEB_VERIFY_SIG_BLOCK *)(data + size - NEB_VERIFY_SIG_BLOCK_SIZE);
    if (sig->commit_marker != NEB_VERIFY_COMMIT_MARKER)
        return 0;
    if (verify(data, size) != NEB_VERIFY_OK) {
        fprintf(stderr, "error: existing NKRN signature trailer is invalid; refusing to replace it\n");
        return -1;
    }
    *payload = size - NEB_VERIFY_SIG_BLOCK_SIZE;
    return 0;
}

static int
verify_file(const char *path)
{
    uint8_t *data;
    size_t size = 0;
    NEB_VERIFY_RESULT result;

    if (!neb_host_has_ext(path, ".nkrn")) {
        fprintf(stderr, "error: nkrn verifies .nkrn files only\n");
        return 2;
    }
    data = neb_host_read_file(path, &size);
    if (data == NULL)
        return 2;
    if (size < NEB_VERIFY_SIG_BLOCK_SIZE ||
        validate_nkrn(data, size - NEB_VERIFY_SIG_BLOCK_SIZE) != 0) {
        free(data);
        return 1;
    }
    result = neb_verify_nkrn(data, size);
    printf("%s: %s\n", path, neb_verify_result_str(result));
    free(data);
    return result == NEB_VERIFY_OK ? 0 : 1;
}

static int
sign_file(const char *input, const char *output, const char *key_path)
{
    uint8_t *data = NULL, *signed_data = NULL, raw_key[32];
    size_t size = 0, payload = 0;
    NEB_SIG_BLOCK sig;
    int rc = 1;

    memset(raw_key, 0, sizeof(raw_key));
    memset(&sig, 0, sizeof(sig));
    if (!neb_host_has_ext(input, ".nkrn")) {
        fprintf(stderr, "error: nkrn signs .nkrn files only\n");
        return 2;
    }
    data = neb_host_read_file(input, &size);
    if (data == NULL)
        goto out;
    if (payload_length(data, size, neb_verify_nkrn, &payload) != 0)
        goto out;
    if (validate_nkrn(data, payload) != 0)
        goto out;
    if (neb_pem_load_privkey(key_path, raw_key) != 0)
        goto out;
    if (neb_sign_data(data, payload, raw_key, sizeof(raw_key), 1, 1, 0, 0, &sig) != 0) {
        fprintf(stderr, "error: NKRN signing operation failed\n");
        goto out;
    }
    signed_data = malloc(payload + NEB_SIG_BLOCK_SIZE);
    if (signed_data == NULL) {
        fprintf(stderr, "error: out of memory creating signed NKRN\n");
        goto out;
    }
    memcpy(signed_data, data, payload);
    memcpy(signed_data + payload, &sig, NEB_SIG_BLOCK_SIZE);
    if (neb_verify_nkrn(signed_data, payload + NEB_SIG_BLOCK_SIZE) != NEB_VERIFY_OK) {
        fprintf(stderr, "error: generated NKRN signature does not match the embedded boot trust anchor\n");
        goto out;
    }
    if (neb_host_write_file(output, signed_data, payload + NEB_SIG_BLOCK_SIZE) != 0)
        goto out;
    printf("signed and boot-verified NKRN: %s -> %s (%zu + %u bytes)\n",
           input, output, payload, (unsigned)NEB_SIG_BLOCK_SIZE);
    rc = 0;
out:
    neb_secure_zeroize(raw_key, sizeof(raw_key));
    if (signed_data != NULL) free(signed_data);
    if (data != NULL) free(data);
    return rc;
}

int
main(int argc, char **argv)
{
    time_t verify_time = time(NULL);
    if (verify_time < 0) {
        fprintf(stderr, "error: system clock unavailable for signature verification\\n");
        return 2;
    }
    neb_verify_set_time((uint64_t)verify_time);
    const char *input = NULL, *output = NULL;
    const char *key = "security/key-management/security/nkrn/keys/signing.priv.pem";
    int i;

    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        usage(argv[0]);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "verify") == 0 && argc == 3)
        return verify_file(argv[2]);
    if (argc < 3 || strcmp(argv[1], "sign") != 0) {
        usage(argv[0]);
        return 2;
    }
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) input = argv[++i];
        else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) key = argv[++i];
        else { usage(argv[0]); return 2; }
    }
    if (input == NULL) { usage(argv[0]); return 2; }
    if (output == NULL) output = input;
    return sign_file(input, output, key);
}
