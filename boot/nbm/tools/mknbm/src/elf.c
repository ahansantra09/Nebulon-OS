/*
 * =============================================================
 * Nebulon ELF Reader
 *
 * Reads ELF64 executable and extracts everything required
 * to build an NBM image.
 *
 * Phase 2.2
 * =============================================================
 */

#include "internal.h"
#include "memory.h"


MKNBM_ERROR
elf_load(
    const char *path,
    MKNBM_ELF *image
)
{
    FILE *file;



    if(path == NULL ||
       image == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }



    file =
        fopen(
            path,
            "rb"
        );


    if(file == NULL)
    {
        return MKNBM_ERROR_FILE_OPEN;
    }



    memset(
        image,
        0,
        sizeof(MKNBM_ELF)
    );

    strncpy(
        image->path,
        path,
        sizeof(image->path) - 1
    );



    /*
     * Get file size
     */

    fseek(
        file,
        0,
        SEEK_END
    );


    long file_size = ftell(file);
    if(file_size < 0)
    {
        fclose(file);
        return MKNBM_ERROR_FILE_READ;
    }
    image->size = (size_t)file_size;



    fseek(
        file,
        0,
        SEEK_SET
    );



    /*
     * Load complete ELF
     */

    image->buffer =
        NBM_MALLOC(
            image->size
        );


    if(image->buffer == NULL)
    {
        fclose(file);

        return MKNBM_ERROR_OUT_OF_MEMORY;
    }



    if(fread(
            image->buffer,
            1,
            image->size,
            file)
       != image->size)
    {
        fclose(file);

        NBM_FREE(
            image->buffer
        );

        image->buffer = NULL;

        return MKNBM_ERROR_FILE_READ;
    }



    fclose(file);



    /*
     * Validate ELF header
     */

    if(image->size <
       sizeof(Elf64_Ehdr))
    {
        goto fail;
    }



    image->header =
        *(Elf64_Ehdr *)
        image->buffer;



    if(memcmp(
            image->header.e_ident,
            ELFMAG,
            SELFMAG)
       != 0)
    {
        goto fail;
    }



    if(image->header.e_ident[EI_CLASS]
       != ELFCLASS64)
    {
        goto fail;
    }



    /*
     * Load section table
     */

    image->section_count =
        image->header.e_shnum;



    if(image->section_count != 0)
    {
        uint64_t sh_end =
            (uint64_t)image->header.e_shoff +
            (uint64_t)image->section_count *
            sizeof(Elf64_Shdr);

        if(sh_end > image->size)
        {
            goto fail;
        }

        image->sections =
            NBM_MALLOC(
                sizeof(Elf64_Shdr) *
                image->section_count
            );


        if(image->sections == NULL)
        {
            goto fail;
        }



        memcpy(
            image->sections,
            (uint8_t *)image->buffer +
            image->header.e_shoff,
            sizeof(Elf64_Shdr) *
            image->section_count
        );
    }



    return MKNBM_SUCCESS;



fail:

    if(image->sections)
    {
        NBM_FREE(
            image->sections
        );

        image->sections = NULL;
    }



    if(image->buffer)
    {
        NBM_FREE(
            image->buffer
        );

        image->buffer = NULL;
    }



    return MKNBM_ERROR_INVALID_ELF;
}
