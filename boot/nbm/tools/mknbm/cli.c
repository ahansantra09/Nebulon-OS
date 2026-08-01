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

    printf("mknbm <input.elf> <output.nbm>\n");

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
    MKNBM_CONTEXT Context;


    MKNBM_ERROR result;

	nbm_memory_initialize();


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
        mknbm_initialize(
            &Context
        );


    if(result != MKNBM_SUCCESS)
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
        MKNBM_MAX_PATH_LENGTH - 1
    );


    strncpy(
        Context.output_file,
        argv[2],
        MKNBM_MAX_PATH_LENGTH - 1
    );



    /*
     * Load ELF
     */
    result =
        mknbm_load_elf(
            &Context
        );


    if(result != MKNBM_SUCCESS)
    {
        printf(
            "ELF loading failed.\n"
        );

        goto fail;
    }



    /*
     * Build NBM image
     */
    result =
        mknbm_build_image(
            &Context
        );


    if(result != MKNBM_SUCCESS)
    {
        printf(
            "Image build failed.\n"
        );

        goto fail;
    }



    /*
     * Write output
     */
    result =
        mknbm_write_output(
            &Context
        );


    if(result != MKNBM_SUCCESS)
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



    mknbm_destroy(
        &Context
    );
    
    nbm_memory_shutdown();
    
    return 0;



fail:

    mknbm_destroy(
        &Context
    );
    
    nbm_memory_shutdown();
    
    return 1;
}
