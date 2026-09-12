/*
 * encrypt.c - Nebulon Encryption CLI Tool
 *
 * Encrypts proprietary binary files (NBM, nebuloader.efi)
 * with AES-256-GCM government-grade encryption.
 *
 * Usage:
 *   encrypt -key <keyfile> <input> [output]     Encrypt single file
 *   encrypt -key <keyfile> -dir <dir>           Batch encrypt directory
 *   encrypt -keygen <keyfile>                   Generate master key
 *
 * Nebulon Security Module v7.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>

#include "neb_encryption.h"

#include <openssl/evp.h>


static void
usage(const char *prog)
{
    fprintf(stderr,
        "Nebulon Encryption Tool v7.0\n"
        "Encrypts proprietary binaries with AES-256-GCM.\n"
        "\n"
        "Usage:\n"
        "  %s [options] -key <keyfile> <input> [output]\n"
        "  %s [options] -key <keyfile> -dir <directory>\n"
        "  %s -keygen <keyfile>\n"
        "\n"
        "Options:\n"
        "  -key <file>     Master key file (required for encrypt/decrypt)\n"
        "  -keygen <file>  Generate new master key file\n"
        "  -dir <dir>      Batch encrypt all .nbm and .efi files in directory\n"
        "  -r              Recursive (with -dir)\n"
        "  -v              Verbose output\n"
        "  -n              Dry run (don't write files)\n"
        "  -h              Show this help\n"
        "\n"
        "Examples:\n"
        "  %s -keygen /secure/master.key\n"
        "  %s -key /secure/master.key boot/nbm/Nebulon_OS.nbm\n"
        "  %s -key /secure/master.key -dir boot/nbm/ -r\n"
        "\n"
        "File types encrypted:\n"
        "  .nbm  — Nebulon Binary Modules (boot code)\n"
        "  .efi  — nebuloader.efi (UEFI boot manager)\n"
        "\n"
        "Output format:\n"
        "  input.nbm  -> input.nbm.enc  (64-byte header + ciphertext + GCM tag)\n",
        prog, prog, prog, prog, prog, prog);
}


static int
do_keygen(const char *keyfile)
{
    uint8_t master_key[32];

    if (neb_enc_keyfile_generate_random(master_key) != 0) {
        fprintf(stderr, "Failed to generate random key\n");
        return 1;
    }

    if (neb_enc_keyfile_generate(keyfile, master_key) != 0) {
        fprintf(stderr, "Failed to write keyfile\n");
        OPENSSL_cleanse(master_key, sizeof(master_key));
        return 1;
    }

    fprintf(stdout, "Generated master key: %s\n", keyfile);

    /* Display key ID */
    uint8_t key_id[8];
    neb_enc_compute_key_id(master_key, 32, key_id);
    fprintf(stdout, "Key ID: ");
    for (int i = 0; i < 8; i++)
        fprintf(stdout, "%02x", key_id[i]);
    fprintf(stdout, "\n");

    OPENSSL_cleanse(master_key, sizeof(master_key));
    return 0;
}


static int
do_encrypt_single(
    NEB_ENC_CTX *ctx,
    const char *input,
    const char *output)
{
    /* Auto-generate output path if not provided */
    char auto_output[NEB_ENC_MAX_PATH];
    if (!output) {
        snprintf(auto_output, sizeof(auto_output), "%s%s", input, NEB_ENC_EXTENSION);
        output = auto_output;
    }

    uint16_t file_type = neb_enc_file_type_from_name(input);
    if (file_type == 0) {
        fprintf(stderr, "Unknown file type: %s\n", input);
        fprintf(stderr, "Supported: .nbm, .efi (nebuloader.efi only)\n");
        return 1;
    }

    return neb_enc_encrypt_file(ctx, input, output, file_type);
}


int
main(int argc, char **argv)
{
    static struct option long_opts[] = {
        {"key",    required_argument, NULL, 'k'},
        {"keygen", required_argument, NULL, 'G'},
        {"dir",    required_argument, NULL, 'd'},
        {"recursive", no_argument,    NULL, 'r'},
        {"verbose", no_argument,      NULL, 'v'},
        {"dry-run", no_argument,      NULL, 'n'},
        {"help",   no_argument,       NULL, 'h'},
        {NULL, 0, NULL, 0}
    };

    const char *keyfile = NULL;
    const char *keygen_path = NULL;
    const char *batch_dir = NULL;
    int recursive = 0;
    int verbose = 0;
    int dry_run = 0;
    int opt;

    while ((opt = getopt_long(argc, argv, "k:G:drvnh", long_opts, NULL)) != -1) {
        switch (opt) {
            case 'k': keyfile = optarg; break;
            case 'G': keygen_path = optarg; break;
            case 'd': batch_dir = optarg; break;
            case 'r': recursive = 1; break;
            case 'v': verbose = 1; break;
            case 'n': dry_run = 1; break;
            case 'h': usage(argv[0]); return 0;
            default:  usage(argv[0]); return 1;
        }
    }

    /* Key generation mode */
    if (keygen_path) {
        return do_keygen(keygen_path);
    }

    /* Encrypt/decrypt mode requires key file */
    if (!keyfile) {
        fprintf(stderr, "Error: -key <keyfile> required\n\n");
        usage(argv[0]);
        return 1;
    }

    /* Load master key */
    uint8_t master_key[32];
    uint8_t salt[32];
    if (neb_enc_keyfile_load(master_key, salt, keyfile) != 0) {
        fprintf(stderr, "Failed to load keyfile\n");
        return 1;
    }

    /* Initialize context */
    NEB_ENC_CTX ctx;
    neb_enc_init_with_salt(&ctx, master_key, salt);
    ctx.verbose = verbose;
    ctx.dry_run = dry_run;
    OPENSSL_cleanse(master_key, sizeof(master_key));

    int rc = 0;

    /* Batch mode */
    if (batch_dir) {
        fprintf(stdout, "Batch encrypting: %s\n", batch_dir);
        int count = neb_enc_batch_encrypt(&ctx, batch_dir, recursive);
        if (count < 0) {
            fprintf(stderr, "Batch encryption failed\n");
            rc = 1;
        } else {
            fprintf(stdout, "Encrypted %d file(s)\n", count);
        }
    }
    /* Single file mode */
    else if (optind < argc) {
        const char *input = argv[optind];
        const char *output = (optind + 1 < argc) ? argv[optind + 1] : NULL;
        if (do_encrypt_single(&ctx, input, output) != 0) {
            rc = 1;
        }
    }
    else {
        fprintf(stderr, "Error: no input files specified\n\n");
        usage(argv[0]);
        rc = 1;
    }

    return rc;
}
