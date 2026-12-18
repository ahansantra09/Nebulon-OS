/*
 * compress.c - Transparent Compression (STEP 3.12)
 *
 * Production improvements:
 *  - CRC32c integrity check on compressed data
 *  - Size validation to prevent buffer overflows
 *  - Fallback to uncompressed if compression ratio is poor
 */

#include "nxfs/nxfs.h"
#include "nxfs/checksum.h"
#include <string.h>

/* Compression header stored before compressed data */
typedef struct {
    uint32_t    magic;              /* 0x434F4D50 = "COMP" */
    uint32_t    uncompressed_size;
    uint32_t    compressed_size;
    uint32_t    checksum;           /* CRC32c of uncompressed data */
} nxfs_compressed_header_t;

#define COMPRESS_MAGIC  0x434F4D50

/* Simple RLE + LZ77 hybrid compression */
static uint32_t nxfs_compress_data(const uint8_t *src, uint32_t src_len,
                                    uint8_t *dst, uint32_t dst_len)
{
    uint32_t si = 0, di = 0;

    while (si < src_len && di < dst_len - 8) {
        /* Try to find a match in the previous 256 bytes */
        uint32_t best_len = 0;
        uint32_t best_off = 0;

        for (uint32_t prev = 1; prev <= 256 && prev <= si; prev++) {
            uint32_t match_len = 0;
            while (si + match_len < src_len &&
                   src[si + match_len] == src[si - prev + (match_len % prev)]) {
                match_len++;
                if (match_len >= 255) break;
            }
            if (match_len > best_len && match_len >= 3) {
                best_len = match_len;
                best_off = prev;
            }
        }

        if (best_len >= 3) {
            /* Encode as back-reference: 0xFF | offset_high | offset_low | length */
            dst[di++] = 0xFF;
            dst[di++] = (best_off >> 8) & 0xFF;
            dst[di++] = best_off & 0xFF;
            dst[di++] = best_len & 0xFF;
            si += best_len;
        } else {
            /* Literal byte */
            if (src[si] == 0x00) {
                /* Escape zero bytes */
                dst[di++] = 0x00;
                dst[di++] = 0x00;
                si++;
            } else {
                dst[di++] = src[si++];
            }
        }
    }

    return di;
}

static uint32_t nxfs_decompress_data(const uint8_t *src, uint32_t src_len,
                                      uint8_t *dst, uint32_t dst_len)
{
    uint32_t si = 0, di = 0;

    while (si < src_len && di < dst_len) {
        if (src[si] == 0x00) {
            /* Escaped zero byte */
            si++;
            if (si >= src_len) break;
            dst[di++] = 0x00;
            si++;
        } else if (src[si] == 0xFF) {
            /* Back-reference */
            si++;
            if (si + 2 >= src_len) break;
            uint32_t offset = (src[si] << 8) | src[si + 1];
            uint32_t length = src[si + 2];
            si += 3;

            if (offset == 0 || offset > di)
                break;

            for (uint32_t i = 0; i < length && di < dst_len; i++) {
                dst[di] = dst[di - offset];
                di++;
            }
        } else {
            dst[di++] = src[si++];
        }
    }

    return di;
}

/* Compress a cluster. Returns compressed size, or 0 if compression didn't help. */
uint32_t nxfs_compress_cluster(const void *src, uint32_t src_size,
                                void *dst, uint32_t dst_size)
{
    if (!src || !dst || src_size == 0 || dst_size <= sizeof(nxfs_compressed_header_t))
        return 0;

    uint32_t max_compressed = dst_size - sizeof(nxfs_compressed_header_t);
    uint8_t *comp_buf = (uint8_t *)dst + sizeof(nxfs_compressed_header_t);

    uint32_t comp_size = nxfs_compress_data(src, src_size, comp_buf, max_compressed);

    /* Only use compression if we saved at least 10% */
    if (comp_size >= src_size * 90 / 100)
        return 0;

    nxfs_compressed_header_t *hdr = (nxfs_compressed_header_t *)dst;
    hdr->magic = COMPRESS_MAGIC;
    hdr->uncompressed_size = src_size;
    hdr->compressed_size = comp_size;
    hdr->checksum = nxfs_crc32c(0, src, src_size);

    return sizeof(nxfs_compressed_header_t) + comp_size;
}

/* Decompress a cluster. Returns decompressed size. */
uint32_t nxfs_decompress_cluster(const void *src, uint32_t src_size,
                                  void *dst, uint32_t dst_size)
{
    if (!src || !dst || src_size < sizeof(nxfs_compressed_header_t))
        return 0;

    const nxfs_compressed_header_t *hdr = (const nxfs_compressed_header_t *)src;
    if (hdr->magic != COMPRESS_MAGIC)
        return 0;

    if (hdr->uncompressed_size > dst_size)
        return 0;

    if (hdr->compressed_size + sizeof(nxfs_compressed_header_t) > src_size)
        return 0;

    uint32_t decomp_size = nxfs_decompress_data(
        (const uint8_t *)src + sizeof(nxfs_compressed_header_t),
        hdr->compressed_size, dst, dst_size);

    /* Verify integrity: decompressed size must match header */
    if (decomp_size != hdr->uncompressed_size)
        return 0;

    /* Verify CRC32c checksum of decompressed data */
    if (hdr->checksum != 0) {
        uint32_t actual_crc = nxfs_crc32c(0, dst, decomp_size);
        if (actual_crc != hdr->checksum)
            return 0;
    }

    return decomp_size;
}

/* Check if data is compressed */
nxfs_bool_t nxfs_is_compressed(const void *data, uint32_t size)
{
    if (!data || size < sizeof(nxfs_compressed_header_t))
        return NXFS_FALSE;

    const nxfs_compressed_header_t *hdr = (const nxfs_compressed_header_t *)data;
    return hdr->magic == COMPRESS_MAGIC ? NXFS_TRUE : NXFS_FALSE;
}
