/*
 * crc32.c - CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320).
 *
 * Used for the GPT header and entry-array checksums.  Same polynomial
 * as zlib / the UEFI GPT specification; known-answer for "123456789"
 * is 0xCBF43926 and is pinned by the master test.
 */

#include "vmcrc32.h"

static uint32_t g_table[256];
static int      g_ready = 0;

static void
build_table(void)
{
    uint32_t i;
    uint32_t j;

    for (i = 0; i < 256; i++)
    {
        uint32_t c = i;

        for (j = 0; j < 8; j++)
        {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        g_table[i] = c;
    }
    g_ready = 1;
}

uint32_t
vm_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;

    if (!g_ready)
    {
        build_table();
    }

    for (i = 0; i < len; i++)
    {
        crc = g_table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFFu;
}
