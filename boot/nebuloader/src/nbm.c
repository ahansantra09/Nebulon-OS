/*
 * Nebulon Boot Module Loader
 */

#include <efi.h>
#include <efilib.h>

#include "nbm.h"
#include "neb_verify.h"
#include "neb_enc_boot.h"
#include "debug.h"
#include "neb_tpm.h"
#include "sha256.h"


#define NBM_MAX_FILE_SIZE (64U * 1024U * 1024U)
#define NBM_PAGE_SIZE 4096ULL
#define NBM_MEMORY_XP 0x0000000000004000ULL
#define NBM_MEMORY_RO 0x0000000000020000ULL

/*
 * UEFI 2.10 Memory Attribute Protocol. Kept local to the boot loader:
 * no separate driver or runtime file is placed on the EFI System Partition.
 */
typedef struct _NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL;
typedef EFI_STATUS (EFIAPI *NBM_GET_MEMORY_ATTRIBUTES)(
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64 *);
typedef EFI_STATUS (EFIAPI *NBM_SET_MEMORY_ATTRIBUTES)(
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);
typedef EFI_STATUS (EFIAPI *NBM_CLEAR_MEMORY_ATTRIBUTES)(
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);

struct _NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL {
    NBM_GET_MEMORY_ATTRIBUTES GetMemoryAttributes;
    NBM_SET_MEMORY_ATTRIBUTES SetMemoryAttributes;
    NBM_CLEAR_MEMORY_ATTRIBUTES ClearMemoryAttributes;
};

static EFI_GUID gNbmMemoryAttributeProtocolGuid = {
    0xf4560cf6, 0x40ec, 0x4b4a,
    { 0xa1, 0x92, 0xbf, 0x1d, 0x57, 0xd0, 0xb1, 0x89 }
};

/* OVMF versions without EFI_MEMORY_ATTRIBUTE_PROTOCOL expose the same
 * page-protection operation through EFI_CPU_ARCH_PROTOCOL. */
typedef struct _NBM_EFI_CPU_ARCH_PROTOCOL NBM_EFI_CPU_ARCH_PROTOCOL;
typedef EFI_STATUS (EFIAPI *NBM_CPU_SET_MEMORY_ATTRIBUTES)(
    NBM_EFI_CPU_ARCH_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);
struct _NBM_EFI_CPU_ARCH_PROTOCOL {
    VOID *FlushDataCache;
    VOID *EnableInterrupt;
    VOID *DisableInterrupt;
    VOID *GetInterruptState;
    VOID *Init;
    VOID *RegisterInterruptHandler;
    VOID *GetTimerValue;
    NBM_CPU_SET_MEMORY_ATTRIBUTES SetMemoryAttributes;
    UINT32 NumberOfTimers;
    UINT32 DmaBufferAlignment;
};
static EFI_GUID gNbmCpuArchProtocolGuid = {
    0x26baccb1, 0x6f42, 0x11d4,
    { 0xbc, 0xe7, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 }
};

static void
nbm_log_efi_status(const char *Stage, EFI_STATUS Status)
{
    DBG_PUTS("[NBLD] NBM W^X ");
    DBG_PUTS(Stage);
    DBG_PUTS(" status 0x");
    DBG_PHEX64((uint64_t)Status);
    DBG_PUTS("\n");
}

static EFI_STATUS
nbm_cpu_set_memory_attributes(EFI_PHYSICAL_ADDRESS Base, UINT64 Length,
                              UINT64 Attributes)
{
    NBM_EFI_CPU_ARCH_PROTOCOL *Cpu = NULL;
    EFI_STATUS Status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNbmCpuArchProtocolGuid, NULL, (VOID **)&Cpu);
    if (EFI_ERROR(Status))
        return Status;
    if (Cpu == NULL || Cpu->SetMemoryAttributes == NULL)
        return EFI_UNSUPPORTED;
    return uefi_call_wrapper(
        Cpu->SetMemoryAttributes, 4,
        Cpu, Base, Length, Attributes);
}

static EFI_STATUS
nbm_memory_attribute_protocol(NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL **Protocol)
{
    if (Protocol == NULL)
        return EFI_INVALID_PARAMETER;
    *Protocol = NULL;
    return uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNbmMemoryAttributeProtocolGuid, NULL, (VOID **)Protocol);
}

static void
nbm_secure_zero(VOID *Buffer, UINTN Size)
{
    volatile UINT8 *p = (volatile UINT8 *)Buffer;
    while (Size-- != 0)
        *p++ = 0;
}

static EFI_STATUS
nbm_mark_staging_pages(EFI_PHYSICAL_ADDRESS Base, UINTN Pages)
{
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol = NULL;
    EFI_STATUS Status;
    UINT64 Length = (UINT64)Pages * NBM_PAGE_SIZE;

    if (Pages == 0 || Length == 0)
        return EFI_INVALID_PARAMETER;
    Status = nbm_memory_attribute_protocol(&Protocol);
    if (!EFI_ERROR(Status) && Protocol != NULL &&
        Protocol->SetMemoryAttributes != NULL &&
        Protocol->ClearMemoryAttributes != NULL) {
        /* Decrypted staging pages must be writable for AES-GCM output, but NX. */
        Status = uefi_call_wrapper(
            Protocol->SetMemoryAttributes, 4,
            Protocol, Base, Length, NBM_MEMORY_XP);
        if (EFI_ERROR(Status))
            return Status;
        return uefi_call_wrapper(
            Protocol->ClearMemoryAttributes, 4,
            Protocol, Base, Length, NBM_MEMORY_RO);
    }

    /* CPU Arch SetMemoryAttributes replaces the page mask: XP alone leaves
       the staging pages writable but non-executable. */
    return nbm_cpu_set_memory_attributes(Base, Length, NBM_MEMORY_XP);
}

