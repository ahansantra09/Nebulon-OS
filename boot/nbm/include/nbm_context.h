#ifndef NEBULON_NBM_CONTEXT_H
#define NEBULON_NBM_CONTEXT_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Runtime Context
 *
 * File:
 * nbm_context.h
 *
 * Passed to every NBM module.
 *
 * Specification:
 * NBM v2.3.1.4
 * ============================================================
 */

#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>


/*
 * ------------------------------------------------------------
 * NVTX Logging Callbacks
 * ------------------------------------------------------------
 *
 * Function pointer types for NVTX logging.
 * The nebuloader populates these in the context
 * before calling nbm_main(). NBM modules use
 * them to write structured boot events.
 *
 * All pointers are NULL if NVTX is unavailable.
 */

typedef void (*NVTX_LOG_FN)(
    const char *event_code,
    int severity,
    const char *component,
    const char *source,
    const char *task,
    const char *message
);

typedef void (*NVTX_LOGFAIL_FN)(
    const char *event_code,
    int severity,
    const char *component,
    const char *source,
    const char *task,
    const char *message,
    uint32_t error_code
);

typedef void (*NVTX_SHUTDOWN_FN)(void);
enum {
    NBM_TPM_ARTIFACT_NKRN = 6,
    NBM_TPM_ARTIFACT_NBDRV = 7
};
typedef EFI_STATUS (*NBM_TPM_ENFORCE_VERSION_FN)(uint32_t artifact, uint16_t security_version);
typedef EFI_STATUS (*NBM_TPM_MEASURE_IMAGE_FN)(const void *image, uint64_t image_size, const char *description);
typedef EFI_STATUS (*NBM_TPM_BOOT_SUCCESS_FN)(void);
typedef EFI_STATUS (*NBM_NCFG_SET_FAIL_COUNT_FN)(
    EFI_FILE_PROTOCOL *root,
    const uint8_t *entry_id,
    void *ncfg_buffer,
    uint32_t ncfg_size,
    uint32_t fail_count
);


/*
 * ------------------------------------------------------------
 * Runtime Context
 * ------------------------------------------------------------
 *
 * This is the only parameter passed to
 * nbm_main().
 *
 * ExitBootServices() is performed by the
 * NBM module itself when it is ready.
 *
 */

typedef struct
{

    /*
     * Original UEFI image handle.
     */
    EFI_HANDLE ImageHandle;



    /*
     * Original EFI System Table.
     */
    EFI_SYSTEM_TABLE *SystemTable;



    /*
     * NBT entry GUID (16 bytes).
     *
     * Unique identifier of the boot entry
     * selected by the bootloader. The NBM
     * module should validate this against
     * the partition it is booting from.
     */
    uint8_t entry_id[16];


    /*
     * NCFG file path (wide string).
     *
     * Full EFI path to the NCFG file for this
     * entry, e.g. L"\\EFI\\NEBULON\\Configuration\\{GUID}.ncfg".
     * Set by the bootloader. The NBM module
     * can use this to modify NCFG fields
     * (e.g. reset fail count).
     *
     * Empty string if no NCFG was loaded.
     */
    CHAR16 ncfg_path[128];

    /*
     * NCFG persistence services. The root handle, signed/mutable NCFG
     * buffer and callback remain valid until ExitBootServices. Modules
     * must reset the failure counter through this callback before the
     * final memory-map query; they must not perform UEFI file I/O after it.
     */
    EFI_FILE_PROTOCOL *NcfgRoot;
    void *ncfg_buffer;
    uint32_t ncfg_size;
    NBM_NCFG_SET_FAIL_COUNT_FN NcfgSetFailCount;


    /*
     * NVTX logging callbacks.
     *
     * Set by the nebuloader before calling
     * nbm_main(). NULL if NVTX is unavailable.
     *
     * Modules must check for NULL before calling.
     */
    NVTX_LOG_FN      NvtxLog;
    NVTX_LOGFAIL_FN  NvtxLogFail;
    NVTX_SHUTDOWN_FN NvtxShutdown;
    NBM_TPM_ENFORCE_VERSION_FN TpmEnforceSecurityVersion;
    NBM_TPM_MEASURE_IMAGE_FN TpmMeasureVerifiedImage;
    NBM_TPM_BOOT_SUCCESS_FN TpmRecordBootSuccess;

} NBM_CONTEXT;


/*
 * ------------------------------------------------------------
 * NBM Entry Point
 * ------------------------------------------------------------
 *
 * Every executable NBM exports exactly one
 * entry point with this prototype.
 *
 */

/*
 * NBM entry points use the Nebulon module ABI: the x86_64 System V
 * calling convention shared by the freestanding module and libnbm.
 * They are not firmware entry points; UEFI services are invoked via
 * the explicit wrapper layer in uefi_wrap.S.
 */
typedef
EFI_STATUS
(*NBM_ENTRY_POINT)
(
    NBM_CONTEXT *Context
);

#endif
