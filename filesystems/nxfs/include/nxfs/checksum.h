/*
 * checksum.h - CRC32c Checksum for NXFS Metadata Integrity
 *
 * Used for per-block metadata checksums on MFT records, index blocks,
 * and other critical structures.  The CRC32c polynomial (0x82F63B78)
 * is the one used by NTFS, ext4, and ZFS.
 */

#ifndef NXFS_CHECKSUM_H
#define NXFS_CHECKSUM_H

#include <stdint.h>
#include <stddef.h>

/*
 * CRC32c lookup table and computation.
 * Polynomial: 0x82F63B78 (Castagnoli)
 */
uint32_t nxfs_crc32c(uint32_t crc, const void *data, size_t len);

/* Convenience: compute CRC32c of a buffer (no initial value) */
static inline uint32_t nxfs_crc32c_data(const void *data, size_t len)
{
    return nxfs_crc32c(0xFFFFFFFF, data, len) ^ 0xFFFFFFFF;
}

/*
 * Update Sequence Array (USA) helpers.
 *
 * NTFS/NXFS use USA to detect partial sector writes in multi-sector
 * structures (MFT records spanning clusters, index blocks, etc.).
 *
 * The USA is stored at the end of the first sector:
 *   - update_seq_offset: byte offset from start of structure to USA
 *   - update_seq_size:   number of USA entries (includes the expected
 *     value in entry[0], followed by one entry per subsequent sector)
 *
 * On write:  set USA[0] = expected value, set USA[i] = expected value
 *            for each sector boundary, then corrupt all sector-final
 *            words with the expected value.
 * On read:   check that each sector-final word == USA[0], then restore
 *            the original values from USA[1..n].
 */

/* Maximum sectors per structure (cluster_size / sector_size) */
#define NXFS_MAX_SECTORS_PER_CLUSTER  8

/* Apply USA to a multi-sector buffer before writing to disk.
 * buf:        pointer to the full multi-sector buffer
 * buf_size:   total buffer size in bytes (must be multiple of sector_size)
 * sector_size: sector size in bytes (typically 512)
 * usa_offset: byte offset within buf where USA array starts
 * usa_count:  number of USA entries (including expected value at [0])
 */
void nxfs_usa_apply(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                     uint32_t usa_offset, uint32_t usa_count);

/* Verify and restore USA after reading from disk.
 * Returns 0 on success, -1 if any sector-final word doesn't match.
 */
int nxfs_usa_verify(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                     uint32_t usa_offset, uint32_t usa_count);

/* Initialize USA entries for a fresh structure.
 * Sets usa[0] = sequence_value, usa[1..n] = sequence_value.
 */
void nxfs_usa_init(uint8_t *buf, uint32_t buf_size, uint32_t sector_size,
                    uint32_t usa_offset, uint32_t usa_count,
                    uint16_t sequence_value);

#endif /* NXFS_CHECKSUM_H */
