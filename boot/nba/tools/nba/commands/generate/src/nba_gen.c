/*
 * nba_gen.c - NBA v2 Synthetic Animation Generator (nba-gen)
 *
 * Generates a synthetic test animation directly in NBA v2 format
 * without needing libpng. Used for testing the decoder, feeding the
 * master test suite and measuring compression ratios.
 *
 * Creates a grid background with a moving spinner, encoded exactly
 * like mknba's output (raw DEFLATE, dirty rectangles, keyframes).
 *
 * The command-line surface (usage, positional parsing) lives in
 * cli.c; this file owns the generation work and main().
 *
 * Usage: nba-gen [output.nba] [width] [height] [frames] [fps]
 *
 * Nebulon Engineering Standard - Phase 2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <zlib.h>

#include "nba_gen.h"
#include "nba.h"


/* ================================================================
 * DEFLATE ENCODING (raw deflate, windowBits=-15)
 * ================================================================ */

static uint32_t
deflate_encode(
    const uint8_t *pixels,
    uint32_t num_bytes,
    uint8_t *out,
    uint32_t out_capacity
)
{
    z_stream strm;
    memset(&strm, 0, sizeof(strm));

    int zret = deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                            -15, 8, Z_DEFAULT_STRATEGY);
    if(zret != Z_OK)
        return 0;

    strm.next_in = (Bytef *)pixels;
    strm.avail_in = num_bytes;
    strm.next_out = out;
    strm.avail_out = out_capacity;

    zret = deflate(&strm, Z_FINISH);
    deflateEnd(&strm);

    if(zret != Z_STREAM_END)
        return 0;

    return (uint32_t)strm.total_out;
}


/* ================================================================
 * DIRTY RECTANGLE DETECTION
 * ================================================================ */

typedef struct
{
    uint16_t x, y, w, h;
} TEST_RECT;


static uint32_t
detect_dirty_rects(
    const uint8_t *prev,
    const uint8_t *curr,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    TEST_RECT *rects,
    uint32_t max_rects
)
{
    uint32_t tiles_x = (width + tile_size - 1) / tile_size;
    uint32_t tiles_y = (height + tile_size - 1) / tile_size;
    uint32_t total_tiles = tiles_x * tiles_y;

    uint8_t *dirty = (uint8_t *)calloc(total_tiles, 1);
    if(!dirty) return 0;

    for(uint32_t ty = 0; ty < tiles_y; ty++)
    {
        for(uint32_t tx = 0; tx < tiles_x; tx++)
        {
            uint32_t x0 = tx * tile_size;
            uint32_t y0 = ty * tile_size;
            uint32_t x1 = x0 + tile_size;
            uint32_t y1 = y0 + tile_size;
            if(x1 > width) x1 = width;
            if(y1 > height) y1 = height;

            for(uint32_t y = y0; y < y1; y++)
            {
                const uint8_t *prow = prev + (y * width + x0) * 4;
                const uint8_t *crow = curr + (y * width + x0) * 4;
                for(uint32_t x = x0; x < x1; x++)
                {
                    uint32_t pi, ci;
                    memcpy(&pi, prow + (x - x0) * 4, 4);
                    memcpy(&ci, crow + (x - x0) * 4, 4);
                    if(pi != ci)
                    {
                        dirty[ty * tiles_x + tx] = 1;
                        goto next_tile;
                    }
                }
            }
            next_tile:;
        }
    }

    uint8_t *visited = (uint8_t *)calloc(total_tiles, 1);
    if(!visited) { free(dirty); return 0; }

    uint32_t rect_count = 0;

    for(uint32_t ty = 0; ty < tiles_y && rect_count < max_rects; ty++)
    {
        for(uint32_t tx = 0; tx < tiles_x && rect_count < max_rects; tx++)
        {
            uint32_t idx = ty * tiles_x + tx;
            if(!dirty[idx] || visited[idx])
                continue;

            uint32_t rx0 = tx, ry0 = ty;
            uint32_t rx1 = tx + 1, ry1 = ty + 1;

            while(rx1 < tiles_x)
            {
                int ok = 1;
                for(uint32_t y = ry0; y < ry1; y++)
                    if(!dirty[y * tiles_x + rx1] || visited[y * tiles_x + rx1]) { ok = 0; break; }
                if(!ok) break;
                rx1++;
            }

            while(ry1 < tiles_y)
            {
                int ok = 1;
                for(uint32_t x = rx0; x < rx1; x++)
                    if(!dirty[ry1 * tiles_x + x] || visited[ry1 * tiles_x + x]) { ok = 0; break; }
                if(!ok) break;
                ry1++;
            }

            for(uint32_t y = ry0; y < ry1; y++)
                for(uint32_t x = rx0; x < rx1; x++)
                    visited[y * tiles_x + x] = 1;

            uint32_t px0 = rx0 * tile_size;
            uint32_t py0 = ry0 * tile_size;
            uint32_t px1 = rx1 * tile_size;
            uint32_t py1 = ry1 * tile_size;
            if(px1 > width) px1 = width;
            if(py1 > height) py1 = height;

            rects[rect_count].x = (uint16_t)px0;
            rects[rect_count].y = (uint16_t)py0;
            rects[rect_count].w = (uint16_t)(px1 - px0);
            rects[rect_count].h = (uint16_t)(py1 - py0);
            rect_count++;
        }
    }

    free(dirty);
    free(visited);
    return rect_count;
}


