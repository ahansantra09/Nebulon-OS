/*
 * mknba.c - NBA v2.0 Bundle Builder Tool
 *
 * Converts PNG animation frames into an optimized .nba file using
 * dirty rectangles and RLE compression for fast UEFI playback.
 *
 * Pipeline: PNG -> libpng decode -> BGRA -> dirty rect detect -> RLE compress -> NBA
 *
 * Usage: mknba <input_folder> <output.nba> [options]
 *
 * Input folder structure:
 *   <input_folder>/
 *   ├── metadata.ini      (frame_count, fps)
 *   └── frames/           (PNG files, sorted alphabetically)
 *
 * Nebulon Engineering Standard - Phase 2.0
 */

#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <ctype.h>
#include <unistd.h>
#include <limits.h>

#include <png.h>
#include <zlib.h>

#include "../include/nba.h"


/* ================================================================
 * TYPES
 * ================================================================ */

typedef struct
{
    uint32_t width;
    uint32_t height;
    uint8_t *bgra;  /* BGRA pixel data, 4 bytes per pixel */
} BGRA_FRAME;

typedef struct
{
    uint32_t frame_count;
    uint32_t fps;
} NBA_METADATA;

typedef struct
{
    char    *name;
    char    *full_path;
    uint32_t size;
} FRAME_INFO;

typedef struct
{
    char    *cache_dir;
    int      enabled;
} NBA_CACHE;


/* ================================================================
 * HELP
 * ================================================================ */

static void
print_usage(const char *prog)
{
    printf("Nebulon Boot Animation Builder v2.0 (mknba)\n\n");
    printf("Usage: %s <input_folder> <output.nba> [options]\n\n", prog);
    printf("Converts PNG animation frames into an optimized .nba file.\n\n");
    printf("Input folder structure:\n");
    printf("  <input_folder>/metadata.ini    (frame_count, fps)\n");
    printf("  <input_folder>/frames/*.png    (animation frames)\n\n");
    printf("Options:\n");
    printf("  --verify            Verify the output file after writing\n");
    printf("  --info              Show information about an .nba file\n");
    printf("  --obfuscate         XOR-scramble output (for EFI embedding)\n");
    printf("  --target-fps N      Store only every Nth frame for target FPS\n");
    printf("  --keyframe-interval N  Frames between keyframes (default: 60)\n");
    printf("  --tile-size N       Tile size for dirty rect detection (default: 32)\n");
    printf("  --help              Show this help message\n");
}


/* ================================================================
 * METADATA INI PARSER
 * ================================================================ */

static char *
trim(char *str)
{
    char *end;

    if(str == NULL)
        return NULL;

    while(isspace((unsigned char)*str))
        str++;

    if(*str == '\0')
        return str;

    end = str + strlen(str) - 1;
    while(end > str && isspace((unsigned char)*end))
        end--;

    *(end + 1) = '\0';

    return str;
}


static int
parse_metadata(const char *path, NBA_METADATA *meta)
{
    FILE *f;
    char line[256];
    char *key, *value, *eq;

    f = fopen(path, "r");
    if(f == NULL)
    {
        printf("Error: Cannot open metadata file: %s\n", path);
        return 0;
    }

    meta->frame_count = 0;
    meta->fps = 0;

    while(fgets(line, sizeof(line), f) != NULL)
    {
        line[strcspn(line, "\r\n")] = '\0';
        key = trim(line);

        if(*key == '\0' || *key == '#' || *key == ';' || *key == '[')
            continue;

        eq = strchr(key, '=');
        if(eq == NULL)
            continue;

        *eq = '\0';
        key = trim(key);
        value = trim(eq + 1);

        if(strcmp(key, "frame_count") == 0)
            meta->frame_count = (uint32_t)strtoul(value, NULL, 10);
        else if(strcmp(key, "fps") == 0)
            meta->fps = (uint32_t)strtoul(value, NULL, 10);
    }

    fclose(f);

    if(meta->frame_count == 0)
    {
        printf("Error: frame_count not set or zero in %s\n", path);
        return 0;
    }

    if(meta->fps == 0)
    {
        printf("Error: fps not set or zero in %s\n", path);
        return 0;
    }

    return 1;
}


/* ================================================================
 * FRAME COLLECTION
 * ================================================================ */

static int
compare_frames(const void *a, const void *b)
{
    return strcmp(((const FRAME_INFO *)a)->name, ((const FRAME_INFO *)b)->name);
}