static EFI_STATUS
nbm_free_staging_pages(EFI_PHYSICAL_ADDRESS Base, UINTN Pages)
{
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol = NULL;
    UINT64 Length;
    EFI_STATUS Status;

    if (Base == 0 || Pages == 0)
        return EFI_SUCCESS;
    Length = (UINT64)Pages * NBM_PAGE_SIZE;

    Status = nbm_memory_attribute_protocol(&Protocol);
    if (!EFI_ERROR(Status) && Protocol != NULL &&
        Protocol->SetMemoryAttributes != NULL &&
        Protocol->ClearMemoryAttributes != NULL) {
        /* First make every page writable-but-NX before wiping it. */
        Status = uefi_call_wrapper(
            Protocol->SetMemoryAttributes, 4,
            Protocol, Base, Length, NBM_MEMORY_XP);
        if (EFI_ERROR(Status))
            return Status;
        Status = uefi_call_wrapper(
            Protocol->ClearMemoryAttributes, 4,
            Protocol, Base, Length, NBM_MEMORY_RO);
        if (EFI_ERROR(Status))
            return Status;
        nbm_secure_zero((VOID *)(UINTN)Base, (UINTN)Length);
        Status = uefi_call_wrapper(
            Protocol->ClearMemoryAttributes, 4,
            Protocol, Base, Length, NBM_MEMORY_XP | NBM_MEMORY_RO);
        if (EFI_ERROR(Status))
            return Status;
    } else {
        /* Older OVMF exposes CPU Arch only; preserve W^X while erasing. */
        Status = nbm_cpu_set_memory_attributes(Base, Length, NBM_MEMORY_XP);
        if (EFI_ERROR(Status))
            return Status;
        nbm_secure_zero((VOID *)(UINTN)Base, (UINTN)Length);
        Status = nbm_cpu_set_memory_attributes(Base, Length, 0);
        if (EFI_ERROR(Status))
            return Status;
    }
    return uefi_call_wrapper(BS->FreePages, 2, Base, Pages);
}

static EFI_STATUS
nbm_erase_plaintext_pages(EFI_PHYSICAL_ADDRESS Base, UINTN Pages)
{
    if (Base != 0 && Pages != 0)
        nbm_secure_zero((VOID *)(UINTN)Base, (UINTN)Pages * NBM_PAGE_SIZE);
    /* Plaintext staging remains writable/NX until this cleanup call. */
    return nbm_free_staging_pages(Base, Pages);
}



/*
 * Apply W^X at UEFI page granularity after all relocations and BSS
 * initialization have finished. Unclassified pages remain read-only/NX.
 * Sections may share a page when their merged permissions remain W^X-safe:
 * RX + RO becomes RX, RO + RW becomes RW/NX, and RX + RW is rejected.
 * The NBM entry point must reside in an executable section. Missing
 * firmware support is a hard failure, never a writable+executable fallback.
 */
