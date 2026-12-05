/*
 * ============================================================
 * Nebulon Boot Module – Kernel Loader
 *
 * File:
 * Nebulon_OS.c
 *
 * Purpose:
 * This NBM module is responsible for the final stage
 * of the boot process:
 *
 *   1. Find the NXFS partition (partition 2) via Block I/O
 *   2. Parse the NXFS volume (NVL header, MFT)
 *   3. Load the kernel (.nkrn) from /Nebulon/System32/nbkrnl.nkrn
 *   4. Collect UEFI firmware info (memory map, framebuffer, RSDP)
 *   5. Call ExitBootServices
 *   6. Set up the NKRN_BOOT_CONTEXT
 *   7. Jump to the kernel entry point
 *
 * All UEFI calls are routed through nebuloader_call_efi()
 * which handles the SysV -> MS x64 ABI conversion.
 *
 * ============================================================
 */

#include "nbm_context.h"
#include "neb_verify.h"
#include <nbdrv_format.h>
#include <efi.h>

/*
 * NVTX severity levels (matches nvtx_format.h).
 * Defined here to avoid pulling the full NVTX
 * header into standalone NBM modules.
 */
#define NVTX_SEVERITY_INFO     0
#define NVTX_SEVERITY_WARN     1
#define NVTX_SEVERITY_CRITICAL 2


/*
 * NVTX logging through context function pointers.
 * NULL-safe wrappers. The context is set once at
 * nbm_main entry and used throughout.
 */

static NBM_CONTEXT *g_nbm_ctx = NULL;

#define NB_LOG(ev, sev, comp, src, task, msg) \
    do { if(g_nbm_ctx && g_nbm_ctx->NvtxLog) \
        g_nbm_ctx->NvtxLog(ev, sev, comp, src, task, msg); \
    } while(0)

#define NB_LOGFAIL(ev, sev, comp, src, task, msg, err) \
    do { if(g_nbm_ctx && g_nbm_ctx->NvtxLogFail) \
        g_nbm_ctx->NvtxLogFail(ev, sev, comp, src, task, msg, err); \
    } while(0)

typedef NEB_VERIFY_RESULT (*NBM_PAYLOAD_VERIFY_FN)(const uint8_t *, size_t);

