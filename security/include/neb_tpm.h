/*
 * neb_tpm.h - Nebulon TPM 2.0 Interface
 *
 * Provides TPM 2.0 operations through a pluggable backend:
 *   - UEFI backend: uses EFI_TCG2_PROTOCOL for real TPM hardware
 *   - Kernel backend: kernel registers its own TPM driver via neb_tpm_register_backend()
 *   - Null backend: returns errors (for environments without TPM)
 *
 * Nebulon Security Module v1.0
 */

#ifndef NEBULON_TPM_H
#define NEBULON_TPM_H

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 * Constants
 * ================================================================ */

#define NEB_TPM_KEY_SLOT_BOOT       0
#define NEB_TPM_KEY_SLOT_UPDATE     1
#define NEB_TPM_KEY_SLOT_USER       2
#define NEB_TPM_MAX_KEY_SLOTS       3

#define NEB_TPM_PCR_BOOT_CODE       0
#define NEB_TPM_PCR_BOOT_CONFIG     1
#define NEB_TPM_PCR_BOOT_LOADER     2
#define NEB_TPM_PCR_BOOT_MODULES    3
#define NEB_TPM_PCR_BOOT_DISPATCH   4
#define NEB_TPM_PCR_NVTX_LOG        5
#define NEB_TPM_MAX_PCR_INDEX       23

#define NEB_TPM_NV_BASE             0x01800000
#define NEB_TPM_NV_SIZE             64
#define NEB_TPM_NV_MAX_SLOTS        256

/* TPM2 command codes */
#define TPM2_CC_PCR_Extend          0x00000182
#define TPM2_CC_PCR_Read            0x0000017E
#define TPM2_CC_NV_Read             0x0000014E
#define TPM2_CC_NV_Write            0x0000014F
#define TPM2_CC_NV_DefineSpace      0x0000012A
#define TPM2_CC_Startup             0x00000143
#define TPM2_CC_FlushContext        0x00000165
#define TPM2_CC_Create              0x00000153
#define TPM2_CC_Load                0x00000154
#define TPM2_CC_Unseal              0x0000015E

/* TPM2 response codes */
#define TPM2_RC_SUCCESS             0x000
#define TPM2_RC_VALUE               0x004
#define TPM2_RC_NV_DEFINED          0x14C
#define TPM2_RC_NV_UNINITIALIZED    0x14B
#define TPM2_RC_HANDLE              0x00B
#define TPM2_RC_SEQUENCE            0x010

/* TPM2 algorithm IDs */
#define TPM2_ALG_SHA256             0x000B
#define TPM2_ALG_NULL               0x0010

/* ================================================================
 * Result codes
 * ================================================================ */

typedef enum {
    NEB_TPM_OK              =  0,
    NEB_TPM_ERROR           = -1,
    NEB_TPM_NOT_FOUND       = -2,
    NEB_TPM_UNSEALED        = -3,
    NEB_TPM_PCR_MISMATCH    = -4,
    NEB_TPM_AUTH_FAILED     = -5,
    NEB_TPM_KEY_NOT_FOUND   = -6,
    NEB_TPM_NV_WRITE_FAILED = -7,
    NEB_TPM_NO_BACKEND      = -8,
    NEB_TPM_TPM_UNAVAILABLE = -9
} NEB_TPM_RESULT;

/* ================================================================
 * Backend operations (kernel or UEFI implements these)
 *
 * Each function pointer maps to a real TPM 2.0 operation.
 * The backend is responsible for building the proper TPM2 command
 * buffer and sending it to the TPM hardware.
 *
 * All functions return NEB_TPM_OK on success, negative on error.
 * ================================================================ */

typedef struct neb_tpm_ops NEB_TPM_OPS;

struct neb_tpm_ops {
    /* Name of this backend (for diagnostics) */
    const char *name;

    /* TPM startup: must be called before any other operation.
     * startup_type: 1 = TPM2_SU_CLEAR, 2 = TPM2_SU_STATE */
    NEB_TPM_RESULT (*startup)(void *backend_ctx, uint32_t startup_type);

    /* TPM shutdown */
    NEB_TPM_RESULT (*shutdown)(void *backend_ctx);

    /* Extend a PCR: pcr[pcr_index] = Hash(pcr[pcr_index] || data) */
    NEB_TPM_RESULT (*pcr_extend)(
        void *backend_ctx,
        uint32_t pcr_index,
        const void *data, uint32_t data_size
    );

    /* Read a PCR value (32 bytes for SHA-256) */
    NEB_TPM_RESULT (*pcr_read)(
        void *backend_ctx,
        uint32_t pcr_index,
        uint8_t out[32]
    );

    /* NV Define Space: create an NV index */
    NEB_TPM_RESULT (*nv_define)(
        void *backend_ctx,
        uint32_t nv_index,
        uint32_t nv_size
    );

