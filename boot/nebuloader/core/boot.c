/*
 * Nebulon Bootloader
 *
 * Recursive Boot Manager
 *
 * Boot Flow:
 *   1. Read NBT (Nebulon Boot Table)
 *   2. Find entry with priority 1
 *   3. Read its NCFG file ({GUID}.ncfg)
 *   4. Check fail counter:
 *      - If fail >= 3, boot recovery NBM directly (no NCFG)
 *   5. Check boot field:
 *      - "normal": load and execute NBM specified by NBT entry
 *      - "recovery": boot recovery NBM directly (no NCFG)
 *      - "special": read special field (contains GUID), find that entry in NBT, repeat
 *   6. Before NBM jump, increment fail counter
 *   7. After NBM success, reset fail counter to 0
 *
 * All debug output goes to NVTX boot log (EFI/NEBULON/log/Boot.nvtx).
 * Screen is reserved for boot animation and kernel messages only.
 */

#include <efi.h>
#include <efilib.h>
#include <string.h>

#include "nbt_wrapper.h"
#include "nbm_wrapper.h"
#include "ncfg_wrapper.h"
#include "nba_wrapper.h"
#include "nvtx_wrapper.h"
#include "neb_verify.h"
#include "neb_firmware_policy.h"
#include "neb_tpm.h"




#define SERIAL_PORT 0x3F8

#include "debug.h"

/* NBM ABI carries only the version; bind it explicitly to the NBM counter. */
static EFI_STATUS
nbm_tpm_enforce_security_version(uint32_t artifact, uint16_t security_version)
{
    return NebTpmEnforceSecurityVersion((NEB_TPM_ARTIFACT)artifact, security_version);
}

#ifdef NEBULON_DEBUG

