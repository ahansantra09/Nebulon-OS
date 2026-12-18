/*
 * nba.h - Nebulon Boot Animation Format v2.0
 *
 * A new versioned NBA format optimized for fast UEFI/Nebuloader playback.
 * Uses dirty rectangles with RLE compression for minimal decode cost.
 *
 * Format layout:
 *   NBA_HEADER           (48 bytes)
 *   Frame Index          (frame_count * 16 bytes)
 *   Frame Data           (concatenated frame payloads)
 *
 * Each frame payload contains:
 *   uint16_t rect_count
 *   For each rectangle:
 *     NBA_RECT_HEADER    (12 bytes)
 *     RLE pixel data     (data_size bytes)
 *
 * Nebulon Engineering Standard - Phase 2.0
 */

#ifndef NEBULON_NBA_H
#define NEBULON_NBA_H

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 * FORMAT CONSTANTS
 * ================================================================ */

#define NBA_MAGIC               0x3241424E  /* "NBA2" (little-endian) */
#define NBA_VERSION_MAJOR       2
#define NBA_VERSION_MINOR       0
#define NBA_HEADER_SIZE         48
#define NBA_INDEX_ENTRY_SIZE    16
#define NBA_RECT_HEADER_SIZE    12

/* Pixel formats */
#define NBA_PIXFMT_BGRA8888     0

/* Compression types */
#define NBA_COMP_NONE           0
#define NBA_COMP_RLE            1
#define NBA_COMP_DEFLATE        2   /* Raw DEFLATE (no zlib header) */

/* Frame types */
#define NBA_FRAME_KEYFRAME      0
#define NBA_FRAME_DELTA         1

/* Maximum rectangle dimensions */
#define NBA_MAX_WIDTH           8192
#define NBA_MAX_HEIGHT          8192
#define NBA_MAX_RECTS           4096
#define NBA_MAX_FRAME_SIZE      (64 * 1024 * 1024)

/* Tile size for dirty rectangle detection (encoder-side) */
#define NBA_TILE_SIZE           32

/* ================================================================
 * BINARY FILE LAYOUT
 *
 * On-disk format (all fields little-endian):
 *   NBA_HEADER             (48 bytes)
 *   Frame Index            (frame_count * 16 bytes)
 *   Frame Data             (concatenated frame payloads)
 * ================================================================ */

#pragma pack(push, 1)

/*
 * NBA_HEADER - File header (48 bytes)
 *
 * Identifies the file and provides offsets to all data.
 */
typedef struct NBA_HEADER
{
    /* Magic number: 0x3241424E ("NBA2") */
    uint32_t magic;

    /* Format version */
    uint16_t version_major;
    uint16_t version_minor;

    /* Animation dimensions in pixels */
    uint16_t width;
    uint16_t height;

    /* Number of animation frames */
    uint32_t frame_count;

    /* Target frames per second */
    uint16_t fps;

    /* Pixel format: NBA_PIXFMT_BGRA8888 */
    uint8_t pixel_format;

    /* Compression: NBA_COMP_NONE or NBA_COMP_RLE */
    uint8_t compression;

    /* Frames between keyframes (0 = only frame 0 is keyframe) */
    uint16_t keyframe_interval;

    /* Byte offset to frame index from start of file */
    uint32_t index_offset;

    /* Byte offset to frame data from start of file */
    uint32_t data_offset;

    /* Total file size in bytes */
    uint32_t total_size;

    /* Reserved, must be zero */
    uint8_t reserved[14];
} NBA_HEADER;


/*
 * NBA_INDEX_ENTRY - Frame index descriptor (16 bytes)
 *
 * One entry per frame, stored sequentially in the index block.
 */
typedef struct NBA_INDEX_ENTRY
{
    /* Absolute file offset to frame data */
    uint32_t offset;

    /* Size of frame data in bytes (including rect_count field) */
    uint32_t size;

    /* Frame type: NBA_FRAME_KEYFRAME or NBA_FRAME_DELTA */
    uint16_t frame_type;

    /* Number of dirty rectangles in this frame */
    uint16_t rect_count;

    /* Reserved flags */
    uint32_t flags;
} NBA_INDEX_ENTRY;


/*
 * NBA_RECT_HEADER - Rectangle descriptor (12 bytes)
 *
 * Precedes each rectangle's compressed pixel data within a frame.
 */
