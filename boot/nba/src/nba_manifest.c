/*
 * nba_manifest.c - Freestanding-safe per-frame manifest operations.
 */
#include "nba_manifest.h"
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
    if ((size_t)frame_count > (SIZE_MAX - NBA_MANIFEST_HEADER_SIZE) /
                              NBA_MANIFEST_HASH_SIZE)
        return -1;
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
        neb_sha256(image + entry->offset, entry->size,
                   manifest + NBA_MANIFEST_HEADER_SIZE +
                   (size_t)i * NBA_MANIFEST_HASH_SIZE);
    }
    return 0;
}

int
nba_manifest_verify_header(const uint8_t *image, size_t image_size,
                           const uint8_t *manifest, size_t manifest_size)
{
    const NBA_HEADER *hdr;
    const NBA_MANIFEST_HEADER *mh;
    uint8_t structure_hash[32];
    size_t body_size;
    const char *reason = NULL;

    if (image == NULL || manifest == NULL ||
        image_size < NBA_HEADER_SIZE ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;

    mh = (const NBA_MANIFEST_HEADER *)manifest;
    hdr = (const NBA_HEADER *)image;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        mh->version != NBA_MANIFEST_VERSION ||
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
        nba_validate(image, image_size, &reason) != NBA_SUCCESS)
        return -1;

    /* The manifest signature authenticates the manifest body and hashes. */
    if (neb_verify_nba(manifest, manifest_size) != NEB_VERIFY_OK)
        return -2;

    if (hdr->data_offset > image_size)
        return -1;
    neb_sha256(image, hdr->data_offset, structure_hash);
    if (memcmp(structure_hash, mh->structure_hash, sizeof(structure_hash)) != 0)
        return -3;
    return 0;
}

int
nba_manifest_verify_frame(const uint8_t *image, size_t image_size,
                          const uint8_t *manifest, size_t manifest_size,
                          uint32_t frame_index)
{
    const NBA_HEADER *hdr;
    const NBA_MANIFEST_HEADER *mh;
    const NBA_INDEX_ENTRY *index;
    uint8_t frame_hash[32];
    size_t body_size;

    if (image == NULL || manifest == NULL ||
        image_size < NBA_HEADER_SIZE ||
        manifest_size < NBA_MANIFEST_HEADER_SIZE + NBA_MANIFEST_SIG_SIZE)
        return -1;
    hdr = (const NBA_HEADER *)image;
    mh = (const NBA_MANIFEST_HEADER *)manifest;
    if (mh->magic != NBA_MANIFEST_MAGIC ||
        mh->version != NBA_MANIFEST_VERSION ||
        mh->header_size != NBA_MANIFEST_HEADER_SIZE ||
        nba_manifest_size(mh->frame_count, &body_size) != 0 ||
        manifest_size != body_size + NBA_MANIFEST_SIG_SIZE ||
        frame_index >= hdr->frame_count ||
        frame_index >= mh->frame_count ||
        mh->image_size != image_size)
        return -1;

    index = (const NBA_INDEX_ENTRY *)(image + hdr->index_offset);
    if (index[frame_index].offset > image_size ||
        index[frame_index].size > image_size - index[frame_index].offset)
        return -1;

    neb_sha256(image + index[frame_index].offset,
               index[frame_index].size, frame_hash);
    if (memcmp(frame_hash,
               manifest_hashes(manifest) +
                   (size_t)frame_index * NBA_MANIFEST_HASH_SIZE,
               sizeof(frame_hash)) != 0)
        return -2;
    return 0;
}
