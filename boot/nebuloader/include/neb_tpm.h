#ifndef NEB_TPM_H
#define NEB_TPM_H

#include <efi.h>
#include <stdint.h>

/*
 * Read the encryption master key from TPM NV index 0x01800001.
 * The index must enforce a SHA-256 PCR 7 policy (POLICYREAD).
 * No software/embedded fallback is permitted.
 */
EFI_STATUS NebTpmReadEncryptionKey(uint8_t key[32], uint8_t salt[32]);

/* Unwrap one NBKM v1 keyfile using the device-resident RSA-3072 TPM key. */
EFI_STATUS NebTpmUnwrapDeviceKey(
    const uint8_t *wrapped_key,
    uint16_t wrapped_size,
    const uint8_t expected_device_id[16],
    uint8_t nbkm_keyfile[114]
);
typedef enum {
    NEB_TPM_ARTIFACT_STAGE2 = 1,
    NEB_TPM_ARTIFACT_NBM = 2,
    NEB_TPM_ARTIFACT_NBT = 3,
    NEB_TPM_ARTIFACT_NCFG = 4,
    NEB_TPM_ARTIFACT_NBA = 5
} NEB_TPM_ARTIFACT;

/* Each signed artifact family has its own monotonic TPM NV counter. */
EFI_STATUS NebTpmEnforceSecurityVersion(NEB_TPM_ARTIFACT artifact, uint16_t security_version);

/*
 * Measure an already-authenticated image into TPM PCR 4 using the
 * UEFI TCG2 protocol. Callers must verify its signature first.
 */
EFI_STATUS NebTpmMeasureVerifiedImage(
    const void *image,
    uint64_t image_size,
    const char *description
);

#endif
