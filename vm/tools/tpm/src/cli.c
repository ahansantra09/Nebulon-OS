/*
 * cli.c - tpm command-line surface: usage and argv parsing.
 *
 *   tpm key add <name>
 *   tpm key list
 *   tpm key remove <name>
 *   tpm verify
 *   tpm help
 */

#include "tpm.h"
#include "vtpm.h"

#include <stdio.h>
#include <string.h>

void
tpm_usage(const char *prog)
{
    printf("Nebulon Virtual TPM (software emulator) v"
           TPM_TOOL_VERSION "\n\n");
    printf("Usage: %s <command>\n\n", prog);
    printf("Commands:\n");
    printf("  key add <name>     Create an Ed25519 key pair "
           "(private 0600,\n"
           "                     public 0644)\n");
    printf("  key list           List keys (name, fingerprint, "
           "created)\n");
    printf("  key remove <name>  Delete a key and its files\n");
    printf("  verify             Check store health (permissions "
           "+ index)\n");
    printf("  help               Show this help\n");
    printf("\n");
    printf("State directory: %s  (env NEB_VTPM_DIR)\n",
           vtpm_state_dir_default());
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
        tpm_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }

    if (strcmp(argv[1], "key") == 0)
    {
        if (argc < 3)
        {
            fprintf(stderr,
                    "error: 'key' needs one of: add, list, remove\n");
            tpm_usage(argv[0]);
            return 1;
        }
        if (strcmp(argv[2], "add") == 0)
        {
            if (argc != 4)
            {
                fprintf(stderr,
                        "error: key add needs exactly '<name>'\n");
                tpm_usage(argv[0]);
                return 1;
            }
            return tpm_cmd_key_add(argv[3]);
        }
        if (strcmp(argv[2], "list") == 0)
        {
            if (argc != 3)
            {
                fprintf(stderr,
                        "error: key list takes no arguments\n");
                return 1;
            }
            return tpm_cmd_key_list();
        }
        if (strcmp(argv[2], "remove") == 0)
        {
            if (argc != 4)
            {
                fprintf(stderr,
                        "error: key remove needs exactly '<name>'\n");
                tpm_usage(argv[0]);
                return 1;
            }
            return tpm_cmd_key_remove(argv[3]);
        }
        fprintf(stderr, "error: unknown key command '%s'\n", argv[2]);
        tpm_usage(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "verify") == 0)
    {
        if (argc != 2)
        {
            fprintf(stderr, "error: verify takes no arguments\n");
            return 1;
        }
        return tpm_cmd_verify();
    }

    fprintf(stderr, "error: unknown command '%s'\n", argv[1]);
    tpm_usage(argv[0]);
    return 1;
}
