#include "../include/nbt.h"
#include "../src/internal.h"


int test_valid_header(void)
{

    NBT_TABLE table;


    nbt_memory_zero(
        &table,
        sizeof(table)
    );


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
        sizeof(table);


    handle.readonly = 0;


    handle.strings.data = NULL;

    handle.strings.size = 0;

    handle.strings.capacity = 0;



    if(nbt_validate(&handle)
        != NBT_SUCCESS)
    {
        return 1;
    }


    return 0;
}
