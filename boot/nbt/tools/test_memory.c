#include "../src/internal.h"



int test_memory(void)
{

    uint8_t a[8];

    uint8_t b[8];



    nbt_memory_zero(
        a,
        sizeof(a)
    );



    for(int i = 0;
        i < 8;
        i++)
    {
        if(a[i] != 0)
        {
            return 1;
        }
    }



    for(int i = 0;
        i < 8;
        i++)
    {
        b[i] = i;
    }



    nbt_memory_copy(
        a,
        b,
        sizeof(a)
    );



    if(nbt_memory_compare(
        a,
        b,
        sizeof(a)) != 0)
    {
        return 1;
    }



    return 0;
}