static FRAME_INFO *
collect_frames(const char *frame_dir, uint32_t *count)
{
    DIR *dir;
    struct dirent *entry;
    struct stat st;
    FRAME_INFO *frames = NULL;
    uint32_t capacity = 64;
    uint32_t num = 0;
    char path[1024];

    dir = opendir(frame_dir);
    if(dir == NULL)
    {
        printf("Error: Cannot open frame directory: %s\n", frame_dir);
        return NULL;
    }

    frames = (FRAME_INFO *)malloc(capacity * sizeof(FRAME_INFO));
    if(frames == NULL)
    {
        printf("Error: Out of memory\n");
        closedir(dir);
        return NULL;
    }

    while((entry = readdir(dir)) != NULL)
    {
        if(strstr(entry->d_name, ".png") == NULL &&
           strstr(entry->d_name, ".PNG") == NULL)
            continue;

        snprintf(path, sizeof(path), "%s/%s", frame_dir, entry->d_name);

        if(stat(path, &st) != 0)
            continue;

        if(!S_ISREG(st.st_mode))
            continue;

        if(num >= capacity)
        {
            capacity *= 2;
            frames = (FRAME_INFO *)realloc(frames, capacity * sizeof(FRAME_INFO));
            if(frames == NULL)
            {
                printf("Error: Out of memory\n");
                closedir(dir);
                return NULL;
            }
        }

        frames[num].name = strdup(entry->d_name);
        frames[num].full_path = strdup(path);
        frames[num].size = (uint32_t)st.st_size;

        if(frames[num].name == NULL || frames[num].full_path == NULL)
        {
            printf("Error: Out of memory\n");
            closedir(dir);
            return NULL;
        }

        num++;
    }

    closedir(dir);
    qsort(frames, num, sizeof(FRAME_INFO), compare_frames);
    *count = num;

    return frames;
}


static void
free_frames(FRAME_INFO *frames, uint32_t count)
{
    for(uint32_t i = 0; i < count; i++)
    {
        free(frames[i].name);
        free(frames[i].full_path);
    }
    free(frames);
}


/* ================================================================
 * FILE I/O
 * ================================================================ */

static time_t
get_file_mtime(const char *path)
{
    struct stat st;
    if(stat(path, &st) == 0)
        return st.st_mtime;
    return 0;
}


static void *
read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if(f == NULL)
        return NULL;

    fseek(f, 0, SEEK_END);
    long length = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(length <= 0)
    {
        fclose(f);
        return NULL;
    }

    void *buffer = malloc((size_t)length);
    if(buffer == NULL)
    {
        fclose(f);
        return NULL;
    }

    if(fread(buffer, 1, (size_t)length, f) != (size_t)length)
    {
        free(buffer);
        fclose(f);
        return NULL;
    }

    *size = (size_t)length;
    fclose(f);
    return buffer;
}


/* ================================================================
 * PNG TO BGRA CONVERSION (using libpng)
 * ================================================================ */

