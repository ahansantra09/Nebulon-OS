#include "neb_verify.h"
#include "hostfile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *format = NULL, *path = NULL;
    uint8_t *data;
    size_t size = 0;
    NEB_VERIFY_RESULT result;

    for(int i = 1; i < argc; i++) {
        if(strcmp(argv[i], "--format") == 0 && i + 1 < argc) format = argv[++i];
        else if(strcmp(argv[i], "--input") == 0 && i + 1 < argc) path = argv[++i];
        else {
            fprintf(stderr, "Usage: %s --format nkrn|nbdrv --input FILE\n", argv[0]);
            return 2;
        }
    }
    if(!format || !path) {
        fprintf(stderr, "Usage: %s --format nkrn|nbdrv --input FILE\n", argv[0]);
        return 2;
    }
    data = neb_host_read_file(path, &size);
    if(!data) return 1;
    neb_verify_init();
    if(strcmp(format, "nkrn") == 0) result = neb_verify_nkrn(data, size);
    else if(strcmp(format, "nbdrv") == 0) result = neb_verify_nbdrv(data, size);
    else { fprintf(stderr, "Unknown payload format: %s\n", format); free(data); return 2; }
    if(result == NEB_VERIFY_OK) printf("Verified %s: %s\n", format, path);
    else fprintf(stderr, "Rejected %s: %s (%d)\n", path, neb_verify_result_str(result), (int)result);
    free(data);
    return result == NEB_VERIFY_OK ? 0 : 1;
}
