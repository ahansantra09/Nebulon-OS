/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_checksum.c
 *
 * Purpose:
 * Compute and verify CRC64 checksum over the NBM image.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include <string.h>


static uint64_t nbm_crc64_table[256];
static int nbm_crc64_initialized = 0;


static void
nbm_crc64_init(void)
{
    uint64_t crc;
    uint32_t i;
    int j;

    for(i = 0; i < 256; i++)
    {
        crc = (uint64_t)i;

        for(j = 0; j < 8; j++)
        {
            if(crc & 1)
            {
                crc = (crc >> 1) ^ 0x95AC3B5BC4724A02ULL;
            }
            else
            {
                crc = crc >> 1;
            }
        }

        nbm_crc64_table[i] = crc;
    }

    nbm_crc64_initialized = 1;
}


static uint64_t
nbm_crc64_compute(
    const uint8_t *Data,
    uint64_t Length
)
{
    uint64_t crc = 0xFFFFFFFFFFFFFFFFULL;
    uint64_t i;

    if(!nbm_crc64_initialized)
    {
        nbm_crc64_init();
    }

    for(i = 0; i < Length; i++)
    {
        crc = nbm_crc64_table[(crc ^ Data[i]) & 0xFF] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFFFFFFFFFFULL;
}


NBM_ERROR_CODE
nbm_checksum(
    NBM_HANDLE *Handle
)
{
    uint64_t Computed;
    uint64_t ChecksumOffset;

    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    if(Handle->header->checksum == 0)
    {
        return NBM_ERROR_CHECKSUM;
    }

    ChecksumOffset = (uint64_t)((uint8_t *)&Handle->header->checksum -
                                (uint8_t *)Handle->image);

    Computed = nbm_crc64_compute(
        (const uint8_t *)Handle->image,
        ChecksumOffset
    );

    if(Computed != Handle->header->checksum)
    {
        return NBM_ERROR_CHECKSUM;
    }

    return NBM_SUCCESS;
}
