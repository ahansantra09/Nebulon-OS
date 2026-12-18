#include "internal.h"



/*
 * Nebulon Boot Table
 *
 * CRC32 (IEEE 802.3)
 * Lookup Table Implementation
 *
 * Version:
 * 2.0
 */



static uint32_t nbt_crc32_table[256];
static int      nbt_crc32_table_ready = 0;



static void
nbt_crc32_build_table(void)
{

    for(uint32_t i = 0;
        i < 256;
        i++)
    {

        uint32_t crc = i;

        for(int j = 0;
            j < 8;
            j++)
        {

            if(crc & 1)
            {
                crc = (crc >> 1) ^
                      0xEDB88320;
            }
            else
            {
                crc >>= 1;
            }

        }

        nbt_crc32_table[i] = crc;

    }

    nbt_crc32_table_ready = 1;
}



/*
 * CRC32 calculation
 * (lookup table, 8x faster)
 */
uint32_t
nbt_crc32(
    const void *data,
    size_t length
)
{

    if(!nbt_crc32_table_ready)
    {
        nbt_crc32_build_table();
    }


    const uint8_t *bytes =
        (const uint8_t *)data;


    uint32_t crc = 0xFFFFFFFF;


    for(size_t i = 0;
        i < length;
        i++)
    {

        crc = nbt_crc32_table[
            (crc ^ bytes[i]) & 0xFF
        ] ^ (crc >> 8);

    }


    return crc ^ 0xFFFFFFFF;

}
