#include "../include/nbt.h"
#include "../src/internal.h"

static char test_str_buf[4096];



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



    NBT_HANDLE handle;



    handle.table =
        &table;


    handle.size =
        sizeof(table);


    handle.readonly = 0;



    STRING_TABLE strings;

    string_table_init(&strings, test_str_buf, 4096);


    handle.strings.data =
        strings.data;

    handle.strings.size =
        strings.size;

    handle.strings.capacity =
        strings.capacity;



    uint8_t buffer[4096];



    if(nbt_write(
        &handle,
        buffer,
        sizeof(buffer))
        != NBT_SUCCESS)
    {
        string_table_free(&strings);
        return 1;
    }



    NBT_HEADER *header =
        (NBT_HEADER *)buffer;



    if(header->table_size !=
       sizeof(NBT_HEADER) +
       sizeof(NBT_METADATA) +
       sizeof(NBT_ENTRY) +
       sizeof(NBT_SECURITY))
    {
        string_table_free(&strings);
        return 1;
    }



    string_table_free(&strings);



    return 0;
}
