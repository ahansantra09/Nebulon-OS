#include "nbde_host.h"
#include <stdio.h>
#include <string.h>

int nbm_cmd_package(int argc, char **argv)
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
            fprintf(stderr, "Usage: nbm package --payload <encrypted-nbm.nbm> --keyfile <key.nbkm> --device-public-key <rsa3072.pem> --output <output.nbm>\n");
            return 2;
        }
    }
    if (payload == NULL || keyfile == NULL || device_key == NULL || output == NULL) {
        fprintf(stderr, "Usage: nbm package --payload <encrypted-nbm.nbm> --keyfile <key.nbkm> --device-public-key <rsa3072.pem> --output <output.nbm>\n");
        return 2;
    }
    return neb_nbde_host_build_file(payload, keyfile, device_key, output,
                                    NEB_NBDE_TYPE_NBM) == 0 ? 0 : 1;
}
