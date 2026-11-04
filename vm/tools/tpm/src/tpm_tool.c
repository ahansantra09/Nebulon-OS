/*
 * tpm_tool.c - command bodies for the software virtual TPM tool.
 * All the store logic is in vm/src/vtpm.c; this file is
 * presentation only - and it is where the "software emulator, NOT
 * hardware" label lives, so it appears on verify and help.
 */

#include "tpm.h"
#include "vtpm.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void
print_banner(void)
{
    printf("Nebulon Virtual TPM (software emulator) v"
           TPM_TOOL_VERSION "\n");
    printf("WARNING: this is a SOFTWARE emulator, not a hardware "
           "TPM.\n");
    printf("  - keys are ordinary host files in a private state "
           "directory;\n");
    printf("    a host administrator or malware with file access can "
           "read\n");
    printf("    or replace them\n");
    printf("  - no secret in this store is protected against a host "
           "attacker\n");
    printf("  - it does not modify, extend or hook the boot chain\n");
    printf("\n");
}

int
tpm_cmd_key_add(const char *name)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";
    VTPM_KEY info;

    if (vtpm_add_key(dir, name, &info, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("added key '%s' (key id %s)\n", info.name, info.key_id);
    printf("state dir: %s\n", dir);
    printf("note: this is a software store; the key is protected by "
           "file\n"
           "      permissions (0600 in a 0700 directory) and by "
           "nothing else.\n");
    return 0;
}

int
tpm_cmd_key_list(void)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";
    VTPM_KEY keys[256];
    int n;
    int i;

    n = vtpm_list_keys(dir, keys, 256, err, sizeof(err));
    if (n < 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    if (n == 0)
    {
        printf("no keys in %s\n", dir);
        return 0;
    }
    printf("%-16s %-17s %s\n", "NAME", "KEY-ID", "CREATED");
    for (i = 0; i < n; i++)
    {
        printf("%-16s %-17s %s\n", keys[i].name, keys[i].key_id,
               keys[i].created);
    }
    return 0;
}

int
tpm_cmd_key_remove(const char *name)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";

    if (vtpm_remove_key(dir, name, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("removed key '%s'\n", name);
    printf("state dir: %s\n", dir);
    return 0;
}

int
tpm_cmd_verify(void)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";
    VTPM_KEY keys[256];
    struct stat st;
    int n;

    print_banner();

    if (stat(dir, &st) != 0)
    {
        printf("verify FAILED: no store at %s (not initialised; run "
               "'tpm key add <name>')\n", dir);
        return 1;
    }
    if (!S_ISDIR(st.st_mode))
    {
        printf("verify FAILED: state path '%s' exists and is not a "
               "directory\n", dir);
        return 1;
    }
    printf("state dir : %s (mode %04o)\n", dir,
           (unsigned)(st.st_mode & 07777));
    if (vtpm_check_store(dir, err, sizeof(err)) != 0)
    {
        printf("verify FAILED: %s\n", err);
        return 1;
    }
    n = vtpm_list_keys(dir, keys, 256, err, sizeof(err));
    if (n < 0)
    {
        printf("verify FAILED: %s\n", err);
        return 1;
    }
    printf("verify OK : index parses, %d key(s), permissions OK\n", n);
    return 0;
}
