/*
 * nba_view.c - NBA Viewer implementation.
 *
 * Displays .nba boot animations in human-readable format.
 * The command-line surface (usage, option parsing) lives in cli.c;
 * this file owns the view formats and main().
 *
 * Views: default (layout + validation + signature status), --raw
 * (header + frame index dump), --json.
 *
 * The structural check is nba_validate() from libnba.a - the same
 * validator mknba --verify and nba-sign run.  The signature trailer
 * is only REPORTED here; nba-verify is the tool that checks it
 * against the trust anchor.
 */

#include "nba_view.h"
#include "toolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nba.h"
#include "neb_sign.h"     /* NEB_SIG_BLOCK trailer constants only */


/* ================================================================
 * FILE I/O
 * ================================================================ */

static void *
read_file(const char *path, size_t *size)
{
    FILE *f = NULL;
    long length = 0;
    void *buffer = NULL;

    f = fopen(path, "rb");
    if(f == NULL)
    {
        printf("Error: Cannot open file: %s\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    length = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(length <= 0)
    {
        printf("Error: File is empty: %s\n", path);
        fclose(f);
        return NULL;
    }

    buffer = malloc((size_t)length);
    if(buffer == NULL)
    {
        printf("Error: Out of memory\n");
        fclose(f);
        return NULL;
    }

    if(fread(buffer, 1, (size_t)length, f) != (size_t)length)
    {
        printf("Error: Failed to read file: %s\n", path);
        free(buffer);
        fclose(f);
        return NULL;
    }

    *size = (size_t)length;
    fclose(f);

    return buffer;
}


/* ================================================================
 * SHARED HELPERS
 * ================================================================ */

/*
 * The image is everything before a live NEB_SIG_BLOCK trailer; an
 * unsigned file is the whole buffer.  *signed_out receives 1 when a
 * marker-valid trailer sits at the very end.
 */
static size_t
image_length(const uint8_t *data, size_t size, int *signed_out)
{
    const NEB_SIG_BLOCK *blk;

    *signed_out = 0;

    if(size <= (size_t)NEB_SIG_BLOCK_SIZE)
    {
        return size;
    }

    blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

    if(blk->commit_marker == NEB_SIG_COMMIT_MARKER)
    {
        *signed_out = 1;
        return size - NEB_SIG_BLOCK_SIZE;
    }

    return size;
}


static const char *
compression_name(uint8_t compression)
{
    switch(compression)
    {
        case NBA_COMP_NONE:    return "none";
        case NBA_COMP_RLE:     return "RLE";
        case NBA_COMP_DEFLATE: return "DEFLATE";
        default:               return "unknown";
    }
}


static void
print_key_id(const uint8_t *key_id)
{
    int i;

    for(i = 0; i < 8; i++)
    {
        printf("%02x", key_id[i]);
    }
}


/*
 * Signature status, shared by the default and raw views.  Returns 1
 * when a marker-valid trailer is present.
 */
static int
print_signature(const uint8_t *data, size_t size)
{
    const NEB_SIG_BLOCK *blk;

    if(size <= (size_t)NEB_SIG_BLOCK_SIZE)
    {
        printf("Signed:      no - run nba-sign before deploying\n");
        return 0;
    }

    blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);

    if(blk->commit_marker != NEB_SIG_COMMIT_MARKER)
    {
        printf("Signed:      no - run nba-sign before deploying\n");
        return 0;
    }

    printf("Signed:      NEB_SIG_BLOCK key_id=");
    print_key_id(blk->key_id);
    printf("  alg=%s  keyver=%u  secver=%u  flags=0x%04X\n",
           (blk->algorithm == NEB_SIG_ALG_ED25519) ? "ed25519" : "other",
           (unsigned)blk->key_version,
           (unsigned)blk->security_version,
           (unsigned)blk->flags);
    printf("             ts=%llu  exp=%llu%s\n",
           (unsigned long long)blk->timestamp,
           (unsigned long long)blk->expiration,
           (blk->expiration == 0) ? " (no expiry)" : "");

    return 1;
}


/* ================================================================
 * VIEW FORMATS
 * ================================================================ */

static void
view_default(const uint8_t *data, size_t size, const char *path)
{
    const NBA_HEADER *hdr = (const NBA_HEADER *)data;
    const char *reason = NULL;
    size_t image;
    size_t index_bytes;
    int is_signed = 0;
    NBA_ERROR_CODE validation;

    image = image_length(data, size, &is_signed);

    printf("Nebulon Boot Animation\n");
    printf("======================\n");
    printf("File:        %s\n", path);
    printf("Format:      NBA%u.%u\n",
           hdr->version_major,
           hdr->version_minor);
    printf("Dimensions:  %ux%u\n", hdr->width, hdr->height);
    printf("Frames:      %u @ %u fps\n", hdr->frame_count, hdr->fps);
    printf("Compression: %s\n", compression_name(hdr->compression));
    printf("Keyframes:   every %u frames\n",
           (unsigned)hdr->keyframe_interval);

    index_bytes = (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    printf("Layout:      header %u + index %zu @0x%X + data @0x%X\n",
           (unsigned)NBA_HEADER_SIZE, index_bytes,
           (unsigned)hdr->index_offset,
           (unsigned)hdr->data_offset);
    printf("Image size:  %u bytes   file: %zu bytes%s\n",
           (unsigned)hdr->total_size, size,
           is_signed ? " (+ NEB_SIG_BLOCK 160)" : "");

    printf("\n");

    /*
     * Validate the image portion only - the trailer is not part of
     * the format.
     */
    validation = nba_validate(data, image, &reason);
    printf("Validate:    %s\n",
           (validation == NBA_SUCCESS)
               ? "OK"
               : (reason != NULL) ? reason : nba_error_string(validation));

    print_signature(data, size);
}


static void
view_raw(const uint8_t *data, size_t size)
{
    const NBA_HEADER *hdr = (const NBA_HEADER *)data;
    const uint8_t *idx;
    size_t image;
    size_t index_bytes;
    int is_signed = 0;
    uint32_t i;
    uint32_t keyframes = 0;
    uint32_t rects = 0;
    uint64_t payload = 0;
    int reserved_nonzero = 0;
    const char *reason = NULL;
    NBA_ERROR_CODE validation;

    image = image_length(data, size, &is_signed);

    printf("NBA Raw Layout\n");
    printf("===============\n\n");

    printf("HEADER (offset 0x0000, size %u)\n", NBA_HEADER_SIZE);
    printf("  magic:            0x%08X (\"NBA2\")\n", (unsigned)hdr->magic);
    printf("  version:          %u.%u\n",
           hdr->version_major, hdr->version_minor);
    printf("  width:            %u\n", hdr->width);
    printf("  height:           %u\n", hdr->height);
    printf("  frame_count:      %u\n", hdr->frame_count);
    printf("  fps:              %u\n", hdr->fps);
    printf("  pixel_format:     %u%s\n",
           hdr->pixel_format,
           (hdr->pixel_format == NBA_PIXFMT_BGRA8888) ? " (BGRA8888)" : "");
    printf("  compression:      %u (%s)\n",
           hdr->compression, compression_name(hdr->compression));
    printf("  keyframe_interval:%u\n", hdr->keyframe_interval);
    printf("  index_offset:     0x%08X\n", hdr->index_offset);
    printf("  data_offset:      0x%08X\n", hdr->data_offset);
    printf("  total_size:       %u\n", hdr->total_size);

    for(i = 0; i < sizeof(hdr->reserved); i++)
    {
        if(hdr->reserved[i] != 0)
        {
            reserved_nonzero = 1;
        }
    }
    printf("  reserved[14]:     %s\n",
           reserved_nonzero ? "NONZERO (must be zero)" : "zero");

    index_bytes = (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    idx = data + hdr->index_offset;

    printf("\nFRAME INDEX (offset 0x%08X, %zu entries)\n",
           hdr->index_offset, index_bytes / NBA_INDEX_ENTRY_SIZE);

    for(i = 0; i < hdr->frame_count; i++)
    {
        const NBA_INDEX_ENTRY *entry =
            (const NBA_INDEX_ENTRY *)(idx + (size_t)i * NBA_INDEX_ENTRY_SIZE);

        printf("  [%u] offset=%u size=%u type=%s rects=%u flags=0x%08X\n",
               i, entry->offset, entry->size,
               (entry->frame_type == NBA_FRAME_KEYFRAME) ? "K" : "D",
               entry->rect_count, entry->flags);

        if(entry->frame_type == NBA_FRAME_KEYFRAME)
        {
            keyframes++;
        }
        rects += entry->rect_count;
        payload += entry->size;
    }

    printf("\n  keyframes=%u deltas=%u rects=%u payload=%llu bytes\n",
           keyframes, hdr->frame_count - keyframes, rects,
           (unsigned long long)payload);

    if(is_signed)
    {
        printf("\nTRAILER (offset 0x%08zX, %d bytes)\n",
               size - (size_t)NEB_SIG_BLOCK_SIZE, NEB_SIG_BLOCK_SIZE);
    }

    printf("\nVALIDATION\n");
    validation = nba_validate(data, image, &reason);
    printf("  %s\n",
           (validation == NBA_SUCCESS)
               ? "OK"
               : (reason != NULL) ? reason : nba_error_string(validation));

    printf("\nSIGNATURE\n");
    print_signature(data, size);
}


/*
 * Minimal JSON string escape for file paths.
 */
static void
json_string(const char *s)
{
    putchar('"');

    for(; *s != '\0'; s++)
    {
        unsigned char c = (unsigned char)*s;

        if(c == '"' || c == '\\')
        {
            putchar('\\');
            putchar((int)c);
        }
        else if(c < 0x20)
        {
            printf("\\u%04x", c);
        }
        else
        {
            putchar((int)c);
        }
    }

    putchar('"');
}


static void
view_json(const uint8_t *data, size_t size, const char *path)
{
    const NBA_HEADER *hdr = (const NBA_HEADER *)data;
    const NEB_SIG_BLOCK *blk = NULL;
    const char *reason = NULL;
    size_t image;
    int is_signed = 0;
    int i;
    NBA_ERROR_CODE validation;

    image = image_length(data, size, &is_signed);

    if(is_signed)
    {
        blk = (const NEB_SIG_BLOCK *)(data + size - NEB_SIG_BLOCK_SIZE);
    }

    validation = nba_validate(data, image, &reason);

    printf("{\n  \"file\": ");
    json_string(path);
    printf(",\n");
    printf("  \"size\": %zu,\n", size);
    printf("  \"format\": \"NBA%u.%u\",\n",
           hdr->version_major, hdr->version_minor);
    printf("  \"width\": %u,\n", hdr->width);
    printf("  \"height\": %u,\n", hdr->height);
    printf("  \"frame_count\": %u,\n", hdr->frame_count);
    printf("  \"fps\": %u,\n", hdr->fps);
    printf("  \"pixel_format\": %u,\n", hdr->pixel_format);
    printf("  \"compression\": %u,\n", hdr->compression);
    printf("  \"keyframe_interval\": %u,\n", hdr->keyframe_interval);
    printf("  \"index_offset\": %u,\n", hdr->index_offset);
    printf("  \"data_offset\": %u,\n", hdr->data_offset);
    printf("  \"total_size\": %u,\n", hdr->total_size);
    printf("  \"validation\": \"%s\",\n",
           (validation == NBA_SUCCESS)
               ? "ok"
               : (reason != NULL) ? reason : nba_error_string(validation));
    printf("  \"signed\": %s,\n", (blk != NULL) ? "true" : "false");

    if(blk != NULL)
    {
        printf("  \"key_id\": \"");
        print_key_id(blk->key_id);
        printf("\",\n");
        printf("  \"key_version\": %u,\n", blk->key_version);
        printf("  \"security_version\": %u,\n", blk->security_version);
        printf("  \"algorithm\": %u,\n", blk->algorithm);
    }

    printf("  \"frames\": [\n");

    for(i = 0; i < (int)hdr->frame_count; i++)
    {
        const NBA_INDEX_ENTRY *entry = (const NBA_INDEX_ENTRY *)
            (data + hdr->index_offset + (size_t)i * NBA_INDEX_ENTRY_SIZE);

        printf("    {\"offset\": %u, \"size\": %u, \"type\": \"%s\", "
               "\"rects\": %u, \"flags\": %u}%s\n",
               entry->offset, entry->size,
               (entry->frame_type == NBA_FRAME_KEYFRAME) ? "K" : "D",
               entry->rect_count, entry->flags,
               (i + 1 < (int)hdr->frame_count) ? "," : "");
    }

    printf("  ]\n}\n");
}


/* ================================================================
 * MAIN
 * ================================================================ */

int
main(int argc, char *argv[])
{
    NBAVIEW_ARGS args;
    uint8_t *buffer = NULL;
    size_t file_size = 0;
    const char *reason = NULL;
    size_t image;
    int is_signed = 0;
    int parsed;
    NBA_ERROR_CODE result;

    parsed = nbaview_parse(argc, argv, &args);

    if(parsed == 1)
    {
        nbaview_usage(argv[0]);
        return 0;
    }

    if(parsed != 0)
    {
        nbaview_usage(argv[0]);
        return 1;
    }

    /* Read file */
    buffer = read_file(args.file, &file_size);
    if(buffer == NULL)
    {
        return 1;
    }

    /*
     * Structural gate: refuse to display what is not an NBA image.
     * Validate the image portion - a live NEB_SIG_BLOCK trailer is
     * not part of the format.
     */
    image = image_length(buffer, file_size, &is_signed);
    result = nba_validate(buffer, image, &reason);
    if(result != NBA_SUCCESS)
    {
        printf("Error: %s is not a valid NBA image: %s\n",
               args.file,
               (reason != NULL) ? reason : nba_error_string(result));
        free(buffer);
        return 1;
    }

    /* Display */
    if(args.raw)
    {
        view_raw(buffer, file_size);
    }
    else if(args.json)
    {
        view_json(buffer, file_size, args.file);
    }
    else
    {
        view_default(buffer, file_size, args.file);
    }

    free(buffer);

    return 0;
}
