/*
 * nba_manifest.h - Authenticated per-frame NBA manifest.
 *
 * The signed manifest authenticates the NBA structure and each frame
 * independently. It permits first-frame authentication without hashing
 * the complete animation before playback. NBA v2 bytes and renderer stay
 * unchanged; legacy whole-file signatures remain supported.
 */
#ifndef NEBULON_NBA_MANIFEST_H
#define NEBULON_NBA_MANIFEST_H

#include <stdint.h>
#include <stddef.h>

#define NBA_MANIFEST_MAGIC       0x4D41424Eu /* "NBAM" */
#define NBA_MANIFEST_VERSION     2u
#define NBA_MANIFEST_VERSION_SHA256 1u
#define NBA_MANIFEST_HEADER_SIZE 56u
#define NBA_MANIFEST_HASH_SIZE   32u
#define NBA_MANIFEST_MAX_FRAMES  65535u
#define NBA_MANIFEST_SIG_SIZE    160u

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

/* Size of the unsigned manifest body (signature trailer excluded). */
int nba_manifest_size(uint32_t frame_count, size_t *size_out);

/* Build the unsigned manifest body into caller-owned storage. */
int nba_manifest_build(const uint8_t *image, size_t image_size,
                       uint8_t *manifest, size_t manifest_capacity);

/* Verify signed manifest, its image binding, and NBA structural validity.
 * The manifest includes the standard 160-byte NBA Ed25519 signature. */
int nba_manifest_verify_header(const uint8_t *image, size_t image_size,
                               const uint8_t *manifest,
                               size_t manifest_size);

/* Verify one frame immediately before it is decoded/displayed. */
int nba_manifest_verify_frame(const uint8_t *image, size_t image_size,
                              const uint8_t *manifest,
                              size_t manifest_size, uint32_t frame_index);

#endif