static uint8_t io_inb(uint16_t port)
{
    uint8_t val;
    asm volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void io_outb(uint8_t val, uint16_t port)
{
    asm volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

void serial_init(void)
{
    io_outb(0x00, SERIAL_PORT + 1);
    io_outb(0x80, SERIAL_PORT + 3);
    io_outb(0x03, SERIAL_PORT + 0);
    io_outb(0x00, SERIAL_PORT + 1);
    io_outb(0x03, SERIAL_PORT + 3);
    io_outb(0xC7, SERIAL_PORT + 2);
    io_outb(0x0B, SERIAL_PORT + 4);
}

static int serial_available = 1;

void serial_putc(char c)
{
    if (!serial_available)
        return;

    /* Debug output must not stall the boot path when COM1 is absent. */
    unsigned int timeout = 256;
    while (!(io_inb(SERIAL_PORT + 5) & 0x20) && timeout != 0)
        --timeout;
    if (timeout == 0) {
        serial_available = 0;
        return;
    }
    io_outb((uint8_t)c, SERIAL_PORT);
}

void serial_puts(const char *s)
{
    while (*s)
        serial_putc(*s++);
}

void serial_puthex64(uint64_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    serial_puts("0x");
    for (int shift = 60; shift >= 0; shift -= 4)
        serial_putc(digits[(value >> shift) & 0x0F]);
}

#endif /* NEBULON_DEBUG */

/*
 * memcmp for freestanding UEFI.
 * Without this, -fpic -shared causes an unresolved GOT entry (R_X86_64_GLOB_DAT)
 * that the CRT0 _relocate never fills, leading to a page fault on call.
 */
int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *p = a, *q = b;
    while (n--) {
        if (*p != *q) return *p - *q;
        p++; q++;
    }
    return 0;
}

/* malloc/free shims provided by nvtx_wrapper.c */


/*
 * NVTX shim functions for NBM_CONTEXT.
 * Bridge enum nvtx_severity to int for
 * the function pointer types in nbm_context.h.
 */

static void nvtx_log_shim(
    const char *ev, int sev, const char *comp,
    const char *src, const char *task, const char *msg
)
{
    NvtxLog(ev, (enum nvtx_severity)sev, comp, src, task, msg);
    DBG_PUTS("[NBM] ");
    DBG_PUTS(ev);
    DBG_PUTS(" ");
    DBG_PUTS(task);
    DBG_PUTS(": ");
    DBG_PUTS(msg);
    DBG_PUTS("\n");
}

static void nvtx_logfail_shim(
    const char *ev, int sev, const char *comp,
    const char *src, const char *task, const char *msg, uint32_t err
)
{
    NvtxLogFail(ev, (enum nvtx_severity)sev, comp, src, task, msg, err);
    DBG_PUTS("[NBM-FAIL] ");
    DBG_PUTS(ev);
    DBG_PUTS(" ");
    DBG_PUTS(task);
    DBG_PUTS(": ");
    DBG_PUTS(msg);
    DBG_PUTS(" error ");
    DBG_PHEX64(err);
    DBG_PUTS("\n");
}


static int safe_strcmp(const char *a, const char *b)
{
    if(!a && !b) return 0;
    if(!a) return -1;
    if(!b) return 1;
    while(*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}


#define MAX_RECURSION_DEPTH     64


/*
 * ============================================================
 * NBT Entry Lookup
 * ============================================================
 */

static EFI_STATUS
find_nbt_entry_by_priority(
    NBT_HANDLE *Table,
    int32_t priority,
    NBT_ENTRY **out_entry
)
{
    *out_entry = NULL;

    for(uint32_t i = 0; i < Table->table->header.entry_count; i++)
    {
        NBT_ENTRY *current = &Table->table->entries[i];

        if(current->priority == priority)
        {
            *out_entry = current;
            return EFI_SUCCESS;
        }
    }

    return EFI_NOT_FOUND;
}


static EFI_STATUS
find_nbt_entry_by_guid(
    NBT_HANDLE *Table,
    const uint8_t *guid,
    NBT_ENTRY **out_entry
)
{
    *out_entry = NULL;

    for(uint32_t i = 0; i < Table->table->header.entry_count; i++)
    {
        NBT_ENTRY *current = &Table->table->entries[i];
        int match = 1;

        for(int b = 0; b < 16; b++)
        {
            if(current->id.data[b] != guid[b])
            {
                match = 0;
                break;
            }
        }

        if(match)
        {
            *out_entry = current;
            return EFI_SUCCESS;
        }
    }

    return EFI_NOT_FOUND;
}


static EFI_STATUS
find_recovery_entry(
    NBT_HANDLE *Table,
    NBT_ENTRY **out_entry
)
{
    *out_entry = NULL;

    for(uint32_t i = 0; i < Table->table->header.entry_count; i++)
    {
        NBT_ENTRY *current = &Table->table->entries[i];

        if(current->priority == -1)
        {
            *out_entry = current;
            return EFI_SUCCESS;
        }
    }

    return EFI_NOT_FOUND;
}


/*
 * ============================================================
 * NCFG Read and Parse (extracted to reduce stack usage)
 * ============================================================
 */

typedef struct {
    uint32_t fail_count;
    const char *boot_str;
    const char *special_str;
    int has_ncfg;
    void *ncfg_buf;
    uint32_t ncfg_size;
} NCFG_BOOT_INFO;

static EFI_STATUS
ncfg_read_and_parse(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    NCFG_BOOT_INFO *info
)
{
    NCFG_LOADER_HANDLE ncfg_handle;
    const char *fail_str = NULL;

    info->fail_count = 0;
    info->boot_str = NULL;
    info->special_str = NULL;
    info->has_ncfg = 0;
    info->ncfg_buf = NULL;
    info->ncfg_size = 0;

    /* Config is optional: a missing file is not a security event. */
    if(EFI_ERROR(NcfgReadFromFile(Root, guid, &info->ncfg_buf, &info->ncfg_size)))
        return EFI_SUCCESS;

    info->has_ncfg = 1;

    /* Verify NCFG signature (Ed25519) - fail closed */
    {
        NEB_VERIFY_RESULT vrc = neb_verify_ncfg(
            (const uint8_t *)info->ncfg_buf, info->ncfg_size
        );
        if(vrc != NEB_VERIFY_OK)
        {
            NvtxLogFail("BOOT0017", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "ncfg_verify",
                        neb_verify_result_str(vrc), (uint32_t)(-vrc));
            FreePool(info->ncfg_buf);
            info->ncfg_buf = NULL;
            info->ncfg_size = 0;
            info->has_ncfg = 0;
            return EFI_SECURITY_VIOLATION;
        }
        NvtxLog("BOOT0018", NVTX_SEVERITY_INFO, "NBLD", "boot", "ncfg_verify",
                "NCFG signature verified");
        {
            EFI_STATUS rollback_status = NebTpmEnforceSecurityVersion(
                NEB_TPM_ARTIFACT_NCFG,
                neb_verify_security_version((const uint8_t *)info->ncfg_buf,
                                            info->ncfg_size));
            if (EFI_ERROR(rollback_status)) {
                FreePool(info->ncfg_buf);
                info->ncfg_buf = NULL;
                info->ncfg_size = 0;
                info->has_ncfg = 0;
                return EFI_SECURITY_VIOLATION;
            }
        }
        {
            EFI_STATUS tpm_status = NebTpmMeasureVerifiedImage(
                info->ncfg_buf, info->ncfg_size,
                "Nebulon: verified NCFG configuration");
            if (EFI_ERROR(tpm_status) && tpm_status != EFI_NOT_FOUND) {
                FreePool(info->ncfg_buf);
                info->ncfg_buf = NULL;
                info->ncfg_size = 0;
                info->has_ncfg = 0;
                return EFI_SECURITY_VIOLATION;
            }
        }
    }

    if(info->ncfg_size < 4)
    {
        NvtxLogFail("BOOT0007", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "ncfg_parse",
                    "NCFG too small", 0);
        FreePool(info->ncfg_buf);
        info->ncfg_buf = NULL;
        info->has_ncfg = 0;
        return EFI_SUCCESS;
    }

    {
        uint32_t magic = 0;
        for(int b = 0; b < 4; b++)
            ((uint8_t *)&magic)[b] = ((uint8_t *)info->ncfg_buf)[b];
        if(magic != 0x4647434E)
        {
            NvtxLog("BOOT0006", NVTX_SEVERITY_WARN, "NBLD", "boot", "ncfg_parse",
                    "NCFG magic mismatch, resetting");
            NcfgSetFailCount(Root, guid, info->ncfg_buf, info->ncfg_size, 0);
            FreePool(info->ncfg_buf);
            info->ncfg_buf = NULL;
            info->ncfg_size = 0;
            if(EFI_ERROR(NcfgReadFromFile(Root, guid, &info->ncfg_buf, &info->ncfg_size)))
            {
                info->has_ncfg = 0;
                return EFI_SUCCESS;
            }
        }
    }

    if(ncfg_loader_open(&ncfg_handle, info->ncfg_buf, info->ncfg_size) != NCFG_SUCCESS)
    {
        NvtxLogFail("BOOT0007", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "ncfg_open",
                    "NCFG parse failed", 0);
        FreePool(info->ncfg_buf);
        info->ncfg_buf = NULL;
        info->has_ncfg = 0;
        return EFI_SUCCESS;
    }

    ncfg_loader_get_key(&ncfg_handle, "Boot", "fail", &fail_str);
    if(fail_str != NULL)
    {
        for(const char *p = fail_str; *p >= '0' && *p <= '9'; p++)
            info->fail_count = info->fail_count * 10 + (*p - '0');
    }

    ncfg_loader_get_key(&ncfg_handle, "Boot", "boot", &info->boot_str);
    ncfg_loader_get_key(&ncfg_handle, "Boot", "special", &info->special_str);

    ncfg_loader_close(&ncfg_handle);

    return EFI_SUCCESS;
}



/*
 * Recovery that does not depend on NBT or NCFG. The fixed recovery module
 * is still authenticated, anti-rollback checked, TPM measured and decrypted
 * by the normal NBM loader before execution.
 */
static EFI_STATUS
boot_recovery_standalone(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable,
    EFI_FILE_PROTOCOL *Root
)
{
    static CHAR8 recovery_path[] = "\\EFI\\NEBULON\\manifest\\Recovery.nbm";
    EFI_STATUS Status;
    NBM_CONTEXT *RecoveryCtx = NULL;
    NBM_HANDLE *RecoveryModule = NULL;

    if (Root == NULL || SystemTable == NULL)
        return EFI_INVALID_PARAMETER;

    NvtxLog("BOOT0024", NVTX_SEVERITY_CRITICAL, "NBLD", "recovery",
            "standalone_recovery", "Normal boot metadata unavailable; using standalone recovery");

    RecoveryCtx = AllocateZeroPool(sizeof(NBM_CONTEXT));
    RecoveryModule = AllocateZeroPool(sizeof(NBM_HANDLE));
    if (RecoveryCtx == NULL || RecoveryModule == NULL) {
        if (RecoveryCtx != NULL) FreePool(RecoveryCtx);
        if (RecoveryModule != NULL) FreePool(RecoveryModule);
        return EFI_OUT_OF_RESOURCES;
    }

    RecoveryCtx->ImageHandle = ImageHandle;
    RecoveryCtx->SystemTable = SystemTable;
    RecoveryCtx->TpmRecordBootSuccess = NebTpmRecordBootSuccess;
    RecoveryCtx->TpmEnforceSecurityVersion = nbm_tpm_enforce_security_version;
    RecoveryCtx->TpmMeasureVerifiedImage = NebTpmMeasureVerifiedImage;
    RecoveryCtx->NvtxLog = nvtx_log_shim;
    RecoveryCtx->NvtxLogFail = nvtx_logfail_shim;
    RecoveryCtx->NvtxShutdown = NvtxShutdown;

    Status = NbmLoadModule(Root, recovery_path, RecoveryModule);
    if (EFI_ERROR(Status)) {
        NvtxLogFail("BOOT0025", NVTX_SEVERITY_CRITICAL, "NBLD", "recovery",
                    "standalone_load", "Standalone recovery NBM could not be authenticated or loaded",
                    (uint32_t)Status);
        FreePool(RecoveryModule);
        FreePool(RecoveryCtx);
        return Status;
    }

    NvtxLog("BOOT0026", NVTX_SEVERITY_WARN, "NBLD", "recovery",
            "standalone_execute", "Executing independently located recovery NBM");
    Status = NbmExecuteModule(RecoveryModule, RecoveryCtx);

    NbmUnloadModule(RecoveryModule);
    FreePool(RecoveryModule);
    FreePool(RecoveryCtx);

    NvtxLogFail("BOOT0027", NVTX_SEVERITY_CRITICAL, "NBLD", "recovery",
                "standalone_return", "Standalone recovery returned instead of completing its reset",
                (uint32_t)(EFI_ERROR(Status) ? Status : EFI_ABORTED));
    return EFI_ERROR(Status) ? Status : EFI_ABORTED;
}

/*
 * ============================================================
 * Boot recovery (extracted to reduce stack usage)
 * ============================================================
 */

static EFI_STATUS
boot_recovery(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable,
    EFI_FILE_PROTOCOL *Root,
    NBT_HANDLE *Table,
    NBT_ENTRY *Entry,
    NCFG_BOOT_INFO *info
)
{
    EFI_STATUS Status;
    NBT_ENTRY *RecoveryEntry = NULL;

    Status = find_recovery_entry(Table, &RecoveryEntry);
    if(EFI_ERROR(Status) || RecoveryEntry == NULL)
    {
        NvtxLogFail("BOOT0011", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "recovery",
                    "No recovery entry found; trying independent Recovery.nbm", 0);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    NvtxLog("BOOT0013", NVTX_SEVERITY_WARN, "NBLD", "boot", "recovery",
            "Entering recovery boot path");

    {
        NBM_CONTEXT *RecoveryCtx = AllocateZeroPool(sizeof(NBM_CONTEXT));
        if(RecoveryCtx == NULL)
            return EFI_OUT_OF_RESOURCES;

        RecoveryCtx->ImageHandle = ImageHandle;
        RecoveryCtx->SystemTable = SystemTable;
        RecoveryCtx->NcfgRoot = Root;
        RecoveryCtx->ncfg_buffer = info->ncfg_buf;
        RecoveryCtx->ncfg_size = info->ncfg_size;
        RecoveryCtx->NcfgSetFailCount =
            (info->has_ncfg && info->ncfg_buf != NULL) ? NcfgSetFailCount : NULL;
        RecoveryCtx->TpmRecordBootSuccess = NebTpmRecordBootSuccess;
        for(UINT32 i = 0; i < 16; i++)
            RecoveryCtx->entry_id[i] = Entry->id.data[i];
        if(info->has_ncfg)
            NcfgGuidToPath(Entry->id.data, RecoveryCtx->ncfg_path);
        else
            RecoveryCtx->ncfg_path[0] = L'\0';

        RecoveryCtx->NvtxLog      = nvtx_log_shim;
        RecoveryCtx->NvtxLogFail  = nvtx_logfail_shim;
        RecoveryCtx->NvtxShutdown = NvtxShutdown;

        NBM_HANDLE *RecoveryModule = AllocateZeroPool(sizeof(NBM_HANDLE));
        if(RecoveryModule == NULL) {
            FreePool(RecoveryCtx);
            return EFI_OUT_OF_RESOURCES;
        }

        CHAR8 RecoveryPathBuffer[512];
        const char *RecoveryPath = NULL;

        if(RecoveryEntry->path_offset >= Table->table->header.string_table_size ||
           RecoveryEntry->path_length == 0 ||
           RecoveryEntry->path_length >= sizeof(RecoveryPathBuffer) ||
           RecoveryEntry->path_length >
               Table->table->header.string_table_size - RecoveryEntry->path_offset ||
           string_table_get(&Table->strings, RecoveryEntry->path_offset,
                            RecoveryEntry->path_length, &RecoveryPath) != NBT_SUCCESS ||
           RecoveryPath == NULL) {
            FreePool(RecoveryCtx);
            return boot_recovery_standalone(ImageHandle, SystemTable, Root);
        }

        for(UINT32 i = 0; i < RecoveryEntry->path_length; i++)
            RecoveryPathBuffer[i] = (CHAR8)RecoveryPath[i];
        RecoveryPathBuffer[RecoveryEntry->path_length] = 0;

        Status = NbmLoadModule(Root, RecoveryPathBuffer, RecoveryModule);
        if(EFI_ERROR(Status)) {
            NvtxLogFail("BOOT0014", NVTX_SEVERITY_CRITICAL, "NBLD", "boot",
                        "recovery_load", "Failed to load recovery module",
                        (uint32_t)Status);
            FreePool(RecoveryModule);
            FreePool(RecoveryCtx);
            return boot_recovery_standalone(ImageHandle, SystemTable, Root);
        }

        Status = NbmExecuteModule(RecoveryModule, RecoveryCtx);
        NbmUnloadModule(RecoveryModule);
        FreePool(RecoveryModule);
        FreePool(RecoveryCtx);

        /* Recovery.nbm must cold-reset after persisting fail_count=0. */
        if(!EFI_ERROR(Status)) {
            NvtxLogFail("BOOT0015", NVTX_SEVERITY_CRITICAL, "NBLD", "boot",
                        "recovery_return", "Recovery module returned without reset",
                        EFI_ABORTED);
            return EFI_ABORTED;
        }
        return Status;
    }


}


/*
 * ============================================================
 * Parse GUID from string (extracted to reduce stack usage)
 * ============================================================
 */

static int
parse_special_guid(
    const char *special_str,
    uint8_t *target_guid
)
{
    uint32_t hex_vals[16];
    const char *p = special_str;
    int idx = 0;

    while(*p && idx < 16)
    {
        if(*p == '-') { p++; continue; }

        uint32_t val = 0;
        for(int nibble = 0; nibble < 2 && *p; nibble++)
        {
            char c = *p++;
            if(c >= '0' && c <= '9') val = (val << 4) | (c - '0');
            else if(c >= 'A' && c <= 'F') val = (val << 4) | (c - 'A' + 10);
            else if(c >= 'a' && c <= 'f') val = (val << 4) | (c - 'a' + 10);
            else break;
        }

        if(idx < 16) hex_vals[idx++] = val;
    }

    if(idx < 16) return -1;

    target_guid[0] = (uint8_t)(hex_vals[0] & 0xFF);
    target_guid[1] = (uint8_t)((hex_vals[0] >> 8) & 0xFF);
    target_guid[2] = (uint8_t)((hex_vals[0] >> 16) & 0xFF);
    target_guid[3] = (uint8_t)((hex_vals[0] >> 24) & 0xFF);
    target_guid[4] = (uint8_t)(hex_vals[1] & 0xFF);
    target_guid[5] = (uint8_t)((hex_vals[1] >> 8) & 0xFF);
    target_guid[6] = (uint8_t)(hex_vals[2] & 0xFF);
    target_guid[7] = (uint8_t)((hex_vals[2] >> 8) & 0xFF);
    target_guid[8] = (uint8_t)hex_vals[3];
    target_guid[9] = (uint8_t)hex_vals[4];
    target_guid[10] = (uint8_t)hex_vals[5];
    target_guid[11] = (uint8_t)hex_vals[6];
    target_guid[12] = (uint8_t)hex_vals[7];
    target_guid[13] = (uint8_t)hex_vals[8];
    target_guid[14] = (uint8_t)hex_vals[9];
    target_guid[15] = (uint8_t)hex_vals[10];

    return 0;
}


/*
 * ============================================================
 * Boot a single entry (recursive)
 * ============================================================
 */

static EFI_STATUS
execute_boot_entry(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable,
    EFI_FILE_PROTOCOL *Root,
    NBT_HANDLE *Table,
    NBT_ENTRY *Entry,
    uint32_t depth
)
{
    EFI_STATUS Status;
    NCFG_BOOT_INFO ncfg;
    uint32_t tpm_fail_count = 0;

    if(depth >= MAX_RECURSION_DEPTH)
    {
        NvtxLogFail("BOOT0011", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "execute",
                    "Max recursion depth", 0);
        return EFI_UNSUPPORTED;
    }

    NvtxLog("BOOT0008", NVTX_SEVERITY_INFO, "NBLD", "boot", "execute",
            "Preparing boot entry");
    DBG_PUTS("[NBLD] Parsing NCFG...\n");

    /* Read, verify and parse NCFG (unsigned / tampered / foreign-key
     * configurations are refused here: EFI_SECURITY_VIOLATION) */
    Status = ncfg_read_and_parse(Root, Entry->id.data, &ncfg);
    if(EFI_ERROR(Status))
    {
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }
    DBG_PUTS("[NBLD] NCFG parsed\n");

    /* TPM monotonic counters are authoritative; NCFG Boot.fail is only a mirror. */
    Status = NebTpmGetBootFailureCount(&tpm_fail_count);
    if (EFI_ERROR(Status)) {
        NvtxLogFail("BOOT0020", NVTX_SEVERITY_CRITICAL, "NBLD", "security",
                    "tpm_boot_state", "TPM boot-failure state unavailable",
                    (uint32_t)Status);
        if (ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SECURITY_VIOLATION;
    }
    if (ncfg.has_ncfg && ncfg.fail_count != tpm_fail_count) {
        NvtxLog("BOOT0021", NVTX_SEVERITY_WARN, "NBLD", "security",
                "boot_fail_mirror", "NCFG Boot.fail differs from TPM authoritative state");
    }

    /* Three unacknowledged boot attempts force recovery. */
    if(tpm_fail_count >= 3)
    {
        Status = boot_recovery(ImageHandle, SystemTable, Root, Table, Entry, &ncfg);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SUCCESS;
    }

    /* Check boot field */
    if(ncfg.boot_str != NULL && safe_strcmp(ncfg.boot_str, "recovery") == 0)
    {
        Status = boot_recovery(ImageHandle, SystemTable, Root, Table, Entry, &ncfg);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SUCCESS;
    }
    else if(ncfg.boot_str != NULL && safe_strcmp(ncfg.boot_str, "special") == 0)
    {
        if(ncfg.special_str == NULL || ncfg.special_str[0] == '\0')
        {
            NvtxLog("BOOT0006", NVTX_SEVERITY_WARN, "NBLD", "boot", "special",
                    "Special field empty");
            goto boot_nbm;
        }

        uint8_t target_guid[16];
        if(parse_special_guid(ncfg.special_str, target_guid) != 0)
        {
            NvtxLog("BOOT0006", NVTX_SEVERITY_WARN, "NBLD", "boot", "special",
                    "Invalid special GUID");
            goto boot_nbm;
        }

        NBT_ENTRY *TargetEntry = NULL;
        Status = find_nbt_entry_by_guid(Table, target_guid, &TargetEntry);

        if(EFI_ERROR(Status) || TargetEntry == NULL)
        {
            NvtxLog("BOOT0006", NVTX_SEVERITY_WARN, "NBLD", "boot", "special",
                    "Special GUID not found in NBT");
            goto boot_nbm;
        }

        {
            EFI_STATUS RecurseStatus = execute_boot_entry(
                ImageHandle, SystemTable, Root,
                Table, TargetEntry, depth + 1
            );
            if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
            return RecurseStatus;
        }
    }

boot_nbm:
    /* Get NBM path from entry — validate string bounds first */
    const char *EntryPath = NULL;
    CHAR8 EntryPathBuffer[512];

    if(Entry->path_offset >= Table->table->header.string_table_size ||
       Entry->path_length == 0 ||
       Entry->path_length >= sizeof(EntryPathBuffer) ||
       Entry->path_length > Table->table->header.string_table_size - Entry->path_offset)
    {
        NvtxLogFail("BOOT0007", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "path_validate",
                    "NBT entry path out of string table bounds", 0);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SECURITY_VIOLATION;
    }

    if(string_table_get(&Table->strings, Entry->path_offset, Entry->path_length, &EntryPath) != NBT_SUCCESS || EntryPath == NULL)
    {
        NvtxLogFail("BOOT0007", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "path_lookup",
                    "NBT entry path could not be resolved", 0);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SECURITY_VIOLATION;
    }

    for(UINT32 i = 0; i < Entry->path_length; i++)
        EntryPathBuffer[i] = (CHAR8)EntryPath[i];
    EntryPathBuffer[Entry->path_length] = 0;

    DBG_PUTS("[NBLD] NBM path copied safely\n");

    /* Increment the TPM attempt counter before loading NBM. A failed load
     * leaves attempts > successes, so the next boot can enter recovery. */
    Status = NebTpmRecordBootAttempt();
    if (EFI_ERROR(Status)) {
        NvtxLogFail("BOOT0022", NVTX_SEVERITY_CRITICAL, "NBLD", "security",
                    "tpm_boot_attempt", "Could not record TPM boot attempt",
                    (uint32_t)Status);
        if (ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_SECURITY_VIOLATION;
    }
    if(ncfg.has_ncfg && ncfg.ncfg_buf != NULL) {
        EFI_STATUS mirror_status = NcfgSetFailCount(
            Root, Entry->id.data, ncfg.ncfg_buf, ncfg.ncfg_size,
            tpm_fail_count + 1
        );
        if (EFI_ERROR(mirror_status)) {
            NvtxLog("BOOT0023", NVTX_SEVERITY_WARN, "NBLD", "boot",
                    "boot_fail_mirror", "Could not update mutable NCFG fail-count mirror");
        }
    }

    /* Load and execute NBM */
    DBG_PUTS("[NBLD] Loading NBM module...\n");
    NBM_HANDLE *Module = AllocateZeroPool(sizeof(NBM_HANDLE));
    if(Module == NULL) return EFI_OUT_OF_RESOURCES;

    Status = NbmLoadModule(Root, EntryPathBuffer, Module);
    DBG_PUTS("[NBLD] NbmLoadModule returned\n");

    if(EFI_ERROR(Status))
    {
        DBG_PUTS("[NBLD] NBM load failed; logging failure\n");
        NvtxLogFail("BOOT0007", NVTX_SEVERITY_CRITICAL, "NBM_", "boot", "nbm_load",
                    "Failed to load NBM module", (uint32_t)Status);
        DBG_PUTS("[NBLD] NBM failure logged\n");
        FreePool(Module);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return Status;
    }

    NBM_CONTEXT *Context = AllocateZeroPool(sizeof(NBM_CONTEXT));
    if(Context == NULL)
    {
        NbmUnloadModule(Module);
        if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);
        return EFI_OUT_OF_RESOURCES;
    }

    Context->ImageHandle = ImageHandle;
    Context->SystemTable = SystemTable;
    Context->NcfgRoot = Root;
    Context->ncfg_buffer = ncfg.ncfg_buf;
    Context->ncfg_size = ncfg.ncfg_size;
    Context->NcfgSetFailCount =
        (ncfg.has_ncfg && ncfg.ncfg_buf != NULL) ? NcfgSetFailCount : NULL;

    for(int i = 0; i < 16; i++)
        Context->entry_id[i] = Entry->id.data[i];

    if(ncfg.has_ncfg)
        NcfgGuidToPath(Entry->id.data, Context->ncfg_path);
    else
        Context->ncfg_path[0] = L'\0';

    Context->NvtxLog      = nvtx_log_shim;
    Context->NvtxLogFail  = nvtx_logfail_shim;
    Context->NvtxShutdown = NvtxShutdown;
    Context->TpmEnforceSecurityVersion = nbm_tpm_enforce_security_version;
    Context->TpmMeasureVerifiedImage = NebTpmMeasureVerifiedImage;
    Context->TpmRecordBootSuccess = NebTpmRecordBootSuccess;

    NvtxLog("BOOT0005", NVTX_SEVERITY_INFO, "NBM_", "boot", "nbm_exec",
            "Executing boot module");
    DBG_PUTS("[NBLD] Executing NBM...\n");

    Status = NbmExecuteModule(Module, Context);
    DBG_PUTS("[NBLD] NBM execute status ");
    DBG_PHEX64((uint64_t)Status);
    DBG_PUTS("\n");
    DBG_PUTS("[NBLD] NBM returned\n");

    /* NBM failed before ExitBootServices; flush remaining events */
    NvtxShutdown();

    NbmUnloadModule(Module);
    FreePool(Context);
    if(ncfg.ncfg_buf != NULL) FreePool(ncfg.ncfg_buf);

    return Status;
}


/*
 * ============================================================
 * Main Entry Point
 * ============================================================
 */

EFI_STATUS EFIAPI
efi_main(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable
)
{
    DBG_INIT();
    DBG_PUTS("[NBLD] Nebuloader started\n");

    InitializeLib(ImageHandle, SystemTable);
    DBG_PUTS("boot started\n");

    EFI_STATUS Status = neb_require_firmware_secure_boot(SystemTable);
    if (EFI_ERROR(Status)) {
        DBG_PUTS("[NBLD] Firmware Secure Boot disabled or SetupMode active; refusing Stage-2\n");
        return EFI_SECURITY_VIOLATION;
    }
    DBG_PUTS("[NBLD] Firmware Secure Boot policy accepted\n");
    UINT64 firmware_unix_time = 0;
    Status = neb_firmware_get_unix_time(SystemTable, &firmware_unix_time);
    if (EFI_ERROR(Status) || firmware_unix_time == 0) {
        DBG_PUTS("[NBLD] Firmware clock unavailable; refusing signed boot artifacts\n");
        return EFI_SECURITY_VIOLATION;
    }
    neb_verify_set_time(firmware_unix_time);
    DBG_PUTS("[NBLD] Firmware signature time policy initialized\n");

    EFI_LOADED_IMAGE *LoadedImage = NULL;
    EFI_LOADED_IMAGE *ParentLoadedImage = NULL;
    EFI_HANDLE BootDeviceHandle = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL;
    EFI_FILE_PROTOCOL *File = NULL;

    NBT_HANDLE Table;

    Status =
        uefi_call_wrapper(
            BS->HandleProtocol,
            3,
            ImageHandle,
            &gEfiLoadedImageProtocolGuid,
            (VOID **)&LoadedImage
        );

    if(EFI_ERROR(Status) || LoadedImage == NULL)
    {
        DBG_PUTS("[NBLD] LoadedImage protocol lookup failed\\n");
        return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
    }
    DBG_PUTS("[NBLD] LoadedImage protocol OK\\n");

    /* Stage-2 was loaded from an authenticated memory buffer by Stage-1.
     * Firmware may therefore leave this image's DeviceHandle unset. The
     * parent image is the transferer loaded from the ESP, so inherit its
     * filesystem device handle rather than trying HandleProtocol(NULL). */
    BootDeviceHandle = LoadedImage->DeviceHandle;
    if (BootDeviceHandle == NULL) {
        DBG_PUTS("[NBLD] Stage-2 DeviceHandle absent; resolving parent\\n");
        if (LoadedImage->ParentHandle == NULL) {
            DBG_PUTS("[NBLD] Stage-2 ParentHandle absent\\n");
            return EFI_NOT_FOUND;
        }

        Status = uefi_call_wrapper(
            BS->HandleProtocol, 3,
            LoadedImage->ParentHandle,
            &gEfiLoadedImageProtocolGuid,
            (VOID **)&ParentLoadedImage
        );
        if (EFI_ERROR(Status) || ParentLoadedImage == NULL) {
            DBG_PUTS("[NBLD] Parent LoadedImage lookup failed\\n");
            return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
        }

        BootDeviceHandle = ParentLoadedImage->DeviceHandle;
    }

    if (BootDeviceHandle == NULL) {
        DBG_PUTS("[NBLD] No boot filesystem device handle\\n");
        return EFI_NOT_FOUND;
    }
    DBG_PUTS("[NBLD] Boot filesystem device handle resolved\\n");

    Status =
        uefi_call_wrapper(
            BS->HandleProtocol,
            3,
            BootDeviceHandle,
            &gEfiSimpleFileSystemProtocolGuid,
            (VOID **)&FileSystem
        );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

    Status =
        uefi_call_wrapper(
            FileSystem->OpenVolume,
            2,
            FileSystem,
            &Root
        );

    if(EFI_ERROR(Status))
    {
        DBG_PUTS("[NBLD] OpenVolume FAILED\n");
        return Status;
    }
    DBG_PUTS("[NBLD] Volume opened\n");

    /* Initialize the trusted key table before accepting any signed boot
     * asset. NVTX is diagnostic, so its disk work is deferred until the
     * signed animation has completed its first playback. */
    neb_verify_init();
    DBG_PUTS("[NBLD] Trust table initialized\\n");

    /* The trust-anchor/revocation policy itself is monotonic per device. */
    Status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_TRUST_POLICY, NEB_VERIFY_TRUST_POLICY_VERSION);
    if (EFI_ERROR(Status)) {
        DBG_PUTS("[NBLD] trust policy rollback or TPM enforcement failure\n");
        return EFI_SECURITY_VIOLATION;
    }

    /*
     * Start the signed boot animation before reading NBT/NCFG or selecting
     * an NBM. The trust table, firmware time and TPM policy are ready here.
     * Animation failure is non-fatal: recovery and text boot paths remain
     * available if the display asset is absent or the GOP cannot render it.
     */
    Status = NbaDisplayShow(Root);
    EFI_STATUS nba_status = Status;

    /* Diagnostic logging is not on the pre-animation critical path. */
    Status = NvtxInit(Root);
    if (EFI_ERROR(Status)) {
        DBG_PUTS("[NBLD] NVTX unavailable; continuing without file logging\\n");
    }

    if (EFI_ERROR(nba_status)) {
        NvtxLog("BOOT0028", NVTX_SEVERITY_WARN, "NBA_", "boot",
                "animation", "NBA animation unavailable; continuing boot");
        DBG_PUTS("[NBA] Animation unavailable; continuing boot\\n");
    } else {
        NvtxLog("BOOT0029", NVTX_SEVERITY_INFO, "NBA_", "boot",
                "animation", "NBA animation completed");
    }

    NvtxLog("BOOT0001", NVTX_SEVERITY_INFO, "NBLD", "boot", "init_start",
            "Nebuloader started");
    NvtxLog("BOOT0002", NVTX_SEVERITY_INFO, "NBLD", "boot", "init_done",
            "Initialization complete");
    DBG_PUTS("[NBLD] NvtxLog OK\n");

    NvtxLog("BOOT0008", NVTX_SEVERITY_INFO, "NBLD", "boot", "boot_prep",
            "Boot preparation initiated");
    DBG_PUTS("[NBLD] Boot prep logged\n");

    /* --- NBT/NBM boot path --- */

    DBG_PUTS("[NBLD] Opening NBT file...\n");
    Status =
        uefi_call_wrapper(
            Root->Open,
            5,
            Root,
            &File,
            L"\\EFI\\NEBULON\\nebulon.nbt",
            EFI_FILE_MODE_READ,
            0
        );

    if(EFI_ERROR(Status))
    {
        DBG_PUTS("[NBLD] NBT open FAILED\n");
        NvtxLogFail("BOOT0003", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_open",
                    "Failed to open NBT file", (uint32_t)Status);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }
    DBG_PUTS("[NBLD] NBT file opened\n");

    Status = NbtOpenFromFile(File, &Table);
    DBG_PUTS("[NBLD] NbtOpenFromFile returned\n");

    if(EFI_ERROR(Status))
    {
        DBG_PUTS("[NBLD] NbtOpenFromFile FAILED\n");
        NvtxLogFail("BOOT0004", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_open",
                    "Failed to parse NBT", (uint32_t)Status);
        uefi_call_wrapper(File->Close, 1, File);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    uefi_call_wrapper(File->Close, 1, File);
    DBG_PUTS("[NBLD] NBT parsed OK\n");

    /* Validate NBT header fields before proceeding */
    DBG_PUTS("[NBLD] Validating NBT...\n");
    if(Table.table->header.entry_count > NBT_MAX_ENTRIES)
    {
        DBG_PUTS("[NBLD] NBT validation FAILED: entry_count\n");
        NvtxLogFail("BOOT0004", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_validate",
                    "NBT entry count exceeds maximum", Table.table->header.entry_count);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    if(Table.table->header.string_table_size > NBT_MAX_STRING_SIZE)
    {
        DBG_PUTS("[NBLD] NBT validation FAILED: string_table_size\n");
        NvtxLogFail("BOOT0004", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_validate",
                    "NBT string table size exceeds maximum", Table.table->header.string_table_size);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    if(Table.table->header.string_table_offset >= Table.table->header.table_size)
    {
        DBG_PUTS("[NBLD] NBT validation FAILED: string_table_offset\n");
        NvtxLogFail("BOOT0004", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_validate",
                    "NBT string table offset out of bounds", 0);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }
    DBG_PUTS("[NBLD] NBT validation OK\n");

    /* Verify NBT signature (Ed25519) */
    {
        DBG_PUTS("[NBLD] Verifying NBT signature...\n");
        NEB_VERIFY_RESULT vrc = neb_verify_nbt(
            (const uint8_t *)Table.table, Table.size
        );
        if(vrc != NEB_VERIFY_OK)
        {
            NvtxLogFail("BOOT0015", NVTX_SEVERITY_CRITICAL, "NBT_", "boot", "nbt_verify",
                        neb_verify_result_str(vrc), (uint32_t)(-vrc));
            return boot_recovery_standalone(ImageHandle, SystemTable, Root);
        }
        NvtxLog("BOOT0016", NVTX_SEVERITY_INFO, "NBT_", "boot", "nbt_verify",
                "NBT signature verified");
        {
            EFI_STATUS rollback_status = NebTpmEnforceSecurityVersion(
                NEB_TPM_ARTIFACT_NBT,
                neb_verify_security_version((const uint8_t *)Table.table, Table.size));
            if (EFI_ERROR(rollback_status))
                return boot_recovery_standalone(ImageHandle, SystemTable, Root);
        }
        DBG_PUTS("[NBLD] NBT verified OK\n");
    }

    NvtxLog("BOOT0008", NVTX_SEVERITY_INFO, "NBLD", "boot", "config_load",
            "Boot table loaded");

    if(Table.table->header.entry_count == 0)
    {
        NvtxLogFail("BOOT0011", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "config_load",
                    "No boot entries in NBT", 0);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    NBT_ENTRY *Entry = NULL;
    Status = find_nbt_entry_by_priority(&Table, 1, &Entry);

    if(EFI_ERROR(Status) || Entry == NULL)
    {
        NvtxLogFail("BOOT0011", NVTX_SEVERITY_CRITICAL, "NBLD", "boot", "config_load",
                    "No priority-1 entry found", 0);
        return boot_recovery_standalone(ImageHandle, SystemTable, Root);
    }

    DBG_PUTS("[NBLD] Executing boot entry...\n");
    Status =
        execute_boot_entry(
            ImageHandle,
            SystemTable,
            Root,
            &Table,
            Entry,
            0
        );

    /* NVTX is already flushed inside execute_boot_entry before NBM jump.
     * Any log calls here are no-ops (logger destroyed). */

    while(1)
    {
        __asm__ __volatile__("hlt");
    }

    return EFI_SUCCESS;
}