static BGRA_FRAME *
decode_png_to_bgra(const char *path)
{
    FILE *f;
    png_structp png_ptr;
    png_infop info_ptr;
    BGRA_FRAME *frame = NULL;
    png_bytep row_ptrs[1];

    f = fopen(path, "rb");
    if(f == NULL)
    {
        printf("Error: Cannot open PNG: %s\n", path);
        return NULL;
    }

    png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if(png_ptr == NULL)
    {
        fclose(f);
        return NULL;
    }

    info_ptr = png_create_info_struct(png_ptr);
    if(info_ptr == NULL)
    {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        fclose(f);
        return NULL;
    }

    if(setjmp(png_jmpbuf(png_ptr)))
    {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(f);
        return NULL;
    }

    png_init_io(png_ptr, f);
    png_read_info(png_ptr, info_ptr);

    uint32_t width = png_get_image_width(png_ptr, info_ptr);
    uint32_t height = png_get_image_height(png_ptr, info_ptr);
    uint8_t color_type = png_get_color_type(png_ptr, info_ptr);
    uint8_t bit_depth = png_get_bit_depth(png_ptr, info_ptr);

    if(color_type == PNG_COLOR_TYPE_PALETTE)
        png_set_palette_to_rgb(png_ptr);
    if(color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
        png_set_expand_gray_1_2_4_to_8(png_ptr);
    if(png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
        png_set_tRNS_to_alpha(png_ptr);
    if(color_type == PNG_COLOR_TYPE_RGB ||
       color_type == PNG_COLOR_TYPE_GRAY ||
       color_type == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png_ptr, 0xFF, PNG_FILLER_AFTER);
    if(color_type == PNG_COLOR_TYPE_GRAY ||
       color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png_ptr);

    png_read_update_info(png_ptr, info_ptr);

    frame = (BGRA_FRAME *)malloc(sizeof(BGRA_FRAME));
    if(frame == NULL)
    {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(f);
        return NULL;
    }

    frame->width = width;
    frame->height = height;
    frame->bgra = (uint8_t *)malloc(width * height * 4);
    if(frame->bgra == NULL)
    {
        free(frame);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(f);
        return NULL;
    }

    row_ptrs[0] = (png_bytep)malloc(png_get_rowbytes(png_ptr, info_ptr));
    if(row_ptrs[0] == NULL)
    {
        free(frame->bgra);
        free(frame);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(f);
        return NULL;
    }

    for(uint32_t y = 0; y < height; y++)
    {
        png_read_row(png_ptr, row_ptrs[0], NULL);

        uint8_t *dst = frame->bgra + y * width * 4;
        png_bytep row = row_ptrs[0];

        for(uint32_t x = 0; x < width; x++)
        {
            dst[x * 4 + 0] = row[x * 4 + 2]; /* B */
            dst[x * 4 + 1] = row[x * 4 + 1]; /* G */
            dst[x * 4 + 2] = row[x * 4 + 0]; /* R */
            dst[x * 4 + 3] = row[x * 4 + 3]; /* A */
        }
    }

    free(row_ptrs[0]);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    fclose(f);

    return frame;
}


/* ================================================================
 * DEFLATE ENCODING (raw DEFLATE, no zlib header)
 *
 * Uses zlib's deflate with windowBits=-15 for raw DEFLATE output
 * compatible with the nebuloader's inflate_deflate() function.
 * Falls back to raw storage if compressed is larger.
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
 *
 * Grid-based approach:
 * 1. Divide frame into tiles of TILE_SIZE x TILE_SIZE
 * 2. Compare each tile between prev and curr frame
 * 3. Group adjacent dirty tiles into rectangles
 * ================================================================ */

typedef struct
{
    uint16_t x, y, w, h;
    uint8_t *pixels;    /* Pointer into curr frame's BGRA data */
    uint32_t pixel_count;
} DIRTY_RECT;


static uint32_t
detect_dirty_rects(
    const uint8_t *prev,
    const uint8_t *curr,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    DIRTY_RECT *rects,
    uint32_t max_rects
)
{
    uint32_t tiles_x = (width + tile_size - 1) / tile_size;
    uint32_t tiles_y = (height + tile_size - 1) / tile_size;
    uint32_t total_tiles = tiles_x * tiles_y;

    /* Track which tiles are dirty */
    uint8_t *dirty = (uint8_t *)calloc(total_tiles, 1);
    if(dirty == NULL)
        return 0;

    /* Compare tiles */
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

            int is_dirty = 0;
            for(uint32_t y = y0; y < y1 && !is_dirty; y++)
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
                        is_dirty = 1;
                        break;
                    }
                }
            }

            dirty[ty * tiles_x + tx] = is_dirty;
        }
    }

    /* Group dirty tiles into rectangles using greedy expansion */
    uint8_t *visited = (uint8_t *)calloc(total_tiles, 1);
    if(visited == NULL)
    {
        free(dirty);
        return 0;
    }

    uint32_t rect_count = 0;

    for(uint32_t ty = 0; ty < tiles_y && rect_count < max_rects; ty++)
    {
        for(uint32_t tx = 0; tx < tiles_x && rect_count < max_rects; tx++)
        {
            uint32_t idx = ty * tiles_x + tx;
            if(!dirty[idx] || visited[idx])
                continue;

            /* Found a dirty tile - grow rectangle */
            uint32_t rx0 = tx;
            uint32_t ry0 = ty;
            uint32_t rx1 = tx + 1;
            uint32_t ry1 = ty + 1;

            /* Expand right */
            while(rx1 < tiles_x)
            {
                int can_expand = 1;
                for(uint32_t y = ry0; y < ry1; y++)
                {
                    if(!dirty[y * tiles_x + rx1] || visited[y * tiles_x + rx1])
                    {
                        can_expand = 0;
                        break;
                    }
                }
                if(!can_expand) break;
                rx1++;
            }

            /* Expand down */
            while(ry1 < tiles_y)
            {
                int can_expand = 1;
                for(uint32_t x = rx0; x < rx1; x++)
                {
                    if(!dirty[ry1 * tiles_x + x] || visited[ry1 * tiles_x + x])
                    {
                        can_expand = 0;
                        break;
                    }
                }
                if(!can_expand) break;
                ry1++;
            }

            /* Mark tiles as visited */
            for(uint32_t y = ry0; y < ry1; y++)
                for(uint32_t x = rx0; x < rx1; x++)
                    visited[y * tiles_x + x] = 1;

            /* Convert tile coords to pixel coords */
            uint32_t px0 = rx0 * tile_size;
            uint32_t py0 = ry0 * tile_size;
            uint32_t px1 = rx1 * tile_size;
            uint32_t py1 = ry1 * tile_size;
            if(px1 > width) px1 = width;
            if(py1 > height) py1 = height;

            uint32_t rw = px1 - px0;
            uint32_t rh = py1 - py0;

            rects[rect_count].x = (uint16_t)px0;
            rects[rect_count].y = (uint16_t)py0;
            rects[rect_count].w = (uint16_t)rw;
            rects[rect_count].h = (uint16_t)rh;
            rects[rect_count].pixels = (uint8_t *)(uintptr_t)0; /* Set later */
            rects[rect_count].pixel_count = rw * rh;

            rect_count++;
        }
    }

    free(dirty);
    free(visited);

    return rect_count;
}


/* ================================================================
 * FRAME CACHE
 * ================================================================ */

static void
cache_init(NBA_CACHE *cache, const char *input_dir, int enabled)
{
    if(!enabled)
    {
        cache->cache_dir = NULL;
        cache->enabled = 0;
        return;
    }

    char path[1024];
    struct stat st;

    snprintf(path, sizeof(path), "%s/.nba_cache", input_dir);
    if(stat(path, &st) != 0)
        mkdir(path, 0755);

    cache->cache_dir = strdup(path);
    cache->enabled = 1;
}


static void
cache_free(NBA_CACHE *cache)
{
    if(cache->cache_dir)
        free(cache->cache_dir);
    cache->cache_dir = NULL;
    cache->enabled = 0;
}