static EFI_STATUS
nbm_verify_payload(
    NBM_CONTEXT *context,
    void *buffer,
    uint64_t *file_size,
    NBM_PAYLOAD_VERIFY_FN verify,
    const char *description
)
{
    NEB_VERIFY_RESULT result;
    EFI_STATUS status;

    if(context == NULL || buffer == NULL || file_size == NULL || verify == NULL ||
       *file_size < NEB_VERIFY_SIG_BLOCK_SIZE ||
       context->TpmEnforceSecurityVersion == NULL ||
       context->TpmMeasureVerifiedImage == NULL)
        return EFI_SECURITY_VIOLATION;

    NB_LOG("NBM0046", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_verify", "Checking signed boot payload");
    NB_LOG("NBM0058", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_verify", "Entering payload signature verifier");
    result = verify((const uint8_t *)buffer, (size_t)*file_size);
    NB_LOG("NBM0059", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_verify", "Payload signature verifier returned");
    if(result != NEB_VERIFY_OK) {
        NB_LOGFAIL("NBM0040", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                   "payload_verify", neb_verify_result_str(result), (uint32_t)(-result));
        return EFI_SECURITY_VIOLATION;
    }

    NB_LOG("NBM0047", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_verify", "Boot payload signature accepted");
    status = context->TpmEnforceSecurityVersion(
        neb_verify_security_version((const uint8_t *)buffer, (size_t)*file_size));
    if(EFI_ERROR(status)) {
        NB_LOGFAIL("NBM0041", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                   "payload_rollback", "Payload rollback rejected", (uint32_t)status);
        return EFI_SECURITY_VIOLATION;
    }

    NB_LOG("NBM0048", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_rollback", "Boot payload security version accepted");
    status = context->TpmMeasureVerifiedImage(buffer, *file_size, description);
    if(EFI_ERROR(status)) {
        NB_LOGFAIL("NBM0042", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                   "payload_measure", "Payload measurement failed", (uint32_t)status);
        return EFI_SECURITY_VIOLATION;
    }

    NB_LOG("NBM0049", NVTX_SEVERITY_INFO, "NBM_", "security",
           "payload_measure", "Boot payload TPM measurement complete");
    *file_size -= NEB_VERIFY_SIG_BLOCK_SIZE;
    return EFI_SUCCESS;
}

#define NB_SHUTDOWN() \
    do { if(g_nbm_ctx && g_nbm_ctx->NvtxShutdown) \
        g_nbm_ctx->NvtxShutdown(); \
    } while(0)


/*
 * NKRN Boot Context – passed to the kernel.
 * Replicated here to avoid cross-module header deps.
 */

#pragma pack(1)

typedef struct
{
    void     *memory_map;
    uint64_t  memory_map_entries;
    uint64_t  rsdp_address;
    uint64_t  framebuffer_address;
    uint32_t  framebuffer_width;
    uint32_t  framebuffer_height;
    uint32_t  framebuffer_pitch;
    uint32_t  framebuffer_format;
    uint64_t  kernel_address;
    uint64_t  kernel_size;
    uint64_t  initrd_address;
    uint64_t  initrd_size;
    uint32_t  boot_drive;
    uint64_t  nxfs_nbdrv_address;
    uint64_t  nxfs_nbdrv_size;
    uint64_t  driver_list_address;
    uint64_t  driver_list_count;
    uint8_t   reserved[224];
} NKRN_BOOT_CONTEXT;

#pragma pack()

typedef void (*NKRN_ENTRY)(NKRN_BOOT_CONTEXT *);


/*
 * NKRN header
 */

#define NKRN_MAGIC 0x304E4B52

#pragma pack(1)

typedef struct
{
    uint32_t magic;
    uint16_t version_major;
    uint16_t version_minor;
    uint16_t architecture;
    uint16_t module_type;
    uint32_t flags;
    uint64_t image_size;
    uint64_t entry_point;
    uint64_t preferred_base;
    uint32_t section_count;
    uint32_t relocation_count;
    uint64_t section_table_offset;
    uint64_t relocation_table_offset;
    uint64_t import_table_offset;
    uint64_t export_table_offset;
    uint32_t import_count;
    uint32_t export_count;
    uint64_t checksum;
    uint8_t  module_id[16];
    uint8_t  reserved[64];
} NKRN_HEADER;


/*
 * NKRN section descriptor (matches kernel/nkrn/include/nkrn_types.h)
 */
typedef struct
{
    char     name[64];
    uint32_t type;
    uint32_t flags;
    uint64_t file_offset;
    uint64_t virtual_address;
    uint64_t file_size;
    uint64_t memory_size;
    uint64_t alignment;
} NKRN_SECTION;

/*
 * NKRN relocation entry
 */
typedef struct
{
    uint64_t offset;
    uint64_t addend;
    uint32_t type;
    uint32_t section;
} NKRN_RELOCATION;

/*
 * NKRN relocation types
 */
#define NKRN_RELOC_ABSOLUTE64   1
#define NKRN_RELOC_RELATIVE64   2
#define NKRN_RELOC_RELATIVE32   3
#define NKRN_RELOC_POINTER      4

#pragma pack()


/*
 * Minimal ELF64 types for kernel loading.
 */

#define PT_LOAD     1
#define PT_DYNAMIC  2

#define DT_NULL     0
#define DT_RELA     7
#define DT_RELASZ   8
#define DT_RELAENT  9

#define R_X86_64_RELATIVE  8

#pragma pack(1)

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

typedef struct {
    int64_t  d_tag;
    union {
        uint64_t d_val;
        uint64_t d_ptr;
    } d_un;
} Elf64_Dyn;

#pragma pack()


/*
 * ============================================================
 * NXFS On-Disk Structures (packed, read-only subset)
 * ============================================================
 */

#pragma pack(1)

/* NVL magic */
#define NVL_MAGIC   0x4E564C56  /* "NVLV" */

/* NVL header at sector 0 of the partition (matches host compiler layout) */
typedef struct {
    uint32_t        magic;
    uint16_t        version_major;
    uint16_t        version_minor;
    uint32_t        flags;
    uint8_t         volume_uuid[16];
    char            volume_label[64];
    uint32_t        _pad0;              /* compiler padding before uint64_t */
    uint64_t        total_sectors;
    uint32_t        sector_size;
    uint32_t        cluster_size;
    uint64_t        mft_start;
    uint64_t        mft_mirror_start;
    uint64_t        journal_start;
    uint64_t        journal_size;
    uint64_t        bitmap_start;
    uint64_t        bitmap_size;
    uint64_t        nmt_start;
    uint64_t        nmt_size;
    uint64_t        nacl_start;
    uint64_t        nacl_size;
    uint64_t        nqt_start;
    uint64_t        nqt_size;
    uint64_t        nix_start;
    uint64_t        nix_size;
    uint64_t        data_start;
    uint64_t        data_size;
    uint32_t        checksum;
    uint8_t         reserved[384];
} nxfs_nvl_header_t;

/* MFT record header */
#define NXFS_MFT_RECORD_SIZE  1024
#define MFT_FLAG_IN_USE       0x01
#define MFT_FLAG_DIRECTORY    0x02

typedef struct {
    uint32_t        magic;          /* "FILE" = 0x45494C46 */
    uint16_t        update_seq_offset;
    uint16_t        update_seq_size;
    uint64_t        log_seq;
    uint16_t        sequence;
    uint16_t        hard_link_count;
    uint16_t        attrs_offset;
    uint16_t        flags;
    uint32_t        bytes_used;
    uint32_t        bytes_allocated;
    uint64_t        base_mft_record;
    uint16_t        next_attr_id;
    uint16_t        reserved;
    uint32_t        mft_record_num;
    uint32_t        checksum;
} nxfs_mft_record_t;

/* Attribute types */
#define ATTR_END             0xFFFFFFFF
#define ATTR_FILE_NAME       0x00000030
#define ATTR_DATA            0x00000080
#define ATTR_INDEX_ROOT      0x00000090
#define ATTR_INDEX_ALLOC     0x000000A0

/* Attribute header */
typedef struct {
    uint32_t        type;
    uint32_t        length;
    uint8_t         non_resident;
    uint8_t         name_length;
    uint16_t        name_offset;
    uint16_t        flags;
    uint16_t        attribute_id;
} nxfs_attr_header_t;

/* Filename attribute (after attr header) */
typedef struct {
    uint64_t        parent_directory;
    uint64_t        creation_time;
    uint64_t        modification_time;
    uint64_t        mft_change_time;
    uint64_t        access_time;
    uint64_t        file_size;
    uint64_t        allocated_size;
    uint32_t        file_attributes;
    uint32_t        ea_length;
    uint32_t        filename_length;   /* in bytes (wchar_t) */
    uint8_t         namespace;
    uint8_t         _pad1;             /* alignment to wchar_t */
    uint16_t        _pad2;
    wchar_t         filename[1];       /* variable */
} nxfs_attr_filename_t;

/* Non-resident attribute header extension */
typedef struct {
    uint64_t        lowest_vcn;
    uint64_t        highest_vcn;
    uint16_t        data_runs_offset;
    uint16_t        compression_unit;
    uint32_t        reserved;
    uint64_t        allocated_size;
    uint64_t        data_size;
    uint64_t        initialized_size;
} nxfs_attr_nonres_t;

/* Index root header (inside ATTR_INDEX_ROOT) */
typedef struct {
    uint32_t        index_type;     /* 0=small, 1=large */
    uint32_t        collation_rule;
    uint32_t        index_block_size;
    uint8_t         clusters_per_index_block;
    uint8_t         reserved[3];
} nxfs_index_root_t;

/* Index entry header */
typedef struct {
    uint64_t        file_ref;
    uint16_t        sequence;
    uint16_t        entry_length;
    uint16_t        filename_length;
    uint16_t        reserved;
} nxfs_index_entry_t;

/* Index block header (for INDEX_ALLOC overflow blocks) */
#define INDEX_BLOCK_MAGIC 0x44584E49  /* "INDX" */

typedef struct {
    uint32_t        magic;
    uint16_t        update_seq_offset;
    uint16_t        update_seq_size;
    uint64_t        log_seq;
    uint64_t        index_block_vcn;
    uint32_t        index_entry_offset;
    uint32_t        index_entry_length;
    uint32_t        allocated_size;
    uint32_t        flags;
} nxfs_index_block_t;

/* Data run */
typedef struct {
    int64_t         offset;
    uint64_t        length;
} nxfs_data_run_t;

#define NXFS_MAX_EXTENTS 128
#define NXFS_MAX_NAME    256
#define NXFS_ROOT_DIR    5

#pragma pack()


/*
 * ============================================================
 * External ABI wrapper
 * ============================================================
 */

extern __attribute__((visibility("hidden")))
void *
nebuloader_call_efi(
    void *Function,
    unsigned long ArgCount,
    ...
);


/*
 * EFI GUIDs
 */

static EFI_GUID LoadedImgGuid =
{
    0x5B1B31A1, 0x9562, 0x11d2,
    { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static EFI_GUID SimpleFsGuid =
{
    0x964E5B22, 0x6459, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static EFI_GUID GraphicsOutputGuid =
{
    0x9042A9DE, 0x23DC, 0x4A38,
    { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A }
};

static EFI_GUID Acpi20Guid =
{
    0x8868E871, 0xE4F1, 0x11D3,
    { 0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81 }
};

static EFI_GUID Acpi10Guid =
{
    0xEB9D2D2F, 0x2D88, 0x11D3,
    { 0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D }
};

static EFI_GUID BlockIoProtocolGuid =
{
    0x964E5B21, 0x6459, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static EFI_GUID DevicePathProtocolGuid =
{
    0x09576E91, 0x6D3F, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};


/*
 * ============================================================
 * NCFG Binary Types (replicated to avoid cross-module deps)
 * ============================================================
 */

#pragma pack(push, 1)

typedef struct {
    uint32_t magic;
    uint16_t version_major;
    uint16_t version_minor;
    uint32_t file_size;
    uint32_t section_count;
    uint32_t key_count;
    uint32_t section_offset;
    uint32_t key_offset;
    uint32_t string_offset;
    uint32_t string_size;
    uint32_t security_offset;
    uint32_t flags;
    uint8_t  reserved[8];
} NBM_NCFG_HEADER;

typedef struct {
    uint32_t name_offset;
    uint16_t name_length;
    uint16_t key_count;
    uint32_t key_start_index;
    uint8_t  reserved[4];
} NBM_NCFG_SECTION;

typedef struct {
    uint32_t key_offset;
    uint16_t key_length;
    uint16_t value_type;
    uint32_t value_offset;
    uint16_t value_length;
    uint8_t  reserved[2];
} NBM_NCFG_KEY;

typedef struct {
    uint32_t checksum;
    uint32_t signature_algorithm;
    uint8_t  signature[228];
    uint8_t  reserved[24];
} NBM_NCFG_SECURITY;

#pragma pack(pop)


/*
 * ============================================================
 * CRC32 for NCFG integrity
 * ============================================================
 */

static uint32_t nbm_crc32(const void *data, uint32_t size)
{
    uint32_t crc = 0xFFFFFFFF;
    const uint8_t *p = (const uint8_t *)data;

    for(uint32_t i = 0; i < size; i++)
    {
        uint32_t byte = p[i];
        crc = crc ^ byte;
        for(int j = 0; j < 8; j++)
        {
            uint32_t mask = -(crc & 1);
            crc = (crc >> 1) ^ (0xEDB88320 & mask);
        }
    }

    return crc ^ 0xFFFFFFFF;
}


/*
 * ============================================================
 * Minimal string helpers for NCFG
 * ============================================================
 */

static int nbm_memcmp(const void *a, const void *b, uint32_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for(uint32_t i = 0; i < n; i++)
    {
        if(pa[i] != pb[i])
            return (int)pa[i] - (int)pb[i];
    }
    return 0;
}


/*
 * Serial debug output - wrapped in NEBULON_DEBUG
 */
#ifdef NEBULON_DEBUG


static inline unsigned char inb(unsigned short port)
{
    unsigned char val;
    __asm__ __volatile__("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void serial_putc(char c)
{
    int timeout = 100000;
    while ((inb(0x3FD) & 0x20) == 0 && --timeout) {}
    if(timeout > 0) outb(0x3F8, c);
}



#define DBG_PUTS(s)      DBG_PUTS(s)
#define DBG_PHEX64(v)    DBG_PHEX64(v)

#else

#define DBG_PUTS(s)      ((void)0)
#define DBG_PHEX64(v)    ((void)0)

#endif /* NEBULON_DEBUG */


/*
 * ============================================================
 * NCFG Fail Count Reset (in-place modification)
 *
 * Modifies the NCFG binary buffer to set Boot.fail = "0"
 * and recomputes CRC32.
 *
 * Returns 0 on success, -1 on error.
 * ============================================================
 */

static int nbm_ncfg_reset_fail_count(void *buf, uint32_t size)
{
    if(buf == NULL || size < 64)
    {
        return -1;
    }

    NBM_NCFG_HEADER *hdr = (NBM_NCFG_HEADER *)buf;

    /* Validate magic: 0x4647434E "NCFG" */
    if(hdr->magic != 0x4647434E)
    {
        return -1;
    }

    /* Bounds check */
    if(hdr->section_offset + hdr->section_count * sizeof(NBM_NCFG_SECTION) > size)
    {
        return -1;
    }
    if(hdr->key_offset + hdr->key_count * sizeof(NBM_NCFG_KEY) > size)
    {
        return -1;
    }
    if(hdr->string_offset + hdr->string_size > size)
    {
        return -1;
    }
    if(hdr->security_offset + 256 > size)
    {
        return -1;
    }

    NBM_NCFG_SECTION *sections =
        (NBM_NCFG_SECTION *)((uint8_t *)buf + hdr->section_offset);
    NBM_NCFG_KEY *keys =
        (NBM_NCFG_KEY *)((uint8_t *)buf + hdr->key_offset);
    char *strings =
        (char *)((uint8_t *)buf + hdr->string_offset);

    /* Find the "Boot" section */
    int boot_found = 0;
    for(uint32_t s = 0; s < hdr->section_count; s++)
    {
        NBM_NCFG_SECTION *sec = &sections[s];
        if(sec->name_length == 4 &&
           nbm_memcmp(strings + sec->name_offset, "Boot", 4) == 0)
        {
            boot_found = 1;
            /* Found Boot section - scan its keys for "fail" */
            for(uint32_t k = 0; k < sec->key_count; k++)
            {
                NBM_NCFG_KEY *key = &keys[sec->key_start_index + k];
                if(key->key_length == 4 &&
                   nbm_memcmp(strings + key->key_offset, "fail", 4) == 0)
                {
                    /* Found fail key - set its value to "0" */
                    if(key->value_offset < hdr->string_size)
                    {
                        strings[key->value_offset] = '0';
                        /* If value is longer than 1 char, null the rest */
                        for(uint16_t i = 1; i < key->value_length; i++)
                        {
                            if(key->value_offset + i < hdr->string_size)
                                strings[key->value_offset + i] = '\0';
                        }
                        key->value_length = 1;
                    }
                    boot_found = 1;
                    break;
                }
            }
            break;
        }
    }

    if(!boot_found)
        return -1;

    /* Recompute CRC32 over everything before security block */
    uint32_t crc = nbm_crc32(buf, hdr->security_offset);

    /* Write new CRC32 */
    NBM_NCFG_SECURITY *sec_block =
        (NBM_NCFG_SECURITY *)((uint8_t *)buf + hdr->security_offset);
    sec_block->checksum = crc;

    return 0;
}


/*
 * Kernel path on NXFS partition (N:/Nebulon/System32/nbkrnl.nkrn)
 */

static char KERNEL_PATH_NXFS[] =
{
    '/','N','e','b','u','l','o','n',
    '/','S','y','s','t','e','m','3','2',
    '/','n','b','k','r','n','l','.','n','k','r','n', 0
};


/*
 * NXFS driver path on NXFS partition (N:/Nebulon/System32/drivers/nxfs.nbdrv)
 */

static char NXFS_DRV_PATH_NXFS[] =
{
    '/','N','e','b','u','l','o','n',
    '/','S','y','s','t','e','m','3','2',
    '/','d','r','i','v','e','r','s',
    '/','n','x','f','s','.','n','b','d','r','v', 0
};


/*
 * Driver list entry for passing to the kernel via boot context.
 */
#define MAX_DRIVER_LIST_ENTRIES 32

#pragma pack(1)
typedef struct {
    uint64_t address;
    uint64_t size;
    char     name[56];
} NKRN_DRIVER_ENTRY;
#pragma pack()


/*
 * Memory map buffer
 */

#define MAX_MEMORY_MAP_SIZE  (1024 * 64)

static UINT8 memory_map_buffer[MAX_MEMORY_MAP_SIZE];


/*
 * UEFI helpers
 */

static int __attribute__((noinline))
efi_error(EFI_STATUS Status)
{
    return (Status & 0x8000000000000000) != 0;
}

static void *efi_alloc_pool(EFI_BOOT_SERVICES *BS, UINTN size)
{
    void *buf = NULL;
    EFI_STATUS st = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->AllocatePool,
        3,
        EfiBootServicesData,
        size,
        &buf
    );
    if (efi_error(st))
        return NULL;
    return buf;
}

static void efi_free_pool(EFI_BOOT_SERVICES *BS, void *buf)
{
    if (buf)
        nebuloader_call_efi((void *)BS->FreePool, 1, buf);
}

/*
 * Allocate pages of EfiLoaderData that persist after ExitBootServices.
 * Used for driver list + driver buffers that must survive into the kernel.
 */
static void *efi_alloc_loader_data(EFI_BOOT_SERVICES *BS, UINTN size)
{
    UINTN num_pages = (size + 0xFFF) / 0x1000;
    void *buf = NULL;
    EFI_STATUS st = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->AllocatePages,
        4,
        (UINTN)AllocateAnyPages,
        (UINTN)EfiLoaderData,
        num_pages,
        &buf
    );
    if (efi_error(st))
        return NULL;
    return buf;
}

static void efi_free_loader_data(EFI_BOOT_SERVICES *BS, void *buf, UINTN size)
{
    if (buf) {
        UINTN num_pages = (size + 0xFFF) / 0x1000;
        nebuloader_call_efi((void *)BS->FreePages, 2, buf, num_pages);
    }
}


/*
 * ============================================================
 * NXFS Boot Reader
 *
 * Minimal read-only NXFS parser for boot-time kernel loading.
 * Reads directly from Block I/O, no full mount required.
 * ============================================================
 */

typedef struct {
    EFI_BOOT_SERVICES       *BS;
    EFI_BLOCK_IO_PROTOCOL   *block_io;
    nxfs_nvl_header_t        header;
    uint64_t                 partition_lba;  /* start LBA of NXFS partition on disk */
} nxfs_boot_vol_t;


/*
 * Read raw sectors from the NXFS partition.
 */
static EFI_STATUS nxfs_boot_read_sectors(
    nxfs_boot_vol_t *vol,
    uint64_t lba_offset,
    uint32_t count,
    void *buf
)
{
    if(vol == NULL || vol->block_io == NULL || buf == NULL ||
       vol->header.sector_size == 0 || vol->header.total_sectors == 0 ||
       count == 0 || lba_offset > vol->header.total_sectors ||
       count > vol->header.total_sectors - lba_offset)
        return EFI_VOLUME_CORRUPTED;

    /* Add partition base LBA for whole-disk I/O */
    uint64_t abs_lba = vol->partition_lba + lba_offset;
    EFI_STATUS st = (EFI_STATUS)nebuloader_call_efi(
        (void *)vol->block_io->ReadBlocks,
        5,
        vol->block_io,
        vol->block_io->Media->MediaId,
        (EFI_LBA)abs_lba,
        (UINTN)(count * vol->header.sector_size),
        buf
    );
    return st;
}


/*
 * Read a cluster from the NXFS partition.
 * cluster_number is relative to the partition start.
 */
static EFI_STATUS nxfs_boot_read_cluster(
    nxfs_boot_vol_t *vol,
    uint64_t cluster,
    void *buf
)
{
    if(vol == NULL || vol->header.sector_size == 0 ||
       vol->header.cluster_size < vol->header.sector_size ||
       (vol->header.cluster_size % vol->header.sector_size) != 0 ||
       vol->header.total_sectors == 0)
        return EFI_VOLUME_CORRUPTED;

    uint32_t spc = vol->header.cluster_size / vol->header.sector_size;
    uint64_t total_clusters =
        (vol->header.total_sectors * (uint64_t)vol->header.sector_size) /
        vol->header.cluster_size;
    if(cluster >= total_clusters || cluster > UINT64_MAX / spc)
        return EFI_VOLUME_CORRUPTED;

    uint64_t lba = cluster * spc;
    return nxfs_boot_read_sectors(vol, lba, spc, buf);
}


/*
 * Read an MFT record by inode number.
 * Returns 0 on success, negative on error.
 */
static int nxfs_boot_read_mft_record(
    nxfs_boot_vol_t *vol,
    uint32_t inode,
    nxfs_mft_record_t *record
)
{
    uint64_t byte_offset = (uint64_t)inode * NXFS_MFT_RECORD_SIZE;
    uint64_t cluster = vol->header.mft_start + (byte_offset / vol->header.cluster_size);
    uint32_t offset_in_cluster = (uint32_t)(byte_offset % vol->header.cluster_size);

    void *cluster_buf = efi_alloc_pool(vol->BS, vol->header.cluster_size);
    if (!cluster_buf)
        return -1;

    EFI_STATUS st = nxfs_boot_read_cluster(vol, cluster, cluster_buf);
    if (efi_error(st)) {
        efi_free_pool(vol->BS, cluster_buf);
        return -1;
    }

    /* Copy the 1024-byte MFT record from the cluster */
    uint8_t *src = (uint8_t *)cluster_buf + offset_in_cluster;
    uint8_t *dst = (uint8_t *)record;

    /* Read up to 1024 bytes, but don't read past cluster boundary */
    uint32_t avail = vol->header.cluster_size - offset_in_cluster;
    uint32_t to_copy = NXFS_MFT_RECORD_SIZE;
    if (to_copy > avail)
        to_copy = avail;

    for (uint32_t i = 0; i < to_copy; i++)
        dst[i] = src[i];
    /* Zero-fill remainder */
    for (uint32_t i = to_copy; i < NXFS_MFT_RECORD_SIZE; i++)
        dst[i] = 0;

    efi_free_pool(vol->BS, cluster_buf);

    /* Verify magic */
    if (record->magic != 0x45494C46)  /* "FILE" */ {
        return -1;
    }

    return 0;
}


/*
 * Find an attribute in an MFT record by type.
 * Returns pointer to attribute header, or NULL.
 */
static nxfs_attr_header_t *nxfs_boot_find_attr(
    nxfs_mft_record_t *record,
    uint32_t attr_type
)
{
    if (record->attrs_offset == 0 || record->bytes_used == 0)
        return NULL;

    uint16_t offset = record->attrs_offset;
    uint16_t max_offset = record->bytes_used;

    while (offset < max_offset) {
        nxfs_attr_header_t *attr = (nxfs_attr_header_t *)((uint8_t *)record + offset);

        if (attr->length < sizeof(nxfs_attr_header_t) || attr->length > (max_offset - offset))
            break;

        if (attr->type == attr_type)
            return attr;
        if (attr->type == ATTR_END || attr->length == 0)
            break;
        offset += attr->length;
    }

    return NULL;
}


/*
 * Parse data runs from a non-resident attribute.
 * Returns number of runs parsed, or 0 on error.
 */
static uint32_t nxfs_boot_parse_data_runs(
    const uint8_t *run_data,
    uint32_t run_size,
    nxfs_data_run_t *runs,
    uint32_t max_runs
)
{
    uint32_t run_count = 0;
    uint32_t pos = 0;

    while (pos < run_size && run_data[pos] != 0 && run_count < max_runs) {
        uint8_t header = run_data[pos++];
        uint8_t len_bytes = header & 0x0F;
        uint8_t off_bytes = (header >> 4) & 0x0F;

        if (len_bytes == 0 || len_bytes > 8 || off_bytes > 8 ||
            pos > run_size || (uint32_t)len_bytes + off_bytes > run_size - pos)
            return 0;

        /* Parse length */
        uint64_t len = 0;
        for (uint8_t i = 0; i < len_bytes; i++)
            len |= (uint64_t)run_data[pos + i] << (i * 8);
        pos += len_bytes;

        /* Parse offset (sign-extended) */
        int64_t off = 0;
        if (off_bytes > 0) {
            uint64_t raw = 0;
            for (uint8_t i = 0; i < off_bytes; i++)
                raw |= (uint64_t)run_data[pos + i] << (i * 8);
            /*
             * Sign-extend only widths smaller than the destination.
             * A full-width (8-byte) offset is already represented as
             * a complete two's-complement uint64_t bit pattern; shifting
             * by 64 is undefined in C and can compile into a trap.
             */
            if (off_bytes < sizeof(raw)) {
                uint32_t bits = (uint32_t)off_bytes * 8U;
                uint64_t sign_bit = UINT64_C(1) << (bits - 1U);
                if (raw & sign_bit)
                    raw |= UINT64_MAX << bits;
            }
            off = (int64_t)raw;
        }
        pos += off_bytes;

        /* Apply previous offset (runs are relative), rejecting overflow. */
        if (run_count > 0) {
            int64_t previous = runs[run_count - 1].offset;
            if ((off > 0 && previous > INT64_MAX - off) ||
                (off < 0 && previous < INT64_MIN - off))
                return 0;
            off += previous;
        }
        if (len == 0 || off < 0)
            return 0;

        runs[run_count].length = len;
        runs[run_count].offset = off;
        run_count++;
    }

    return run_count;
}


/*
 * Case-insensitive wide char comparison.
 * Returns 0 if equal.
 */
static int nxfs_boot_wide_cmp(const wchar_t *a, uint32_t a_len,
                               const wchar_t *b, uint32_t b_len)
{
    if (a_len != b_len)
        return (a_len < b_len) ? -1 : 1;

    for (uint32_t i = 0; i < a_len; i++) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca < cb) return -1;
        if (ca > cb) return 1;
    }
    return 0;
}


/*
 * Compare UEFI 2-byte wchar_t name against on-disk 4-byte Linux wchar_t name.
 * On-disk filenames are stored as uint32_t (Linux sizeof(wchar_t)=4).
 * Returns 0 if equal.
 */
static int nxfs_boot_wide_cmp_disk32(const uint32_t *disk_name, uint32_t disk_char_count,
                                      const wchar_t *uefi_name, uint32_t uefi_len)
{
    if (disk_char_count != uefi_len)
        return (disk_char_count < uefi_len) ? -1 : 1;

    for (uint32_t i = 0; i < uefi_len; i++) {
        uint32_t cd = disk_name[i];
        wchar_t  cu = uefi_name[i];
        if (cd > 0xFFFF) return 1;
        wchar_t dc = (wchar_t)cd;
        if (dc >= 'a' && dc <= 'z') dc -= 32;
        if (cu >= 'a' && cu <= 'z') cu -= 32;
        if (dc < cu) return -1;
        if (dc > cu) return 1;
    }
    return 0;
}


/*
 * Convert a single path component to wide chars.
 * Returns length in wchar_t units.
 */
static uint32_t nxfs_boot_name_to_wide(const char *name, wchar_t *wname, uint32_t max)
{
    uint32_t len = 0;
    while (name[len] && len < max - 1) {
        wname[len] = (wchar_t)(unsigned char)name[len];
        len++;
    }
    wname[len] = 0;
    return len;
}


/*
 * Look up a single name in a directory's INDEX_ROOT (and INDEX_ALLOC if large).
 * Returns the file_ref (inode) on success, 0 on failure.
 */
static uint64_t nxfs_boot_lookup_in_dir(
    nxfs_boot_vol_t *vol,
    uint32_t dir_inode,
    const char *name
)
{
    nxfs_mft_record_t *rec = (nxfs_mft_record_t *)efi_alloc_pool(vol->BS, NXFS_MFT_RECORD_SIZE);
    if (!rec)
        return 0;

    if (nxfs_boot_read_mft_record(vol, dir_inode, rec) != 0) {
        efi_free_pool(vol->BS, rec);
        return 0;
    }

    /* Verify it's a directory */
    if (!(rec->flags & MFT_FLAG_DIRECTORY)) {
        efi_free_pool(vol->BS, rec);
        return 0;
    }

    nxfs_attr_header_t *ia = nxfs_boot_find_attr(rec, ATTR_INDEX_ROOT);
    if (!ia) {
        efi_free_pool(vol->BS, rec);
        return 0;
    }

    nxfs_index_root_t *rh = (nxfs_index_root_t *)((uint8_t *)ia + sizeof(nxfs_attr_header_t));
    uint8_t *entries_start = (uint8_t *)rh + sizeof(nxfs_index_root_t);
    uint32_t entries_size = ia->length - sizeof(nxfs_attr_header_t) - sizeof(nxfs_index_root_t);

    /* Convert search name to wide */
    wchar_t wk[NXFS_MAX_NAME];
    uint32_t wk_len = nxfs_boot_name_to_wide(name, wk, NXFS_MAX_NAME);

    uint64_t result = 0;

    /* Check if there's an INDEX_ALLOC attribute (large index) */
    nxfs_attr_header_t *aa = nxfs_boot_find_attr(rec, ATTR_INDEX_ALLOC);

    /* Small index or root-only search: linear scan of root entries */
    if (!aa || rh->index_type == 0) {
        uint32_t pos = 0;
        while (pos + sizeof(nxfs_index_entry_t) <= entries_size) {
            nxfs_index_entry_t *ie = (nxfs_index_entry_t *)(entries_start + pos);
            if (ie->entry_length == 0)
                break;

            if (ie->filename_length > 0) {
                const uint32_t *ek = (const uint32_t *)((uint8_t *)ie + sizeof(nxfs_index_entry_t));
                uint32_t ekl = ie->filename_length / 4;

                if (nxfs_boot_wide_cmp_disk32(ek, ekl, wk, wk_len) == 0) {
                    result = ie->file_ref;
                    break;
                }
            }
            pos += ie->entry_length;
            if (pos > entries_size) break;
        }
    } else {
        /* Large index: parse INDEX_ALLOC data runs */
        nxfs_attr_nonres_t *nr = (nxfs_attr_nonres_t *)((uint8_t *)aa + sizeof(nxfs_attr_header_t));

        const uint8_t *run_data = (const uint8_t *)nr + nr->data_runs_offset;
        uint32_t run_size = aa->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset;

        nxfs_data_run_t *runs = (nxfs_data_run_t *)efi_alloc_pool(vol->BS, NXFS_MAX_EXTENTS * sizeof(nxfs_data_run_t));
        if (!runs) {
            efi_free_pool(vol->BS, rec);
            return 0;
        }
        uint32_t run_count = nxfs_boot_parse_data_runs(run_data, run_size, runs, NXFS_MAX_EXTENTS);
    NB_LOG("NBM0054", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "data_runs", "NXFS data runs parsed");

        void *idx_buf = efi_alloc_pool(vol->BS, vol->header.cluster_size);
        if (!idx_buf) {
            efi_free_pool(vol->BS, rec);
            return 0;
        }

        for (uint32_t r = 0; r < run_count; r++) {
            for (uint64_t c = 0; c < runs[r].length; c++) {
                uint64_t cl = (uint64_t)(runs[r].offset + (int64_t)c);

                EFI_STATUS st = nxfs_boot_read_cluster(vol, cl, idx_buf);
                if (efi_error(st))
                    continue;

                nxfs_index_block_t *bh = (nxfs_index_block_t *)idx_buf;

                if (bh->magic != INDEX_BLOCK_MAGIC)
                    continue;

                uint8_t *ientries = (uint8_t *)idx_buf + bh->index_entry_offset;
                uint32_t esize = bh->index_entry_length;

                uint32_t pos = 0;
                while (pos + sizeof(nxfs_index_entry_t) <= esize) {
                    nxfs_index_entry_t *ie = (nxfs_index_entry_t *)(ientries + pos);
                    if (ie->entry_length == 0)
                        break;

                    if (ie->filename_length > 0) {
                        const uint32_t *ek = (const uint32_t *)((uint8_t *)ie + sizeof(nxfs_index_entry_t));
                        uint32_t ekl = ie->filename_length / 4;

                        if (nxfs_boot_wide_cmp_disk32(ek, ekl, wk, wk_len) == 0) {
                            result = ie->file_ref;
                            break;
                        }
                    }
                    pos += ie->entry_length;
                }

                if (result != 0)
                    break;
            }
            if (result != 0)
                break;
        }

        efi_free_pool(vol->BS, idx_buf);
        efi_free_pool(vol->BS, runs);
    }

    efi_free_pool(vol->BS, rec);
    return result;
}


/*
 * Resolve a full NXFS path (e.g. "/Nebulon/System32/nbkrnl.nkrn")
 * to an inode number. Returns 0 on failure.
 */
static uint64_t nxfs_boot_resolve_path(
    nxfs_boot_vol_t *vol,
    const char *path
)
{
    const char *p = path;
    if (*p == '/') p++;

    uint64_t current = NXFS_ROOT_DIR;

    while (*p) {
        const char *start = p;
        while (*p && *p != '/') p++;
        uint32_t len = (uint32_t)(p - start);

        if (*p == '/') p++;

        if (len == 0 || len >= NXFS_MAX_NAME)
            continue;

        char component[NXFS_MAX_NAME];
        for (uint32_t i = 0; i < len; i++)
            component[i] = start[i];
        component[len] = '\0';

        current = nxfs_boot_lookup_in_dir(vol, (uint32_t)current, component);
        if (current == 0) {
            return 0;
        }
    }

    return current;
}


/*
 * Read a file's data content from NXFS.
 * Allocates a buffer and returns file size.
 * Caller must free with FreePool.
 */
static EFI_STATUS nxfs_boot_read_file(
    nxfs_boot_vol_t *vol,
    uint64_t inode,
    void **out_buf,
    uint64_t *out_size
)
{
    NB_LOG("NBM0050", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "mft_read", "NXFS MFT read begin");
    nxfs_mft_record_t *rec = (nxfs_mft_record_t *)efi_alloc_pool(vol->BS, NXFS_MFT_RECORD_SIZE);
    if (!rec) {
        return EFI_OUT_OF_RESOURCES;
    }

    if (nxfs_boot_read_mft_record(vol, (uint32_t)inode, rec) != 0) {
        efi_free_pool(vol->BS, rec);
        return EFI_DEVICE_ERROR;
    }

    NB_LOG("NBM0051", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "mft_read", "NXFS MFT read complete");
    /* Get file size from FILE_NAME attribute */
    nxfs_attr_header_t *fn_attr = nxfs_boot_find_attr(rec, ATTR_FILE_NAME);
    if (!fn_attr) {
        efi_free_pool(vol->BS, rec);
        return EFI_NOT_FOUND;
    }

    nxfs_attr_filename_t *fn = (nxfs_attr_filename_t *)((uint8_t *)fn_attr + sizeof(nxfs_attr_header_t));
    uint64_t file_size = fn->file_size;

    if (file_size > (128ULL * 1024ULL * 1024ULL)) {
        NB_LOGFAIL("NBM0045", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                   "nxfs_file_size", "NXFS file size exceeds boot limit", 0);
        efi_free_pool(vol->BS, rec);
        return EFI_VOLUME_CORRUPTED;
    }

    if (file_size == 0) {
        *out_buf = NULL;
        *out_size = 0;
        efi_free_pool(vol->BS, rec);
        return EFI_SUCCESS;
    }

    NB_LOG("NBM0052", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "file_name", "NXFS filename attribute located");
    /* Find DATA attribute */
    nxfs_attr_header_t *data_attr = nxfs_boot_find_attr(rec, ATTR_DATA);
    if (!data_attr) {
        efi_free_pool(vol->BS, rec);
        return EFI_NOT_FOUND;
    }

    void *file_buf = NULL;
    EFI_STATUS st;

    if (!data_attr->non_resident) {
        /* Resident data: inline in the attribute */
        uint8_t *src = (uint8_t *)data_attr + sizeof(nxfs_attr_header_t);
        uint32_t data_len = data_attr->length - sizeof(nxfs_attr_header_t);
        if (data_len > file_size)
            data_len = (uint32_t)file_size;

        file_buf = efi_alloc_pool(vol->BS, (UINTN)file_size);
        if (!file_buf) {
            efi_free_pool(vol->BS, rec);
            return EFI_OUT_OF_RESOURCES;
        }

        for (uint64_t i = 0; i < file_size; i++)
            ((uint8_t *)file_buf)[i] = (i < data_len) ? src[i] : 0;

        *out_buf = file_buf;
        *out_size = file_size;
        efi_free_pool(vol->BS, rec);
        return EFI_SUCCESS;
    }

    NB_LOG("NBM0053", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "data_attr", "NXFS data attribute located");
    /* Non-resident: parse data runs */
    if (data_attr->length < sizeof(nxfs_attr_header_t) + sizeof(nxfs_attr_nonres_t)) {
        efi_free_pool(vol->BS, rec);
        return EFI_VOLUME_CORRUPTED;
    }

    nxfs_attr_nonres_t *nr = (nxfs_attr_nonres_t *)((uint8_t *)data_attr + sizeof(nxfs_attr_header_t));
    uint32_t attr_payload_size = data_attr->length - sizeof(nxfs_attr_header_t);
    if (nr->data_runs_offset < sizeof(nxfs_attr_nonres_t) ||
        nr->data_runs_offset >= attr_payload_size) {
        efi_free_pool(vol->BS, rec);
        return EFI_VOLUME_CORRUPTED;
    }
    const uint8_t *run_data = (const uint8_t *)nr + nr->data_runs_offset;
    uint32_t run_size = attr_payload_size - nr->data_runs_offset;


    nxfs_data_run_t *runs = (nxfs_data_run_t *)efi_alloc_pool(vol->BS, NXFS_MAX_EXTENTS * sizeof(nxfs_data_run_t));
    if (!runs) {
        efi_free_pool(vol->BS, rec);
        return EFI_OUT_OF_RESOURCES;
    }
    uint32_t run_count = nxfs_boot_parse_data_runs(run_data, run_size, runs, NXFS_MAX_EXTENTS);
    if (run_count == 0 || run_count > NXFS_MAX_EXTENTS) {
        efi_free_pool(vol->BS, runs);
        efi_free_pool(vol->BS, rec);
        return EFI_VOLUME_CORRUPTED;
    }

    uint64_t total_clusters =
        (vol->header.total_sectors * (uint64_t)vol->header.sector_size) /
        vol->header.cluster_size;
    for (uint32_t r = 0; r < run_count; r++) {
        uint64_t start = (uint64_t)runs[r].offset;
        if (runs[r].length == 0 || start >= total_clusters ||
            runs[r].length > total_clusters - start) {
            efi_free_pool(vol->BS, runs);
            efi_free_pool(vol->BS, rec);
            return EFI_VOLUME_CORRUPTED;
        }
    }

    /* Allocate file buffer */
    file_buf = efi_alloc_pool(vol->BS, (UINTN)file_size);
    if (!file_buf) {
        efi_free_pool(vol->BS, rec);
        return EFI_OUT_OF_RESOURCES;
    }

    /* Zero entire buffer */
    for (uint64_t i = 0; i < file_size; i++)
        ((uint8_t *)file_buf)[i] = 0;

    /* Allocate cluster read buffer */
    void *cluster_buf = efi_alloc_pool(vol->BS, vol->header.cluster_size);
    if (!cluster_buf) {
        efi_free_pool(vol->BS, file_buf);
        efi_free_pool(vol->BS, rec);
        return EFI_OUT_OF_RESOURCES;
    }

    /* Read data through runs */
    uint64_t file_offset = 0;
    for (uint32_t r = 0; r < run_count; r++) {
        for (uint64_t c = 0; c < runs[r].length; c++) {
            uint64_t cl = (uint64_t)(runs[r].offset + (int64_t)c);
            NB_LOG("NBM0055", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "cluster_read", "NXFS cluster read begin");
            st = nxfs_boot_read_cluster(vol, cl, cluster_buf);
            NB_LOG("NBM0056", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "cluster_read", "NXFS cluster read complete");
            if (efi_error(st)) {
                efi_free_pool(vol->BS, cluster_buf);
                efi_free_pool(vol->BS, file_buf);
                efi_free_pool(vol->BS, runs);
                efi_free_pool(vol->BS, rec);
                return st;
            }

            uint64_t to_copy = vol->header.cluster_size;
            if (file_offset + to_copy > file_size)
                to_copy = file_size - file_offset;

            for (uint64_t i = 0; i < to_copy; i++)
                ((uint8_t *)file_buf)[file_offset + i] = ((uint8_t *)cluster_buf)[i];

            file_offset += to_copy;
            if (file_offset >= file_size)
                break;
        }
        if (file_offset >= file_size)
            break;
    }

    efi_free_pool(vol->BS, cluster_buf);
    efi_free_pool(vol->BS, runs);
    efi_free_pool(vol->BS, rec);

    NB_LOG("NBM0057", NVTX_SEVERITY_INFO, "NBM_", "nxfs", "file_read", "NXFS file read complete");
    if (file_offset != file_size) {
        efi_free_pool(vol->BS, file_buf);
        return EFI_VOLUME_CORRUPTED;
    }

    *out_buf = file_buf;
    *out_size = file_size;
    return EFI_SUCCESS;
}


/*
 * ============================================================
 * Find NXFS partition (partition 2) via Block I/O protocol.
 *
 * Enumerates all Block I/O handles and checks sector 0 for
 * NVL magic to identify the NXFS partition.
 * ============================================================
 */

/*
 * GPT structures for partition discovery
 */
#pragma pack(1)

typedef struct {
    uint8_t  signature[8];
    uint32_t revision;
    uint32_t header_size;
    uint32_t header_crc32;
    uint32_t reserved;
    uint64_t my_lba;
    uint64_t alternate_lba;
    uint64_t first_usable_lba;
    uint64_t last_usable_lba;
    uint8_t  disk_guid[16];
    uint64_t partition_entry_lba;
    uint32_t num_partition_entries;
    uint32_t partition_entry_size;
    uint32_t partition_array_crc32;
} gpt_header_t;

typedef struct {
    uint8_t  type_guid[16];
    uint8_t  unique_guid[16];
    uint64_t starting_lba;
    uint64_t ending_lba;
    uint64_t attributes;
    wchar_t  name[36];
} gpt_entry_t;

#pragma pack()

/* NXFS GPT type GUID: we use Linux filesystem GUID 0FC63DAF-8483-4772-8E79-3D69D8477DE4 */
static const uint8_t nxfs_type_guid[16] = {
    0xAF, 0x3D, 0xC6, 0x0F, 0x83, 0x84, 0x72, 0x47,
    0x8E, 0x79, 0x3D, 0x69, 0xD8, 0x47, 0x7D, 0xE4
};


static EFI_STATUS find_nxfs_partition(
    EFI_BOOT_SERVICES *BS,
    EFI_BLOCK_IO_PROTOCOL **out_block_io,
    uint64_t *out_partition_start_lba,
    const uint8_t *expected_id
)
{
    EFI_STATUS st;
    UINTN num_handles = 0;
    EFI_HANDLE *handle_buffer = NULL;

    /* Locate all Block I/O handles */
    st = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->LocateHandleBuffer,
        5,
        (void *)2,  /* EFI_LOCATE_BY_PROTOCOL = 2 */
        &BlockIoProtocolGuid,
        NULL,
        &num_handles,
        &handle_buffer
    );

    if (efi_error(st) || num_handles == 0) {
        return EFI_NOT_FOUND;
    }

    /*
     * Strategy: find the whole-disk Block I/O (LogicalPartition == FALSE),
     * read GPT, find partition 2, then find its partition-level Block I/O.
     *
     * If no partition-level I/O found, use the whole-disk I/O with LBA offset.
     */

    EFI_BLOCK_IO_PROTOCOL *disk_block_io = NULL;
    EFI_BLOCK_IO_PROTOCOL *part_block_io = NULL;
    uint64_t partition_start_lba = 0;

    for (UINTN i = 0; i < num_handles; i++) {
        EFI_BLOCK_IO_PROTOCOL *block_io = NULL;

        st = (EFI_STATUS)nebuloader_call_efi(
            (void *)BS->HandleProtocol,
            3,
            handle_buffer[i],
            &BlockIoProtocolGuid,
            &block_io
        );

        if (efi_error(st) || block_io == NULL)
            continue;

        if (!block_io->Media->LogicalPartition && !disk_block_io &&
            block_io->Media->LastBlock > 0) {
            disk_block_io = block_io;
        }
    }

    if (!disk_block_io) {
        efi_free_pool(BS, handle_buffer);
        return EFI_NOT_FOUND;
    }

    /* Read GPT header from LBA 1 */
    void *gpt_hdr_buf = efi_alloc_pool(BS, 512);
    if (!gpt_hdr_buf) {
        efi_free_pool(BS, handle_buffer);
        return EFI_OUT_OF_RESOURCES;
    }

    st = (EFI_STATUS)nebuloader_call_efi(
        (void *)disk_block_io->ReadBlocks,
        5,
        disk_block_io,
        disk_block_io->Media->MediaId,
        (EFI_LBA)1,
        (UINTN)512,
        gpt_hdr_buf
    );

    if (efi_error(st)) {
        efi_free_pool(BS, gpt_hdr_buf);
        efi_free_pool(BS, handle_buffer);
        return st;
    }

    gpt_header_t *gpt = (gpt_header_t *)gpt_hdr_buf;

    /* Verify GPT signature "EFI PART" */
    if (gpt->signature[0] != 'E' || gpt->signature[1] != 'F' ||
        gpt->signature[2] != 'I' || gpt->signature[3] != ' ' ||
        gpt->signature[4] != 'P' || gpt->signature[5] != 'A' ||
        gpt->signature[6] != 'R' || gpt->signature[7] != 'T') {
        efi_free_pool(BS, gpt_hdr_buf);
        efi_free_pool(BS, handle_buffer);
        return EFI_INVALID_PARAMETER;
    }

    /* Read GPT partition entries */
    uint32_t entry_size = gpt->partition_entry_size;
    uint32_t num_entries = gpt->num_partition_entries;
    uint32_t table_size = entry_size * num_entries;

    /* Limit to reasonable size */
    if (table_size > 128 * 1024)
        table_size = 128 * 1024;

    void *gpt_table_buf = efi_alloc_pool(BS, table_size);
    if (!gpt_table_buf) {
        efi_free_pool(BS, gpt_hdr_buf);
        efi_free_pool(BS, handle_buffer);
        return EFI_OUT_OF_RESOURCES;
    }

    uint32_t sectors_for_table = (table_size + 511) / 512;
    st = (EFI_STATUS)nebuloader_call_efi(
        (void *)disk_block_io->ReadBlocks,
        5,
        disk_block_io,
        disk_block_io->Media->MediaId,
        (EFI_LBA)gpt->partition_entry_lba,
        (UINTN)(sectors_for_table * 512),
        gpt_table_buf
    );

    if (efi_error(st)) {
        efi_free_pool(BS, gpt_table_buf);
        efi_free_pool(BS, gpt_hdr_buf);
        efi_free_pool(BS, handle_buffer);
        return st;
    }

    /* Find the NXFS partition (2nd GPT entry, or first with matching type) */
    for (uint32_t i = 0; i < num_entries; i++) {
        gpt_entry_t *entry = (gpt_entry_t *)((uint8_t *)gpt_table_buf + i * entry_size);

        /* Check if empty */
        uint8_t zero_check = 0;
        for (int b = 0; b < 16; b++)
            zero_check |= entry->type_guid[b];
        if (zero_check == 0)
            continue;

        /* Check for NXFS type GUID (Linux filesystem) */
        int match = 1;
        for (int b = 0; b < 16; b++) {
            if (entry->type_guid[b] != nxfs_type_guid[b]) {
                match = 0;
                break;
            }
        }

        if (match) {
            /*
             * If expected_id is provided, validate
             * the partition unique GUID matches.
             * This ensures we boot from the exact
             * partition the NBT entry specifies.
             */
            if (expected_id != NULL) {
                int guid_match = 1;
                for (int b = 0; b < 16; b++) {
                    if (entry->unique_guid[b] != expected_id[b]) {
                        guid_match = 0;
                        break;
                    }
                }
                if (!guid_match) {
                    continue;
                }
            }

            partition_start_lba = entry->starting_lba;
            break;
        }
    }

    efi_free_pool(BS, gpt_table_buf);
    efi_free_pool(BS, gpt_hdr_buf);

    if (partition_start_lba == 0) {
        efi_free_pool(BS, handle_buffer);
        return EFI_NOT_FOUND;
    }

    /*
     * Now find the partition-level Block I/O for this partition.
     * Check all handles again for one with LogicalPartition == TRUE
     * that matches our partition start LBA.
     */
    for (UINTN i = 0; i < num_handles; i++) {
        EFI_BLOCK_IO_PROTOCOL *block_io = NULL;

        st = (EFI_STATUS)nebuloader_call_efi(
            (void *)BS->HandleProtocol,
            3,
            handle_buffer[i],
            &BlockIoProtocolGuid,
            &block_io
        );

        if (efi_error(st) || block_io == NULL)
            continue;

        if (block_io->Media->LogicalPartition) {
            void *sector_buf = efi_alloc_pool(BS, 512);
            if (!sector_buf)
                continue;

            st = (EFI_STATUS)nebuloader_call_efi(
                (void *)block_io->ReadBlocks,
                5,
                block_io,
                block_io->Media->MediaId,
                (EFI_LBA)0,
                (UINTN)512,
                sector_buf
            );

            if (!efi_error(st)) {
                uint32_t magic = 0;
                for (int b = 0; b < 4; b++)
                    ((uint8_t *)&magic)[b] = ((uint8_t *)sector_buf)[b];

                if (magic == NVL_MAGIC) {
                    *out_block_io = block_io;
                    *out_partition_start_lba = 0;
                    efi_free_pool(BS, sector_buf);
                    efi_free_pool(BS, handle_buffer);
                    return EFI_SUCCESS;
                }
            }
            efi_free_pool(BS, sector_buf);
        }
    }

    /*
     * No partition-level Block I/O found with NVL magic.
     * Fall back to using the whole-disk I/O with LBA offset.
     */
    *out_block_io = disk_block_io;
    *out_partition_start_lba = partition_start_lba;
    efi_free_pool(BS, handle_buffer);
    return EFI_SUCCESS;
}


/*
 * ============================================================
 * Module Entry Point
 * ============================================================
 */

EFI_STATUS
nbm_main(
    NBM_CONTEXT *Context
)
{
    EFI_STATUS Status;

    g_nbm_ctx = Context;


    if(Context == NULL) {
        return EFI_ABORTED;
    }

    if(Context->SystemTable == NULL) {
        return EFI_ABORTED;
    }


    EFI_SYSTEM_TABLE *ST = Context->SystemTable;
    EFI_BOOT_SERVICES *BS = ST->BootServices;


    NB_LOG("NBM0001", NVTX_SEVERITY_INFO, "NBM_", "nbm", "entry",
           "Kernel loader initialized");


    /*
     * =====================================================
     * Step 1: Find the NXFS partition via Block I/O
     * =====================================================
     */

    NB_LOG("NBM0002", NVTX_SEVERITY_INFO, "NBM_", "nbm", "nxfs_search",
           "Searching NXFS partition");

    EFI_BLOCK_IO_PROTOCOL *NxfsBlockIo = NULL;
    uint64_t NxfsPartitionLba = 0;
    Status = find_nxfs_partition(BS, &NxfsBlockIo, &NxfsPartitionLba, Context->entry_id);

    if (efi_error(Status)) {
        NB_LOGFAIL("NBM0004", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "nxfs_search",
                   "NXFS partition absent", (uint32_t)Status);
        return Status;
    }

    NB_LOG("NBM0003", NVTX_SEVERITY_INFO, "NBM_", "nbm", "nxfs_search",
           "NXFS partition located");


    /*
     * =====================================================
     * Step 2: Read the NVL header from the NXFS partition
     * =====================================================
     */

    nxfs_boot_vol_t vol;
    vol.BS = BS;
    vol.block_io = NxfsBlockIo;
    vol.partition_lba = NxfsPartitionLba;

    NB_LOG("NBM0005", NVTX_SEVERITY_INFO, "NBM_", "nbm", "nvl_read",
           "Reading NVL header");
    /* Read the NVL header (sector 0 of the partition) */
    void *hdr_buf = efi_alloc_pool(BS, 4096);
    if (!hdr_buf) {
        NB_LOGFAIL("NBM0006", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "nvl_read",
                   "NVL header allocation failed", 0);
        return EFI_OUT_OF_RESOURCES;
    }

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)NxfsBlockIo->ReadBlocks,
        5,
        NxfsBlockIo,
        NxfsBlockIo->Media->MediaId,
        (EFI_LBA)NxfsPartitionLba,
        (UINTN)4096,
        hdr_buf
    );

    if (efi_error(Status)) {
        NB_LOGFAIL("NBM0006", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "nvl_read",
                   "NVL header read failed", (uint32_t)Status);
        efi_free_pool(BS, hdr_buf);
        return Status;
    }

    /* Copy header fields */
    for (uint32_t i = 0; i < sizeof(nxfs_nvl_header_t); i++)
        ((uint8_t *)&vol.header)[i] = ((uint8_t *)hdr_buf)[i];

    efi_free_pool(BS, hdr_buf);

    if (vol.header.magic != NVL_MAGIC) {
        NB_LOGFAIL("NBM0006", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "nvl_read",
                   "NVL header invalid", 0);
        return EFI_INVALID_PARAMETER;
    }

    NB_LOG("NBM0007", NVTX_SEVERITY_INFO, "NBM_", "nbm", "nvl_read",
           "NVL header validated");


    /*
     * =====================================================
     * Step 3: Resolve the kernel path on NXFS
     * =====================================================
     */

    NB_LOG("NBM0008", NVTX_SEVERITY_INFO, "NBM_", "nbm", "kern_path",
           "Resolving kernel path");

    uint64_t kernel_inode = nxfs_boot_resolve_path(&vol, KERNEL_PATH_NXFS);

    if (kernel_inode == 0) {
        NB_LOGFAIL("NBM0009", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "kern_path",
                   "Kernel file absent", 0);
        return EFI_NOT_FOUND;
    }

    NB_LOG("NBM0010", NVTX_SEVERITY_INFO, "NBM_", "nbm", "kern_load",
           "Loading kernel file");


    /*
     * =====================================================
     * Step 4: Read the kernel file from NXFS
     * =====================================================
     */

    void *KernelBuffer = NULL;
    uint64_t KernelFileSize = 0;

    Status = nxfs_boot_read_file(&vol, kernel_inode, &KernelBuffer, &KernelFileSize);

    if (efi_error(Status)) {
        NB_LOGFAIL("NBM0011", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "kern_load",
                   "Kernel read failed", (uint32_t)Status);
        return Status;
    }

    if (KernelFileSize == 0) {
        NB_LOGFAIL("NBM0012", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "kern_load",
                   "Kernel file empty", 0);
        efi_free_pool(BS, KernelBuffer);
        return EFI_NOT_FOUND;
    }

    Status = nbm_verify_payload(Context, KernelBuffer, &KernelFileSize,
                                neb_verify_nkrn, "Nebulon: verified NKRN kernel");
    if (efi_error(Status)) {
        efi_free_pool(BS, KernelBuffer);
        return EFI_SECURITY_VIOLATION;
    }

    NB_LOG("NBM0013", NVTX_SEVERITY_INFO, "NBM_", "nbm", "kern_load",
           "Kernel loaded");


    /*
     * =====================================================
     * Step 4.5: Load NXFS driver from NXFS
     * =====================================================
     */

    NB_LOG("NBM0029", NVTX_SEVERITY_INFO, "NBM_", "nbm", "drv_load",
           "Resolving nxfs.nbdrv path");

    uint64_t nxfs_drv_inode = nxfs_boot_resolve_path(&vol, NXFS_DRV_PATH_NXFS);

    void *NxfsDrvBuffer = NULL;
    uint64_t NxfsDrvFileSize = 0;

    if (nxfs_drv_inode != 0) {
        NB_LOG("NBM0030", NVTX_SEVERITY_INFO, "NBM_", "nbm", "drv_load",
               "Loading nxfs.nbdrv");

        Status = nxfs_boot_read_file(&vol, nxfs_drv_inode, &NxfsDrvBuffer, &NxfsDrvFileSize);

        if (efi_error(Status) || NxfsDrvFileSize == 0) {
            NB_LOGFAIL("NBM0031", NVTX_SEVERITY_WARN, "NBM_", "nbm", "drv_load",
                       "nxfs.nbdrv read failed", (uint32_t)Status);
            NxfsDrvBuffer = NULL;
            NxfsDrvFileSize = 0;
        } else {
            Status = nbm_verify_payload(Context, NxfsDrvBuffer, &NxfsDrvFileSize,
                                         neb_verify_nbdrv,
                                         "Nebulon: verified nxfs.nbdrv");
            if (efi_error(Status) ||
                NxfsDrvFileSize < sizeof(NBDRV_FILE_HEADER) ||
                ((NBDRV_FILE_HEADER *)NxfsDrvBuffer)->magic != NBDRV_MAGIC ||
                ((NBDRV_FILE_HEADER *)NxfsDrvBuffer)->file_size != NxfsDrvFileSize) {
                efi_free_pool(BS, NxfsDrvBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }
    } else {
        NB_LOG("NBM0033", NVTX_SEVERITY_WARN, "NBM_", "nbm", "drv_load",
               "nxfs.nbdrv not found on NXFS");
    }


    /*
     * =====================================================
     * Step 4.6: Load additional .nbdrv drivers from NXFS
     * =====================================================
     */

    NKRN_DRIVER_ENTRY *driver_list = NULL;
    uint32_t driver_list_count = 0;

    /* Static staging area; final list is copied to EfiLoaderData below. */
    static NKRN_DRIVER_ENTRY saved_drivers[MAX_DRIVER_LIST_ENTRIES];
    uint32_t saved_driver_count = 0;
    NKRN_DRIVER_ENTRY *persistent_driver_list = NULL;

    driver_list = (NKRN_DRIVER_ENTRY *)efi_alloc_pool(
        BS, sizeof(NKRN_DRIVER_ENTRY) * MAX_DRIVER_LIST_ENTRIES);

    if (driver_list != NULL) {
        /*
         * Each driver path as a static char array.
         * Static arrays of *pointers* don't work in NBM PE/COFF
         * (pointers aren't relocated), so we use a stack array
         * and assign pointers at runtime.
         */
        static char P0[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','a','h','c','i','.','n','b','d','r','v', 0 };
        static char P1[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','v','i','r','t','i','o','b','l','k','.','n','b','d','r','v', 0 };
        static char P2[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','d','i','s','k','.','n','b','d','r','v', 0 };
        static char P3[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','p','a','r','t','i','t','i','o','n','.','n','b','d','r','v', 0 };
        static char P4[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','x','f','s','.','n','b','d','r','v', 0 };
        static char P5[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','h','d','d','.','n','b','d','r','v', 0 };
        static char P6[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','s','s','d','.','n','b','d','r','v', 0 };
        static char P7[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','b','l','o','c','k','.','n','b','d','r','v', 0 };
        static char P8[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','g','p','t','.','n','b','d','r','v', 0 };
        static char P9[]  = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','m','b','r','.','n','b','d','r','v', 0 };
        static char P10[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','f','a','t','3','2','.','n','b','d','r','v', 0 };
        static char P11[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','e','x','f','a','t','.','n','b','d','r','v', 0 };
        static char P12[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','n','t','f','s','.','n','b','d','r','v', 0 };
        static char P13[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','c','l','a','s','s','p','n','p','.','n','b','d','r','v', 0 };
        static char P14[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','n','v','m','e','.','n','b','d','r','v', 0 };
        static char P15[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','s','c','s','i','.','n','b','d','r','v', 0 };
        static char P16[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','s','a','s','.','n','b','d','r','v', 0 };
        static char P17[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','u','s','b','s','t','o','r','.','n','b','d','r','v', 0 };
        static char P18[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','u','s','b','u','a','s','.','n','b','d','r','v', 0 };
        static char P19[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','v','i','r','t','i','o','s','c','s','i','.','n','b','d','r','v', 0 };
        static char P20[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','s','t','o','r','p','o','r','t','.','n','b','d','r','v', 0 };
        static char P21[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','v','o','l','m','g','r','.','n','b','d','r','v', 0 };
        static char P22[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','v','o','l','s','n','a','p','.','n','b','d','r','v', 0 };
        static char P23[] = { '/','N','e','b','u','l','o','n','/','S','y','s','t','e','m','3','2','/','d','r','i','v','e','r','s','/','n','a','t','a','.','n','b','d','r','v', 0 };

        /* Stack-allocated pointer arrays — safe from relocation bugs */
        char *drv_paths[24];
        char *drv_names[24];
        drv_paths[0]  = P0;   drv_names[0]  = "nahci";
        drv_paths[1]  = P1;   drv_names[1]  = "nvirtioblk";
        drv_paths[2]  = P2;   drv_names[2]  = "ndisk";
        drv_paths[3]  = P3;   drv_names[3]  = "npartition";
        drv_paths[4]  = P4;   drv_names[4]  = "nxfs";
        drv_paths[5]  = P5;   drv_names[5]  = "nhdd";
        drv_paths[6]  = P6;   drv_names[6]  = "nssd";
        drv_paths[7]  = P7;   drv_names[7]  = "nblock";
        drv_paths[8]  = P8;   drv_names[8]  = "ngpt";
        drv_paths[9]  = P9;   drv_names[9]  = "nmbr";
        drv_paths[10] = P10;  drv_names[10] = "nfat32";
        drv_paths[11] = P11;  drv_names[11] = "nexfat";
        drv_paths[12] = P12;  drv_names[12] = "nntfs";
        drv_paths[13] = P13;  drv_names[13] = "nclasspnp";
        drv_paths[14] = P14;  drv_names[14] = "nnvme";
        drv_paths[15] = P15;  drv_names[15] = "nscsi";
        drv_paths[16] = P16;  drv_names[16] = "nsas";
        drv_paths[17] = P17;  drv_names[17] = "nusbstor";
        drv_paths[18] = P18;  drv_names[18] = "nusbuas";
        drv_paths[19] = P19;  drv_names[19] = "nvirtioscsi";
        drv_paths[20] = P20;  drv_names[20] = "nstorport";
        drv_paths[21] = P21;  drv_names[21] = "nvolmgr";
        drv_paths[22] = P22;  drv_names[22] = "nvolsnap";
        drv_paths[23] = P23;  drv_names[23] = "nata";
        #define NUM_EXTRA_DRIVERS 24

        for (uint32_t d = 0; d < NUM_EXTRA_DRIVERS && driver_list_count < MAX_DRIVER_LIST_ENTRIES; d++) {

            uint64_t drv_inode = nxfs_boot_resolve_path(&vol, drv_paths[d]);

            if (drv_inode == 0) {
                continue;
            }

            void *drv_buffer = NULL;
            uint64_t drv_size = 0;
            Status = nxfs_boot_read_file(&vol, drv_inode, &drv_buffer, &drv_size);

            if (efi_error(Status) || drv_size == 0 || drv_buffer == NULL) {
                continue;
            }

            Status = nbm_verify_payload(Context, drv_buffer, &drv_size,
                                         neb_verify_nbdrv,
                                         "Nebulon: verified NBDrv payload");
            if (efi_error(Status) ||
                drv_size < sizeof(NBDRV_FILE_HEADER) ||
                ((NBDRV_FILE_HEADER *)drv_buffer)->magic != NBDRV_MAGIC ||
                ((NBDRV_FILE_HEADER *)drv_buffer)->file_size != drv_size) {
                efi_free_pool(BS, drv_buffer);
                return EFI_SECURITY_VIOLATION;
            }


            /* Populate a fully initialized driver list entry. */
            NKRN_DRIVER_ENTRY *entry = &driver_list[driver_list_count];
            for (uint32_t c = 0; c < sizeof(entry->name); c++)
                entry->name[c] = '\0';
            entry->address = (uint64_t)(uintptr_t)drv_buffer;
            entry->size = drv_size;
            for (uint32_t c = 0; c < sizeof(entry->name) - 1 &&
                                 drv_names[d][c]; c++)
                entry->name[c] = drv_names[d][c];

            /* Also save to static storage (pool may corrupt driver_list) */
            saved_drivers[saved_driver_count] = *entry;
            saved_driver_count++;

            driver_list_count++;
        }

    } else {
    }

    /* The temporary pool array is no longer needed after metadata staging. */
    if (driver_list != NULL) {
        efi_free_pool(BS, driver_list);
        driver_list = NULL;
    }

    /*
     * =====================================================
     * Step 4.7: Migrate driver data to EfiLoaderData
     *
     * MUST happen BEFORE GetMemoryMap. Calling AllocatePages
     * after GetMemoryMap violates the UEFI spec and causes
     * EFI_OUT_OF_RESOURCES on OVMF. EfiLoaderData pages
     * persist after ExitBootServices so the kernel can
     * access the driver binaries.
     * =====================================================
     */

    /* Compute total data size: all extra drivers + nxfs.nbdrv */
    uint64_t total_drv_size = 0;
    for (uint32_t d = 0; d < saved_driver_count; d++) {
        total_drv_size += saved_drivers[d].size;
    }
    if (NxfsDrvBuffer != NULL && NxfsDrvFileSize > 0) {
        total_drv_size += NxfsDrvFileSize;
    }

    /* Single AllocatePages call for all driver data */
    void *drv_blob = NULL;
    if (total_drv_size > 0) {
        drv_blob = efi_alloc_loader_data(BS, (UINTN)total_drv_size);
    }

    if (total_drv_size > 0 && drv_blob == NULL) {
        NB_LOGFAIL("NBM0030", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm",
                   "driver_migrate", "Unable to reserve persistent driver storage",
                   EFI_OUT_OF_RESOURCES);
        return EFI_OUT_OF_RESOURCES;
    }

    if (drv_blob != NULL) {
        uint64_t blob_offset = 0;
        for (uint32_t d = 0; d < saved_driver_count; d++) {
            if (saved_drivers[d].address != 0 && saved_drivers[d].size > 0) {
                uint8_t *dst = (uint8_t *)drv_blob + blob_offset;
                void *original = (void *)(uintptr_t)saved_drivers[d].address;
                const uint8_t *src = (const uint8_t *)original;
                for (uint64_t i = 0; i < saved_drivers[d].size; i++)
                    dst[i] = src[i];
                saved_drivers[d].address = (uint64_t)(uintptr_t)dst;
                blob_offset += saved_drivers[d].size;
                efi_free_pool(BS, original);
            }
        }

        if (NxfsDrvBuffer != NULL && NxfsDrvFileSize > 0) {
            void *original = NxfsDrvBuffer;
            uint8_t *dst = (uint8_t *)drv_blob + blob_offset;
            const uint8_t *src = (const uint8_t *)original;
            for (uint64_t i = 0; i < NxfsDrvFileSize; i++)
                dst[i] = src[i];
            NxfsDrvBuffer = (void *)dst;
            efi_free_pool(BS, original);
        }
    }

    /*
     * Driver metadata must also survive ExitBootServices. Do not place
     * 24 entries (24 * 72 bytes) inside NKRN_BOOT_CONTEXT.reserved[224].
     * Give the kernel a dedicated EfiLoaderData array instead.
     */
    if (saved_driver_count > 0) {
        UINTN list_bytes = (UINTN)saved_driver_count * sizeof(NKRN_DRIVER_ENTRY);
        persistent_driver_list = (NKRN_DRIVER_ENTRY *)efi_alloc_loader_data(BS, list_bytes);
        if (persistent_driver_list == NULL) {
            NB_LOGFAIL("NBM0031", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm",
                       "driver_migrate", "Unable to reserve persistent driver list",
                       EFI_OUT_OF_RESOURCES);
            return EFI_OUT_OF_RESOURCES;
        }

        for (uint32_t d = 0; d < saved_driver_count; d++)
            persistent_driver_list[d] = saved_drivers[d];
    }



    /*
     * =====================================================
     * Step 5: Parse kernel as NKRN
     * =====================================================
     */

    NB_LOG("NBM0014", NVTX_SEVERITY_INFO, "NBM_", "nbm", "elf_parse",
           "Validating kernel header");


    NKRN_HEADER *NkrnHdr = (NKRN_HEADER *)KernelBuffer;

    if(NkrnHdr->magic != NKRN_MAGIC ||
       NkrnHdr->version_major != 1 ||
       NkrnHdr->architecture != 1 ||
       NkrnHdr->module_type != 1 ||
       NkrnHdr->image_size != KernelFileSize ||
       NkrnHdr->section_count == 0 || NkrnHdr->section_count > 64 ||
       NkrnHdr->relocation_count > 65535 ||
       NkrnHdr->entry_point >= KernelFileSize ||
       (NkrnHdr->section_count &&
        (NkrnHdr->section_table_offset < sizeof(NKRN_HEADER) ||
         NkrnHdr->section_table_offset > KernelFileSize ||
         (uint64_t)NkrnHdr->section_count * sizeof(NKRN_SECTION) >
             KernelFileSize - NkrnHdr->section_table_offset)) ||
       (NkrnHdr->relocation_count &&
        (NkrnHdr->relocation_table_offset < sizeof(NKRN_HEADER) ||
         NkrnHdr->relocation_table_offset > KernelFileSize ||
         (uint64_t)NkrnHdr->relocation_count * sizeof(NKRN_RELOCATION) >
             KernelFileSize - NkrnHdr->relocation_table_offset)))
    {
        NB_LOGFAIL("NBM0015", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "elf_parse",
                   "Kernel format or bounds invalid", 0);
        efi_free_pool(BS, KernelBuffer);
        return EFI_SECURITY_VIOLATION;
    }


    NB_LOG("NBM0016", NVTX_SEVERITY_INFO, "NBM_", "nbm", "elf_parse",
           "Kernel entry point parsed");

    /*
     * Parse NKRN section table.
     * Sections have file_offset, virtual_address, file_size, memory_size.
     * The kernel binary is already in KernelBuffer as a flat file image.
     *
     * For NKRN format, the section data lives at file_offset within
     * the buffer. The preferred_base tells us where the kernel expects
     * to be loaded. We compute Delta = actual_load - preferred_base
     * and apply relocations using that delta.
     */
    NKRN_SECTION *NkrnSections = NULL;
    if(NkrnHdr->section_count > 0 && NkrnHdr->section_table_offset > 0)
    {
        NkrnSections = (NKRN_SECTION *)((uint8_t *)KernelBuffer +
                        NkrnHdr->section_table_offset);
    }


    /* Zero BSS for sections where memory_size > file_size */
    if(NkrnSections != NULL)
    {
        for(uint32_t s = 0; s < NkrnHdr->section_count; s++)
        {
            NKRN_SECTION *Sec = &NkrnSections[s];
            if(Sec->file_offset > KernelFileSize ||
               Sec->file_size > KernelFileSize - Sec->file_offset ||
               Sec->memory_size < Sec->file_size ||
               Sec->memory_size > (256ULL * 1024ULL * 1024ULL)) {
                NB_LOGFAIL("NBM0043", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                           "nkrn_section", "Kernel section bounds invalid", s);
                efi_free_pool(BS, KernelBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            if(Sec->memory_size > Sec->file_size)
            {
                uint8_t *BssStart = (uint8_t *)KernelBuffer + Sec->file_offset + Sec->file_size;
                uint64_t bss_len = Sec->memory_size - Sec->file_size;
                for(uint64_t b = 0; b < bss_len; b++)
                    BssStart[b] = 0;
            }
        }
    }

    /*
     * Apply NKRN relocations.
     * Delta = actual image address - preferred_base.
     * Each relocation adjusts an address within the image by Delta.
     */
    if(NkrnHdr->relocation_count > 0 && NkrnHdr->relocation_table_offset > 0)
    {
        NKRN_RELOCATION *NkrnRelocs =
            (NKRN_RELOCATION *)((uint8_t *)KernelBuffer +
             NkrnHdr->relocation_table_offset);

        uint64_t Delta = (uint64_t)KernelBuffer - NkrnHdr->preferred_base;


        for(uint32_t r = 0; r < NkrnHdr->relocation_count; r++)
        {
            NKRN_RELOCATION *Rel = &NkrnRelocs[r];
            uint64_t width = (Rel->type == NKRN_RELOC_RELATIVE32) ? 4 : 8;
            if((Rel->type != NKRN_RELOC_ABSOLUTE64 &&
                Rel->type != NKRN_RELOC_RELATIVE64 &&
                Rel->type != NKRN_RELOC_RELATIVE32 &&
                Rel->type != NKRN_RELOC_POINTER) ||
               Rel->offset > KernelFileSize ||
               width > KernelFileSize - Rel->offset) {
                NB_LOGFAIL("NBM0044", NVTX_SEVERITY_CRITICAL, "NBM_", "security",
                           "nkrn_relocation", "Kernel relocation bounds invalid", r);
                efi_free_pool(BS, KernelBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            uint8_t *Address = (uint8_t *)KernelBuffer + Rel->offset;

            switch(Rel->type)
            {
                case NKRN_RELOC_ABSOLUTE64:
                case NKRN_RELOC_RELATIVE64:
                case NKRN_RELOC_POINTER:
                {
                    uint64_t *Value = (uint64_t *)Address;
                    *Value += Delta;
                    break;
                }
                case NKRN_RELOC_RELATIVE32:
                {
                    uint32_t *Value = (uint32_t *)Address;
                    *Value += (uint32_t)Delta;
                    break;
                }
                default:
                    break;
            }
        }
    }

    uint64_t FinalEntryPoint = (uint64_t)KernelBuffer + NkrnHdr->entry_point;

    NB_LOG("NBM0017", NVTX_SEVERITY_INFO, "NBM_", "nbm", "kern_load",
           "Kernel NKRN loaded");


    /*
     * =====================================================
     * Step 6: Get framebuffer information
     * =====================================================
     */

    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->LocateProtocol,
        3,
        &GraphicsOutputGuid,
        NULL,
        &Gop
    );

    UINT64 FramebufferAddr = 0;
    UINT32 FramebufferWidth = 0;
    UINT32 FramebufferHeight = 0;
    UINT32 FramebufferPitch = 0;
    UINT32 FramebufferFormat = 0;

    if(!efi_error(Status) && Gop != NULL)
    {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info = NULL;
        UINTN InfoSize = 0;

        Status = (EFI_STATUS)nebuloader_call_efi(
            (void *)Gop->QueryMode,
            3,
            Gop,
            Gop->Mode->Mode,
            &InfoSize,
            &Info
        );

        if(!efi_error(Status) && Info != NULL)
        {
            FramebufferAddr   = Gop->Mode->FrameBufferBase;
            FramebufferWidth  = Info->HorizontalResolution;
            FramebufferHeight = Info->VerticalResolution;
            FramebufferPitch  = Info->PixelsPerScanLine;

            if(Info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor)
                FramebufferFormat = 1;
            else
                FramebufferFormat = 0;
        }

        NB_LOG("NBM0018", NVTX_SEVERITY_INFO, "NBM_", "nbm", "gop_info",
               "Framebuffer info obtained");
    }
    else
    {
        NB_LOG("NBM0019", NVTX_SEVERITY_WARN, "NBM_", "nbm", "gop_info",
               "No GOP found");
    }



    /*
     * =====================================================
     * Step 7: Find ACPI RSDP
     * =====================================================
     */

    UINT64 RsdpAddress = 0;

    for(UINTN i = 0; i < ST->NumberOfTableEntries; i++)
    {
        EFI_CONFIGURATION_TABLE *Entry =
            &ST->ConfigurationTable[i];

        if(Entry->VendorGuid.Data1 == Acpi20Guid.Data1 &&
           Entry->VendorGuid.Data2 == Acpi20Guid.Data2 &&
           Entry->VendorGuid.Data3 == Acpi20Guid.Data3)
        {
            RsdpAddress = (UINT64)Entry->VendorTable;
            break;
        }

        if(Entry->VendorGuid.Data1 == Acpi10Guid.Data1 &&
           Entry->VendorGuid.Data2 == Acpi10Guid.Data2 &&
           Entry->VendorGuid.Data3 == Acpi10Guid.Data3)
        {
            RsdpAddress = (UINT64)Entry->VendorTable;
        }
    }

    if(RsdpAddress != 0)
    {
        NB_LOG("NBM0020", NVTX_SEVERITY_INFO, "NBM_", "nbm", "acpi",
               "ACPI RSDP found");
    }
    else
    {
        NB_LOG("NBM0021", NVTX_SEVERITY_WARN, "NBM_", "nbm", "acpi",
               "No ACPI RSDP found");
    }




    /*
     * =====================================================
     * Step 8: Get memory map (MUST be last boot service call)
     * =====================================================
     */

    UINTN MemoryMapSize = MAX_MEMORY_MAP_SIZE;
    UINTN MapKey = 0;
    UINTN DescriptorSize = 0;
    UINT32 DescriptorVersion = 0;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->GetMemoryMap,
        5,
        &MemoryMapSize,
        (EFI_MEMORY_DESCRIPTOR *)memory_map_buffer,
        &MapKey,
        &DescriptorSize,
        &DescriptorVersion
    );

    if(efi_error(Status))
    {
        NB_LOGFAIL("NBM0022", NVTX_SEVERITY_CRITICAL, "NBM_", "nbm", "memmap",
                   "Memory map failed", (uint32_t)Status);
        for(;;) { __asm__ __volatile__("hlt"); }
    }

    NB_LOG("NBM0023", NVTX_SEVERITY_INFO, "NBM_", "nbm", "memmap",
           "Memory map collected");


    /*
     * =====================================================
     * Step 8.5: Reset NCFG fail count to 0
     *
     * This ensures the fail count resets on every successful
     * boot. If the NBM crashes before this point, the fail
     * count persists and recovery will trigger after 3 failures.
     *
     * NOTE: Skipped during two-stage boot to avoid UEFI calls
     * after memory map collection which can corrupt OVMF state.
     * =====================================================
     */


    /*
     * =====================================================
     * Step 9: Build the NKRN Boot Context
     * =====================================================
     */

    NKRN_BOOT_CONTEXT BootContext;
    memset(&BootContext, 0, sizeof(BootContext));

    BootContext.memory_map          = memory_map_buffer;
    BootContext.memory_map_entries  = MemoryMapSize / DescriptorSize;
    BootContext.rsdp_address        = RsdpAddress;
    BootContext.framebuffer_address = FramebufferAddr;
    BootContext.framebuffer_width   = FramebufferWidth;
    BootContext.framebuffer_height  = FramebufferHeight;
    BootContext.framebuffer_pitch   = FramebufferPitch;
    BootContext.framebuffer_format  = FramebufferFormat;
    BootContext.kernel_address      = (UINT64)KernelBuffer;
    BootContext.kernel_size         = KernelFileSize;
    BootContext.initrd_address      = 0;
    BootContext.initrd_size         = 0;
    BootContext.boot_drive          = 0;
    BootContext.nxfs_nbdrv_address  = (UINT64)(uintptr_t)NxfsDrvBuffer;
    BootContext.nxfs_nbdrv_size     = NxfsDrvFileSize;

    BootContext.driver_list_address =
        (uint64_t)(uintptr_t)persistent_driver_list;
    BootContext.driver_list_count = (uint64_t)saved_driver_count;

    NB_LOG("NBM0028", NVTX_SEVERITY_INFO, "NBM_", "nbm", "boot_ctx",
           "Boot context built");

    /*
     * =====================================================
     * Step 10: ExitBootServices
     * =====================================================
     */

    NB_SHUTDOWN();

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->ExitBootServices,
        2,
        Context->ImageHandle,
        MapKey
    );

    if(efi_error(Status))
    {
        MemoryMapSize = MAX_MEMORY_MAP_SIZE;

        Status = (EFI_STATUS)nebuloader_call_efi(
            (void *)BS->GetMemoryMap,
            6,
            &MemoryMapSize,
            (EFI_MEMORY_DESCRIPTOR *)memory_map_buffer,
            &MapKey,
            &DescriptorSize,
            &DescriptorVersion
        );

        BootContext.memory_map_entries = MemoryMapSize / DescriptorSize;

        Status = (EFI_STATUS)nebuloader_call_efi(
            (void *)BS->ExitBootServices,
            2,
            Context->ImageHandle,
            MapKey
        );

        if(efi_error(Status))
        {
            for(;;) { __asm__ __volatile__("hlt"); }
        }
    }


    /*
     * =====================================================
     * Step 11: Jump to the kernel
     * =====================================================
     */

    static uint8_t boot_stack[0x40000] __attribute__((aligned(16)));
    uint64_t boot_stack_end_val = (uint64_t)&boot_stack[sizeof(boot_stack)];


    __asm__ __volatile__(
        "cli\n"
        "mov %0, %%r12\n"
        "mov %1, %%r13\n"
        "mov %2, %%rsp\n"
        "xor %%rbp, %%rbp\n"
        "mov %%r13, %%rdi\n"
        "call *%%r12\n"
        "1: hlt\n"
        "jmp 1b\n"
        :
        : "r"(FinalEntryPoint), "r"(&BootContext), "r"(boot_stack_end_val)
        : "r12", "r13", "memory"
    );

    for(;;)
    {
        __asm__ __volatile__("hlt");
    }

    return EFI_SUCCESS;
}
