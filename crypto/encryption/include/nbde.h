#ifndef NEB_NBDE_H
#define NEB_NBDE_H

#include <stddef.h>
#include <stdint.h>

#define NEB_NBDE_MAGIC "NBDE"
#define NEB_NBDE_VERSION 1u
#define NEB_NBDE_ALGORITHM_RSA3072_OAEP_SHA256 1u
#define NEB_NBDE_HEADER_SIZE 64u
#define NEB_NBDE_WRAPPED_KEY_SIZE 384u
#define NEB_NBDE_PREFIX_SIZE (NEB_NBDE_HEADER_SIZE + NEB_NBDE_WRAPPED_KEY_SIZE)
#define NEB_NBDE_TYPE_NBM 1u
#define NEB_NBDE_TYPE_EFI 2u

/* Header bytes are explicitly encoded little-endian; no host packing ABI. */
int neb_nbde_header_init(uint8_t header[NEB_NBDE_HEADER_SIZE],
                         uint16_t artifact_type,
                         const uint8_t device_id[16],
                         uint64_t payload_size);
int neb_nbde_header_validate(const uint8_t header[NEB_NBDE_HEADER_SIZE],
                             uint64_t total_size,
                             uint16_t expected_artifact_type);

#endif
