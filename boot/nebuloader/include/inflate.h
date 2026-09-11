#ifndef NEBULOADER_INFLATE_H
#define NEBULOADER_INFLATE_H

#include <stdint.h>

/*
 * inflate - Minimal deflate decompressor for PNG
 *
 * Decompresses a deflate stream (as used in PNG IDAT chunks).
 * Handles stored, fixed Huffman, and dynamic Huffman blocks.
 */

/* Set to non-zero by inflate_deflate on error; read by caller for diagnostics. */
extern int inflate_err_code;

typedef struct {
    const uint8_t *in;
    uint32_t      in_len;
    uint32_t      in_pos;
    uint64_t      bit_buf;
    int           bit_cnt;
} INFLATE_STREAM;

int
inflate_deflate(
    const uint8_t *in,
    uint32_t       in_len,
    uint8_t       *out,
    uint32_t       out_len
);

#endif /* NEBULOADER_INFLATE_H */
