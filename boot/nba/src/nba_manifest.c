/*
 * nba_manifest.c - Freestanding-safe per-frame manifest operations.
 */
#include "nba_manifest.h"
#include "nba_blake2s.h"
#include "nba_blake2b.h"
#include "nba.h"
#include "neb_verify.h"
#include <string.h>

extern void neb_sha256(const uint8_t *data, size_t len, uint8_t hash[32]);

static const uint8_t *
manifest_hashes(const uint8_t *manifest)
{
    return manifest + NBA_MANIFEST_HEADER_SIZE;
}

int
nba_manifest_size(uint32_t frame_count, size_t *size_out)
{
    size_t hashes_size;
    if (size_out == NULL || frame_count == 0 ||
        frame_count > NBA_MANIFEST_MAX_FRAMES)
        return -1;
    /* 65,535 * 32 + 56 fits even a 32-bit size_t. */
    hashes_size = (size_t)frame_count * NBA_MANIFEST_HASH_SIZE;
    *size_out = NBA_MANIFEST_HEADER_SIZE + hashes_size;
    return 0;
}

int
nba_manifest_build(const uint8_t *image, size_t image_size,
                   uint8_t *manifest, size_t manifest_capacity)
{
    const NBA_HEADER *hdr;
    const NBA_INDEX_ENTRY *index;
    NBA_MANIFEST_HEADER mh;
    const char *reason = NULL;
    size_t body_size;

    if (image == NULL || manifest == NULL || image_size < NBA_HEADER_SIZE)
        return -1;
    hdr = (const NBA_HEADER *)image;
    if (hdr->magic != NBA_MAGIC ||
        nba_validate(image, image_size, &reason) != NBA_SUCCESS ||
        nba_manifest_size(hdr->frame_count, &body_size) != 0 ||
        manifest_capacity < body_size ||
        hdr->index_offset > image_size ||
        (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE >
            image_size - hdr->index_offset)
        return -1;

    memset(&mh, 0, sizeof(mh));
    mh.magic = NBA_MANIFEST_MAGIC;
    /* New manifests use BLAKE2b-256. Runtime dispatch selects the
     * guarded AVX2 four-lane path when firmware-enabled state permits it;
     * older CPUs retain the baseline SSE2/scalar implementation. */
    mh.version = NBA_MANIFEST_VERSION;
    mh.header_size = NBA_MANIFEST_HEADER_SIZE;
    mh.frame_count = hdr->frame_count;
    mh.image_size = (uint32_t)image_size;
    mh.index_offset = hdr->index_offset;
    mh.index_size = hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    neb_sha256(image, hdr->data_offset, mh.structure_hash);
    memcpy(manifest, &mh, sizeof(mh));

    index = (const NBA_INDEX_ENTRY *)(image + hdr->index_offset);
    for (uint32_t i = 0; i < hdr->frame_count; ++i) {
        const NBA_INDEX_ENTRY *entry = &index[i];
        nba_blake2b_256(image + entry->offset, entry->size,
                        manifest + NBA_MANIFEST_HEADER_SIZE +
                        (size_t)i * NBA_MANIFEST_HASH_SIZE);
    }
    return 0;
}

int
nba_manifest_verify_index(const uint8_t *prefix, size_t prefix_size,
                          size_t image_size, const uint8_t *manifest,
                          size_t manifest_size)
{
    const NBA_HEADER *hdr;
    const NBA_MANIFEST_HEADER *mh;
    const NBA_INDEX_ENTRY *index;
    uint8_t structure_hash[32];
    size_t body_size;

    if (prefix == NULL || manifest == NULL ||
        prefix_size < NBA_HEADER_SIZE || prefix_size > image_size ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;

    mh = (const NBA_MANIFEST_HEADER *)manifest;
    hdr = (const NBA_HEADER *)prefix;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        (mh->version != NBA_MANIFEST_VERSION &&
         mh->version != NBA_MANIFEST_VERSION_SHA256 &&
         mh->version != NBA_MANIFEST_VERSION_BLAKE2S) ||
        mh->header_size != NBA_MANIFEST_HEADER_SIZE ||
        mh->frame_count == 0 ||
        mh->frame_count > NBA_MANIFEST_MAX_FRAMES ||
        nba_manifest_size(mh->frame_count, &body_size) != 0 ||
        manifest_size != body_size + NBA_MANIFEST_SIG_SIZE ||
        mh->image_size != image_size ||
        mh->frame_count != hdr->frame_count ||
        mh->index_offset != hdr->index_offset ||
        mh->index_size != hdr->frame_count * NBA_INDEX_ENTRY_SIZE ||
        hdr->magic != NBA_MAGIC ||
        hdr->version_major != NBA_VERSION_MAJOR ||
        hdr->total_size != image_size ||
        hdr->width == 0 || hdr->height == 0 ||
        hdr->width > NBA_MAX_WIDTH || hdr->height > NBA_MAX_HEIGHT ||
        hdr->data_offset != prefix_size ||
        hdr->index_offset < NBA_HEADER_SIZE ||
        hdr->data_offset <= hdr->index_offset)
        return -1;

    /* Authenticate the manifest before walking any untrusted index entries. */
    if (neb_verify_nba(manifest, manifest_size) != NEB_VERIFY_OK)
        return -2;

    neb_sha256(prefix, prefix_size, structure_hash);
    if (memcmp(structure_hash, mh->structure_hash, sizeof(structure_hash)) != 0)
        return -3;

    if ((size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE >
        prefix_size - hdr->index_offset)
        return -1;

    index = (const NBA_INDEX_ENTRY *)(prefix + hdr->index_offset);
    for (uint32_t i = 0; i < hdr->frame_count; ++i) {
        const NBA_INDEX_ENTRY *entry = &index[i];
        if (entry->offset < hdr->data_offset ||
            entry->offset >= image_size ||
            entry->size < 2 ||
            (size_t)entry->offset + (size_t)entry->size > image_size ||
            entry->rect_count > NBA_MAX_RECTS)
            return -1;
    }
    return 0;
}

int
nba_manifest_verify_header(const uint8_t *image, size_t image_size,
                           const uint8_t *manifest, size_t manifest_size)
{
    const NBA_HEADER *hdr;
    const char *reason = NULL;

    if (image == NULL || image_size < NBA_HEADER_SIZE)
        return -1;
    hdr = (const NBA_HEADER *)image;
    if (hdr->data_offset > image_size ||
        nba_manifest_verify_index(image, hdr->data_offset, image_size,
                                  manifest, manifest_size) != 0)
        return -1;
    if (nba_validate(image, image_size, &reason) != NBA_SUCCESS)
        return -1;
    return 0;
}

int
nba_manifest_verify_frame_data(const uint8_t *manifest,
                               size_t manifest_size,
                               uint32_t frame_index,
                               const uint8_t *frame_data,
                               size_t frame_size)
{
    const NBA_MANIFEST_HEADER *mh;
    uint8_t frame_hash[32];
    size_t body_size;

    if (manifest == NULL || frame_data == NULL ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;
    mh = (const NBA_MANIFEST_HEADER *)manifest;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        (mh->version != NBA_MANIFEST_VERSION &&
         mh->version != NBA_MANIFEST_VERSION_SHA256 &&
         mh->version != NBA_MANIFEST_VERSION_BLAKE2S) ||
        mh->header_size != NBA_MANIFEST_HEADER_SIZE ||
        nba_manifest_size(mh->frame_count, &body_size) != 0 ||
        manifest_size != body_size + NBA_MANIFEST_SIG_SIZE ||
        frame_index >= mh->frame_count)
        return -1;

    if (mh->version == NBA_MANIFEST_VERSION_SHA256)
        neb_sha256(frame_data, frame_size, frame_hash);
    else if (mh->version == NBA_MANIFEST_VERSION_BLAKE2S)
        nba_blake2s_256(frame_data, frame_size, frame_hash);
    else
        nba_blake2b_256(frame_data, frame_size, frame_hash);

    if (memcmp(frame_hash,
               manifest_hashes(manifest) +
                   (size_t)frame_index * NBA_MANIFEST_HASH_SIZE,
               sizeof(frame_hash)) != 0)
        return -2;
    return 0;
}

int
nba_manifest_verify_frame_data_batch(
    const uint8_t *manifest, size_t manifest_size, uint32_t first_frame,
    const uint8_t *const frame_data[4], const size_t frame_sizes[4],
    uint32_t frame_count)
{
    const NBA_MANIFEST_HEADER *mh;
    uint8_t frame_hashes[4][NBA_MANIFEST_HASH_SIZE];
    size_t body_size;

    if (manifest == NULL || frame_data == NULL || frame_sizes == NULL ||
        frame_count == 0 || frame_count > 4 ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;

    mh = (const NBA_MANIFEST_HEADER *)manifest;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        (mh->version != NBA_MANIFEST_VERSION &&
         mh->version != NBA_MANIFEST_VERSION_SHA256 &&
         mh->version != NBA_MANIFEST_VERSION_BLAKE2S) ||
        mh->header_size != NBA_MANIFEST_HEADER_SIZE ||
        nba_manifest_size(mh->frame_count, &body_size) != 0 ||
        manifest_size != body_size + NBA_MANIFEST_SIG_SIZE ||
        first_frame >= mh->frame_count ||
        frame_count > mh->frame_count - first_frame)
        return -1;

    for (uint32_t i = 0; i < frame_count; ++i) {
        if (frame_data[i] == NULL || frame_sizes[i] < 2)
            return -1;
    }

    /* v1 SHA-256 remains scalar; v2/v3 use their matching multi-buffer hash. */
    if (mh->version == NBA_MANIFEST_VERSION_SHA256) {
        for (uint32_t i = 0; i < frame_count; ++i) {
            if (nba_manifest_verify_frame_data(
                    manifest, manifest_size, first_frame + i,
                    frame_data[i], frame_sizes[i]) != 0)
                return -2;
        }
        return 0;
    }

    if (mh->version == NBA_MANIFEST_VERSION_BLAKE2S) {
        if (nba_blake2s_256x4(frame_data, frame_sizes, frame_hashes) != 0)
            return -1;
    } else if (nba_blake2b_256x4(frame_data, frame_sizes, frame_hashes) != 0) {
        return -1;
    }

    const uint8_t *expected = manifest_hashes(manifest) +
        (size_t)first_frame * NBA_MANIFEST_HASH_SIZE;
    for (uint32_t i = 0; i < frame_count; ++i) {
        if (memcmp(frame_hashes[i],
                   expected + (size_t)i * NBA_MANIFEST_HASH_SIZE,
                   NBA_MANIFEST_HASH_SIZE) != 0) {
            memset(frame_hashes, 0, sizeof(frame_hashes));
            return -2;
        }
    }

    memset(frame_hashes, 0, sizeof(frame_hashes));
    return 0;
}

int
nba_manifest_verify_frame(const uint8_t *image, size_t image_size,
                          const uint8_t *manifest, size_t manifest_size,
                          uint32_t frame_index)
{
    const NBA_HEADER *hdr;
    const NBA_INDEX_ENTRY *index;

    if (image == NULL || manifest == NULL || image_size < NBA_HEADER_SIZE)
        return -1;
    hdr = (const NBA_HEADER *)image;
    if (frame_index >= hdr->frame_count ||
        hdr->index_offset > image_size ||
        (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE >
            image_size - hdr->index_offset)
        return -1;
    index = (const NBA_INDEX_ENTRY *)(image + hdr->index_offset);
    if (index[frame_index].offset > image_size ||
        index[frame_index].size > image_size - index[frame_index].offset)
        return -1;
    return nba_manifest_verify_frame_data(
        manifest, manifest_size, frame_index,
        image + index[frame_index].offset, index[frame_index].size);
}


int
nba_manifest_verify_frames(const uint8_t *image, size_t image_size,
                           const uint8_t *manifest, size_t manifest_size,
                           uint32_t first_frame, uint32_t frame_count)
{
    const NBA_HEADER *hdr;
    const NBA_MANIFEST_HEADER *mh;
    const NBA_INDEX_ENTRY *index;
    const uint8_t *frame_data[4] = { NULL, NULL, NULL, NULL };
    size_t frame_sizes[4] = { 0, 0, 0, 0 };
    uint8_t frame_hashes[4][NBA_MANIFEST_HASH_SIZE];
    size_t body_size;

    if (image == NULL || manifest == NULL || frame_count == 0 ||
        frame_count > 4 || image_size < NBA_HEADER_SIZE ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;

    hdr = (const NBA_HEADER *)image;
    mh = (const NBA_MANIFEST_HEADER *)manifest;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        (mh->version != NBA_MANIFEST_VERSION &&
         mh->version != NBA_MANIFEST_VERSION_SHA256 &&
         mh->version != NBA_MANIFEST_VERSION_BLAKE2S) ||
        mh->header_size != NBA_MANIFEST_HEADER_SIZE ||
        nba_manifest_size(mh->frame_count, &body_size) != 0 ||
        manifest_size != body_size + NBA_MANIFEST_SIG_SIZE ||
        mh->frame_count != hdr->frame_count ||
        mh->image_size != image_size ||
        first_frame >= hdr->frame_count ||
        frame_count > hdr->frame_count - first_frame ||
        hdr->index_offset > image_size ||
        (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE >
            image_size - hdr->index_offset)
        return -1;

    /* v1 retains scalar SHA-256; v2/v3 use their matching multi-buffer hash. */
    if (mh->version == NBA_MANIFEST_VERSION_SHA256) {
        for (uint32_t i = 0; i < frame_count; ++i) {
            if (nba_manifest_verify_frame(image, image_size, manifest,
                                          manifest_size, first_frame + i) != 0)
                return -2;
        }
        return 0;
    }

    index = (const NBA_INDEX_ENTRY *)(image + hdr->index_offset);
    for (uint32_t i = 0; i < frame_count; ++i) {
        const NBA_INDEX_ENTRY *entry = &index[first_frame + i];
        if (entry->offset > image_size || entry->size < 2 ||
            entry->size > image_size - entry->offset)
            return -1;
        frame_data[i] = image + entry->offset;
        frame_sizes[i] = entry->size;
    }

    if (mh->version == NBA_MANIFEST_VERSION_BLAKE2S) {
        if (nba_blake2s_256x4(frame_data, frame_sizes, frame_hashes) != 0)
            return -1;
    } else if (nba_blake2b_256x4(frame_data, frame_sizes, frame_hashes) != 0) {
        return -1;
    }

    const uint8_t *expected = manifest_hashes(manifest) +
        (size_t)first_frame * NBA_MANIFEST_HASH_SIZE;
    for (uint32_t i = 0; i < frame_count; ++i) {
        if (memcmp(frame_hashes[i],
                   expected + (size_t)i * NBA_MANIFEST_HASH_SIZE,
                   NBA_MANIFEST_HASH_SIZE) != 0)
            return -2;
    }
    memset(frame_hashes, 0, sizeof(frame_hashes));
    return 0;
}
