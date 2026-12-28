/* nba_decode.c - Shared, freestanding NBA frame decoding primitives. */
#include "nba.h"
#include <string.h>

/* The NBA decoder is x86_64 firmware code as well as host-test code. REP
 * string operations avoid the branch-heavy per-pixel loops under QEMU TCG;
 * the ABI guarantees DF=0 on entry to C functions. */
static inline void nba_fill_dwords(uint32_t *dst, uint32_t value, size_t count)
{
#if defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__(
        "rep stosl"
        : "+D"(dst), "+c"(count)
        : "a"(value)
        : "memory");
#else
    for(size_t i = 0; i < count; ++i)
        dst[i] = value;
#endif
}

static inline void nba_copy_dwords(uint32_t *dst, const uint32_t *src,
                                   size_t count)
{
#if defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__(
        "rep movsl"
        : "+D"(dst), "+S"(src), "+c"(count)
        :
        : "memory");
#else
    for (size_t i = 0; i < count; ++i)
        dst[i] = src[i];
#endif
}

NBA_ERROR_CODE
nba_decode_rle_rect(const uint8_t *data, size_t data_size,
                    uint8_t *dst, size_t dst_size, size_t dst_pitch,
                    uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
    size_t src_pos = 0;
    size_t row_bytes;
    size_t row_count;
    size_t last_row_offset;

    if (data == NULL || dst == NULL || width == 0 || height == 0 || dst_pitch == 0)
        return NBA_ERROR_INVALID_PARAMETER;
    /* width is uint16_t, so width*4 is representable by size_t on x86_64. */
    row_bytes = (size_t)width * 4U;
    if (dst_pitch < ((size_t)x * 4U) + row_bytes)
        return NBA_ERROR_BUFFER_TOO_SMALL;
    row_count = (size_t)y + (size_t)height;
    if (row_count == 0U || row_count - 1U > SIZE_MAX / dst_pitch)
        return NBA_ERROR_INTEGER_OVERFLOW;
    last_row_offset = (row_count - 1U) * dst_pitch;
    if (last_row_offset > dst_size || (size_t)x * 4U > dst_size - last_row_offset ||
        row_bytes > dst_size - last_row_offset - (size_t)x * 4U)
        return NBA_ERROR_BUFFER_TOO_SMALL;

    for (uint16_t row = 0; row < height; ++row) {
        uint8_t *row_dst = dst + ((size_t)y + row) * dst_pitch + (size_t)x * 4U;
        size_t pixels_written = 0;
        while (pixels_written < width) {
            uint8_t ctrl;
            size_t count;
            size_t bytes;
            if (src_pos >= data_size)
                return NBA_ERROR_DATA_TRUNCATED;
            ctrl = data[src_pos++];
            count = (size_t)(ctrl & 0x7FU) + 1U;
            if (count > (size_t)width - pixels_written)
                return NBA_ERROR_INVALID_RECT;
            if (ctrl & 0x80U) {
                if (data_size - src_pos < 4U)
                    return NBA_ERROR_DATA_TRUNCATED;
                /* Decode the little-endian pixel explicitly. This
                 * avoids compiler/library memcpy lowering in the boot path. */
                uint32_t pixel = (uint32_t)data[src_pos]
                    | ((uint32_t)data[src_pos + 1U] << 8)
                    | ((uint32_t)data[src_pos + 2U] << 16)
                    | ((uint32_t)data[src_pos + 3U] << 24);
                uint32_t *run_dst =
                    (uint32_t *)(row_dst + pixels_written * 4U);
                if(count <= 4U) {
                    /* Keep tiny RLE runs inline; REP setup costs more than
                     * four stores on short packets under TCG. */
                    switch(count) {
                        case 4: run_dst[3] = pixel; /* fall through */
                        case 3: run_dst[2] = pixel; /* fall through */
                        case 2: run_dst[1] = pixel; /* fall through */
                        case 1: run_dst[0] = pixel; break;
                        default: break;
                    }
                } else {
                    nba_fill_dwords(run_dst, pixel, count);
                }
                src_pos += 4U;
            } else {
                bytes = count * 4U;
                if (bytes > data_size - src_pos)
                    return NBA_ERROR_DATA_TRUNCATED;
                nba_copy_dwords(
                    (uint32_t *)(row_dst + pixels_written * 4U),
                    (const uint32_t *)(data + src_pos), count);
                src_pos += bytes;
            }
            pixels_written += count;
        }
    }
    return (src_pos == data_size) ? NBA_SUCCESS : NBA_ERROR_SIZE_MISMATCH;
}
