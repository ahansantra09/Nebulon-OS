/*
 * =============================================================
 * Nebulon Module Builder
 *
 * File:
 * cli.c
 *
 * Purpose:
 * Main command line interface for mknbm.
 *
 * Converts:
 *
 * ELF
 *  |
 *  v
 * NBM
 *
 * Usage:
 *   mknbm <input.elf> <output.nbm> [options]
 *
 * Options:
 *   --sign-key <file>     Ed25519 seed (raw 32 B or 64 hex chars)
 *   --module-type <type>  boot | driver | library
 *   --name <s>            module name    (NBM_METADATA)
 *   --version <s>         module version
 *   --compiler <s>        compiler string
 *   --date <s>            build date
 *   --time <s>            build time
 *   --os <s>              target OS
 *   --library <s>         provider library for imports
 *   -h, --help            show this help
 *
 * =============================================================
 */

#include "internal.h"
#include "memory.h"


/*
 * Print usage
 */
static void
print_usage(
void
)
{
    printf("\n");
    printf("Nebulon Module Builder\n");
    printf("======================\n\n");

    printf("Usage:\n\n");
    printf("  mknbm <input.elf> <output.nbm> [options]\n\n");

    printf("Options:\n\n");
    printf("  --sign-key <file>     Ed25519 seed (raw 32 B or 64 hex)\n");
    printf("  --module-type <type>  boot | driver | library (default: boot)\n");
    printf("                        NBM is the bootloader module format;\n");
    printf("                        the kernel is nbkrnl.nkrn, not an NBM.\n");
    printf("  --name <s>            module name\n");
    printf("  --version <s>         module version\n");
    printf("  --compiler <s>        compiler string\n");
    printf("  --date <s>            build date\n");
    printf("  --time <s>            build time\n");
    printf("  --os <s>              target OS\n");
    printf("  --library <s>         provider library for imports\n");
    printf("  -h, --help            show this help\n\n");

    printf("Every image gets a strict CRC-64 checksum. Passing\n");
    printf("--sign-key additionally writes an internal Ed25519\n");
    printf("signature and sets NBM_FLAG_SIGNED.\n\n");
}


static int
hex_value(
    int c
)
{
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}


/*
 * Load an Ed25519 seed.
 *
 * Accepts either the raw 32-byte binary seed or its 64-character
 * hex encoding (whitespace tolerated). Refuses anything else
 * rather than silently truncating.
 */
static int
load_signing_seed(
    const char *path,
    uint8_t seed[32]
)
{
    FILE *file;
    uint8_t raw[256];
    size_t got;
    size_t hexlen = 0;
    int digits[64];

    file = fopen(path, "rb");

    if(file == NULL)
    {
        printf("Cannot open signing key: %s\n", path);
        return 0;
    }

    got = fread(raw, 1, sizeof(raw), file);
    fclose(file);

    if(got == 32)
    {
        memcpy(seed, raw, 32);
        return 1;
    }

    /*
     * Treat it as hex text.
     */
    for(size_t i = 0; i < got && hexlen < 64; i++)
    {
        int v = hex_value(raw[i]);

        if(v < 0)
        {
            /* Allow whitespace inside the hex text. */
            if(raw[i] == ' ' || raw[i] == '\n' ||
               raw[i] == '\r' || raw[i] == '\t')
            {
                continue;
            }

            printf("Signing key is neither 32 raw bytes nor hex: %s\n",
                   path);
            return 0;
        }

        digits[hexlen++] = v;
    }

    if(hexlen != 64)
    {
        printf("Signing key must be 32 raw bytes or 64 hex chars "
               "(got %zu usable): %s\n", hexlen, path);
        return 0;
    }

    for(size_t i = 0; i < 32; i++)
    {
        seed[i] = (uint8_t)((digits[2 * i] << 4) | digits[2 * i + 1]);
    }

    return 1;
}


static int
parse_module_type(
    const char *text,
    uint16_t *out
)
{
    if(strcmp(text, "boot")   == 0) { *out = NBM_MODULE_BOOT;   return 1; }
    if(strcmp(text, "driver") == 0) { *out = NBM_MODULE_DRIVER; return 1; }
    if(strcmp(text, "library")== 0) { *out = NBM_MODULE_LIBRARY;return 1; }

    /*
     * "kernel" used to be accepted here and is now rejected on
     * purpose: an NBM is loaded by nebuloader, never by the kernel
     * and never as the kernel.  The kernel is nbkrnl.nkrn.
     */
    if(strcmp(text, "kernel") == 0)
    {
        fprintf(stderr,
            "Error: 'kernel' is not a valid NBM module type.\n"
            "       NBM is the bootloader module format; the kernel is\n"
            "       nbkrnl.nkrn, produced by mknkrn, not by mknbm.\n"
            "       Use: boot | driver | library\n");
        return 0;
    }

    return 0;
}


