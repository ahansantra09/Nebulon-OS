#include "../include/nbt.h"



int test_writer(void)
{

    NBT_TABLE table;


    for(size_t i = 0;
        i < sizeof(table);
        i++)
    {
        ((uint8_t *)&table)[i] = 0;
    }



    table.header.magic =
        NBT_MAGIC;


    table.header.version_major =
        NBT_VERSION_MAJOR;


    table.header.header_size =
        sizeof(NBT_HEADER);



    table.header.entry_count = 1;



    table.entries[0].name[0] =
        'B';


    table.entries[0].kernel_path[0] =
        'K';



    NBT_HANDLE handle;



    handle.table =
        &table;


    handle.size =
        sizeof(table);


    handle.readonly = 0;



    uint8_t buffer[1024];



    if(nbt_write(
        &handle,
        buffer,
        sizeof(buffer))
        != NBT_SUCCESS)
    {
        return 1;
    }



    NBT_HEADER *header =
        (NBT_HEADER *)buffer;



    if(header->table_size !=
       sizeof(NBT_HEADER) +
       sizeof(NBT_ENTRY))
    {
        return 1;
    }



    return 0;
}
