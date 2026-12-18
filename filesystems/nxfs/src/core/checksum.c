/*
 * checksum.c - CRC32c and Update Sequence Array implementation
 *
 * Thread-safe CRC32c initialization using pthread_once.
 * The CRC32c polynomial (0x82F63B78, Castagnoli) is the same used by
 * NTFS, ext4, XFS, and ZFS for metadata checksums.
 */

#include "nxfs/checksum.h"
#include <string.h>
#include <pthread.h>

/* CRC32c lookup table (Castagnoli polynomial 0x82F63B78) */
static uint32_t crc32c_table[256];
static pthread_once_t crc32c_once = PTHREAD_ONCE_INIT;

static void crc32c_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t crc = i;
        for (int j = 0; j < 8; j++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0x82F63B78;
            else
                crc >>= 1;
        }
        crc32c_table[i] = crc;
    }
}

uint32_t nxfs_crc32c(uint32_t crc, const void *data, size_t len)
{
    pthread_once(&crc32c_once, crc32c_init);

    const uint8_t *p = (const uint8_t *)data;
    crc ^= 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++)
        crc = crc32c_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

/* ===================================================================
 * Update Sequence Array (USA)
 *
 * Multi-sector structures have a USA at a known offset in the first
 * sector.  USA[0] holds the expected value (sequence number), and
 * USA[1..n-1] hold the original values of the last uint16_t of each
 * subsequent sector.  On write, those words are replaced with USA[0]
 * as a corruption sentinel.  On read, they're verified and restored.
 *
 * This provides detection of torn writes at the sector level. If any
 * sector-final word doesn't match the expected value, the structure
 * is corrupt and the caller should fall back to a mirror copy.
 * =================================================================== */

void nxfs_usa_apply(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                     uint32_t usa_offset, uint32_t usa_count)
{
    if (!buf || usa_count < 2 || sector_size < 4)
        return;

    uint16_t *usa = (uint16_t *)(buf + usa_offset);
    uint16_t expected = usa[0];
    uint32_t sector_count = buf_size / sector_size;

    /* Store original sector-final words in USA[1..n-1] and replace
     * each with the expected sentinel value. We only protect sectors
     * 1..usa_count-1 (sector 0 contains the USA itself). */
    for (uint32_t i = 1; i < usa_count && i <= sector_count; i++) {
        uint32_t pos = i * sector_size - 2; /* last uint16_t of sector i */
        if (pos + 2 <= buf_size) {
            /* Save original value in USA[i] */
            usa[i] = *(uint16_t *)(buf + pos);
            /* Replace with sentinel */
            *(uint16_t *)(buf + pos) = expected;
        }
    }
}

int nxfs_usa_verify(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                     uint32_t usa_offset, uint32_t usa_count)
{
    if (!buf || usa_count < 2 || sector_size < 4)
        return -1;

    uint16_t *usa = (uint16_t *)(buf + usa_offset);
    uint16_t expected = usa[0];
    uint32_t sector_count = buf_size / sector_size;

    /* First pass: verify all sector-final words match the sentinel */
    for (uint32_t i = 1; i < usa_count && i <= sector_count; i++) {
        uint32_t pos = i * sector_size - 2;
        if (pos + 2 > buf_size)
            return -1;
        uint16_t on_disk = *(uint16_t *)(buf + pos);
        if (on_disk != expected)
            return -1;  /* Sector corruption detected */
    }

    /* Second pass: restore original values from USA */
    for (uint32_t i = 1; i < usa_count && i <= sector_count; i++) {
        uint32_t pos = i * sector_size - 2;
        if (pos + 2 <= buf_size)
            *(uint16_t *)(buf + pos) = usa[i];
    }

    return 0;
}

void nxfs_usa_init(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                    uint32_t usa_offset, uint32_t usa_count,
                    uint16_t sequence_value)
{
    if (!buf || usa_count < 2 || sector_size < 4)
        return;

    uint16_t *usa = (uint16_t *)(buf + usa_offset);
    uint32_t sector_count = (usa_count > 1) ? usa_count - 1 : 0;

    /* Store expected value in usa[0] */
    usa[0] = sequence_value;

    /* Store original sector-final words in usa[1..n-1] */
    for (uint32_t i = 1; i < usa_count; i++) {
        uint32_t pos = i * sector_size - 2;
        if (pos + 2 <= buf_size)
            usa[i] = *(uint16_t *)(buf + pos);
    }

    /* Replace sector-final words with sentinel */
    for (uint32_t i = 1; i <= sector_count; i++) {
        uint32_t pos = i * sector_size - 2;
        if (pos + 2 <= buf_size)
            *(uint16_t *)(buf + pos) = sequence_value;
    }
}
