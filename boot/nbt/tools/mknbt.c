#include <stdio.h>
#include <stdint.h>

#include "../include/nbt_types.h"



/*
 * Create a minimal NBT file
 *
 * Host-side development tool
 */


int main(void)
{

    NBT_TABLE table;



    /*
     * Clear structure
     */
    for(size_t i = 0;
        i < sizeof(NBT_TABLE);
        i++)
    {
        ((uint8_t *)&table)[i] = 0;
    }



    /*
     * Header
     */

    table.header.magic =
        NBT_MAGIC;


    table.header.version_major =
        NBT_VERSION_MAJOR;


    table.header.version_minor =
        NBT_VERSION_MINOR;


    table.header.header_size =
        sizeof(NBT_HEADER);


    table.header.entry_count = 1;



    /*
     * Default boot entry
     */

    table.entries[0].flags =
        NBT_ENTRY_ACTIVE |
        NBT_ENTRY_DEFAULT;



    /*
     * Entry name
     */

    table.entries[0].name[0] =
        'N';

    table.entries[0].name[1] =
        'e';

    table.entries[0].name[2] =
        'b';

    table.entries[0].name[3] =
        'u';

    table.entries[0].name[4] =
        'l';

    table.entries[0].name[5] =
        'o';

    table.entries[0].name[6] =
        'n';




    /*
     * Kernel path
     */

    const char kernel[] =
        "N:\\System\\Kernel\\nbkrnl.nkrn";



    for(size_t i = 0;
        kernel[i] != '\0';
        i++)
    {
        table.entries[0]
        .kernel_path[i] =
            kernel[i];
    }



    /*
     * Write file
     */

    FILE *file =
        fopen(
            "boot.nbt",
            "wb"
        );


    if(file == NULL)
    {
        return 1;
    }



    fwrite(
        &table,
        sizeof(table),
        1,
        file
    );



    fclose(file);



    return 0;
}
