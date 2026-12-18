#include "nbs.h"

const char *nbs_error_string(NBS_ERROR error)
{
    static const char *const messages[] = {
        "success",
        "invalid parameter",
        "truncated NBS header or samples",
        "invalid NBS1 magic",
        "unsupported NBS version",
        "unsupported audio codec",
        "sample rate outside supported range",
        "invalid channel count",
        "PCM alignment/byte rate mismatch",
        "invalid sample-data offset",
        "sample data/total size mismatch",
        "reserved fields must be zero"
    };

    return (unsigned)error < sizeof(messages) / sizeof(messages[0])
        ? messages[error]
        : "unknown NBS error";
}

NBS_ERROR nbs_validate(const uint8_t *data, size_t size, const char **why)
{
    const NBS_HEADER *header;
    uint32_t alignment;
    uint32_t byte_rate;

    if (why != NULL) {
        *why = NULL;
    }
    if (data == NULL) {
        if (why != NULL) {
            *why = "null input";
        }
        return NBS_ERR_PARAMETER;
    }
    if (size < NBS_HEADER_SIZE) {
        if (why != NULL) {
            *why = "file shorter than 40-byte header";
        }
        return NBS_ERR_TRUNCATED;
    }

    header = (const NBS_HEADER *)data;
    if (header->magic != NBS_MAGIC) {
        if (why != NULL) {
            *why = "expected NBS1 magic";
        }
        return NBS_ERR_MAGIC;
    }
    if (header->version_major != 1 || header->version_minor > 0) {
        if (why != NULL) {
            *why = "unsupported NBS version";
        }
        return NBS_ERR_VERSION;
    }
    if (header->codec != NBS_CODEC_PCM_S16LE || header->bits_per_sample != 16) {
        if (why != NULL) {
            *why = "v1 supports signed 16-bit little-endian PCM only";
        }
        return NBS_ERR_CODEC;
    }
    if (header->channels < 1 || header->channels > NBS_MAX_CHANNELS) {
        if (why != NULL) {
            *why = "channels must be mono or stereo";
        }
        return NBS_ERR_CHANNELS;
    }
    if (header->sample_rate < NBS_MIN_SAMPLE_RATE || header->sample_rate > NBS_MAX_SAMPLE_RATE) {
        if (why != NULL) {
            *why = "sample rate outside 8000..192000 Hz";
        }
        return NBS_ERR_RATE;
    }

    alignment = (uint32_t)header->channels * 2u;
    byte_rate = header->sample_rate * alignment;
    if (header->block_align != alignment || header->byte_rate != byte_rate) {
        if (why != NULL) {
            *why = "block_align or byte_rate mismatch";
        }
        return NBS_ERR_ALIGNMENT;
    }
    if (header->flags != 0 || header->reserved != 0) {
        if (why != NULL) {
            *why = "nonzero reserved field";
        }
        return NBS_ERR_RESERVED;
    }
    if (header->data_offset < NBS_HEADER_SIZE || header->data_offset > size) {
        if (why != NULL) {
            *why = "sample data offset outside file";
        }
        return NBS_ERR_OFFSET;
    }
    if (header->data_size == 0 || header->data_size % alignment != 0 ||
        header->total_size != size ||
        (uint64_t)header->data_offset + header->data_size != size) {
        if (why != NULL) {
            *why = "data_size must contain whole PCM frames and exactly match total_size";
        }
        return NBS_ERR_SIZE;
    }

    return NBS_SUCCESS;
}
