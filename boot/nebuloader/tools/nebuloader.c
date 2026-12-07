/*
 * efi_pack.c - Build the authenticated encrypted Stage-2 EFI payload.
 *
 * Input:  an Authenticode-signed nebuloader.efi PE/COFF image
 * Output: NBEN header + AES-256-GCM ciphertext + tag
 *
 * The plaintext PE image (including its Authenticode certificate table) is first signed with the same Ed25519 trust anchor
 * used by neb_verify_efi(), then encrypted as NEB_ENC_FILE_EFI.
 * The transferer decrypts it and verifies the detached trailer before
 * asking UEFI to LoadImage() the recovered PE/COFF image.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "neb_sign.h"
#include "pemkey.h"
#include "hostfile.h"
#include "keyfile.h"
#include "neb_encryption.h"

static int stage2_build(int argc, char **argv)
{
    uint8_t *plain = NULL;
    uint8_t *signed_image = NULL;
    uint8_t *encrypted_image = NULL;
    uint8_t signing_seed[32] = {0};
    NEB_SIG_BLOCK signature;
    NEB_ENC_CTX encryption;
    size_t plain_size = 0;
    size_t signed_size;
    size_t encrypted_capacity;
    size_t encrypted_size = 0;
    int rc = 1;

    memset(&signature, 0, sizeof(signature));
    memset(&encryption, 0, sizeof(encryption));

    if (argc != 5) {
        fprintf(stderr,
            "Usage: nebuloader stage2 build <input.efi> <output.nben> <signing-key.pem> <encryption-key.nbkm>\n",
            argv[0]);
        return 2;
    }

    plain = neb_host_read_file(argv[1], &plain_size);
    if (plain == NULL || plain_size == 0 || plain_size > UINT32_MAX) {
        fprintf(stderr, "nebuloader: invalid input EFI image\n");
        goto cleanup;
    }

    if (neb_pem_load_privkey(argv[3], signing_seed) != 0) {
        fprintf(stderr, "efi-pack: cannot load EFI signing key\n");
        goto cleanup;
    }

    if (neb_sign_data(plain, plain_size, signing_seed, sizeof(signing_seed),
                      1, 1, 0, 0, &signature) != 0) {
        fprintf(stderr, "efi-pack: EFI signing failed\n");
        goto cleanup;
    }

    signed_size = plain_size + sizeof(signature);
    signed_image = malloc(signed_size);
    if (signed_image == NULL) {
        fprintf(stderr, "efi-pack: out of memory for signed image\n");
        goto cleanup;
    }

    memcpy(signed_image, plain, plain_size);
    memcpy(signed_image + plain_size, &signature, sizeof(signature));

    if (neb_host_key_open(&encryption, argv[4], 0, 0) != 0) {
        fprintf(stderr, "efi-pack: cannot open EFI encryption key\n");
        goto cleanup;
    }

    encrypted_capacity = NEB_ENC_HEADER_SIZE + signed_size + NEB_ENC_TAG_SIZE;
    encrypted_image = malloc(encrypted_capacity);
    if (encrypted_image == NULL) {
        fprintf(stderr, "efi-pack: out of memory for encrypted image\n");
        goto cleanup;
    }

    if (neb_enc_encrypt_buffer(&encryption, signed_image, signed_size,
                               encrypted_image, encrypted_capacity,
                               &encrypted_size, NEB_ENC_FILE_EFI,
                               NEB_ENC_FLAG_SIGNED) != 0) {
        fprintf(stderr, "efi-pack: EFI encryption failed\n");
        goto cleanup;
    }

    if (neb_host_write_file(argv[2], encrypted_image, encrypted_size) != 0) {
        fprintf(stderr, "efi-pack: cannot write encrypted EFI image\n");
        goto cleanup;
    }

    printf("EFI pack complete: %zu-byte PE + %u-byte signature -> %zu-byte NBEN payload\n",
           plain_size, (unsigned)sizeof(signature), encrypted_size);
    rc = 0;

cleanup:
    neb_secure_zeroize(signing_seed, sizeof(signing_seed));
    neb_secure_zeroize(&encryption, sizeof(encryption));
    neb_secure_zeroize(&signature, sizeof(signature));
    if (plain != NULL) free(plain);
    if (signed_image != NULL) {
        neb_secure_zeroize(signed_image, plain_size + sizeof(signature));
        free(signed_image);
    }
    if (encrypted_image != NULL) {
        neb_secure_zeroize(encrypted_image, encrypted_capacity);
        free(encrypted_image);
    }
    return rc;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "help") || !strcmp(argv[1], "--help"))) {
        fprintf(stderr, "Usage: nebuloader stage2 build <input.efi> <output.nben> <signing-key.pem> <encryption-key.nbkm>\n");
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "stage2") == 0 && strcmp(argv[2], "build") == 0) {
        argv += 2;
        argc -= 2;
        return stage2_build(argc, argv);
    }
    fprintf(stderr, "nebuloader: unknown command; use 'nebuloader stage2 build'\n");
    return 2;
}