static BGRA_FRAME *
cache_load_bgra(NBA_CACHE *cache, const char *name,
                uint32_t file_size, time_t mtime,
                uint32_t width, uint32_t height)
{
    if(!cache->enabled) return NULL;

    char path[1100];
    snprintf(path, sizeof(path), "%s/%s_%u_%ld.bgra",
             cache->cache_dir, name, file_size, (long)mtime);

    struct stat st;
    if(stat(path, &st) != 0) return NULL;
    if((uint32_t)st.st_size != width * height * 4) return NULL;

    FILE *f = fopen(path, "rb");
    if(!f) return NULL;

    BGRA_FRAME *frame = malloc(sizeof(BGRA_FRAME));
    if(!frame) { fclose(f); return NULL; }

    frame->width = width;
    frame->height = height;
    frame->bgra = malloc(width * height * 4);
    if(!frame->bgra) { free(frame); fclose(f); return NULL; }

    if(fread(frame->bgra, 1, width * height * 4, f) != width * height * 4)
    {
        free(frame->bgra);
        free(frame);
        fclose(f);
        return NULL;
    }

    fclose(f);
    return frame;
}


static void
cache_store_bgra(NBA_CACHE *cache, const char *name,
                 uint32_t file_size, time_t mtime, const BGRA_FRAME *frame)
{
    if(!cache->enabled || !frame) return;

    char path[1100];
    snprintf(path, sizeof(path), "%s/%s_%u_%ld.bgra",
             cache->cache_dir, name, file_size, (long)mtime);

    FILE *f = fopen(path, "wb");
    if(!f) return;

    fwrite(frame->bgra, 1, frame->width * frame->height * 4, f);
    fclose(f);
}


/* ================================================================
 * VALIDATE NBA FILE
 * ================================================================ */

static int
validate_nba(const uint8_t *data, uint32_t size)
{
    if(size < NBA_HEADER_SIZE)
    {
        printf("Validation FAILED: file too small\n");
        return 0;
    }

    const NBA_HEADER *hdr = (const NBA_HEADER *)data;

    if(hdr->magic != NBA_MAGIC)
    {
        printf("Validation FAILED: bad magic 0x%08X\n", hdr->magic);
        return 0;
    }

    if(hdr->version_major != NBA_VERSION_MAJOR)
    {
        printf("Validation FAILED: unsupported version %u.%u\n",
               hdr->version_major, hdr->version_minor);
        return 0;
    }

    if(hdr->width == 0 || hdr->height == 0 ||
       hdr->width > NBA_MAX_WIDTH || hdr->height > NBA_MAX_HEIGHT)
    {
        printf("Validation FAILED: invalid dimensions %ux%u\n",
               hdr->width, hdr->height);
        return 0;
    }

    if(hdr->total_size != size)
    {
        printf("Validation FAILED: size mismatch (header=%u, file=%u)\n",
               hdr->total_size, size);
        return 0;
    }

    if(hdr->index_offset < NBA_HEADER_SIZE ||
       hdr->data_offset <= hdr->index_offset)
    {
        printf("Validation FAILED: invalid offsets\n");
        return 0;
    }

    uint32_t index_size = hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    if(hdr->index_offset + index_size > hdr->data_offset)
    {
        printf("Validation FAILED: index extends beyond data\n");
        return 0;
    }

    /* Validate each frame's index entry */
    const uint8_t *idx = data + hdr->index_offset;
    for(uint32_t i = 0; i < hdr->frame_count; i++)
    {
        const NBA_INDEX_ENTRY *entry = (const NBA_INDEX_ENTRY *)(idx + i * NBA_INDEX_ENTRY_SIZE);

        if(entry->offset < hdr->data_offset || entry->offset >= size)
        {
            printf("Validation FAILED: frame %u has invalid offset %u\n", i, entry->offset);
            return 0;
        }

        if(entry->offset + entry->size > size)
        {
            printf("Validation FAILED: frame %u extends beyond file\n", i);
            return 0;
        }

        if(entry->rect_count > NBA_MAX_RECTS)
        {
            printf("Validation FAILED: frame %u has too many rects (%u)\n", i, entry->rect_count);
            return 0;
        }
    }

    printf("Validation PASSED: %s\n", "OK");
    printf("  Magic:     0x%08X\n", hdr->magic);
    printf("  Version:   %u.%u\n", hdr->version_major, hdr->version_minor);
    printf("  Dimensions: %ux%u\n", hdr->width, hdr->height);
    printf("  Frames:    %u\n", hdr->frame_count);
    printf("  FPS:       %u\n", hdr->fps);
    printf("  Size:      %u bytes\n", hdr->total_size);
    printf("  Compression: %s\n", hdr->compression == NBA_COMP_DEFLATE ? "DEFLATE" :
                                  hdr->compression == NBA_COMP_RLE ? "RLE" : "none");

    return 1;
}


/* ================================================================
 * PRINT INFO
 * ================================================================ */

