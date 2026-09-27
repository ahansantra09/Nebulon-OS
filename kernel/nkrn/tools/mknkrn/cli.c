/*
 * =============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * cli.c
 *
 * Purpose:
 * Main command line interface for mknkrn.
 *
 * Converts:
 *
 * ELF
 *  |
 *  v
 * NKRN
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
    printf("Nebulon Kernel Builder\n");
    printf("======================\n\n");

    printf("Usage:\n\n");

    printf("mknkrn <input.elf> <output.nkrn>\n");

    printf("\n");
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
    MKNKRN_CONTEXT Context;


    MKNKRN_ERROR result;


    if(argc != 3)
    {
        print_usage();

        return 1;
    }
    memset(
        &Context,
        0,
        sizeof(Context)
    );



    /*
     * Initialize
     */
    result =
        mknkrn_initialize(
            &Context
        );


    if(result != MKNKRN_SUCCESS)
    {
        printf(
            "Initialization failed.\n"
        );

        return 1;
    }



    /*
     * Store paths
     */
    strncpy(
        Context.input_file,
        argv[1],
        MKNKRN_MAX_PATH_LENGTH - 1
    );


    strncpy(
        Context.output_file,
        argv[2],
        MKNKRN_MAX_PATH_LENGTH - 1
    );



    /*
     * Load ELF
     */
    result =
        mknkrn_load_elf(
            &Context
        );


    if(result != MKNKRN_SUCCESS)
    {
        printf(
            "ELF loading failed.\n"
        );

        goto fail;
    }



    /*
     * Build NKRN image
     */
    result =
        mknkrn_build_image(
            &Context
        );


    if(result != MKNKRN_SUCCESS)
    {
        printf(
            "Image build failed.\n"
        );

        goto fail;
    }



    /*
     * Populate section table, relocation table,
     * and copy section data into the image buffer.
     */
    result =
        mknkrn_finalize(
            &Context
        );


    if(result != MKNKRN_SUCCESS)
    {
        printf(
            "Image finalize failed.\n"
        );

        goto fail;
    }



    /*
     * Write output
     */
    result =
        mknkrn_write_output(
            &Context
        );


    if(result != MKNKRN_SUCCESS)
    {
        printf(
            "Output write failed.\n"
        );

        goto fail;
    }



    printf(
        "Created %s\n",
        Context.output_file
    );



    mknkrn_destroy(
        &Context
    );

    return 0;



fail:

    mknkrn_destroy(
        &Context
    );

    return 1;
}
