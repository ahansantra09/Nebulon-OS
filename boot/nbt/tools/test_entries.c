#include "../include/nbt.h"
#include "../src/internal.h"


int test_boot_entry(void)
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


    table.header.header_size =
        sizeof(NBT_HEADER);



    table.header.entry_count = 1;



    table.entries[0].name[0] =
        'A';


    table.entries[0].kernel_path[0] =
        'N';



    NBT_HANDLE handle;



    handle.table =
        &table;


    handle.size =
        sizeof(table);


    handle.readonly = 0;



    if(nbt_validate(&handle)
        != NBT_SUCCESS)
    {
        return 1;
    }



    return 0;
}
