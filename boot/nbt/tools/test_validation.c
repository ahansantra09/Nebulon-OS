#include "../include/nbt.h"



int test_invalid_magic(void)
{

    NBT_TABLE table;


    table.header.magic =
        0;



    table.header.version_major =
        NBT_VERSION_MAJOR;



    NBT_HANDLE handle;


    handle.table =
        &table;


    handle.size =
        sizeof(table);



    if(nbt_validate(&handle)
        != NBT_ERROR_INVALID_MAGIC)
    {
        return 1;
    }


    return 0;
}
