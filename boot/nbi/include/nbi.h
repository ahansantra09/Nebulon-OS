/* Nebulon Boot Image (NBI) format v1.0. */
#ifndef NEBULON_NBI_H
#define NEBULON_NBI_H
#include <stddef.h>
#include <stdint.h>
#define NBI_MAGIC 0x3149424Eu /* NBI1 */
#define NBI_VERSION_MAJOR 1
#define NBI_VERSION_MINOR 0
#define NBI_HEADER_SIZE 40u
#define NBI_MAX_WIDTH 16384u
#define NBI_MAX_HEIGHT 16384u
#define NBI_PIXFMT_BGRA8888 1u
#define NBI_PIXFMT_RGBA8888 2u
#define NBI_COMP_NONE 0u
#pragma pack(push, 1)
typedef struct NBI_HEADER {
    uint32_t magic;
    uint16_t version_major, version_minor;
    uint32_t width, height;
    uint16_t pixel_format, compression;
    uint32_t stride;
    uint32_t data_offset, data_size, total_size;
    uint32_t flags, reserved;
} NBI_HEADER;
#pragma pack(pop)
typedef enum NBI_ERROR {
    NBI_SUCCESS=0, NBI_ERR_PARAMETER, NBI_ERR_TRUNCATED, NBI_ERR_MAGIC,
    NBI_ERR_VERSION, NBI_ERR_DIMENSIONS, NBI_ERR_FORMAT, NBI_ERR_OFFSET,
    NBI_ERR_SIZE, NBI_ERR_OVERFLOW, NBI_ERR_RESERVED
} NBI_ERROR;
NBI_ERROR nbi_validate(const uint8_t *data, size_t size, const char **reason);
const char *nbi_error_string(NBI_ERROR error);
#endif
