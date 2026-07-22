#include "../include/nbt.h"


int test_valid_header(void)
{

    NBT_TABLE table;


    table.header.magic =
        NBT_MAGIC;


    table.header.version_major =
        NBT_VERSION_MAJOR;


    table.header.version_minor =
        NBT_VERSION_MINOR;


    table.header.header_size =
        sizeof(NBT_HEADER);


    table.header.entry_count = 0;



    NBT_HANDLE handle;


    handle.table =
        &table;


    handle.size =
        sizeof(NBT_HEADER);



    if(nbt_validate(&handle)
        != NBT_SUCCESS)
    {
        return 1;
    }


    return 0;
}
