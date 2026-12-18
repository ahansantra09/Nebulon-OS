#ifndef NEB_TPM_H
#define NEB_TPM_H

#include <efi.h>
#include <stdint.h>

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
    NEB_TPM_ARTIFACT_NBA = 5,
    NEB_TPM_ARTIFACT_NKRN = 6,
    NEB_TPM_ARTIFACT_NBDRV = 7,
    NEB_TPM_ARTIFACT_TRUST_POLICY = 8
} NEB_TPM_ARTIFACT;

/* TPM monotonic boot-attempt/success counters; failure count is attempts - successes. */
EFI_STATUS NebTpmGetBootFailureCount(uint32_t *failure_count);
EFI_STATUS NebTpmRecordBootAttempt(void);
EFI_STATUS NebTpmRecordBootSuccess(void);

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
