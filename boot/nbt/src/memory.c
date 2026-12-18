#include "internal.h"



/*
 * Nebulon NBT Memory Layer
 *
 * Freestanding compatible
 * memory operations.
 *
 * Version:
 * 1.0
 */





/*
 * Copy memory block
 */
void
nbt_memory_copy(
    void *destination,
    const void *source,
    size_t size
)
{

    if(destination == NULL ||
       source == NULL)
    {
        return;
    }



    uint8_t *dst =
        (uint8_t *)destination;



    const uint8_t *src =
        (const uint8_t *)source;



    for(size_t i = 0;
        i < size;
        i++)
    {
        dst[i] = src[i];
    }

}





/*
 * Zero memory block
 */
void
nbt_memory_zero(
    void *buffer,
    size_t size
)
{

    if(buffer == NULL)
    {
        return;
    }



    uint8_t *ptr =
        (uint8_t *)buffer;



    for(size_t i = 0;
        i < size;
        i++)
    {
        ptr[i] = 0;
    }

}





/*
 * Compare memory blocks
 *
 * Returns:
 *
 * 0  = equal
 * >0 = different
 */
int
nbt_memory_compare(
    const void *left,
    const void *right,
    size_t size
)
{

    if(left == NULL ||
       right == NULL)
    {
        return -1;
    }



    const uint8_t *a =
        (const uint8_t *)left;



    const uint8_t *b =
        (const uint8_t *)right;



    for(size_t i = 0;
        i < size;
        i++)
    {

        if(a[i] != b[i])
        {
            return 1;
        }

    }



    return 0;
}