static EFI_STATUS
nbm_protect_loaded_image(NBM_HANDLE *Handle, EFI_PHYSICAL_ADDRESS Base,
                         UINTN Pages)
{
    NBM_EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol = NULL;
    EFI_STATUS Status;
    UINT64 AllocationLength;
    UINT64 raw_start[NBM_MAX_SECTIONS];
    UINT64 raw_end_saved[NBM_MAX_SECTIONS];
    UINT64 page_start[NBM_MAX_SECTIONS];
    UINT64 page_end[NBM_MAX_SECTIONS];
    UINT32 page_perm[NBM_MAX_SECTIONS];
    UINT32 protected_count = 0;
    int entry_is_executable = 0;

    if (Handle == NULL || Handle->header == NULL ||
        Handle->sections == NULL || Pages == 0)
        return EFI_INVALID_PARAMETER;

    AllocationLength = (UINT64)Pages * NBM_PAGE_SIZE;
    if (AllocationLength / NBM_PAGE_SIZE != Pages)
        return EFI_BAD_BUFFER_SIZE;

    Status = nbm_memory_attribute_protocol(&Protocol);
    int UseMemoryAttributeProtocol =
        !EFI_ERROR(Status) && Protocol != NULL &&
        Protocol->SetMemoryAttributes != NULL &&
        Protocol->ClearMemoryAttributes != NULL;

    /* Start with the entire allocation read-only and non-executable. */
    if (UseMemoryAttributeProtocol) {
        Status = uefi_call_wrapper(
            Protocol->SetMemoryAttributes, 4,
            Protocol, Base, AllocationLength, NBM_MEMORY_XP | NBM_MEMORY_RO);
    } else {
        Status = nbm_cpu_set_memory_attributes(
            Base, AllocationLength, NBM_MEMORY_XP | NBM_MEMORY_RO);
    }
    nbm_log_efi_status("whole-image baseline", Status);
    if (EFI_ERROR(Status))
        return Status;

    DBG_PUTS("[NBLD] NBM W^X entry point ");
    DBG_PHEX64(Handle->header->entry_point);
    DBG_PUTS(" section count ");
    DBG_PHEX64(Handle->header->section_count);
    DBG_PUTS("\n");
    if (Handle->header->section_count == 0 ||
        Handle->header->section_count > NBM_MAX_SECTIONS) {
        DBG_PUTS("[NBLD] NBM W^X invalid section count\n");
        return EFI_SECURITY_VIOLATION;
    }

    for (UINT32 i = 0; i < Handle->header->section_count; ++i) {
        NBM_SECTION *Section = &Handle->sections[i];
        UINT64 start, raw_end, end;
        UINT32 flags = Section->flags;

        DBG_PUTS("[NBLD] NBM W^X section ");
        DBG_PHEX64(i);
        DBG_PUTS(" flags ");
        DBG_PHEX64(flags);
        DBG_PUTS(" file ");
        DBG_PHEX64(Section->file_offset);
        DBG_PUTS(" va ");
        DBG_PHEX64(Section->virtual_address);
        DBG_PUTS(" mem ");
        DBG_PHEX64(Section->memory_size);
        DBG_PUTS("\n");

        if (!(flags & NBM_SECTION_ALLOCATE) || Section->memory_size == 0)
            continue;

        if ((flags & NBM_SECTION_WRITE) &&
            (flags & NBM_SECTION_EXECUTE)) {
            DBG_PUTS("[NBLD] NBM W^X rejected writable+executable section\n");
            return EFI_SECURITY_VIOLATION;
        }

        if (Section->file_offset > AllocationLength ||
            Section->memory_size > AllocationLength - Section->file_offset) {
            DBG_PUTS("[NBLD] NBM W^X section outside allocation\n");
            return EFI_SECURITY_VIOLATION;
        }

        raw_end = Section->file_offset + Section->memory_size;
        if (raw_end > UINT64_MAX - (NBM_PAGE_SIZE - 1))
            return EFI_BAD_BUFFER_SIZE;
        start = Section->file_offset & ~(NBM_PAGE_SIZE - 1);
        end = (raw_end + NBM_PAGE_SIZE - 1) & ~(NBM_PAGE_SIZE - 1);
        if (end > AllocationLength || end <= start) {
            DBG_PUTS("[NBLD] NBM W^X invalid aligned section range\n");
            return EFI_SECURITY_VIOLATION;
        }

        /* Permission classes: 1=RX, 2=RW/NX, 0=RO/NX. */
        UINT32 permission = (flags & NBM_SECTION_EXECUTE) ? 1U :
                            ((flags & NBM_SECTION_WRITE) ? 2U : 0U);
        for (UINT32 j = 0; j < protected_count; ++j) {
            /* Real byte ranges may never overlap. Shared pages are allowed
               only when both sections require identical page permissions. */
            if (Section->file_offset < raw_end_saved[j] &&
                raw_start[j] < raw_end) {
                DBG_PUTS("[NBLD] NBM W^X overlapping section bytes\n");
                return EFI_SECURITY_VIOLATION;
            }
            if (start < page_end[j] && page_start[j] < end) {
                UINT32 existing = page_perm[j];

                /* Never allow a page to become writable and executable.
                   RX+RO safely merges to RX; RO+RW safely merges to RW/NX. */
                if ((existing == 1U && permission == 2U) ||
                    (existing == 2U && permission == 1U)) {
                    DBG_PUTS("[NBLD] NBM W^X writable+executable page rejected\n");
                    return EFI_SECURITY_VIOLATION;
                }

                UINT32 merged = (existing == 1U || permission == 1U) ? 1U :
                                ((existing == 2U || permission == 2U) ? 2U : 0U);
                page_perm[j] = merged;
                permission = merged;
            }
        }
        if (protected_count >= NBM_MAX_SECTIONS)
            return EFI_OUT_OF_RESOURCES;

        raw_start[protected_count] = Section->file_offset;
        raw_end_saved[protected_count] = raw_end;
        page_start[protected_count] = start;
        page_end[protected_count] = end;
        page_perm[protected_count] = permission;
        protected_count++;

        if (permission == 1U &&
            Handle->header->entry_point >= Section->file_offset &&
            Handle->header->entry_point < raw_end)
            entry_is_executable = 1;
    }

    DBG_PUTS("[NBLD] NBM W^X executable entry match ");
    DBG_PHEX64((uint64_t)entry_is_executable);
    DBG_PUTS("\n");
    if (!entry_is_executable) {
        DBG_PUTS("[NBLD] NBM W^X entry is not in executable section\n");
        return EFI_SECURITY_VIOLATION;
    }

    for (UINT32 i = 0; i < protected_count; ++i) {
        EFI_PHYSICAL_ADDRESS Address = Base + page_start[i];
        UINT64 Length = page_end[i] - page_start[i];
        UINT32 permission = page_perm[i];

        if (permission == 1U) {
            /* Executable pages are immutable: RX, never RWX. */
            if (UseMemoryAttributeProtocol) {
                Status = uefi_call_wrapper(
                    Protocol->SetMemoryAttributes, 4,
                    Protocol, Address, Length, NBM_MEMORY_RO);
                if (!EFI_ERROR(Status)) {
                    Status = uefi_call_wrapper(
                        Protocol->ClearMemoryAttributes, 4,
                        Protocol, Address, Length, NBM_MEMORY_XP);
                }
            } else {
                Status = nbm_cpu_set_memory_attributes(
                    Address, Length, NBM_MEMORY_RO);
            }
        } else if (permission == 2U) {
            /* Writable data is NX and remains writable. */
            if (UseMemoryAttributeProtocol) {
                Status = uefi_call_wrapper(
                    Protocol->ClearMemoryAttributes, 4,
                    Protocol, Address, Length, NBM_MEMORY_RO);
            } else {
                Status = nbm_cpu_set_memory_attributes(
                    Address, Length, NBM_MEMORY_XP);
            }
        } else {
            /* Read-only data, metadata and constants are NX + RO. */
            if (UseMemoryAttributeProtocol) {
                Status = uefi_call_wrapper(
                    Protocol->SetMemoryAttributes, 4,
                    Protocol, Address, Length, NBM_MEMORY_XP | NBM_MEMORY_RO);
            } else {
                Status = nbm_cpu_set_memory_attributes(
                    Address, Length, NBM_MEMORY_XP | NBM_MEMORY_RO);
            }
        }

        if (EFI_ERROR(Status)) {
            DBG_PUTS("[NBLD] NBM W^X section index ");
            DBG_PHEX64(i);
            DBG_PUTS(" permission ");
            DBG_PHEX64(permission);
            DBG_PUTS("\n");
            nbm_log_efi_status("section attributes", Status);
            return Status;
        }
    }

    return EFI_SUCCESS;
}


