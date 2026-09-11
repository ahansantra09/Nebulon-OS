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

    table.metadata.creation_time = 1000;
    table.metadata.modification_time = 1000;
    table.metadata.nbm_version_major = 1;



    table.entries[0].name_offset =
        0;

    table.entries[0].name_length =
        1;


    table.entries[0].path_offset =
        0;

    table.entries[0].path_length =
        1;


    table.entries[0].priority =
        1;

    table.entries[0].flags =
        NBT_ENTRY_ACTIVE;



    NBT_HANDLE handle;



    handle.table =
        &table;


    handle.size =
        sizeof(table);


    handle.readonly = 0;



    handle.strings.data = NULL;

    handle.strings.size = 256;

    handle.strings.capacity = 256;



    if(nbt_validate(&handle)
        != NBT_SUCCESS)
    {
        return 1;
    }



    return 0;
}
