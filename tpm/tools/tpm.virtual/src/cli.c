/*
 * cli.c - tpm.virtual command-line surface: usage and argv parsing.
 */

#include "tpm_virtual.h"

#include <stdio.h>
#include <string.h>

void
tpm_virtual_usage(const char *prog)
{
    printf("Nebulon Virtual TPM (software emulator) v"
           TPM_VIRTUAL_TOOL_VERSION "\n\n");
    printf("Usage: %s <command> [args]\n\n", prog);
    printf("Commands:\n");
    printf("  status                          Show store health, key "
           "inventory and\n"
           "                                  the software-emulator "
           "disclaimer\n");
    printf("  add key <name> <signing|storage|wrapping> "
           "[--wrap <kwk-name>]\n"
           "                                  Create a key (signing: "
           "Ed25519 PEM pair;\n"
           "                                  storage/wrapping: "
           "AES-256).  --wrap wraps a\n"
           "                                  storage key under an "
           "existing wrapping key\n");
    printf("  list key                        List keys (names, "
           "types, fingerprints)\n");
    printf("  unwrap key <name> <kwk-name>    Verify a wrapped "
           "storage key round-trips\n"
           "                                  under its wrapping key "
           "(prints no material)\n");
    printf("  help                            Show this help\n");
    printf("\n");
    printf("State directory: ./TPM/virtual  (env NEB_VTPM_DIR)\n");
    printf("\n");
    printf("This is a SOFTWARE emulator, not a hardware TPM: keys are\n");
    printf("host files protected only by file permissions; there is "
           "no\n");
    printf("attestation and no protection against a host attacker.  "
           "It does\n");
    printf("not modify the boot chain.\n");
}

int
main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "help") == 0 ||
        strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
    {
        tpm_virtual_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }

    if (strcmp(argv[1], "status") == 0)
    {
        if (argc != 2)
        {
            fprintf(stderr, "error: status takes no arguments\n");
            return 1;
        }
        return tpm_virtual_cmd_status();
    }

    if (strcmp(argv[1], "add") == 0)
    {
        const char *wrap = NULL;
        int i;

        if (argc < 5 || strcmp(argv[2], "key") != 0)
        {
            fprintf(stderr,
                    "error: add needs 'key <name> "
                    "<signing|storage|wrapping>'\n");
            tpm_virtual_usage(argv[0]);
            return 1;
        }
        for (i = 5; i < argc; i++)
        {
            if (strcmp(argv[i], "--wrap") == 0 && i + 1 < argc)
            {
                wrap = argv[i + 1];
                i++;
            }
            else
            {
                fprintf(stderr, "error: unexpected argument '%s'\n",
                        argv[i]);
                return 1;
            }
        }
        return tpm_virtual_cmd_add_key(argv[3], argv[4], wrap);
    }

    if (strcmp(argv[1], "list") == 0)
    {
        if (argc != 3 || strcmp(argv[2], "key") != 0)
        {
            fprintf(stderr, "error: list needs exactly 'key'\n");
            return 1;
        }
        return tpm_virtual_cmd_list_key();
    }

    if (strcmp(argv[1], "unwrap") == 0)
    {
        if (argc != 5 || strcmp(argv[2], "key") != 0)
        {
            fprintf(stderr,
                    "error: unwrap needs 'key <name> <kwk-name>'\n");
            return 1;
        }
        return tpm_virtual_cmd_unwrap_key(argv[3], argv[4]);
    }

    fprintf(stderr, "error: unknown command '%s'\n", argv[1]);
    tpm_virtual_usage(argv[0]);
    return 1;
}
