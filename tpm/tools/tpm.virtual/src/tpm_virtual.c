/*
 * tpm_virtual.c - command bodies for the virtual TPM tool.  All the
 * emulator logic is in tpm/src/vtpm.c; this file is presentation
 * only (and it is where the "software emulator, NOT hardware" label
 * lives, so it appears on every status/list invocation).
 */

#include "tpm_virtual.h"
#include "vtpm.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void
print_banner(void)
{
    printf("Nebulon Virtual TPM (software emulator) v"
           TPM_VIRTUAL_TOOL_VERSION "\n");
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

static const char *
wrapped_str(const VTPM_KEY *k)
{
    if (k->wrapped)
    {
        return k->wrap_key;                 /* name of the KWK */
    }
    return "-";
}

int
tpm_virtual_cmd_status(void)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";
    VTPM_KEY keys[256];
    int n;
    int i;
    int ns = 0;
    int nw = 0;
    int nwr = 0;
    struct stat st;

    print_banner();

    if (stat(dir, &st) != 0)
    {
        printf("state dir : %s (not initialised yet; run "
               "'tpm.virtual add key ...')\n", dir);
        printf("state     : empty\n");
        printf("keys      : 0\n");
        return 0;
    }

    printf("state dir : %s (mode %04o)\n", dir,
           (unsigned)(st.st_mode & 07777));

    if (vtpm_check_store(dir, err, sizeof(err)) != 0)
    {
        printf("state     : UNHEALTHY - %s\n", err);
        printf("keys      : unknown (store unusable; refusing to "
               "trust it)\n");
        return 1;
    }

    n = vtpm_list_keys(dir, keys, 256, err, sizeof(err));
    if (n < 0)
    {
        printf("state     : UNHEALTHY - %s\n", err);
        return 1;
    }
    for (i = 0; i < n; i++)
    {
        switch (keys[i].type)
        {
        case VTPM_KEY_SIGNING:  ns++;  break;
        case VTPM_KEY_STORAGE:  nw++;  break;
        case VTPM_KEY_WRAPPING: nwr++; break;
        }
    }
    printf("state     : healthy\n");
    printf("keys      : %d total (%d signing, %d storage, %d "
           "wrapping)\n", n, ns, nw, nwr);
    if (n > 0)
    {
        printf("  %-16s %-9s %-17s %-9s %s\n",
               "NAME", "TYPE", "KEY-ID", "WRAPPED", "CREATED");
        for (i = 0; i < n; i++)
        {
            printf("  %-16s %-9s %-17s %-9s %s\n",
                   keys[i].name,
                   vtpm_key_type_name(keys[i].type),
                   keys[i].key_id,
                   wrapped_str(&keys[i]),
                   keys[i].created);
        }
    }
    return 0;
}

int
tpm_virtual_cmd_add_key(const char *name, const char *type_str,
                        const char *wrap_kwk)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";
    VTPM_KEY_TYPE type;
    VTPM_KEY info;

    if (vtpm_key_type_parse(type_str, &type) != 0)
    {
        fprintf(stderr,
                "error: key type must be signing, storage or "
                "wrapping\n");
        return 1;
    }
    if (vtpm_add_key(dir, name, type, wrap_kwk, &info,
                     err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("added %s key '%s' (key id %s)",
           vtpm_key_type_name(type), name, info.key_id);
    if (info.wrapped)
    {
        printf(", wrapped under wrapping key '%s'", info.wrap_key);
    }
    printf("\n");
    printf("state dir: %s\n", dir);
    printf("note: this is a software store; the key is protected by "
           "file\n"
           "      permissions (0600 in a 0700 directory) and by "
           "nothing else.\n");
    return 0;
}

int
tpm_virtual_cmd_list_key(void)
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
    printf("%-16s %-9s %-17s %-16s %s\n",
           "NAME", "TYPE", "KEY-ID", "WRAPPED-BY", "CREATED");
    for (i = 0; i < n; i++)
    {
        printf("%-16s %-9s %-17s %-16s %s\n",
               keys[i].name,
               vtpm_key_type_name(keys[i].type),
               keys[i].key_id,
               keys[i].wrapped ? keys[i].wrap_key : "-",
               keys[i].created);
    }
    return 0;
}

int
tpm_virtual_cmd_unwrap_key(const char *key_name, const char *kwk_name)
{
    const char *dir = vtpm_state_dir_default();
    char err[512] = "";

    if (vtpm_unwrap_verify(dir, key_name, kwk_name,
                           err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("verified: '%s' unwraps correctly under wrapping key "
           "'%s'\n", key_name, kwk_name);
    printf("(authenticated AES-256-GCM round-trip; key material was "
           "not printed)\n");
    return 0;
}
