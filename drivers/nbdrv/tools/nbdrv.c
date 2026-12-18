/*
 * nbdrv - NBDRV-specific signing and verification utility.
 *
 * This is a format-owned CLI. Cryptographic primitives and PEM/file
 * helpers are shared from crypto and crypto/security/host.
 */
#include "nbdrv_format.h"
#include "neb_verify.h"
#include "neb_sign.h"
#include "pemkey.h"
#include "hostfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
validate_nbdrv(const uint8_t *data, size_t size)
{
    const NBDRV_FILE_HEADER *h;

    if (data == NULL || size < sizeof(NBDRV_FILE_HEADER)) {
        fprintf(stderr, "error: input is smaller than an NBDRV header\n");
        return -1;
    }
    h = (const NBDRV_FILE_HEADER *)data;
    if (h->magic != NBDRV_MAGIC ||
        h->format_version_major != NBDRV_FORMAT_VERSION_MAJOR ||
        h->header_size != sizeof(NBDRV_FILE_HEADER) ||
        h->file_size != size ||
        h->num_sections == 0 || h->num_sections > NBDRV_MAX_SECTIONS) {
        fprintf(stderr, "error: NBDRV header or declared file size is invalid\n");
        return -1;
    }
    if (h->section_table_offset > size ||
        h->section_table_size > size - h->section_table_offset ||
        h->section_table_size < (uint32_t)h->num_sections * sizeof(NBDRV_SECTION_ENTRY)) {
        fprintf(stderr, "error: NBDRV section table is out of bounds\n");
        return -1;
    }
    return 0;
}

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
        fprintf(stderr, "error: existing NBDRV signature trailer is invalid; refusing to replace it\n");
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

    if (!neb_host_has_ext(path, ".nbdrv")) {
        fprintf(stderr, "error: nbdrv verifies .nbdrv files only\n");
        return 2;
    }
    data = neb_host_read_file(path, &size);
    if (data == NULL)
        return 2;
    if (size < NEB_VERIFY_SIG_BLOCK_SIZE ||
        validate_nbdrv(data, size - NEB_VERIFY_SIG_BLOCK_SIZE) != 0) {
        free(data);
        return 1;
    }
    result = neb_verify_nbdrv(data, size);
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
    if (!neb_host_has_ext(input, ".nbdrv")) {
        fprintf(stderr, "error: nbdrv signs .nbdrv files only\n");
        return 2;
    }
    data = neb_host_read_file(input, &size);
    if (data == NULL)
        goto out;
    if (payload_length(data, size, neb_verify_nbdrv, &payload) != 0)
        goto out;
    if (validate_nbdrv(data, payload) != 0)
        goto out;
    if (neb_pem_load_privkey(key_path, raw_key) != 0)
        goto out;
    if (neb_sign_data(data, payload, raw_key, sizeof(raw_key), 1, 1, 0, 0, &sig) != 0) {
        fprintf(stderr, "error: NBDRV signing operation failed\n");
        goto out;
    }
    signed_data = malloc(payload + NEB_SIG_BLOCK_SIZE);
    if (signed_data == NULL) {
        fprintf(stderr, "error: out of memory creating signed NBDRV\n");
        goto out;
    }
    memcpy(signed_data, data, payload);
    memcpy(signed_data + payload, &sig, NEB_SIG_BLOCK_SIZE);
    if (neb_verify_nbdrv(signed_data, payload + NEB_SIG_BLOCK_SIZE) != NEB_VERIFY_OK) {
        fprintf(stderr, "error: generated NBDRV signature does not match the embedded boot trust anchor\n");
        goto out;
    }
    if (neb_host_write_file(output, signed_data, payload + NEB_SIG_BLOCK_SIZE) != 0)
        goto out;
    printf("signed and boot-verified NBDRV: %s -> %s (%zu + %u bytes)\n",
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
    const char *key = "security/key-management/security/nbdrv/keys/signing.priv.pem";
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