/* ================================================================
 * RENDER FRAME
 * ================================================================ */

static void
render_frame(uint8_t *buf, uint32_t w, uint32_t h, uint32_t frame_num, uint32_t total_frames)
{
    /* Static background: dark blue-grey gradient */
    for(uint32_t y = 0; y < h; y++)
    {
        uint8_t *row = buf + y * w * 4;
        for(uint32_t x = 0; x < w; x++)
        {
            uint8_t b = (uint8_t)(20 + (y * 15) / h);
            uint8_t g = (uint8_t)(18 + (y * 12) / h);
            uint8_t r = (uint8_t)(15 + (y * 10) / h);
            row[x * 4 + 0] = b;
            row[x * 4 + 1] = g;
            row[x * 4 + 2] = r;
            row[x * 4 + 3] = 0xFF;
        }
    }

    /* Subtle grid lines */
    for(uint32_t y = 0; y < h; y += 64)
    {
        uint8_t *row = buf + y * w * 4;
        for(uint32_t x = 0; x < w; x++)
        {
            row[x * 4 + 0] = 30;
            row[x * 4 + 1] = 28;
            row[x * 4 + 2] = 26;
            row[x * 4 + 3] = 0xFF;
        }
    }
    for(uint32_t x = 0; x < w; x += 64)
    {
        for(uint32_t y = 0; y < h; y++)
        {
            uint8_t *px = buf + (y * w + x) * 4;
            px[0] = 30; px[1] = 28; px[2] = 26; px[3] = 0xFF;
        }
    }

    /* Moving spinner: circle of colored pixels */
    float angle = (float)frame_num / (float)total_frames * 6.28318f * 3.0f;
    float cx = (float)w / 2.0f + cosf(angle) * (float)(w / 4);
    float cy = (float)h / 2.0f + sinf(angle) * (float)(h / 4);
    int radius = 40;

    for(int dy = -radius; dy <= radius; dy++)
    {
        for(int dx = -radius; dx <= radius; dx++)
        {
            float dist = sqrtf((float)(dx * dx + dy * dy));
            if(dist > (float)radius) continue;

            int px = (int)cx + dx;
            int py = (int)cy + dy;
            if(px < 0 || px >= (int)w || py < 0 || py >= (int)h) continue;

            /* Color based on angle from center */
            float a = atan2f((float)dy, (float)dx);
            uint8_t r = (uint8_t)(128 + 127 * cosf(a));
            uint8_t g = (uint8_t)(128 + 127 * cosf(a + 2.094f));
            uint8_t b = (uint8_t)(128 + 127 * cosf(a + 4.189f));

            /* Brightness based on distance from edge */
            float bright = 1.0f - (dist / (float)radius) * 0.5f;
            r = (uint8_t)(r * bright);
            g = (uint8_t)(g * bright);
            b = (uint8_t)(b * bright);

            uint8_t *pixel = buf + (py * w + px) * 4;
            pixel[0] = b;
            pixel[1] = g;
            pixel[2] = r;
            pixel[3] = 0xFF;
        }
    }

    /* Small secondary spinner (tests multiple dirty rects) */
    float angle2 = (float)frame_num / (float)total_frames * 6.28318f * 5.0f;
    float cx2 = (float)w * 0.75f + cosf(angle2) * 100.0f;
    float cy2 = (float)h * 0.25f + sinf(angle2) * 60.0f;
    int radius2 = 15;

    for(int dy = -radius2; dy <= radius2; dy++)
    {
        for(int dx = -radius2; dx <= radius2; dx++)
        {
            float dist = sqrtf((float)(dx * dx + dy * dy));
            if(dist > (float)radius2) continue;

            int px = (int)cx2 + dx;
            int py = (int)cy2 + dy;
            if(px < 0 || px >= (int)w || py < 0 || py >= (int)h) continue;

            uint8_t *pixel = buf + (py * w + px) * 4;
            pixel[0] = 0;
            pixel[1] = 200;
            pixel[2] = 255;
            pixel[3] = 0xFF;
        }
    }
}


