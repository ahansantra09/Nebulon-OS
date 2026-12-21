/*
 * nba_manifest.h - Authenticated per-frame NBA manifest.
 *
 * Manifest v1 uses SHA-256 frame digests, v2 uses BLAKE2s-256, and v3 uses
 * BLAKE2b-256. All versions retain the SHA-256 structure digest and Ed25519
 * signature trailer.
 */
#ifndef NEBULON_NBA_MANIFEST_H
#define NEBULON_NBA_MANIFEST_H

#include <stdint.h>
#include <stddef.h>

#define NBA_MANIFEST_MAGIC          0x4D41424Eu /* "NBAM" */
#define NBA_MANIFEST_VERSION          3u
#define NBA_MANIFEST_VERSION_SHA256   1u
#define NBA_MANIFEST_VERSION_BLAKE2S  2u
#define NBA_MANIFEST_HEADER_SIZE    56u
#define NBA_MANIFEST_HASH_SIZE      32u
#define NBA_MANIFEST_MAX_FRAMES     65535u
#define NBA_MANIFEST_SIG_SIZE       160u

#pragma pack(push, 1)
typedef struct NBA_MANIFEST_HEADER {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint32_t frame_count;
    uint32_t image_size;
    uint32_t index_offset;
    uint32_t index_size;
    uint8_t structure_hash[32];
} NBA_MANIFEST_HEADER;
#pragma pack(pop)

_Static_assert(sizeof(NBA_MANIFEST_HEADER) == NBA_MANIFEST_HEADER_SIZE,
               "NBA manifest header layout changed");

int nba_manifest_size(uint32_t frame_count, size_t *size_out);
int nba_manifest_build(const uint8_t *image, size_t image_size,
                       uint8_t *manifest, size_t manifest_capacity);

/* Verify the signed header/index prefix without loading frame payloads. */
int nba_manifest_verify_index(const uint8_t *prefix, size_t prefix_size,
                              size_t image_size, const uint8_t *manifest,
                              size_t manifest_size);

/* Full-image host verifier: index verification plus complete structural check. */
int nba_manifest_verify_header(const uint8_t *image, size_t image_size,
                               const uint8_t *manifest,
                               size_t manifest_size);

/* Verify one frame payload already read from the NBA file. */
int nba_manifest_verify_frame_data(const uint8_t *manifest,
                                   size_t manifest_size,
                                   uint32_t frame_index,
                                   const uint8_t *frame_data,
                                   size_t frame_size);

/* Verify up to four consecutive frame payloads using the four-lane hash path. */
int nba_manifest_verify_frame_data_batch(
    const uint8_t *manifest, size_t manifest_size, uint32_t first_frame,
    const uint8_t *const frame_data[4], const size_t frame_sizes[4],
    uint32_t frame_count);

/* Verify one frame from a fully loaded image. */
int nba_manifest_verify_frame(const uint8_t *image, size_t image_size,
                              const uint8_t *manifest,
                              size_t manifest_size, uint32_t frame_index);

/* Authenticate up to four consecutive frames in one four-lane BLAKE2s pass. */
int nba_manifest_verify_frames(const uint8_t *image, size_t image_size,
                               const uint8_t *manifest, size_t manifest_size,
                               uint32_t first_frame, uint32_t frame_count);

#endif