static void
print_info(const char *path)
{
    size_t file_size;
    void *buffer = read_file(path, &file_size);
    if(buffer == NULL)
    {
        printf("Error: Cannot read file: %s\n", path);
        return;
    }

    const NBA_HEADER *hdr = (const NBA_HEADER *)buffer;

    if(hdr->magic != NBA_MAGIC)
    {
        printf("Error: Not a valid NBA v2 file (magic 0x%08X)\n", hdr->magic);
        free(buffer);
        return;
    }

    printf("NBA v2.0 File Information\n");
    printf("=========================\n");
    printf("File:        %s\n", path);
    printf("Magic:       0x%08X (NBA2)\n", hdr->magic);
    printf("Version:     %u.%u\n", hdr->version_major, hdr->version_minor);
    printf("Dimensions:  %ux%u\n", hdr->width, hdr->height);
    printf("Frames:      %u\n", hdr->frame_count);
    printf("FPS:         %u\n", hdr->fps);
    printf("Compression: %s\n", hdr->compression == NBA_COMP_DEFLATE ? "DEFLATE" :
                                  hdr->compression == NBA_COMP_RLE ? "RLE" : "none");
    printf("Keyframe interval: %u\n", hdr->keyframe_interval);
    printf("Total Size:  %u bytes\n", hdr->total_size);
    printf("Index Size:  %u bytes\n", hdr->frame_count * NBA_INDEX_ENTRY_SIZE);

    /* Analyze frames */
    const uint8_t *idx = (const uint8_t *)buffer + hdr->index_offset;
    uint32_t total_rects = 0;
    uint32_t total_frame_data = 0;
    uint32_t keyframe_count = 0;

    for(uint32_t i = 0; i < hdr->frame_count; i++)
    {
        const NBA_INDEX_ENTRY *entry = (const NBA_INDEX_ENTRY *)(idx + i * NBA_INDEX_ENTRY_SIZE);
        total_rects += entry->rect_count;
        total_frame_data += entry->size;
        if(entry->frame_type == NBA_FRAME_KEYFRAME)
            keyframe_count++;
    }

    printf("Keyframes:   %u\n", keyframe_count);
    printf("Avg rects:   %.1f per frame\n",
           hdr->frame_count > 0 ? (double)total_rects / hdr->frame_count : 0.0);
    printf("Avg frame:   %.1f bytes\n",
           hdr->frame_count > 0 ? (double)total_frame_data / hdr->frame_count : 0.0);

    free(buffer);
}


/* ================================================================
 * BUILD NBA v2.0
 * ================================================================ */

