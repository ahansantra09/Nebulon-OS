/* NBM unified host-tool dispatcher. */
#include <stdio.h>
#include <string.h>

extern int nbm_cmd_build(int, char **);
extern int nbm_cmd_sign(int, char **);
extern int nbm_cmd_verify(int, char **);
extern int nbm_cmd_encrypt(int, char **);
extern int nbm_cmd_decrypt(int, char **);
extern int nbm_cmd_package(int, char **);

static int dispatch(const char *name, int argc, char **argv)
{
    if (strcmp(name, "mknbm") == 0) return nbm_cmd_build(argc, argv);
    else if (strcmp(name, "nbm-sign") == 0) return nbm_cmd_sign(argc, argv);
    else if (strcmp(name, "nbm-verify") == 0) return nbm_cmd_verify(argc, argv);
    else if (strcmp(name, "nbm-encrypt") == 0) return nbm_cmd_encrypt(argc, argv);
    else if (strcmp(name, "nbm-decrypt") == 0) return nbm_cmd_decrypt(argc, argv);
    else if (strcmp(name, "nbm-device-package") == 0) return nbm_cmd_package(argc, argv);
    else if (strcmp(name, "build") == 0) return nbm_cmd_build(argc, argv);
    else if (strcmp(name, "sign") == 0) return nbm_cmd_sign(argc, argv);
    else if (strcmp(name, "verify") == 0) return nbm_cmd_verify(argc, argv);
    else if (strcmp(name, "encrypt") == 0) return nbm_cmd_encrypt(argc, argv);
    else if (strcmp(name, "decrypt") == 0) return nbm_cmd_decrypt(argc, argv);
    else if (strcmp(name, "package") == 0) return nbm_cmd_package(argc, argv);
    return -1;
}

int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    int result;
    name = name ? name + 1 : argv[0];
    if (strcmp(name, "nbm") == 0) {
        if (argc < 2) {
            fprintf(stderr, "Usage: nbm <subcommand> [arguments]\n");
            return 2;
        }
        name = argv[1];
        argv += 1;
        argc -= 1;
    }
    result = dispatch(name, argc, argv);
    if (result < 0) {
        fprintf(stderr, "Unknown nbm command: %s\n", name);
        fprintf(stderr, "Supported commands: build, sign, verify, encrypt, decrypt, package\n");
        return 2;
    }
    return result;
}
