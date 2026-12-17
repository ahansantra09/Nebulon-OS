/* Generated from log/event-codes.csv; do not hand-edit the event table. */
#include "nvtx_builtin.h"
#include <string.h>
#include <string.h>

static const nvtx_provider_manifest builtin_providers[] = {
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Nebulon Boot Loader", 0 },
    { "1f6d7e10-4a12-4b20-8f01-000000000002", "Nebulon Boot Table", 0 },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Nebulon Boot Manager", 0 },
    { "1f6d7e10-4a12-4b20-8f01-000000000004", "Nebulon Configuration", 0 },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Nebulon Security", 0 },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "Nebulon Event Log", 0 },
};

static const nvtx_event_manifest builtin_events[] = {
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0001", "NBLD", "boot", 1, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "init_start", "Nebuloader started" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0002", "NBLD", "boot", 2, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "init_done", "Initialization complete" },
    { "1f6d7e10-4a12-4b20-8f01-000000000002", "Boot", "BOOT0003", "NBT_", "boot", 3, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbt_open", "Network boot table open" },
    { "1f6d7e10-4a12-4b20-8f01-000000000002", "Boot", "BOOT0004", "NBT_", "boot", 4, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 1, NVTX_EVENT_CRITICAL, 0, "nbt_open", "Critical: NBT missing" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0005", "NBM_", "boot", 5, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbm_exec", "NBM execution started" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0006", "NBM_", "boot", 6, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbm_exec", "NBM load warning" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0007", "NBM_", "boot", 7, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 2, NVTX_EVENT_CRITICAL, 0, "nbm_exec", "Critical: NBM fail" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0008", "NBLD", "boot", 8, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "boot_prep", "Boot preparation" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0009", "NBLD", "boot", 9, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "boot_exec", "Booting OS" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0010", "NBLD", "boot", 10, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "boot_done", "Boot complete" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0011", "NBLD", "boot", 11, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 3, NVTX_EVENT_CRITICAL, 0, "boot_exec", "Critical: Boot failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0012", "NBLD", "boot", 12, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "config_load", "Config loaded" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0013", "NBLD", "boot", 13, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "config_warn", "Config warning" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0014", "NBM_", "boot", 14, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbm_init", "NBM init" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0015", "NBM_", "boot", 15, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbm_done", "NBM complete" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0001", "NBM_", "boot", 1, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "entry", "Kernel loader initialized" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0002", "NBM_", "boot", 2, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nxfs_search", "Searching NXFS partition" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0003", "NBM_", "boot", 3, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nxfs_search", "NXFS partition located" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0004", "NBM_", "boot", 4, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 1, NVTX_EVENT_CRITICAL, 0, "nxfs_search", "NXFS partition absent" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0005", "NBM_", "boot", 5, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nvl_read", "Reading NVL header" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0006", "NBM_", "boot", 6, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 2, NVTX_EVENT_CRITICAL, 0, "nvl_read", "NVL header invalid" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0007", "NBM_", "boot", 7, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nvl_read", "NVL header validated" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0008", "NBM_", "boot", 8, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "kern_path", "Resolving kernel path" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0009", "NBM_", "boot", 9, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 3, NVTX_EVENT_CRITICAL, 0, "kern_path", "Kernel file absent" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0010", "NBM_", "boot", 10, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "kern_load", "Loading kernel file" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0011", "NBM_", "boot", 11, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 4, NVTX_EVENT_CRITICAL, 0, "kern_load", "Kernel read failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0012", "NBM_", "boot", 12, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 5, NVTX_EVENT_CRITICAL, 0, "kern_load", "Kernel file empty" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0013", "NBM_", "boot", 13, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "kern_load", "Kernel loaded" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0014", "NBM_", "boot", 14, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "elf_parse", "Validating ELF header" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0015", "NBM_", "boot", 15, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 6, NVTX_EVENT_CRITICAL, 0, "elf_parse", "ELF validation failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0016", "NBM_", "boot", 16, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "elf_parse", "ELF entry point parsed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0017", "NBM_", "boot", 17, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "kern_load", "Kernel ELF loaded" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0018", "NBM_", "boot", 18, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "gop_info", "Framebuffer info obtained" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0019", "NBM_", "boot", 19, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "gop_info", "No GOP found" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0020", "NBM_", "boot", 20, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "acpi", "ACPI RSDP found" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0021", "NBM_", "boot", 21, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "acpi", "No ACPI RSDP found" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0022", "NBM_", "boot", 22, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 7, NVTX_EVENT_CRITICAL, 0, "memmap", "Memory map failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0023", "NBM_", "boot", 23, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "memmap", "Memory map collected" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0024", "NBM_", "boot", 24, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "ncfg_reset", "Resetting NCFG fail count" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0025", "NBM_", "boot", 25, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "ncfg_reset", "No NCFG path skipped" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0026", "NBM_", "boot", 26, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "ncfg_reset", "NCFG fail count reset" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0027", "NBM_", "boot", 27, 3, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 8, 0, 0, "ncfg_reset", "NCFG reset failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "NBM_0028", "NBM_", "boot", 28, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "boot_ctx", "Boot context built" },
    { "1f6d7e10-4a12-4b20-8f01-000000000002", "Boot", "BOOT0027", "NBT_", "boot", 27, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 4, NVTX_EVENT_CRITICAL, 0, "nbt_verify", "Critical: NBT signature failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000002", "Boot", "BOOT0016", "NBT_", "boot", 16, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbt_verify", "NBT signature verified" },
    { "1f6d7e10-4a12-4b20-8f01-000000000004", "Boot", "BOOT0017", "NCFG", "boot", 17, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 5, NVTX_EVENT_CRITICAL, 0, "ncfg_verify", "Critical: NCFG signature failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000004", "Boot", "BOOT0018", "NCFG", "boot", 18, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "ncfg_verify", "NCFG signature verified" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0019", "NBM_", "boot", 19, 1, 0, 0, 0, UINT64_C(0) | UINT64_C(2), 6, NVTX_EVENT_CRITICAL, 0, "nbm_verify", "Critical: NBM signature failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000003", "Boot", "BOOT0020", "NBM_", "boot", 20, 4, 0, 0, 0, UINT64_C(0), 0, 0, 0, "nbm_verify", "NBM signature verified" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0021", "SECU", "security", 21, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 7, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "nbt_verify", "Critical: NBT untrusted key" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0022", "SECU", "security", 22, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 8, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "ncfg_verify", "Critical: NCFG untrusted key" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0023", "SECU", "security", 23, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 9, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "nbm_verify", "Critical: NBM untrusted key" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0024", "SECU", "security", 24, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 10, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "nbt_verify", "Critical: NBT version rollback" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0025", "SECU", "security", 25, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 11, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "ncfg_verify", "Critical: NCFG version rollback" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "BOOT0026", "SECU", "security", 26, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 12, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "nbm_verify", "Critical: NBM version rollback" },
    { "1f6d7e10-4a12-4b20-8f01-000000000001", "Boot", "BOOT0028", "NBLD", "boot", 28, 3, 0, 0, 0, UINT64_C(0), 0, 0, 0, "log_clear", "Log cleared" },
    { "1f6d7e10-4a12-4b20-8f01-000000000005", "Security", "EVLG0001", "SECU", "security", 1, 3, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 100, NVTX_EVENT_AUDIT | 0, 0, "access_denied", "Event logging access denied" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0002", "NLOG", "eventlog", 2, 3, 0, 0, 0, UINT64_C(1), 101, NVTX_EVENT_AUDIT | 0, 0, "queue_overflow", "Event logging queue overflow" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0003", "NLOG", "eventlog", 3, 3, 0, 0, 0, UINT64_C(1), 102, NVTX_EVENT_AUDIT | 0, 0, "channel_clear", "Event channel cleared" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0004", "NLOG", "eventlog", 4, 3, 0, 0, 0, UINT64_C(1), 103, NVTX_EVENT_AUDIT | 0, 0, "forward_failure", "Remote event forwarding failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0005", "NLOG", "eventlog", 5, 4, 0, 0, 0, UINT64_C(1), 104, NVTX_EVENT_AUDIT | 0, 0, "channel_state", "Event channel state changed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0006", "NLOG", "eventlog", 6, 3, 0, 0, 0, UINT64_C(1), 105, NVTX_EVENT_AUDIT | 0, 0, "rate_limited", "Event producer rate limited" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0007", "NLOG", "eventlog", 7, 1, 0, 0, 0, UINT64_C(1) | UINT64_C(2), 106, NVTX_EVENT_AUDIT | NVTX_EVENT_CRITICAL, 0, "archive_failure", "Event archive rotation failed" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0008", "NLOG", "eventlog", 8, 4, 0, 0, 0, UINT64_C(1), 107, NVTX_EVENT_AUDIT | 0, 0, "message_redacte", "Sensitive event data redacted" },
    { "1f6d7e10-4a12-4b20-8f01-000000000006", "System", "EVLG0009", "NLOG", "eventlog", 9, 4, 0, 0, 0, UINT64_C(1), 108, NVTX_EVENT_AUDIT | 0, 0, "provider_regist", "Event provider registered" },
};

enum nvtx_service_status nvtx_service_register_builtin_catalog(NVTX_SERVICE *service, uint64_t principal)
{
    if (!service) return NVTX_SERVICE_INVALID;
    for (size_t i = 0; i < sizeof(builtin_providers)/sizeof(builtin_providers[0]); ++i) {
        enum nvtx_service_status st = nvtx_service_register_provider(service, principal, &builtin_providers[i]);
        if (st != NVTX_SERVICE_SUCCESS) return st;
    }
    for (size_t i = 0; i < sizeof(builtin_events)/sizeof(builtin_events[0]); ++i) {
        enum nvtx_service_status st = nvtx_service_register_event(service, principal, &builtin_events[i]);
        if (st != NVTX_SERVICE_SUCCESS) return st;
    }
    return NVTX_SERVICE_SUCCESS;
}

const nvtx_event_manifest *nvtx_builtin_find_event(
    const char *event_code, const nvtx_provider_manifest **out_provider)
{
    if (out_provider)
        *out_provider = NULL;
    if (!event_code)
        return NULL;
    for (size_t i = 0; i < sizeof(builtin_events) / sizeof(builtin_events[0]); ++i) {
        const nvtx_event_manifest *event = &builtin_events[i];
        if (strcmp(event->event_code, event_code) != 0)
            continue;
        for (size_t j = 0; j < sizeof(builtin_providers) /
                                sizeof(builtin_providers[0]); ++j) {
            if (strcmp(builtin_providers[j].guid, event->provider_guid) == 0) {
                if (out_provider)
                    *out_provider = &builtin_providers[j];
                return event;
            }
        }
        return NULL;
    }
    return NULL;
}


const nvtx_event_manifest *nvtx_builtin_find_event(const char *event_code)
{
    if (!event_code)
        return NULL;
    for (size_t i = 0; i < sizeof(builtin_events) / sizeof(builtin_events[0]); ++i)
        if (strcmp(builtin_events[i].event_code, event_code) == 0)
            return &builtin_events[i];
    return NULL;
}

const nvtx_provider_manifest *nvtx_builtin_find_provider(const char *provider_guid)
{
    if (!provider_guid)
        return NULL;
    for (size_t i = 0; i < sizeof(builtin_providers) / sizeof(builtin_providers[0]); ++i)
        if (strcmp(builtin_providers[i].guid, provider_guid) == 0)
            return &builtin_providers[i];
    return NULL;
}