static int
build_nba(
    const char *input_dir,
    const char *output_path,
    int do_verify,
    uint32_t target_fps,
    int obfuscate,
    uint32_t keyframe_interval,
    uint32_t tile_size
)
{
    char meta_path[1024];
    char frame_dir[1024];
    NBA_METADATA meta;
    FRAME_INFO *frames = NULL;
    uint32_t frame_count = 0;

    snprintf(meta_path, sizeof(meta_path), "%s/metadata.ini", input_dir);
    snprintf(frame_dir, sizeof(frame_dir), "%s/frames", input_dir);

    if(!parse_metadata(meta_path, &meta))
        return 0;

    printf("Metadata: frame_count=%u fps=%u\n", meta.frame_count, meta.fps);

    frames = collect_frames(frame_dir, &frame_count);
    if(frames == NULL)
        return 0;

    printf("Found %u frames in %s\n", frame_count, frame_dir);

    if(frame_count != meta.frame_count)
    {
        printf("Warning: metadata says %u frames, found %u. Using actual count.\n",
               meta.frame_count, frame_count);
        meta.frame_count = frame_count;
    }

    /* Apply target fps: skip frames to reduce count */
    uint32_t frame_skip = 1;
    if(target_fps > 0 && meta.fps > target_fps)
    {
        frame_skip = meta.fps / target_fps;
        if(frame_skip < 1) frame_skip = 1;
        uint32_t new_count = (frame_count + frame_skip - 1) / frame_skip;
        printf("Target FPS: %u, skip=%u: %u -> %u frames\n",
               target_fps, frame_skip, frame_count, new_count);
        frame_count = new_count;
    }

    /* Decode first frame to get dimensions */
    BGRA_FRAME *first_frame = decode_png_to_bgra(frames[0].full_path);
    if(first_frame == NULL)
    {
        printf("Error: Failed to decode first frame\n");
        free_frames(frames, frame_count);
        return 0;
    }

    uint32_t img_w = first_frame->width;
    uint32_t img_h = first_frame->height;
    uint32_t raw_frame_size = img_w * img_h * 4;

    printf("Image: %ux%u, raw frame: %u bytes\n", img_w, img_h, raw_frame_size);

    if(img_w > NBA_MAX_WIDTH || img_h > NBA_MAX_HEIGHT)
    {
        printf("Error: Image too large (%ux%u, max %ux%u)\n",
               img_w, img_h, NBA_MAX_WIDTH, NBA_MAX_HEIGHT);
        free(first_frame->bgra);
        free(first_frame);
        free_frames(frames, frame_count);
        return 0;
    }

    /* Set up cache */
    NBA_CACHE cache;
    cache_init(&cache, input_dir, 1);

    /* Allocate working buffers */
    uint8_t *prev_bgra = (uint8_t *)malloc(raw_frame_size);
    uint8_t *curr_bgra = (uint8_t *)malloc(raw_frame_size);
    uint8_t *rle_buf = (uint8_t *)malloc(raw_frame_size + 64);
    uint8_t *rect_extract = (uint8_t *)malloc(raw_frame_size);
    DIRTY_RECT *dirty_rects = (DIRTY_RECT *)malloc(NBA_MAX_RECTS * sizeof(DIRTY_RECT));

    if(!prev_bgra || !curr_bgra || !rle_buf || !rect_extract || !dirty_rects)
    {
        printf("Error: Out of memory for working buffers\n");
        free(prev_bgra);
        free(curr_bgra);
        free(rle_buf);
        free(rect_extract);
        free(dirty_rects);
        free(first_frame->bgra);
        free(first_frame);
        free_frames(frames, frame_count);
        cache_free(&cache);
        return 0;
    }

    /* ===== PASS 1: Encode all frames, collect sizes ===== */

    printf("Encoding frames...\n");

    uint32_t *frame_sizes = (uint32_t *)malloc(frame_count * sizeof(uint32_t));
    uint8_t **frame_data = (uint8_t **)malloc(frame_count * sizeof(uint8_t *));
    uint16_t *frame_rect_counts = (uint16_t *)malloc(frame_count * sizeof(uint16_t));
    uint8_t *frame_types = (uint8_t *)malloc(frame_count);

    if(!frame_sizes || !frame_data || !frame_rect_counts || !frame_types)
    {
        printf("Error: Out of memory for frame arrays\n");
        free(prev_bgra);
        free(curr_bgra);
        free(rle_buf);
        free(rect_extract);
        free(dirty_rects);
        free(first_frame->bgra);
        free(first_frame);
        free_frames(frames, frame_count);
        cache_free(&cache);
        free(frame_sizes);
        free(frame_data);
        free(frame_rect_counts);
        free(frame_types);
        return 0;
    }

    uint32_t encoded_count = 0;
    uint32_t src_idx = 0;

    for(uint32_t f = 0; f < frame_count; f++)
    {
        /* Determine source frame index (accounting for skip) */
        if(f == 0)
            src_idx = 0;
        else
            src_idx = f * frame_skip;

        if(src_idx >= meta.frame_count)
            src_idx = meta.frame_count - 1;

        /* Decode current frame (with caching) */
        time_t mtime = get_file_mtime(frames[src_idx].full_path);
        BGRA_FRAME *bgra_frame = cache_load_bgra(&cache, frames[src_idx].name,
                                                  frames[src_idx].size, mtime,
                                                  img_w, img_h);
        if(bgra_frame == NULL)
        {
            bgra_frame = decode_png_to_bgra(frames[src_idx].full_path);
            if(bgra_frame == NULL)
            {
                printf("Error: Failed to decode frame %u (src %u)\n", f, src_idx);
                /* Fill remaining as copies of last good frame */
                frame_types[f] = NBA_FRAME_DELTA;
                frame_rect_counts[f] = 0;
                frame_sizes[f] = 2; /* Just rect_count=0 */
                frame_data[f] = (uint8_t *)malloc(2);
                if(frame_data[f])
                {
                    uint16_t zero = 0;
                    memcpy(frame_data[f], &zero, 2);
                }
                encoded_count++;
                continue;
            }
            cache_store_bgra(&cache, frames[src_idx].name, frames[src_idx].size,
                             mtime, bgra_frame);
        }

        memcpy(curr_bgra, bgra_frame->bgra, raw_frame_size);

        int is_keyframe = (f == 0) ||
                          (keyframe_interval > 0 && (f % keyframe_interval == 0));

        uint32_t rect_count = 0;
        uint32_t total_rle_size = 0;

        if(is_keyframe)
        {
            /* Keyframe: single rectangle covering the entire frame */
            uint32_t rle_size = deflate_encode(curr_bgra, img_w * img_h * 4,
                                               rle_buf, raw_frame_size + 64);
            if(rle_size == 0)
            {
                printf("Error: RLE encode failed on keyframe %u\n", f);
                free(bgra_frame->bgra);
                free(bgra_frame);
                continue;
            }

            /* Build frame payload: rect_count(2) + rect_header(12) + rle_data */
            uint32_t payload_size = 2 + NBA_RECT_HEADER_SIZE + rle_size;
            uint8_t *payload = (uint8_t *)malloc(payload_size);
            if(payload == NULL)
            {
                free(bgra_frame->bgra);
                free(bgra_frame);
                continue;
            }

            uint16_t rc = 1;
            memcpy(payload, &rc, 2);

            NBA_RECT_HEADER rh;
            rh.x = 0;
            rh.y = 0;
            rh.width = (uint16_t)img_w;
            rh.height = (uint16_t)img_h;
            rh.data_size = rle_size;
            memcpy(payload + 2, &rh, NBA_RECT_HEADER_SIZE);
            memcpy(payload + 2 + NBA_RECT_HEADER_SIZE, rle_buf, rle_size);

            frame_data[f] = payload;
            frame_sizes[f] = payload_size;
            frame_rect_counts[f] = 1;
            frame_types[f] = NBA_FRAME_KEYFRAME;
            total_rle_size = rle_size;
            rect_count = 1;
        }
        else
        {
            /* Delta frame: detect dirty rectangles */
            rect_count = detect_dirty_rects(prev_bgra, curr_bgra,
                                            img_w, img_h, tile_size,
                                            dirty_rects, NBA_MAX_RECTS);

            if(rect_count == 0)
            {
                /* No changes - store empty delta */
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
                memcpy(prev_bgra, curr_bgra, raw_frame_size);
                free(bgra_frame->bgra);
                free(bgra_frame);
                encoded_count++;
                if(encoded_count % 30 == 0 || encoded_count == frame_count)
                    printf("\r  Encoding %u/%u (%.1f%%) rects=%u   ",
                           encoded_count, frame_count,
                           (double)encoded_count / frame_count * 100.0, rect_count);
                fflush(stdout);
                continue;
            }

            /* Encode all rectangles */
            uint32_t payload_size = 2; /* rect_count */
            for(uint32_t r = 0; r < rect_count; r++)
                payload_size += NBA_RECT_HEADER_SIZE + dirty_rects[r].pixel_count * 4;

            uint8_t *payload = (uint8_t *)malloc(payload_size);
            if(payload == NULL)
            {
                free(bgra_frame->bgra);
                free(bgra_frame);
                continue;
            }

            uint16_t rc = (uint16_t)rect_count;
            memcpy(payload, &rc, 2);
            uint32_t pos = 2;

            for(uint32_t r = 0; r < rect_count; r++)
            {
                uint32_t raw_size = dirty_rects[r].pixel_count * 4;
                uint16_t rx = dirty_rects[r].x;
                uint16_t ry = dirty_rects[r].y;
                uint16_t rw = dirty_rects[r].w;
                uint16_t rh_h = dirty_rects[r].h;

                /* Extract rect pixels row-by-row into contiguous buffer.
                 * Frame buffer has 'img_w' pixels per row, but rect may
                 * only span 'rw' pixels starting at 'rx'. */
                for(uint16_t row = 0; row < rh_h; row++)
                {
                    const uint8_t *src_row = curr_bgra +
                        ((uint32_t)(ry + row) * img_w + rx) * 4;
                    memcpy(rect_extract + (uint32_t)row * rw * 4, src_row, (uint32_t)rw * 4);
                }

                uint32_t rle_size = deflate_encode(rect_extract, raw_size,
                                                    rle_buf, raw_frame_size + 64);
                if(rle_size == 0)
                {
                    printf("Error: Deflate encode failed on rect %u of frame %u\n", r, f);
                    rle_size = raw_size;
                    memcpy(rle_buf, rect_extract, raw_size);
                }

                /* Check if compressed is larger than raw */
                if(rle_size >= raw_size)
                {
                    rle_size = raw_size;
                    memcpy(rle_buf, rect_extract, raw_size);
                }

                NBA_RECT_HEADER rh;
                rh.x = rx;
                rh.y = ry;
                rh.width = rw;
                rh.height = rh_h;
                rh.data_size = rle_size;

                memcpy(payload + pos, &rh, NBA_RECT_HEADER_SIZE);
                pos += NBA_RECT_HEADER_SIZE;
                memcpy(payload + pos, rle_buf, rle_size);
                pos += rle_size;

                total_rle_size += rle_size;
            }

            frame_data[f] = payload;
            frame_sizes[f] = pos;
            frame_rect_counts[f] = (uint16_t)rect_count;
            frame_types[f] = NBA_FRAME_DELTA;
        }

        /* Save current as previous */
        memcpy(prev_bgra, curr_bgra, raw_frame_size);

        free(bgra_frame->bgra);
        free(bgra_frame);
        encoded_count++;

        if(encoded_count % 30 == 0 || encoded_count == frame_count)
            printf("\r  Encoding %u/%u (%.1f%%) rects=%u avg_rle=%u   ",
                   encoded_count, frame_count,
                   (double)encoded_count / frame_count * 100.0, rect_count,
                   rect_count > 0 ? total_rle_size / rect_count : 0);
        fflush(stdout);
    }

    printf("\n");

    frame_count = encoded_count;

    /* ===== Compute final sizes ===== */

    uint32_t index_size = frame_count * NBA_INDEX_ENTRY_SIZE;
    uint32_t data_offset = NBA_HEADER_SIZE + index_size;
    uint32_t total_frame_data = 0;

    for(uint32_t i = 0; i < frame_count; i++)
        total_frame_data += frame_sizes[i];

    uint32_t total_size = data_offset + total_frame_data;

    printf("Index: %u bytes\n", index_size);
    printf("Frame data: %u bytes\n", total_frame_data);
    printf("Total file: %u bytes\n", total_size);

    /* ===== Build file index ===== */

    uint8_t *index_block = (uint8_t *)malloc(index_size);
    if(index_block == NULL)
    {
        printf("Error: Out of memory for index\n");
        goto cleanup;
    }

    {
        uint32_t offset = data_offset;
        for(uint32_t i = 0; i < frame_count; i++)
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

    /* ===== Build header ===== */

    NBA_HEADER header;
    memset(&header, 0, sizeof(header));
    header.magic = NBA_MAGIC;
    header.version_major = NBA_VERSION_MAJOR;
    header.version_minor = NBA_VERSION_MINOR;
    header.width = (uint16_t)img_w;
    header.height = (uint16_t)img_h;
    header.frame_count = frame_count;
    header.fps = (target_fps > 0 && target_fps < meta.fps) ? (uint16_t)target_fps : (uint16_t)meta.fps;
    header.pixel_format = NBA_PIXFMT_BGRA8888;
    header.compression = NBA_COMP_DEFLATE;
    header.keyframe_interval = (uint16_t)keyframe_interval;
    header.index_offset = NBA_HEADER_SIZE;
    header.data_offset = data_offset;
    header.total_size = total_size;

    /* ===== Write output file ===== */

    FILE *out = fopen(output_path, "wb");
    if(out == NULL)
    {
        printf("Error: Cannot create output: %s\n", output_path);
        free(index_block);
        goto cleanup;
    }

    fwrite(&header, 1, sizeof(header), out);
    fwrite(index_block, 1, index_size, out);

    for(uint32_t i = 0; i < frame_count; i++)
    {
        fwrite(frame_data[i], 1, frame_sizes[i], out);
        if(i % 50 == 0 || i == frame_count - 1)
            printf("\r  Writing %u/%u frames   ", i + 1, frame_count);
        fflush(stdout);
    }
    printf("\n");

    fclose(out);
    free(index_block);

    printf("Written %s (%u bytes)\n", output_path, total_size);

    /* ===== Obfuscate if requested ===== */

    if(obfuscate)
    {
        FILE *f = fopen(output_path, "rb+");
        if(f == NULL)
        {
            printf("Error: Cannot reopen for obfuscation\n");
            goto cleanup;
        }

        fseek(f, 0, SEEK_END);
        long file_size = ftell(f);
        fseek(f, 0, SEEK_SET);

        uint8_t *buf = malloc((size_t)file_size);
        if(buf == NULL)
        {
            printf("Error: Cannot alloc for obfuscation\n");
            fclose(f);
            goto cleanup;
        }

        if(fread(buf, 1, (size_t)file_size, f) != (size_t)file_size)
        {
            printf("Error: Read failed for obfuscation\n");
            free(buf);
            fclose(f);
            goto cleanup;
        }

        static const uint8_t obf_key[32] = {
            0x4E, 0x65, 0x62, 0x75, 0x6C, 0x6F, 0x6E, 0x4F,
            0x53, 0x42, 0x6F, 0x6F, 0x74, 0x41, 0x6E, 0x69,
            0x6D, 0x4B, 0x65, 0x79, 0x32, 0x30, 0x32, 0x36,
            0x41, 0x45, 0x53, 0x32, 0x35, 0x36, 0x43, 0x42
        };

        for(long i = 0; i < file_size; i++)
            buf[i] ^= obf_key[i & 31] ^ (uint8_t)(i * 0x97);

        fseek(f, 0, SEEK_SET);
        fwrite(buf, 1, (size_t)file_size, f);
        fclose(f);
        free(buf);

        printf("Obfuscated %ld bytes\n", file_size);
    }

    /* ===== Verify if requested ===== */

    if(do_verify)
    {
        size_t vsize;
        void *vbuf = read_file(output_path, &vsize);
        if(vbuf)
        {
            validate_nba((const uint8_t *)vbuf, (uint32_t)vsize);
            free(vbuf);
        }
    }

cleanup:
    /* Free all frame data */
    for(uint32_t i = 0; i < frame_count; i++)
        free(frame_data[i]);
    free(frame_sizes);
    free(frame_data);
    free(frame_rect_counts);
    free(frame_types);
    free(prev_bgra);
    free(curr_bgra);
    free(rle_buf);
    free(rect_extract);
    free(dirty_rects);
    free_frames(frames, frame_count);
    cache_free(&cache);

    return 1;
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    const char *input_path = NULL;
    const char *output_path = NULL;
    int do_verify = 0;
    int do_info = 0;
    int do_help = 0;
    int do_obfuscate = 0;
    uint32_t target_fps = 0;
    uint32_t keyframe_interval = 60;
    uint32_t tile_size = NBA_TILE_SIZE;

    for(int i = 1; i < argc; i++)
    {
        if(strcmp(argv[i], "--help") == 0)
            do_help = 1;
        else if(strcmp(argv[i], "--verify") == 0)
            do_verify = 1;
        else if(strcmp(argv[i], "--info") == 0)
            do_info = 1;
        else if(strcmp(argv[i], "--obfuscate") == 0)
            do_obfuscate = 1;
        else if(strcmp(argv[i], "--target-fps") == 0 && i + 1 < argc)
            target_fps = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if(strcmp(argv[i], "--keyframe-interval") == 0 && i + 1 < argc)
            keyframe_interval = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if(strcmp(argv[i], "--tile-size") == 0 && i + 1 < argc)
            tile_size = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if(input_path == NULL)
            input_path = argv[i];
        else if(output_path == NULL)
            output_path = argv[i];
    }

    if(do_help)
    {
        print_usage(argv[0]);
        return 0;
    }

    if(do_info)
    {
        const char *path = input_path ? input_path : output_path;
        if(path)
            print_info(path);
        else
            printf("Error: --info requires a file path\n");
        return 0;
    }

    if(do_verify && input_path && output_path == NULL)
    {
        size_t vsize;
        void *vbuf = read_file(input_path, &vsize);
        if(vbuf)
        {
            int ok = validate_nba((const uint8_t *)vbuf, (uint32_t)vsize);
            free(vbuf);
            return ok ? 0 : 1;
        }
        return 1;
    }

    if(input_path == NULL || output_path == NULL)
    {
        print_usage(argv[0]);
        return 1;
    }

    if(keyframe_interval == 0)
        keyframe_interval = 60;

    return build_nba(input_path, output_path, do_verify, target_fps,
                     do_obfuscate, keyframe_interval, tile_size) ? 0 : 1;
}
