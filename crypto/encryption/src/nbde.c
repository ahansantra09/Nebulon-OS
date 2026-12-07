#include "nbde.h"
#include <string.h>

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint64_t get64(const uint8_t *p)
{
    uint64_t value = 0;
    unsigned int i;
    for (i = 0; i < 8; ++i) value |= (uint64_t)p[i] << (i * 8);
    return value;
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put64(uint8_t *p, uint64_t value)
{
    unsigned int i;
    for (i = 0; i < 8; ++i) p[i] = (uint8_t)(value >> (i * 8));
}

int neb_nbde_header_init(uint8_t header[NEB_NBDE_HEADER_SIZE],
                         uint16_t artifact_type,
                         const uint8_t device_id[16],
                         uint64_t payload_size)
{
    if (header == NULL || device_id == NULL ||
        (artifact_type != NEB_NBDE_TYPE_NBM &&
         artifact_type != NEB_NBDE_TYPE_EFI) ||
        payload_size < 80u ||
        payload_size > UINT64_MAX - NEB_NBDE_PREFIX_SIZE)
        return -1;

    memset(header, 0, NEB_NBDE_HEADER_SIZE);
    memcpy(header, NEB_NBDE_MAGIC, 4);
    put16(header + 4, NEB_NBDE_VERSION);
    put16(header + 6, NEB_NBDE_ALGORITHM_RSA3072_OAEP_SHA256);
    put16(header + 8, artifact_type);
    put16(header + 10, NEB_NBDE_HEADER_SIZE);
    memcpy(header + 12, device_id, 16);
    put16(header + 28, NEB_NBDE_WRAPPED_KEY_SIZE);
    put64(header + 32, payload_size);
    return 0;
}

int neb_nbde_header_validate(const uint8_t header[NEB_NBDE_HEADER_SIZE],
                             uint64_t total_size,
                             uint16_t expected_artifact_type)
{
    uint64_t payload_size;
    static const uint8_t zero[2] = {0, 0};
    static const uint8_t zero_tail[24] = {0};

    if (header == NULL ||
        (expected_artifact_type != NEB_NBDE_TYPE_NBM &&
         expected_artifact_type != NEB_NBDE_TYPE_EFI))
        return -1;
    if (memcmp(header, NEB_NBDE_MAGIC, 4) != 0 ||
        get16(header + 4) != NEB_NBDE_VERSION ||
        get16(header + 6) != NEB_NBDE_ALGORITHM_RSA3072_OAEP_SHA256 ||
        get16(header + 8) != expected_artifact_type ||
        get16(header + 10) != NEB_NBDE_HEADER_SIZE ||
        get16(header + 28) != NEB_NBDE_WRAPPED_KEY_SIZE ||
        memcmp(header + 30, zero, sizeof(zero)) != 0 ||
        memcmp(header + 40, zero_tail, sizeof(zero_tail)) != 0)
        return -1;

    payload_size = get64(header + 32);
    if (payload_size < 80u ||
        payload_size > UINT64_MAX - NEB_NBDE_PREFIX_SIZE ||
        total_size != NEB_NBDE_PREFIX_SIZE + payload_size)
        return -1;
    return 0;
}