/* ================================================================
 * MAIN
 * ================================================================ */

static int
generate(const NBAGEN_ARGS *args)
{
    const char *output_path = args->output;
    uint32_t width = args->width;
    uint32_t height = args->height;
    uint32_t total_frames = args->frames;
    uint32_t fps = args->fps;
    uint32_t keyframe_interval = 60;
    uint32_t tile_size = 32;

    printf("NBA v2 Synthetic Animation Generator\n");
    printf("====================================\n");
    printf("Output: %s\n", output_path);
    printf("Dimensions: %ux%u\n", width, height);
    printf("Frames: %u at %u fps\n", total_frames, fps);
    printf("Duration: %.1f seconds\n", (float)total_frames / (float)fps);
    printf("Keyframe interval: %u\n", keyframe_interval);
    printf("Tile size: %u\n", tile_size);
    printf("\n");

    uint32_t raw_frame_size = width * height * 4;
    uint32_t max_encoded_size = raw_frame_size + 1024;

    /* Allocate working buffers */
    uint8_t *prev_frame = (uint8_t *)malloc(raw_frame_size);
    uint8_t *curr_frame = (uint8_t *)malloc(raw_frame_size);
    uint8_t *comp_buf = (uint8_t *)malloc(max_encoded_size);
    uint8_t *rect_extract = (uint8_t *)malloc(raw_frame_size);

    if(!prev_frame || !curr_frame || !comp_buf || !rect_extract)
    {
        printf("Error: Out of memory\n");
        return 1;
    }

    /* Collect frame data */
    uint32_t *frame_sizes = (uint32_t *)calloc(total_frames, sizeof(uint32_t));
    uint8_t **frame_data = (uint8_t **)calloc(total_frames, sizeof(uint8_t *));
    uint16_t *frame_rect_counts = (uint16_t *)calloc(total_frames, sizeof(uint16_t));
    uint8_t *frame_types = (uint8_t *)calloc(total_frames, sizeof(uint8_t));

    if(!frame_sizes || !frame_data || !frame_rect_counts || !frame_types)
    {
        printf("Error: Out of memory for frame arrays\n");
        return 1;
    }

    /* Generate frames */
    printf("Generating frames...\n");
    uint64_t total_png_equiv = 0;
    uint64_t total_encoded = 0;
    uint32_t total_rects = 0;
    uint32_t max_rects_this_frame = 0;

    for(uint32_t f = 0; f < total_frames; f++)
    {
        render_frame(curr_frame, width, height, f, total_frames);

        int is_keyframe = (f == 0) || (f % keyframe_interval == 0);

        if(is_keyframe)
        {
            uint32_t enc_size = deflate_encode(curr_frame, raw_frame_size,
                                               comp_buf, max_encoded_size);
            if(enc_size == 0)
            {
                printf("Error: Deflate encode failed on frame %u\n", f);
                continue;
            }

            uint32_t payload_size = 2 + NBA_RECT_HEADER_SIZE + enc_size;
            uint8_t *payload = (uint8_t *)malloc(payload_size);
            if(!payload) continue;

            uint16_t rc = 1;
            memcpy(payload, &rc, 2);

            NBA_RECT_HEADER rh;
            rh.x = 0;
            rh.y = 0;
            rh.width = (uint16_t)width;
            rh.height = (uint16_t)height;
            rh.data_size = enc_size;
            memcpy(payload + 2, &rh, NBA_RECT_HEADER_SIZE);

            memcpy(payload + 2 + NBA_RECT_HEADER_SIZE, comp_buf, enc_size);

            frame_data[f] = payload;
            frame_sizes[f] = payload_size;
            frame_rect_counts[f] = 1;
            frame_types[f] = NBA_FRAME_KEYFRAME;
            total_encoded += payload_size;
            total_rects += 1;
        }
        else
        {
            TEST_RECT rects[NBA_MAX_RECTS];
            uint32_t rect_count = detect_dirty_rects(prev_frame, curr_frame,
                                                     width, height, tile_size,
                                                     rects, NBA_MAX_RECTS);

            if(rect_count == 0)
            {
                uint8_t *payload = (uint8_t *)malloc(2);
                if(payload)
                {
                    uint16_t zero = 0;
                    memcpy(payload, &zero, 2);
                }
                frame_data[f] = payload;
                frame_sizes[f] = 2;
                frame_rect_counts[f] = 0;
                frame_types[f] = NBA_FRAME_DELTA;
            }
            else
            {
                /* Encode all rectangles */
                uint32_t payload_size = 2;
                for(uint32_t r = 0; r < rect_count; r++)
                    payload_size += NBA_RECT_HEADER_SIZE + rects[r].w * rects[r].h * 4;

                uint8_t *payload = (uint8_t *)malloc(payload_size);
                if(!payload) continue;

                uint16_t rc = (uint16_t)rect_count;
                memcpy(payload, &rc, 2);
                uint32_t pos = 2;

                for(uint32_t r = 0; r < rect_count; r++)
                {
                    uint32_t num_pixels = rects[r].w * rects[r].h;
                    uint32_t raw_size = num_pixels * 4;
                    uint16_t rx = rects[r].x;
                    uint16_t ry = rects[r].y;
                    uint16_t rw = rects[r].w;
                    uint16_t rh_h = rects[r].h;

                    /* Extract rect pixels row-by-row into contiguous buffer.
                     * Frame buffer has 'width' pixels per row, but rect may
                     * only span 'rw' pixels starting at 'rx'. */
                    for(uint16_t row = 0; row < rh_h; row++)
                    {
                        const uint8_t *src_row = curr_frame +
                            ((uint32_t)(ry + row) * width + rx) * 4;
                        memcpy(rect_extract + (uint32_t)row * rw * 4, src_row, (uint32_t)rw * 4);
                    }

                    uint32_t enc_size = deflate_encode(rect_extract, raw_size,
                                                       comp_buf, max_encoded_size);
                    if(enc_size == 0)
                        enc_size = raw_size;

                    NBA_RECT_HEADER rh;
                    rh.x = rx;
                    rh.y = ry;
                    rh.width = rw;
                    rh.height = rh_h;
                    rh.data_size = enc_size;

                    memcpy(payload + pos, &rh, NBA_RECT_HEADER_SIZE);
                    pos += NBA_RECT_HEADER_SIZE;

                    if(enc_size >= raw_size)
                        memcpy(payload + pos, rect_extract, raw_size);
                    else
                        memcpy(payload + pos, comp_buf, enc_size);
                    pos += enc_size;
                }

                frame_data[f] = payload;
                frame_sizes[f] = pos;
                frame_rect_counts[f] = (uint16_t)rect_count;
                frame_types[f] = NBA_FRAME_DELTA;
                total_encoded += pos;
                total_rects += rect_count;

                if(rect_count > max_rects_this_frame)
                    max_rects_this_frame = rect_count;
            }
        }

        memcpy(prev_frame, curr_frame, raw_frame_size);
        total_png_equiv += raw_frame_size;

        if(f % 50 == 0 || f == total_frames - 1)
            printf("\r  Frame %u/%u (%.1f%%) encoded=%lu bytes   ",
                   f + 1, total_frames,
                   (double)(f + 1) / total_frames * 100.0,
                   (unsigned long)total_encoded);
        fflush(stdout);
    }
    printf("\n\n");

    /* Build file */
    uint32_t index_size = total_frames * NBA_INDEX_ENTRY_SIZE;
    uint32_t data_offset = NBA_HEADER_SIZE + index_size;
    uint32_t total_size = data_offset + (uint32_t)total_encoded;

    /* Build index */
    uint8_t *index_block = (uint8_t *)malloc(index_size);
    {
        uint32_t offset = data_offset;
        for(uint32_t i = 0; i < total_frames; i++)
        {
            NBA_INDEX_ENTRY entry;
            entry.offset = offset;
            entry.size = frame_sizes[i];
            entry.frame_type = (uint16_t)frame_types[i];
            entry.rect_count = frame_rect_counts[i];
            entry.flags = 0;
            memcpy(index_block + i * NBA_INDEX_ENTRY_SIZE, &entry, NBA_INDEX_ENTRY_SIZE);
            offset += frame_sizes[i];
        }
    }

    /* Build header */
    NBA_HEADER header;
    memset(&header, 0, sizeof(header));
    header.magic = NBA_MAGIC;
    header.version_major = NBA_VERSION_MAJOR;
    header.version_minor = NBA_VERSION_MINOR;
    header.width = (uint16_t)width;
    header.height = (uint16_t)height;
    header.frame_count = total_frames;
    header.fps = (uint16_t)fps;
    header.pixel_format = NBA_PIXFMT_BGRA8888;
    header.compression = NBA_COMP_DEFLATE;
    header.keyframe_interval = (uint16_t)keyframe_interval;
    header.index_offset = NBA_HEADER_SIZE;
    header.data_offset = data_offset;
    header.total_size = total_size;

    /* Write file */
    FILE *out = fopen(output_path, "wb");
    if(!out)
    {
        printf("Error: Cannot create %s\n", output_path);
        return 1;
    }

    fwrite(&header, 1, sizeof(header), out);
    fwrite(index_block, 1, index_size, out);

    for(uint32_t i = 0; i < total_frames; i++)
        fwrite(frame_data[i], 1, frame_sizes[i], out);

    fclose(out);

    /* Print statistics */
    printf("=== NBA v2 Test Animation Statistics ===\n\n");
    printf("File:            %s\n", output_path);
    printf("NBA size:        %u bytes (%.2f MB)\n", total_size, (double)total_size / 1048576.0);
    printf("PNG equiv:       %lu bytes (%.2f MB)\n", (unsigned long)total_png_equiv,
           (double)total_png_equiv / 1048576.0);
    printf("Compression:     %.1fx\n", (double)total_png_equiv / total_size);
    printf("\n");
    printf("Keyframe size:   %u bytes\n", frame_sizes[0]);
    printf("Keyframe raw:    %u bytes\n", width * height * 4);
    printf("Keyframe ratio:  %.1fx\n", (double)(width * height * 4) / frame_sizes[0]);
    printf("\n");
    printf("Avg delta size:  %.1f bytes\n",
           total_frames > 1 ? (double)(total_encoded - frame_sizes[0]) / (total_frames - 1) : 0.0);
    printf("Max rects/frame: %u\n", max_rects_this_frame);
    printf("Avg rects/frame: %.1f\n", (double)total_rects / total_frames);

    /* Count changed pixels for delta frames */
    uint64_t total_delta_pixels = 0;
    for(uint32_t f = 1; f < total_frames; f++)
    {
        if(frame_data[f] == NULL || frame_sizes[f] < 2) continue;
        uint16_t rc;
        memcpy(&rc, frame_data[f], 2);
        uint32_t pos = 2;
        for(uint16_t r = 0; r < rc; r++)
        {
            if(pos + NBA_RECT_HEADER_SIZE > frame_sizes[f]) break;
            const NBA_RECT_HEADER *rh = (const NBA_RECT_HEADER *)(frame_data[f] + pos);
            total_delta_pixels += rh->width * rh->height;
            pos += NBA_RECT_HEADER_SIZE + rh->data_size;
        }
    }
    printf("Avg delta pixels: %.1f (%.2f%% of frame)\n",
           (double)total_delta_pixels / (total_frames - 1),
           (double)total_delta_pixels / (total_frames - 1) / (width * height) * 100.0);

    printf("\nKeyframes: %u (every %u frames)\n",
           (total_frames + keyframe_interval - 1) / keyframe_interval, keyframe_interval);

    /* Cleanup */
    for(uint32_t i = 0; i < total_frames; i++)
        free(frame_data[i]);
    free(frame_sizes);
    free(frame_data);
    free(frame_rect_counts);
    free(frame_types);
    free(index_block);
    free(prev_frame);
    free(curr_frame);
    free(comp_buf);
    free(rect_extract);

    return 0;
}


int
main(int argc, char *argv[])
{
    NBAGEN_ARGS args;
    int parsed = nbagen_parse(argc, argv, &args);

    if(parsed == NBAGEN_PARSE_HELP)
    {
        nbagen_usage(argv[0]);
        return 0;
    }

    if(parsed != NBAGEN_PARSE_OK)
    {
        nbagen_usage(argv[0]);
        return 1;
    }

    return generate(&args);
}