/*
 * Report why an NBM operation failed.
 *
 * A fail-closed security rejection (untrusted key, bad signature,
 * checksum mismatch) is otherwise invisible: NbmLoadModule only
 * returns EFI_LOAD_ERROR, so the operator would see a generic
 * load failure with no way to tell "corrupt file" from "tampered
 * signature". The strings from nbm_error_string() are static
 * literals, so this is safe to call from any failure path.
 */
static
void
nbm_report_failure(
    const char *Stage,
    NBM_ERROR_CODE Code
)
{
    (void)Stage;
    (void)Code;

    DBG_PUTS("[NBLD] NBM ");
    DBG_PUTS(Stage);
    DBG_PUTS(" failed: ");
    DBG_PUTS(nbm_error_string(Code));
    DBG_PUTS("\n");
}


static
EFI_STATUS
nbm_open_file(
    EFI_FILE_PROTOCOL *Root,
    CHAR16 *Path,
    EFI_FILE_PROTOCOL **File
)
{
    DBG_PUTS("[NBLD] NBM Root->Open path: ");
    for(UINTN i = 0; Path[i] != L'\0'; i++)
        serial_putc((char)Path[i]);
    DBG_PUTS("\n");
    DBG_PUTS("[NBLD] NBM Root->Open begin\n");
    EFI_STATUS Status =
        uefi_call_wrapper(
            Root->Open,
            5,
            Root,
            File,
            Path,
            EFI_FILE_MODE_READ,
            0
        );
    DBG_PUTS("[NBLD] NBM Root->Open status: ");
    serial_puthex64((uint64_t)Status);
    DBG_PUTS("\n");
    return Status;
}



static
EFI_STATUS
nbm_get_file_size(
    EFI_FILE_PROTOCOL *File,
    UINTN *Size
)
{
    EFI_STATUS Status;

    EFI_GUID FileInfoGuid =
        EFI_FILE_INFO_ID;

    UINTN InfoSize = 0;

    EFI_FILE_INFO *Info = NULL;

    Status =
        uefi_call_wrapper(
            File->GetInfo,
            4,
            File,
            &FileInfoGuid,
            &InfoSize,
            NULL
        );

    if(Status != EFI_BUFFER_TOO_SMALL)
    {
        return Status;
    }

    /* EFI_FILE_INFO is supplied by the filesystem. Bound its allocation
       before trusting the returned metadata size. */
    if(InfoSize < sizeof(EFI_FILE_INFO) || InfoSize > 4096)
    {
        return EFI_BAD_BUFFER_SIZE;
    }

    Info =
        AllocatePool(
            InfoSize
        );

    if(Info == NULL)
    {
        return EFI_OUT_OF_RESOURCES;
    }

    Status =
        uefi_call_wrapper(
            File->GetInfo,
            4,
            File,
            &FileInfoGuid,
            &InfoSize,
            Info
        );

    if(EFI_ERROR(Status))
    {
        FreePool(Info);
        return Status;
    }

    *Size = (UINTN)Info->FileSize;

    FreePool(Info);

    if(*Size == 0 || *Size > NBM_MAX_FILE_SIZE)
    {
        return EFI_BAD_BUFFER_SIZE;
    }

    return EFI_SUCCESS;
}



static
EFI_STATUS
nbm_read_file(
    EFI_FILE_PROTOCOL *File,
    VOID **Buffer,
    UINTN *Size
)
{
    EFI_STATUS Status;

    Status =
        nbm_get_file_size(
            File,
            Size
        );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

    UINTN ExpectedSize = *Size;

    *Buffer =
        AllocatePool(
            ExpectedSize
        );

    if(*Buffer == NULL)
    {
        return EFI_OUT_OF_RESOURCES;
    }

    Status =
        uefi_call_wrapper(
            File->Read,
            3,
            File,
            Size,
            *Buffer
        );

    if(EFI_ERROR(Status) || *Size != ExpectedSize)
    {
        FreePool(*Buffer);
        *Buffer = NULL;
        return EFI_ERROR(Status) ? Status : EFI_END_OF_FILE;
    }

    return EFI_SUCCESS;
}


/*
 * ------------------------------------------------------------
 * Import resolver
 * ------------------------------------------------------------
 *
 * Maps (library, symbol) -> absolute address for a module's
 * import table.
 *
 * The boot chain currently exposes no dynamic export table: NBM
 * modules are statically linked against uefi_wrap, so a well
 * formed module has an empty import table and never reaches this.
 *
 * It is deliberately fail-closed. Returning 0 makes
 * nbm_resolve_imports() abort the load with
 * NBM_ERROR_IMPORT_NOT_FOUND rather than leaving a call site
 * pointing at address 0 or at whatever happened to be in the
 * word. Extend the table below when a kernel export surface is
 * introduced.
 */
