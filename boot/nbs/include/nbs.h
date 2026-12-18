/* Nebulon Boot Sound (NBS) format v1.0. */
#ifndef NEBULON_NBS_H
#define NEBULON_NBS_H
#include <stddef.h>
#include <stdint.h>
#define NBS_MAGIC 0x3153424Eu /* NBS1 */
#define NBS_VERSION_MAJOR 1
#define NBS_VERSION_MINOR 0
#define NBS_HEADER_SIZE 40u
#define NBS_CODEC_PCM_S16LE 1u
#define NBS_MAX_CHANNELS 2u
#define NBS_MIN_SAMPLE_RATE 8000u
#define NBS_MAX_SAMPLE_RATE 192000u
#pragma pack(push,1)
typedef struct NBS_HEADER {
 uint32_t magic;
 uint16_t version_major,version_minor;
 uint16_t codec,channels;
 uint32_t sample_rate;
 uint16_t bits_per_sample,block_align;
 uint32_t byte_rate,data_offset,data_size,total_size;
 uint32_t flags,reserved;
} NBS_HEADER;
#pragma pack(pop)
typedef enum NBS_ERROR {NBS_SUCCESS=0,NBS_ERR_PARAMETER,NBS_ERR_TRUNCATED,NBS_ERR_MAGIC,NBS_ERR_VERSION,NBS_ERR_CODEC,NBS_ERR_RATE,NBS_ERR_CHANNELS,NBS_ERR_ALIGNMENT,NBS_ERR_OFFSET,NBS_ERR_SIZE,NBS_ERR_RESERVED} NBS_ERROR;
NBS_ERROR nbs_validate(const uint8_t *data,size_t size,const char **reason);
const char *nbs_error_string(NBS_ERROR error);
#endif
