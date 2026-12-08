#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "neb_sign.h"
#include "pemkey.h"
#include "hostfile.h"
#include "keyfile.h"
#include "neb_encryption.h"
#include "nbde_host.h"

static int is_pe_image(const uint8_t *data, size_t size)
{
    uint32_t pe_offset;
    if (data == NULL || size < 64 || data[0] != 'M' || data[1] != 'Z')
        return 0;
    memcpy(&pe_offset, data + 0x3c, sizeof(pe_offset));
    return pe_offset <= size - 4 &&
           memcmp(data + pe_offset, "PE\0\0", 4) == 0;
}

static int has_neb_signature(const uint8_t *data, size_t size)
{
    uint32_t marker;
    if (size < sizeof(NEB_SIG_BLOCK)) return 0;
    memcpy(&marker, data + size - sizeof(marker), sizeof(marker));
    return marker == 0x4E454253u;
}

static int command_sign(int argc, char **argv)
{
    uint8_t *input = NULL;
    uint8_t *output = NULL;
    uint8_t seed[32] = {0};
    size_t input_size = 0;
    size_t output_size;
    NEB_SIG_BLOCK signature;
    int rc = 1;

    if (argc != 4) {
        fprintf(stderr, "Usage: nebuloader sign <input.efi> <output.signed.efi> <signing-key.pem>\n");
        return 2;
    }
    input = neb_host_read_file(argv[1], &input_size);
    if (input == NULL || !is_pe_image(input, input_size) ||
        has_neb_signature(input, input_size)) {
        fprintf(stderr, "nebuloader sign: input must be an unsigned PE/COFF EFI image\n");
        goto done;
    }
    if (neb_pem_load_privkey(argv[3], seed) != 0 ||
        neb_sign_data(input, input_size, seed, sizeof(seed),
                      1, 1, 0, 0, &signature) != 0) {
        fprintf(stderr, "nebuloader sign: signing failed\n");
        goto done;
    }
    output_size = input_size + sizeof(signature);
    output = malloc(output_size);
    if (output == NULL) goto done;
    memcpy(output, input, input_size);
    memcpy(output + input_size, &signature, sizeof(signature));
    if (neb_host_write_file(argv[2], output, output_size) != 0) {
        fprintf(stderr, "nebuloader sign: cannot write signed EFI image\n");
        goto done;
    }
    printf("Nebuloader EFI signature created: %s\n", argv[2]);
    rc = 0;
done:
    neb_secure_zeroize(seed, sizeof(seed));
    neb_secure_zeroize(&signature, sizeof(signature));
    if (input != NULL) { neb_secure_zeroize(input, input_size); free(input); }
    if (output != NULL) { neb_secure_zeroize(output, input_size + sizeof(signature)); free(output); }
    return rc;
}

static int command_encrypt(int argc, char **argv)
{
    uint8_t *signed_image = NULL;
    uint8_t *encrypted = NULL;
    size_t signed_size = 0;
    size_t capacity;
    size_t encrypted_size = 0;
    NEB_ENC_CTX encryption;
    int rc = 1;

    memset(&encryption, 0, sizeof(encryption));
    if (argc != 4) {
        fprintf(stderr, "Usage: nebuloader encrypt <input.signed.efi> <output.efi> <encryption-key.nbkm>\n");
        return 2;
    }
    signed_image = neb_host_read_file(argv[1], &signed_size);
    if (signed_image == NULL || !is_pe_image(signed_image, signed_size) ||
        !has_neb_signature(signed_image, signed_size)) {
        fprintf(stderr, "nebuloader encrypt: input must be an Ed25519-signed EFI image\n");
        goto done;
    }
    if (neb_host_key_open(&encryption, argv[3], 0, 0) != 0) {
        fprintf(stderr, "nebuloader encrypt: invalid NBKM key file\n");
        goto done;
    }
    capacity = NEB_ENC_HEADER_SIZE + signed_size + NEB_ENC_TAG_SIZE;
    encrypted = malloc(capacity);
    if (encrypted == NULL ||
        neb_enc_encrypt_buffer(&encryption, signed_image, signed_size,
                               encrypted, capacity, &encrypted_size,
                               NEB_ENC_FILE_EFI, NEB_ENC_FLAG_SIGNED) != 0 ||
        neb_host_write_file(argv[2], encrypted, encrypted_size) != 0) {
        fprintf(stderr, "nebuloader encrypt: EFI encryption failed\n");
        goto done;
    }
    printf("Nebuloader EFI payload encrypted: %s\n", argv[2]);
    rc = 0;
done:
    neb_secure_zeroize(&encryption, sizeof(encryption));
    if (signed_image != NULL) { neb_secure_zeroize(signed_image, signed_size); free(signed_image); }
    if (encrypted != NULL) { neb_secure_zeroize(encrypted, capacity); free(encrypted); }
    return rc;
}

static int command_package(int argc, char **argv)
{
    const char *payload = NULL;
    const char *keyfile = NULL;
    const char *device_key = NULL;
    const char *output = NULL;
    int i;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--payload") && i + 1 < argc)
            payload = argv[++i];
        else if (!strcmp(argv[i], "--keyfile") && i + 1 < argc)
            keyfile = argv[++i];
        else if (!strcmp(argv[i], "--device-public-key") && i + 1 < argc)
            device_key = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc)
            output = argv[++i];
        else {
            fprintf(stderr, "Usage: nebuloader package --payload <encrypted-efi.efi> --keyfile <key.nbkm> --device-public-key <rsa3072.pem> --output <output.efi>\n");
            return 2;
        }
    }
    if (payload == NULL || keyfile == NULL || device_key == NULL || output == NULL) {
        fprintf(stderr, "Usage: nebuloader package --payload <encrypted-efi.efi> --keyfile <key.nbkm> --device-public-key <rsa3072.pem> --output <output.efi>\n");
        return 2;
    }
    return neb_nbde_host_build_file(payload, keyfile, device_key, output,
                                    NEB_NBDE_TYPE_EFI) == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2 || !strcmp(argv[1], "help") || !strcmp(argv[1], "--help")) {
        fprintf(stderr,
            "Nebuloader host tool\n"
            "  nebuloader sign <input.efi> <output.signed.efi> <signing-key.pem>\n"
            "  nebuloader encrypt <input.signed.efi> <output.efi> <encryption-key.nbkm>\n"
            "  nebuloader package --payload <encrypted-efi.efi> --keyfile <key.nbkm> --device-public-key <rsa3072.pem> --output <output.efi>\n");
        return argc < 2 ? 2 : 0;
    }
    if (!strcmp(argv[1], "sign")) return command_sign(argc - 1, argv + 1);
    if (!strcmp(argv[1], "encrypt")) return command_encrypt(argc - 1, argv + 1);
    if (!strcmp(argv[1], "package")) return command_package(argc - 1, argv + 1);
    fprintf(stderr, "nebuloader: unknown command '%s'\n", argv[1]);
    return 2;
}