    /* NV Read: read data from NV index */
    NEB_TPM_RESULT (*nv_read)(
        void *backend_ctx,
        uint32_t nv_index,
        void *out, uint32_t *out_size
    );

    /* NV Write: write data to NV index */
    NEB_TPM_RESULT (*nv_write)(
        void *backend_ctx,
        uint32_t nv_index,
        const void *data, uint32_t data_size
    );

    /* TPM2_Create: create a sealed object */
    NEB_TPM_RESULT (*create_sealed)(
        void *backend_ctx,
        const uint32_t *pcr_indices, uint32_t pcr_count,
        const void *data, uint32_t data_size,
        void **out_blob, uint32_t *out_blob_size
    );

    /* TPM2_Load: load an object into TPM */
    NEB_TPM_RESULT (*load)(
        void *backend_ctx,
        const void *blob, uint32_t blob_size,
        uint32_t *out_handle
    );

    /* TPM2_Unseal: unseal a loaded object */
    NEB_TPM_RESULT (*unseal)(
        void *backend_ctx,
        uint32_t handle,
        void **out_data, uint32_t *out_data_size
    );

    /* TPM2_FlushContext: flush a loaded object */
    NEB_TPM_RESULT (*flush)(
        void *backend_ctx,
        uint32_t handle
    );

    /* Raw TPM command passthrough (for advanced use) */
    NEB_TPM_RESULT (*raw_command)(
        void *backend_ctx,
        const void *cmd, uint32_t cmd_size,
        void *resp, uint32_t *resp_size
    );

    /* Free resources allocated by backend */
    void (*destroy)(void *backend_ctx);
};

/* ================================================================
 * TPM Context (opaque)
 * ================================================================ */

typedef struct neb_tpm_context NEB_TPM_CONTEXT;

/* ================================================================
 * Core API
 * ================================================================ */

/* Initialize TPM with the given backend.
 * If ops is NULL, attempts to auto-detect (UEFI -> kernel -> null) */
NEB_TPM_RESULT neb_tpm_init(NEB_TPM_CONTEXT **ctx, const NEB_TPM_OPS *ops, void *backend_ctx);

/* Initialize with UEFI backend (auto-detects TCG2 protocol) */
NEB_TPM_RESULT neb_tpm_init_uefi(NEB_TPM_CONTEXT **ctx);

/* Initialize with kernel backend (uses registered backend) */
NEB_TPM_RESULT neb_tpm_init_kernel(NEB_TPM_CONTEXT **ctx);

/* Destroy TPM context */
void neb_tpm_destroy(NEB_TPM_CONTEXT *ctx);

/* Check if TPM is available and operational */
int neb_tpm_is_available(NEB_TPM_CONTEXT *ctx);

/* Get backend name */
const char *neb_tpm_backend_name(NEB_TPM_CONTEXT *ctx);

/* ================================================================
 * Register a kernel TPM backend (call before neb_tpm_init_kernel)
 * ================================================================ */

void neb_tpm_register_backend(const NEB_TPM_OPS *ops, void *backend_ctx);

/* ================================================================
 * TPM Operations (dispatch through backend)
 * ================================================================ */

NEB_TPM_RESULT neb_tpm_extend_pcr(
    NEB_TPM_CONTEXT *ctx, uint32_t pcr_index,
    const void *data, uint32_t data_size
);

NEB_TPM_RESULT neb_tpm_read_pcr(
    NEB_TPM_CONTEXT *ctx, uint32_t pcr_index,
    uint8_t out[32]
);

NEB_TPM_RESULT neb_tpm_seal(
    NEB_TPM_CONTEXT *ctx, const uint32_t *pcr_indices,
    uint32_t pcr_count, const void *data, uint32_t data_size,
    void **out_sealed, uint32_t *out_sealed_size
);

NEB_TPM_RESULT neb_tpm_unseal(
    NEB_TPM_CONTEXT *ctx, const void *sealed,
    uint32_t sealed_size, void **out_data, uint32_t *out_data_size
);

NEB_TPM_RESULT neb_tpm_nv_read(
    NEB_TPM_CONTEXT *ctx, uint32_t nv_index,
    void *out, uint32_t *out_size
);

NEB_TPM_RESULT neb_tpm_nv_write(
    NEB_TPM_CONTEXT *ctx, uint32_t nv_index,
    const void *data, uint32_t data_size
);

NEB_TPM_RESULT neb_tpm_read_key(
    NEB_TPM_CONTEXT *ctx, uint32_t key_slot,
    uint8_t key_out[32]
);

NEB_TPM_RESULT neb_tpm_store_key(
    NEB_TPM_CONTEXT *ctx, uint32_t key_slot,
    const uint8_t key[32]
);

/* Raw TPM command passthrough */
NEB_TPM_RESULT neb_tpm_raw_command(
    NEB_TPM_CONTEXT *ctx,
    const void *cmd, uint32_t cmd_size,
    void *resp, uint32_t *resp_size
);

#endif /* NEBULON_TPM_H */
