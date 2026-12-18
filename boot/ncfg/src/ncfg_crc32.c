/*
 * ncfg_crc32.c - Shared CRC32 for NCFG loader and writer
 *
 * IEEE 802.3 polynomial, lookup table.
 */

#include <stdint.h>

static uint32_t ncfg_crc_table[256];
static uint8_t  ncfg_crc_ready = 0;

static void ncfg_crc_build(void)
{
    for(uint32_t i = 0; i < 256; i++)
    {
        uint32_t c = i;
        for(int j = 0; j < 8; j++)
        {
            if(c & 1)
                c = 0xEDB88320 ^ (c >> 1);
            else
                c = c >> 1;
        }
        ncfg_crc_table[i] = c;
    }
    ncfg_crc_ready = 1;
}

uint32_t ncfg_compute_crc32(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFF;

    if(!ncfg_crc_ready)
        ncfg_crc_build();

    for(uint32_t i = 0; i < length; i++)
    {
        crc = ncfg_crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFF;
}
