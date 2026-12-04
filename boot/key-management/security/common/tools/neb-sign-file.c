#include "neb_sign.h"
#include "pemkey.h"
#include "hostfile.h"
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void usage(const char *name)
{
    fprintf(stderr, "Usage: %s --key PRIVATE.pem --input FILE --output FILE [--security-version N]\n", name);
}

int main(int argc, char **argv)
{
    const char *key_path = NULL, *input_path = NULL, *output_path = NULL;
    uint16_t security_version = 1;
    uint8_t raw_key[32] = {0}, digest[32];
    uint8_t *input = NULL, *output = NULL;
    size_t input_size = 0, payload_size, output_size = 0;
    NEB_SIG_BLOCK signature;
    int rc = 1;

    for(int i = 1; i < argc; i++) {
        if(strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_path = argv[++i];
        else if(strcmp(argv[i], "--input") == 0 && i + 1 < argc) input_path = argv[++i];
        else if(strcmp(argv[i], "--output") == 0 && i + 1 < argc) output_path = argv[++i];
        else if(strcmp(argv[i], "--security-version") == 0 && i + 1 < argc) {
            char *end = NULL;
            errno = 0;
            unsigned long v = strtoul(argv[++i], &end, 10);
            if(errno || end == argv[i] || *end || v == 0 || v > 65535) {
                fprintf(stderr, "Invalid security version.\n");
                return 2;
            }
            security_version = (uint16_t)v;
        } else { usage(argv[0]); return 2; }
    }
    if(!key_path || !input_path || !output_path) { usage(argv[0]); return 2; }

    input = neb_host_read_file(input_path, &input_size);
    if(!input) goto out;
    payload_size = input_size;

    if(input_size >= NEB_SIG_BLOCK_SIZE) {
        NEB_SIG_BLOCK old;
        memcpy(&old, input + input_size - NEB_SIG_BLOCK_SIZE, sizeof(old));
        if(old.commit_marker == NEB_SIG_COMMIT_MARKER) {
            SHA256(input, input_size - NEB_SIG_BLOCK_SIZE, digest);
            if(memcmp(digest, old.data_hash, sizeof(digest)) != 0) {
                fprintf(stderr, "Refusing to replace a stale or tampered signature trailer.\n");
                goto out;
            }
            payload_size -= NEB_SIG_BLOCK_SIZE;
        }
    }
    if(neb_pem_load_privkey(key_path, raw_key) != 0) goto out;
    if(neb_sign_data(input, payload_size, raw_key, sizeof(raw_key),
                     1, security_version, 0, 0, &signature) != 0) {
        fprintf(stderr, "Signing failed.\n");
        goto out;
    }
    if(payload_size > SIZE_MAX - sizeof(signature)) {
        fprintf(stderr, "Signed payload size overflow.\n");
        goto out;
    }
    output_size = payload_size + sizeof(signature);
    output = malloc(output_size);
    if(!output) goto out;
    memcpy(output, input, payload_size);
    memcpy(output + payload_size, &signature, sizeof(signature));
    if(neb_host_write_file(output_path, output, output_size) != 0) goto out;
    printf("Signed %s -> %s (%zu payload bytes + %zu-byte trailer).\n",
           input_path, output_path, payload_size, sizeof(signature));
    rc = 0;

out:
    neb_secure_zeroize(raw_key, sizeof(raw_key));
    neb_secure_zeroize(digest, sizeof(digest));
    if(input) { neb_secure_zeroize(input, input_size); free(input); }
    if(output) { neb_secure_zeroize(output, output_size); free(output); }
    return rc;
}
