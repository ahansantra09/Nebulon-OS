/*
 * nba_validate.c - Structural validation of an NBA image.
 *
 * One validator for every tool that touches .nba bytes: mknba
 * --verify, nba-sign (before hashing), nba-view and the master test
 * suite all ask the same question - is this buffer a structurally
 * sound NBA2 image?  The rules mirror exactly what nebuloader's
 * decoder enforces while playing:
 *
 *   header  magic, major version, dimensions, offsets, total_size
 *   index   every entry inside [data_offset..size)
 *   frame   payload >= 2 bytes, payload rect_count == index entry
 *   rects   headers and data inside the payload, inside the image,
 *           payload fully consumed by the rectangle walk
 *
 * Signed files are the CALLER's business: pass the image (file minus
 * the 160-byte NEB_SIG_BLOCK).  total_size must equal that length,
 * which is precisely the rule neb_verify_nba() hashes over.
 *
 * Freestanding-safe (this object is also linked into nebuloader via
 * libnba.a): no allocation, no printf, static reason strings only.
 */

#include "nba.h"

#include <string.h>


NBA_ERROR_CODE
nba_validate(const uint8_t *data, size_t size, const char **reason)
{
    const NBA_HEADER *hdr;
    const uint8_t *idx;
    size_t index_size;
    uint32_t i;

    if (reason != NULL) {
        *reason = NULL;
    }

    if (data == NULL || size == 0) {
        if (reason != NULL) {
            *reason = "no data";
        }
        return NBA_ERROR_INVALID_PARAMETER;
    }

    if (size < NBA_HEADER_SIZE) {
        if (reason != NULL) {
            *reason = "smaller than an NBA header (48 bytes)";
        }
        return NBA_ERROR_DATA_TRUNCATED;
    }

    hdr = (const NBA_HEADER *)data;

    if (hdr->magic != NBA_MAGIC) {
        if (reason != NULL) {
            *reason = "bad magic (expected \"NBA2\")";
        }
        return NBA_ERROR_INVALID_MAGIC;
    }

    if (hdr->version_major != NBA_VERSION_MAJOR) {
        if (reason != NULL) {
            *reason = "unsupported format version";
        }
        return NBA_ERROR_INVALID_VERSION;
    }

    if (hdr->width == 0 || hdr->height == 0 ||
        hdr->width > NBA_MAX_WIDTH || hdr->height > NBA_MAX_HEIGHT) {
        if (reason != NULL) {
            *reason = "invalid image dimensions";
        }
        return NBA_ERROR_INVALID_DIMENSIONS;
    }

    /*
     * The image IS [0..total_size): a signed file's trailer must be
     * stripped by the caller, so any other length is an error.
     */
    if ((size_t)hdr->total_size != size) {
        if (reason != NULL) {
            *reason = "header total_size does not match the image length";
        }
        return NBA_ERROR_SIZE_MISMATCH;
    }

    if (hdr->index_offset < NBA_HEADER_SIZE ||
        hdr->data_offset <= hdr->index_offset) {
        if (reason != NULL) {
            *reason = "invalid index/data offsets";
        }
        return NBA_ERROR_INVALID_OFFSET;
    }

    /* All reads below are inside the image only if data_offset is. */
    if ((size_t)hdr->data_offset > size) {
        if (reason != NULL) {
            *reason = "frame data offset lies beyond the image";
        }
        return NBA_ERROR_DATA_TRUNCATED;
    }

    index_size = (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    if ((size_t)hdr->index_offset + index_size > (size_t)hdr->data_offset) {
        if (reason != NULL) {
            *reason = "frame index extends into frame data";
        }
        return NBA_ERROR_INVALID_OFFSET;
    }

    idx = data + hdr->index_offset;

    for (i = 0; i < hdr->frame_count; i++) {
        const NBA_INDEX_ENTRY *entry =
            (const NBA_INDEX_ENTRY *)(idx + (size_t)i * NBA_INDEX_ENTRY_SIZE);
        const uint8_t *frame;
        size_t pos;
        uint16_t rect_count;
        uint16_t payload_rects;
        uint16_t r;

        if (entry->offset < hdr->data_offset || entry->offset >= size) {
            if (reason != NULL) {
                *reason = "frame offset lies outside frame data";
            }
            return NBA_ERROR_INVALID_OFFSET;
        }

        /* size_t math: u32 offset + u32 size must not wrap. */
        if ((size_t)entry->offset + (size_t)entry->size > size) {
            if (reason != NULL) {
                *reason = "frame extends beyond the image";
            }
            return NBA_ERROR_DATA_TRUNCATED;
        }

        if (entry->rect_count > NBA_MAX_RECTS) {
            if (reason != NULL) {
                *reason = "frame has too many rectangles";
            }
            return NBA_ERROR_TOO_MANY_RECTS;
        }

        if (entry->size < 2) {
            if (reason != NULL) {
                *reason = "frame payload smaller than its rect_count";
            }
            return NBA_ERROR_DATA_TRUNCATED;
        }

        frame = data + entry->offset;

        /* uint16_t rect_count at the head of the payload. */
        payload_rects = (uint16_t)(frame[0] | (frame[1] << 8));

        if (payload_rects != entry->rect_count) {
            if (reason != NULL) {
                *reason = "payload rect_count differs from the index entry";
            }
            return NBA_ERROR_INVALID_RECT;
        }

        rect_count = payload_rects;
        pos = 2;

        for (r = 0; r < rect_count; r++) {
            const NBA_RECT_HEADER *rh;

            if (pos + NBA_RECT_HEADER_SIZE > (size_t)entry->size) {
                if (reason != NULL) {
                    *reason = "rectangle header beyond frame payload";
                }
                return NBA_ERROR_INVALID_RECT;
            }

            rh = (const NBA_RECT_HEADER *)(frame + pos);

            /* u16 + u16 promotes to int: no wrap here. */
            if ((int)rh->x + (int)rh->width > (int)hdr->width ||
                (int)rh->y + (int)rh->height > (int)hdr->height) {
                if (reason != NULL) {
                    *reason = "rectangle lies outside the image bounds";
                }
                return NBA_ERROR_INVALID_RECT;
            }

            if (pos + NBA_RECT_HEADER_SIZE + (size_t)rh->data_size >
                (size_t)entry->size) {
                if (reason != NULL) {
                    *reason = "rectangle data beyond frame payload";
                }
                return NBA_ERROR_DATA_TRUNCATED;
            }

            pos += NBA_RECT_HEADER_SIZE + (size_t)rh->data_size;
        }

        if (pos != (size_t)entry->size) {
            if (reason != NULL) {
                *reason = "frame payload not fully consumed by its rectangles";
            }
            return NBA_ERROR_DATA_TRUNCATED;
        }
    }

    return NBA_SUCCESS;
}