/*
 * Copy an option value, truncating safely.
 */
static void
set_string(
    char *dst,
    size_t dst_size,
    const char *src
)
{
    strncpy(dst, src, dst_size - 1);
    dst[dst_size - 1] = '\0';
}


/*
 * Main entry
 */
int
main(
    int argc,
    char **argv
)
{
    MKNBM_CONTEXT Context;
    MKNBM_ERROR result;
    const char *input  = NULL;
    const char *output = NULL;
    int positional = 0;

    nbm_memory_initialize();

    memset(&Context, 0, sizeof(Context));

    result = mknbm_initialize(&Context);

    if(result != MKNBM_SUCCESS)
    {
        printf("Initialization failed.\n");
        return 1;
    }

    for(int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];

        if(strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0)
        {
            print_usage();
            mknbm_destroy(&Context);
            nbm_memory_shutdown();
            return 0;
        }

        if(arg[0] == '-')
        {
            /*
             * Every remaining flag takes exactly one value.
             */
            const char *value = (i + 1 < argc) ? argv[i + 1] : NULL;

            if(value == NULL)
            {
                printf("Option %s requires a value.\n", arg);
                goto usage_fail;
            }

            i++;

            if(strcmp(arg, "--sign-key") == 0)
            {
                if(!load_signing_seed(value, Context.sign_seed))
                {
                    goto fail;
                }

                Context.sign_enabled = 1;
            }
            else if(strcmp(arg, "--module-type") == 0)
            {
                if(!parse_module_type(value, &Context.module_type))
                {
                    printf("Unknown module type: %s\n", value);
                    goto usage_fail;
                }
            }
            else if(strcmp(arg, "--name") == 0)
            {
                set_string(Context.module_name,
                           sizeof(Context.module_name), value);
            }
            else if(strcmp(arg, "--version") == 0)
            {
                set_string(Context.module_version,
                           sizeof(Context.module_version), value);
            }
            else if(strcmp(arg, "--compiler") == 0)
            {
                set_string(Context.compiler,
                           sizeof(Context.compiler), value);
            }
            else if(strcmp(arg, "--date") == 0)
            {
                set_string(Context.build_date,
                           sizeof(Context.build_date), value);
            }
            else if(strcmp(arg, "--time") == 0)
            {
                set_string(Context.build_time,
                           sizeof(Context.build_time), value);
            }
            else if(strcmp(arg, "--os") == 0)
            {
                set_string(Context.target_os,
                           sizeof(Context.target_os), value);
            }
            else if(strcmp(arg, "--library") == 0)
            {
                set_string(Context.import_library,
                           sizeof(Context.import_library), value);
            }
            else
            {
                printf("Unknown option: %s\n", arg);
                goto usage_fail;
            }

            continue;
        }

        /*
         * Positional: <input.elf> <output.nbm>
         */
        if(positional == 0)
        {
            input = arg;
        }
        else if(positional == 1)
        {
            output = arg;
        }
        else
        {
            printf("Unexpected argument: %s\n", arg);
            goto usage_fail;
        }

        positional++;
    }

    if(input == NULL || output == NULL)
    {
        goto usage_fail;
    }

    set_string(Context.input_file,  sizeof(Context.input_file),  input);
    set_string(Context.output_file, sizeof(Context.output_file), output);

    /*
     * Load ELF
     */
    result = mknbm_load_elf(&Context);

    if(result != MKNBM_SUCCESS)
    {
        printf("ELF loading failed: %s\n", mknbm_error_string(result));
        goto fail;
    }

    /*
     * Build NBM image
     */
    result = mknbm_build_image(&Context);

    if(result != MKNBM_SUCCESS)
    {
        printf("Image build failed: %s\n", mknbm_error_string(result));
        goto fail;
    }

    /*
     * Write output
     */
    result = mknbm_write_output(&Context);

    if(result != MKNBM_SUCCESS)
    {
        printf("Output write failed: %s\n", mknbm_error_string(result));
        goto fail;
    }

    printf("Created %s%s\n",
           Context.output_file,
           Context.sign_enabled ? " (signed)" : "");

    mknbm_destroy(&Context);
    nbm_memory_shutdown();

    return 0;

usage_fail:
    print_usage();

fail:
    mknbm_destroy(&Context);
    nbm_memory_shutdown();

    return 1;
}