static
uint64_t
NbmLoaderResolveSymbol(
    const char *Library,
    const char *Symbol,
    void *Context
)
{
    (void)Library;
    (void)Symbol;
    (void)Context;

    return 0;
}



EFI_STATUS
NbmLoadModule(
    EFI_FILE_PROTOCOL *Root,
    CHAR8 *AbsolutePath,
    NBM_HANDLE *Handle
)
{
    EFI_STATUS Status;
    NBM_ERROR_CODE Result;

    EFI_FILE_PROTOCOL *File = NULL;

    CHAR16 FullPath[512];

    UINTN Length = 0;

    VOID *ImageBuffer = NULL;

    UINTN ImageSize = 0;

    EFI_PHYSICAL_ADDRESS ImageAddress = 0;
    EFI_PHYSICAL_ADDRESS PlainAddress = 0;

    UINTN Pages;
    UINTN PlainPages = 0;


    if(Root == NULL ||
       AbsolutePath == NULL ||
       Handle == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    DBG_PUTS("[NBLD] NBM loader entered\n");

    /* NBT owns the complete absolute path on the EFI System Partition.
       Do not prepend directories or reinterpret the path here. */
    if(AbsolutePath[0] != '\\')
        return EFI_INVALID_PARAMETER;

    while(AbsolutePath[Length] != '\0')
    {
        if(Length >= (sizeof(FullPath) / sizeof(FullPath[0])) - 1)
        {
            DBG_PUTS("[NBLD] NBM absolute path too long\n");
            return EFI_BAD_BUFFER_SIZE;
        }

        if(AbsolutePath[Length] == '/' ||
           (unsigned char)AbsolutePath[Length] > 0x7f)
            return EFI_INVALID_PARAMETER;

        FullPath[Length] = (CHAR16)(unsigned char)AbsolutePath[Length];
        Length++;
    }
    FullPath[Length] = L'\0';

    DBG_PUTS("[NBLD] NBM absolute path copied from NBT\n");

    Status =
        nbm_open_file(
            Root,
            FullPath,
            &File
        );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

    DBG_PUTS("[NBLD] NBM file opened\n");

    Status =
        nbm_read_file(
            File,
            &ImageBuffer,
            &ImageSize
        );

    DBG_PUTS("[NBLD] NBM file read returned\n");

    uefi_call_wrapper(
        File->Close,
        1,
        File
    );

    if(EFI_ERROR(Status))
    {
        if(ImageBuffer != NULL)
            FreePool(ImageBuffer);
        return Status;
    }

    /*
     * Encrypted-only policy: accept either the legacy NBEN-v2 development
     * path or the NBDE-v1 per-device envelope. Plaintext NBM is never accepted.
     */
    {
        const uint8_t *encrypted_data = (const uint8_t *)ImageBuffer;
        UINTN encrypted_size = ImageSize;
        const NEB_ENC_BOOT_HEADER *ench;
        uint8_t master_key[32], master_salt[32];
        uint8_t nbkm[114];
        uint8_t key_hash[32];
        uint32_t plain_size, bytes_written = 0;
        VOID *plain_buf;
        int drc;
        UINTN i;
        int is_nbde = 0;

        memset(master_key, 0, sizeof(master_key));
        memset(master_salt, 0, sizeof(master_salt));
        memset(nbkm, 0, sizeof(nbkm));
        memset(key_hash, 0, sizeof(key_hash));

        if (ImageSize < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
            ImageSize > UINT32_MAX) {
            DBG_PUTS("[NBLD] NBM envelope size invalid\\n");
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        if (memcmp(encrypted_data, "NBDE", 4) == 0) {
            uint64_t payload_size;
            uint16_t version = (uint16_t)(encrypted_data[4] | ((uint16_t)encrypted_data[5] << 8));
            uint16_t algorithm = (uint16_t)(encrypted_data[6] | ((uint16_t)encrypted_data[7] << 8));
            uint16_t artifact_type = (uint16_t)(encrypted_data[8] | ((uint16_t)encrypted_data[9] << 8));
            uint16_t header_size = (uint16_t)(encrypted_data[10] | ((uint16_t)encrypted_data[11] << 8));
            uint16_t wrapped_size = (uint16_t)(encrypted_data[28] | ((uint16_t)encrypted_data[29] << 8));

            if (ImageSize < 448U + NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
                version != 1 || algorithm != 1 || artifact_type != 1 ||
                header_size != 64 || wrapped_size != 384 ||
                encrypted_data[30] != 0 || encrypted_data[31] != 0) {
                DBG_PUTS("[NBLD] NBM NBDE header fields invalid\\n");
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            for (i = 40; i < 64; ++i) {
                if (encrypted_data[i] != 0) {
                    FreePool(ImageBuffer);
                    return EFI_SECURITY_VIOLATION;
                }
            }
            payload_size = 0;
            for (i = 0; i < 8; ++i)
                payload_size |= ((uint64_t)encrypted_data[32 + i]) << (i * 8);
            if (payload_size != (uint64_t)(ImageSize - 448U)) {
                DBG_PUTS("[NBLD] NBM NBDE payload size mismatch\\n");
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }

            DBG_PUTS("[NBLD] NBM TPM DEK unwrap begin\\n");
            Status = NebTpmUnwrapDeviceKey(
                encrypted_data + 64, wrapped_size,
                encrypted_data + 12, nbkm);
            DBG_PUTS("[NBLD] NBM TPM DEK unwrap status ");
            DBG_PHEX64((uint64_t)Status);
            DBG_PUTS("\\n");
            if (EFI_ERROR(Status)) {
                DBG_PUTS("[NBLD] NBM TPM DEK unwrap failed\\n");
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }

            /* Validate the exact NBKM v1 structure before using key material. */
            if (memcmp(nbkm, "NBKM", 4) != 0 ||
                nbkm[4] != 1 || nbkm[5] != 0 ||
                nbkm[6] != 1 || nbkm[7] != 0 ||
                nbkm[8] != 32 || nbkm[9] != 0) {
                DBG_PUTS("[NBLD] NBM NBKM keyfile header invalid\\n");
                memset(nbkm, 0, sizeof(nbkm));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            for (i = 18; i < 50; ++i) {
                if (nbkm[i] != 0) {
                    DBG_PUTS("[NBLD] NBM NBKM reserved salt bytes nonzero\\n");
                    nbm_secure_zero(nbkm, sizeof(nbkm));
                    FreePool(ImageBuffer);
                    return EFI_SECURITY_VIOLATION;
                }
            }
            for (i = 82; i < sizeof(nbkm); ++i) {
                if (nbkm[i] != 0) {
                    DBG_PUTS("[NBLD] NBM NBKM trailing reserved bytes nonzero\\n");
                    nbm_secure_zero(nbkm, sizeof(nbkm));
                    FreePool(ImageBuffer);
                    return EFI_SECURITY_VIOLATION;
                }
            }
            neb_sha256(nbkm + 50, 32, key_hash);
            if (memcmp(key_hash, nbkm + 10, 8) != 0) {
                DBG_PUTS("[NBLD] NBM NBKM key hash mismatch\\n");
                memset(nbkm, 0, sizeof(nbkm));
                memset(key_hash, 0, sizeof(key_hash));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            memcpy(master_salt, nbkm + 18, 32);
            memcpy(master_key, nbkm + 50, 32);
            DBG_PUTS("[NBLD] NBM NBDE keyfile accepted\\n");
            is_nbde = 1;
            encrypted_data += 448;
            encrypted_size -= 448;
        } else {
            /* Plain NBEN without a device-bound NBDE envelope is no longer accepted. */
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        if (encrypted_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
            encrypted_size > UINT32_MAX) {
            DBG_PUTS("[NBLD] NBM inner NBEN size invalid\\n");
            DBG_PHEX64((uint64_t)encrypted_size);
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        ench = (const NEB_ENC_BOOT_HEADER *)encrypted_data;
        {
            int header_status = neb_enc_boot_validate_header(ench, (uint32_t)encrypted_size);
            DBG_PUTS("[NBLD] NBM inner NBEN header fields: validation/type/flags/reserved ");
            DBG_PHEX64((uint64_t)(uint32_t)header_status);
            DBG_PHEX64((uint64_t)ench->file_type);
            DBG_PHEX64((uint64_t)ench->flags);
            DBG_PHEX64((uint64_t)ench->reserved);
            DBG_PUTS("\\n");
            if (header_status != NEB_ENC_OK ||
                ench->file_type != NEB_ENC_FILE_NBM ||
                ench->flags != 0x0001U ||
                ench->reserved != 0 ||
                memcmp(ench->key_id, nbkm + 10, 8) != 0) {
                DBG_PUTS("[NBLD] NBM inner NBEN header rejected\\n");
                DBG_PUTS("[NBLD] NBM inner NBEN key ID match: ");
                DBG_PHEX64((uint64_t)(memcmp(ench->key_id, nbkm + 10, 8) == 0));
                DBG_PUTS("\\n");
                memset(master_key, 0, sizeof(master_key));
                memset(master_salt, 0, sizeof(master_salt));
                memset(nbkm, 0, sizeof(nbkm));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }
        for (i = 0; i < sizeof(ench->reserved2); ++i) {
            if (ench->reserved2[i] != 0) {
                DBG_PUTS("[NBLD] NBM inner NBEN reserved bytes nonzero\\n");
                memset(master_key, 0, sizeof(master_key));
                memset(master_salt, 0, sizeof(master_salt));
                memset(nbkm, 0, sizeof(nbkm));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }

        plain_size = ench->plaintext_size;
        DBG_PUTS("[NBLD] NBM inner NBEN plaintext size ");
        DBG_PHEX64((uint64_t)plain_size);
        DBG_PUTS("\\n");
        if (plain_size == 0 || plain_size > NBM_MAX_FILE_SIZE) {
            DBG_PUTS("[NBLD] NBM plaintext size rejected\\n");
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_BAD_BUFFER_SIZE;
        }

        PlainPages = EFI_SIZE_TO_PAGES(plain_size);
        DBG_PUTS("[NBLD] NBM staging AllocatePages begin\\n");
        Status = uefi_call_wrapper(
            BS->AllocatePages, 4,
            AllocateAnyPages, EfiLoaderData, PlainPages, &PlainAddress);
        DBG_PUTS("[NBLD] NBM staging AllocatePages status ");
        DBG_PHEX64((uint64_t)Status);
        DBG_PUTS("\\n");
        if (EFI_ERROR(Status)) {
            PlainPages = 0;
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return Status;
        }
        plain_buf = (VOID *)(UINTN)PlainAddress;
        DBG_PUTS("[NBLD] NBM mark staging pages begin\\n");
        Status = nbm_mark_staging_pages(PlainAddress, PlainPages);
        DBG_PUTS("[NBLD] NBM mark staging pages status ");
        DBG_PHEX64((uint64_t)Status);
        DBG_PUTS("\\n");
        if (EFI_ERROR(Status)) {
            EFI_STATUS cleanup = nbm_free_staging_pages(PlainAddress, PlainPages);
            if (EFI_ERROR(cleanup))
                (void)uefi_call_wrapper(BS->FreePages, 2, PlainAddress, PlainPages);
            PlainAddress = 0;
            PlainPages = 0;
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        drc = neb_enc_boot_decrypt(
            master_key, master_salt,
            encrypted_data, (uint32_t)encrypted_size,
            (uint8_t *)plain_buf, plain_size,
            &bytes_written
        );
        DBG_PUTS("[NBLD] NBM NBEN decrypt result/bytes ");
        DBG_PHEX64((uint64_t)(uint32_t)drc);
        DBG_PHEX64((uint64_t)bytes_written);
        DBG_PUTS("\\n");
        for (i = 0; i < sizeof(master_key); ++i) {
            ((volatile uint8_t *)master_key)[i] = 0;
            ((volatile uint8_t *)master_salt)[i] = 0;
        }
        for (i = 0; i < sizeof(nbkm); ++i)
            ((volatile uint8_t *)nbkm)[i] = 0;
        for (i = 0; i < sizeof(key_hash); ++i)
            ((volatile uint8_t *)key_hash)[i] = 0;

        if (drc != NEB_ENC_OK || bytes_written != plain_size) {
            for (i = 0; i < plain_size; ++i)
                ((volatile uint8_t *)plain_buf)[i] = 0;
            (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
            PlainAddress = 0;
            PlainPages = 0;
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        (void)is_nbde;
        FreePool(ImageBuffer);
        ImageBuffer = plain_buf;
        ImageSize = (UINTN)bytes_written;
    }

    /* Verify NBM signature before loading into executable pages */
    {
        DBG_PUTS("[NBLD] NBM signature verification started\n");
        NEB_VERIFY_RESULT vrc = neb_verify_nbm(
            (const uint8_t *)ImageBuffer, ImageSize
        );
        if(vrc != NEB_VERIFY_OK)
        {
            DBG_PUTS("[NBLD] NBM signature verification failed\n");
            (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
            PlainAddress = 0; PlainPages = 0; ImageBuffer = NULL;
            return EFI_SECURITY_VIOLATION;
        }
        DBG_PUTS("[NBLD] NBM signature verified\n");
        Status = NebTpmEnforceSecurityVersion(
            NEB_TPM_ARTIFACT_NBM,
            neb_verify_security_version((const uint8_t *)ImageBuffer, ImageSize));
        if (EFI_ERROR(Status)) {
            (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
            PlainAddress = 0; PlainPages = 0; ImageBuffer = NULL;
            return EFI_SECURITY_VIOLATION;
        }
        /*
         * Measured boot is mandatory for executable NBM payloads.
         * A missing TCG2 protocol or failed PCR extension is a security
         * failure: do not execute an image that cannot be measured.
         */
        {
            EFI_STATUS tpm_status = NebTpmMeasureVerifiedImage(
                ImageBuffer, ImageSize, "Nebulon: verified NBM image");
            if (EFI_ERROR(tpm_status)) {
                DBG_PUTS("[NBLD] mandatory TPM PCR4 measurement failed\n");
                (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
                PlainAddress = 0; PlainPages = 0; ImageBuffer = NULL;
                return EFI_SECURITY_VIOLATION;
            }
            DBG_PUTS("[NBLD] TPM PCR4 measurement extended\n");
        }
    }


    /* Compute total memory needed from NBM sections (includes BSS) */
    {
        NBM_HEADER *nbm_hdr = (NBM_HEADER *)ImageBuffer;
        UINTN alloc_size = (UINTN)nbm_hdr->image_size;
        if(alloc_size < ImageSize)
            alloc_size = ImageSize;

        /* Iterate sections to find total virtual footprint including BSS */
        if(nbm_hdr->section_count > 0 && nbm_hdr->section_table_offset > 0)
        {
            uint8_t *sec_base = (uint8_t *)ImageBuffer + nbm_hdr->section_table_offset;
            uint64_t min_va = UINT64_MAX;
            uint64_t max_end = 0;
            for(uint32_t i = 0; i < nbm_hdr->section_count; i++)
            {
                NBM_SECTION *sec = (NBM_SECTION *)(sec_base + i * sizeof(NBM_SECTION));
                if(sec->virtual_address < min_va)
                    min_va = sec->virtual_address;
                uint64_t end = sec->virtual_address + sec->memory_size;
                if(end > max_end)
                    max_end = end;
            }
            if(max_end > min_va)
            {
                UINTN total = (UINTN)(max_end - min_va);
                if(total > alloc_size)
                    alloc_size = total;
            }
        }

        Pages =
            EFI_SIZE_TO_PAGES(
                alloc_size
            );
    }

    DBG_PUTS("[NBLD] NBM pages allocation started\n");

    Status =
        uefi_call_wrapper(
            BS->AllocatePages,
            4,
            AllocateAnyPages,
            EfiLoaderData,
            Pages,
            &ImageAddress
        );

    if(EFI_ERROR(Status))
    {
        (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
        PlainAddress = 0; PlainPages = 0; ImageBuffer = NULL;
        return Status;
    }

    DBG_PUTS("[NBLD] NBM pages allocated\n");

    /* The module image is writable only while being copied/relocated, and
       remains NX throughout that phase. Final section permissions are
       installed only after nbm_load() completes all writes. */
    Status = nbm_mark_staging_pages(ImageAddress, Pages);
    if (EFI_ERROR(Status)) {
        (void)nbm_erase_plaintext_pages(PlainAddress, PlainPages);
        PlainAddress = 0;
        PlainPages = 0;
        EFI_STATUS cleanup = nbm_free_staging_pages(ImageAddress, Pages);
        if (EFI_ERROR(cleanup))
            (void)uefi_call_wrapper(BS->FreePages, 2, ImageAddress, Pages);
        return EFI_SECURITY_VIOLATION;
    }

    for(UINTN i = 0; i < ImageSize; i++)
    {
        ((UINT8 *)ImageAddress)[i] = ((UINT8 *)ImageBuffer)[i];
    }

    DBG_PUTS("[NBLD] NBM image copied\n");

    /* Plaintext exists only in this NX staging allocation; erase it now. */
    Status = nbm_erase_plaintext_pages(PlainAddress, PlainPages);
    PlainAddress = 0;
    PlainPages = 0;
    ImageBuffer = NULL;
    if (EFI_ERROR(Status)) {
        (void)nbm_free_staging_pages(ImageAddress, Pages);
        return EFI_SECURITY_VIOLATION;
    }
    DBG_PUTS("[NBLD] NBM plaintext staging pages NX and erased\n");

    DBG_PUTS("[NBLD] NBM parser started\n");

    Result =
        nbm_open(
            Handle,
            (VOID *)ImageAddress,
            ImageSize
        );

    if(Result != NBM_SUCCESS)
    {
        nbm_report_failure("open", Result);

        (void)nbm_free_staging_pages(ImageAddress, Pages);
        return EFI_LOAD_ERROR;
    }

    DBG_PUTS("[NBLD] NBM parser completed\n");

    /*
     * Install the boot chain's Ed25519 anchor so libnbm can
     * verify the module's INTERNAL NBM_SIGNATURE block.
     *
     * Without this, any module that sets NBM_FLAG_SIGNED is
     * rejected (nbm_verify_signature fails closed), and a module
     * that does not set it is still protected by the external
     * NEB_SIG_BLOCK checked above.
     */
    nbm_set_trusted_key(
        Handle,
        neb_verify_trusted_pubkey()
    );

    /*
     * Resolve imports (kernel/boot-service exports) before the
     * image is relocated, so patched words land at their final
     * values. Modules with no imports skip this entirely.
     */
    if(Handle->header != NULL &&
       Handle->header->import_count != 0)
    {
        Result =
            nbm_resolve_imports(
                Handle,
                NbmLoaderResolveSymbol,
                NULL
            );

        if(Result != NBM_SUCCESS)
        {
            nbm_report_failure("import resolve", Result);

            nbm_close(Handle);
            (void)nbm_free_staging_pages(ImageAddress, Pages);

            return EFI_LOAD_ERROR;
        }
    }

    DBG_PUTS("[NBLD] NBM relocation started\n");

    Result =
        nbm_load(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        nbm_report_failure("load", Result);

        nbm_close(Handle);
        (void)nbm_free_staging_pages(ImageAddress, Pages);

        return EFI_LOAD_ERROR;
    }

    DBG_PUTS("[NBLD] NBM relocation completed\n");

    /*
     * Lock the final relocated image before it can be executed:
     * executable sections become RX, writable sections become RW/NX,
     * and all other allocated pages stay RO/NX.
     */
    Status = nbm_protect_loaded_image(Handle, ImageAddress, Pages);
    if (EFI_ERROR(Status)) {
        nbm_log_efi_status("image protection", Status);
        DBG_PUTS("[NBLD] NBM memory protection unavailable or rejected image\n");
        nbm_close(Handle);
        (void)nbm_free_staging_pages(ImageAddress, Pages);
        return EFI_SECURITY_VIOLATION;
    }
    DBG_PUTS("[NBLD] NBM W^X memory protection applied\n");

    Handle->flags = Pages;

    DBG_PUTS("[NBLD] NBM module loaded\n");
    return EFI_SUCCESS;
}




EFI_STATUS
NbmExecuteModule(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
)
{
    NBM_ERROR_CODE Result;

    if(Handle == NULL ||
       Context == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    Result =
        nbm_execute(
            Handle,
            Context
        );

    if(Result != NBM_SUCCESS)
    {
        return EFI_LOAD_ERROR;
    }


    return EFI_SUCCESS;
}




EFI_STATUS
NbmUnloadModule(
    NBM_HANDLE *Handle
)
{
    EFI_PHYSICAL_ADDRESS Address;

    UINTN Pages;


    if(Handle == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }


    if(Handle->image == NULL)
    {
        return EFI_SUCCESS;
    }



    Address =
        (EFI_PHYSICAL_ADDRESS)
        Handle->image;


    Pages =
        (UINTN)
        Handle->flags;



    if(Pages)
    {
        EFI_STATUS FreeStatus = nbm_free_staging_pages(Address, Pages);
        if (EFI_ERROR(FreeStatus))
            return EFI_SECURITY_VIOLATION;
    }

    nbm_close(Handle);


    return EFI_SUCCESS;
}
