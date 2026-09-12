/*
 * neb_tpm_tcg.h - Minimal TPM 2.0 TCG Command Interface
 *
 * Provides basic TPM 2.0 operations for UEFI boot:
 * - TPM2_Startup
 * - TPM2_PCR_Extend
 * - TPM2_PCR_Read
 * - TPM2_NV_Read / TPM2_NV_Write
 *
 * Uses TCG 2.0 command protocol over TPM TIS (TPM Interface Specification).
 * No stdlib beyond stdint/stddef/string.
 *
 * Nebulon Security Module v7.0
 */

#ifndef NEB_TPM_TCG_H
#define NEB_TPM_TCM_H

#include <stdint.h>
#include <stddef.h>

/* TPM 2.0 return codes */
#define TPM_RC_SUCCESS          0x000
#define TPM_RC_BAD_PARAM        0x021
#define TPM_RC_SEQUENCE         0x03B
#define TPM_RC_DISABLED         0x050
#define TPM_RC_COMMAND_CODE     0x043
#define TPM_RC_PARAMETER_NULL   0x052
#define TPM_RC_TIMEOUT          0x100

/* TPM TIS register offsets */
#define TPM_TIS_REG_ACCESS         0x00
#define TPM_TIS_REG_INT_ENABLE     0x08
#define TPM_TIS_REG_INT_STATUS     0x10
#define TPM_TIS_REG_INT_CAPABILITY 0x14
#define TPM_TIS_REG_STATUS         0x18
#define TPM_TIS_REG_BURST_COUNT    0x19
#define TPM_TIS_REG_DATA_FIFO      0x1F
#define TPM_TIS_REG_VID            0x0F00
#define TPM_TIS_REG_DID            0x0F04

/* TPM TIS access bits */
#define TPM_TIS_ACCESS_REQUEST_USE     (1 << 1)
#define TPM_TIS_ACCESS_REQUEST_SEIZE   (1 << 2)
#define TPM_TIS_ACCESS_RELINQUISH      (1 << 3)
#define TPM_TIS_ACCESS_SEIZE_VALID     (1 << 4)
#define TPM_TIS_ACCESS_SEIZED          (1 << 5)
#define TPM_TIS_ACCESS_ESTABLISHMENT   (1 << 7)

/* TPM TIS status bits */
#define TPM_TIS_STATUS_VALID       (1 << 7)
#define TPM_TIS_STATUS_COMMAND_READY (1 << 6)
#define TPM_TIS_STATUS_EXPECT      (1 << 5)
#define TPM_TIS_STATUS_DATA_AVAIL  (1 << 4)
#define TPM_TIS_STATUS_GO          (0)

/* TPM locality */
#define TPM_LOCALITY_0     0
#define TPM_LOCALITY_4     4

/* Maximum command/response size */
#define TPM_MAX_CMD_SIZE   4096
#define TPM_MAX_RSP_SIZE   4096

/* TPM algorithm IDs */
#define TPM_ALG_SHA256     0x000B
#define TPM_ALG_SHA384     0x000C
#define TPM_ALG_SM3_256    0x0012

/* Hash sizes */
#define TPM_SHA256_DIGEST_SIZE  32
#define TPM_SHA384_DIGEST_SIZE  48

/*
 * TPM 2.0 command header (TCG TPM 2.0 Part 2, Section 6.3).
 */
#pragma pack(push, 1)
typedef struct {
    uint16_t  tag;          /* TPM_ST_COMMANDS or TPM_ST_NO_SESSIONS */
    uint32_t  size;         /* Total command size (including header) */
    uint32_t  code;         /* Command code (CC_PCR_Extend, etc.) */
} TPM2_CMD_HEADER;

typedef struct {
    uint16_t  tag;          /* TPM_ST_RESPONSE */
    uint32_t  size;         /* Total response size */
    uint32_t  code;         /* Response code (RC_SUCCESS or error) */
} TPM2_RSP_HEADER;
#pragma pack(pop)

/*
 * TPM context (opaque to callers).
 */
typedef struct {
    uint32_t  tis_base;     /* TIS MMIO base address */
    uint8_t   locality;     /* Current locality (0 or 4) */
    uint8_t   initialized;  /* 1 if TPM is ready */
    uint8_t   pcr_count;    /* Number of PCR registers */
} NEB_TPM_CTX;

/*
 * Initialize TPM context.
 * base_addr: TIS MMIO base address (e.g., 0xFED40000 for QEMU)
 * locality: TPM locality (0 or 4)
 */
void neb_tpm_tcg_init(NEB_TPM_CTX *ctx, uint32_t base_addr, uint8_t locality);

/*
 * TPM2_Startup. Must be called first after power-on.
 * startup_type: TPM_SU_CLEAR (0) or TPM_SU_STATE (1)
 * Returns TPM_RC_SUCCESS on success.
 */
uint32_t neb_tpm_startup(NEB_TPM_CTX *ctx, uint16_t startup_type);

/*
 * Extend a PCR with new data.
 * pcr_index: PCR register index (0-23)
 * digest: hash to extend (32 bytes for SHA-256)
 * digest_size: 32 for SHA-256
 * Returns TPM_RC_SUCCESS on success.
 */
uint32_t neb_tpm_pcr_extend(NEB_TPM_CTX *ctx, uint32_t pcr_index,
                            const uint8_t *digest, size_t digest_size);

/*
 * Read a PCR value.
 * pcr_index: PCR register index
 * out_digest: output buffer (must be >= digest_size)
 * digest_size: 32 for SHA-256
 * Returns TPM_RC_SUCCESS on success.
 */
uint32_t neb_tpm_pcr_read(NEB_TPM_CTX *ctx, uint32_t pcr_index,
                          uint8_t *out_digest, size_t digest_size);

/*
 * Write data to an NV index.
 * nv_index: NV storage index
 * data: data to write
 * data_size: size of data
 * Returns TPM_RC_SUCCESS on success.
 */
uint32_t neb_tpm_nv_write(NEB_TPM_CTX *ctx, uint32_t nv_index,
                          const uint8_t *data, size_t data_size);

/*
 * Read data from an NV index.
 * nv_index: NV storage index
 * out_data: output buffer
 * out_size: on input, size of buffer; on output, actual bytes read
 * Returns TPM_RC_SUCCESS on success.
 */
uint32_t neb_tpm_nv_read(NEB_TPM_CTX *ctx, uint32_t nv_index,
                         uint8_t *out_data, size_t *out_size);

#endif /* NEB_TPM_TCG_H */
