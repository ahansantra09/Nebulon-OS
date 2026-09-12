/*
 * decrypt.c - Nebulon Decryption CLI Tool
 *
 * Decrypts .nbm.enc and .efi.enc files encrypted by the encrypt tool.
 * Verifies GCM authentication tag before decryption.
 *
 * Usage:
 *   decrypt -key <keyfile> <input.enc> [output]     Decrypt single file
 *   decrypt -key <keyfile> -dir <dir>               Batch decrypt directory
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
        "Nebulon Decryption Tool v7.0\n"
        "Decrypts AES-256-GCM encrypted proprietary binaries.\n"
        "\n"
        "Usage:\n"
        "  %s [options] -key <keyfile> <input.enc> [output]\n"
        "  %s [options] -key <keyfile> -dir <directory>\n"
        "\n"
        "Options:\n"
        "  -key <file>     Master key file (required)\n"
        "  -dir <dir>      Batch decrypt all .enc files in directory\n"
        "  -r              Recursive (with -dir)\n"
        "  -v              Verbose output\n"
        "  -h              Show this help\n"
        "\n"
        "Examples:\n"
        "  %s -key /secure/master.key boot/nbm/Nebulon_OS.nbm.enc\n"
        "  %s -key /secure/master.key -dir boot/nbm/ -r\n"
        "\n"
        "Output:\n"
        "  input.nbm.enc  -> input.nbm  (original plaintext file)\n",
        prog, prog, prog, prog);
}


static int
do_decrypt_single(
    NEB_ENC_CTX *ctx,
    const char *input,
    const char *output)
{
    /* Auto-generate output path if not provided */
    char auto_output[NEB_ENC_MAX_PATH];
    if (!output) {
        /* Strip .enc extension */
        size_t len = strlen(input);
        if (len > 4 && strcasecmp(input + len - 4, ".enc") == 0) {
            snprintf(auto_output, sizeof(auto_output), "%.*s", (int)(len - 4), input);
            output = auto_output;
        } else {
            snprintf(auto_output, sizeof(auto_output), "%s.dec", input);
            output = auto_output;
        }
    }

    return neb_enc_decrypt_file(ctx, input, output);
}


int
main(int argc, char **argv)
{
    static struct option long_opts[] = {
        {"key",    required_argument, NULL, 'k'},
        {"dir",    required_argument, NULL, 'd'},
        {"recursive", no_argument,    NULL, 'r'},
        {"verbose", no_argument,      NULL, 'v'},
        {"help",   no_argument,       NULL, 'h'},
        {NULL, 0, NULL, 0}
    };

    const char *keyfile = NULL;
    const char *batch_dir = NULL;
    int recursive = 0;
    int verbose = 0;
    int opt;

    while ((opt = getopt_long(argc, argv, "k:drvh", long_opts, NULL)) != -1) {
        switch (opt) {
            case 'k': keyfile = optarg; break;
            case 'd': batch_dir = optarg; break;
            case 'r': recursive = 1; break;
            case 'v': verbose = 1; break;
            case 'h': usage(argv[0]); return 0;
            default:  usage(argv[0]); return 1;
        }
    }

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
    OPENSSL_cleanse(master_key, sizeof(master_key));

    int rc = 0;

    /* Batch mode */
    if (batch_dir) {
        fprintf(stdout, "Batch decrypting: %s\n", batch_dir);
        int count = neb_enc_batch_decrypt(&ctx, batch_dir, recursive);
        if (count < 0) {
            fprintf(stderr, "Batch decryption failed\n");
            rc = 1;
        } else {
            fprintf(stdout, "Decrypted %d file(s)\n", count);
        }
    }
    /* Single file mode */
    else if (optind < argc) {
        const char *input = argv[optind];
        const char *output = (optind + 1 < argc) ? argv[optind + 1] : NULL;
        if (do_decrypt_single(&ctx, input, output) != 0) {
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