typedef struct NBA_RECT_HEADER
{
    /* Top-left X position in animation coordinates */
    uint16_t x;

    /* Top-left Y position in animation coordinates */
    uint16_t y;

    /* Rectangle width in pixels */
    uint16_t width;

    /* Rectangle height in pixels */
    uint16_t height;

    /* Size of compressed pixel data in bytes */
    uint32_t data_size;
} NBA_RECT_HEADER;

#pragma pack(pop)


/* ================================================================
 * RLE ENCODING FORMAT
 *
 * Compressed pixel data is a sequence of control chunks.
 * Each chunk: 1 control byte + payload.
 *
 * Control byte:
 *   0x00-0x7F: Literal run. Count = (ctrl + 1) pixels (1-128).
 *              Followed by count * 4 bytes of BGRA pixel data.
 *   0x80-0xFF: Repeat run. Count = (ctrl - 0x80 + 1) pixels (1-128).
 *              Followed by 4 bytes (one BGRA pixel repeated).
 *
 * Decoding is trivial: no Huffman tables, no dictionary, no lookup.
 * ================================================================ */


/* ================================================================
 * ERROR CODES
 * ================================================================ */

typedef enum NBA_ERROR_CODE
{
    NBA_SUCCESS = 0,
    NBA_ERROR_INVALID_PARAMETER,
    NBA_ERROR_OUT_OF_MEMORY,
    NBA_ERROR_FILE_NOT_FOUND,
    NBA_ERROR_FILE_READ_FAILED,
    NBA_ERROR_FILE_WRITE_FAILED,
    NBA_ERROR_INVALID_MAGIC,
    NBA_ERROR_INVALID_VERSION,
    NBA_ERROR_INVALID_DIMENSIONS,
    NBA_ERROR_INVALID_OFFSET,
    NBA_ERROR_INVALID_RECT,
    NBA_ERROR_INTEGER_OVERFLOW,
    NBA_ERROR_DATA_TRUNCATED,
    NBA_ERROR_BUFFER_TOO_SMALL,
    NBA_ERROR_COMPRESSION_FAILED,
    NBA_ERROR_DECOMPRESSION_FAILED,
    NBA_ERROR_INVALID_FRAME_TYPE,
    NBA_ERROR_TOO_MANY_RECTS,
    NBA_ERROR_SIZE_MISMATCH
} NBA_ERROR_CODE;

/* Get human-readable error string */
const char *
nba_error_string(NBA_ERROR_CODE code);

/*
 * Structural validation of an IMAGE: size must be exactly
 * header.total_size, every index entry must lie inside the image and
 * every frame payload must fully account for its rectangles.
 * Callers that handle signed files pass the payload (file minus the
 * 160-byte NEB_SIG_BLOCK) - the trailer is not part of the format.
 *
 * Returns NBA_SUCCESS or the specific failure.  On failure *reason
 * (optional) receives a static description for diagnostics.
 * Freestanding-safe: no allocation, no formatted output.
 */
NBA_ERROR_CODE
nba_validate(const uint8_t *data, size_t size, const char **reason);

/*
 * Decode one BGRA8888 RLE rectangle into a caller-owned frame buffer.
 * dst_size is the complete destination capacity; dst_pitch is bytes
 * per row. Returns NBA_SUCCESS or a bounds/data error.
 * Freestanding-safe: no allocation and no platform dependencies.
 */
NBA_ERROR_CODE
nba_decode_rle_rect(const uint8_t *data, size_t data_size,
                    uint8_t *dst, size_t dst_size, size_t dst_pitch,
                    uint16_t x, uint16_t y, uint16_t width, uint16_t height);

/*
 * Playback control shared with Nebuloader.
 * nba_pause() arms a one-shot pause at a zero-based frame number.
 * nba_play() releases the pause and resumes at the next frame.
 * The platform playback loop calls nba_pause_checkpoint() after
 * rendering each frame and waits while nba_is_paused() is non-zero.
 */
NBA_ERROR_CODE nba_pause(uint32_t frame_number);
void nba_play(void);
int nba_pause_checkpoint(uint32_t current_frame);
int nba_is_paused(void);

/* Raw DEFLATE decoder used by NBA_COMP_DEFLATE frames. */
extern int nba_deflate_error_code;
int nba_decode_deflate(const uint8_t *in, uint32_t in_len,
                       uint8_t *out, uint32_t out_len);

#endif /* NEBULON_NBA_H */
