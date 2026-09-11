#include "internal.h"



/*
 * Nebulon String Table
 *
 * Implementation
 *
 * Version:
 * 2.0
 */




/*
 * Calculate string length
 * (freestanding)
 */
static uint32_t
st_strlen(
    const char *string,
    uint32_t max_len
)
{

    uint32_t len = 0;

    while(len < max_len && string[len] != '\0')
    {
        len++;
    }

    return len;

}



/*
 * Initialize string table
 * with external buffer
 */
NBT_ERROR_CODE
string_table_init(
    STRING_TABLE *table,
    char *buffer,
    uint32_t capacity
)
{

    if(table == NULL ||
       buffer == NULL ||
       capacity == 0)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    table->data = buffer;



    nbt_memory_zero(
        table->data,
        capacity
    );



    table->size = 0;

    table->capacity = capacity;



    return NBT_SUCCESS;

}



/*
 * Free string table
 */
void
string_table_free(
    STRING_TABLE *table
)
{

    if(table == NULL)
    {
        return;
    }



    table->data = NULL;

    table->size = 0;

    table->capacity = 0;

}



/*
 * Add string to table
 */
NBT_ERROR_CODE
string_table_add(
    STRING_TABLE *table,
    const char *string,
    uint32_t *offset,
    uint32_t *length
)
{

    if(table == NULL ||
       string == NULL ||
       offset == NULL ||
       length == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    uint32_t len =
        st_strlen(string, table->capacity);



    if(len == 0)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }

    if(len + 1 > table->capacity - table->size)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    if(table->size + len + 1 >
       table->capacity)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    *offset =
        table->size;

    *length = len;



    nbt_memory_copy(
        table->data + table->size,
        string,
        len
    );



    table->data[table->size + len] =
        '\0';



    table->size += len + 1;



    return NBT_SUCCESS;

}



/*
 * Get string by offset
 */
NBT_ERROR_CODE
string_table_get(
    STRING_TABLE *table,
    uint32_t offset,
    uint32_t length,
    const char **string
)
{

    if(table == NULL ||
       string == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(length > table->size ||
       offset > table->size - length)
    {
        return NBT_ERROR_INDEX_OUT_OF_RANGE;
    }



    *string =
        table->data + offset;



    return NBT_SUCCESS;

}



/*
 * Get total serialized size
 */
uint32_t
string_table_size(
    STRING_TABLE *table
)
{

    if(table == NULL)
    {
        return 0;
    }



    return table->size;

}



/*
 * Serialize string table to buffer
 */
NBT_ERROR_CODE
string_table_write(
    STRING_TABLE *table,
    void *buffer,
    uint32_t size
)
{

    if(table == NULL ||
       buffer == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(size < table->size)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    if(table->size > 0)
    {
        nbt_memory_copy(
            buffer,
            table->data,
            table->size
        );
    }



    return NBT_SUCCESS;

}



/*
 * Load string table from buffer
 */
NBT_ERROR_CODE
string_table_load(
    STRING_TABLE *table,
    const void *buffer,
    uint32_t size
)
{

    if(table == NULL ||
       buffer == NULL)
    {
        return NBT_ERROR_INVALID_PARAMETER;
    }



    if(size > table->capacity)
    {
        return NBT_ERROR_BUFFER_TOO_SMALL;
    }



    nbt_memory_copy(
        table->data,
        buffer,
        size
    );



    table->size = size;



    return NBT_SUCCESS;

}
