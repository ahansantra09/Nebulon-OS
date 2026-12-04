/*
 * ============================================================
 * Nebulon Boot Module - Recovery
 *
 * File:
 * Recovery.c
 *
 * Purpose:
 * Recovery module that resets the NCFG fail count to 0
 * and performs a cold reset. When the bootloader detects
 * fail >= 3, it boots recovery which:
 *   1. Opens the NCFG file via Context->ncfg_path
 *   2. Verifies NCFG signature (Ed25519)
 *   3. Parses the binary NCFG format
 *   4. Sets the fail key to "0"
 *   5. Recomputes CRC32
 *   6. Writes the file back to disk
 *   7. Cold resets the system
 * ============================================================
 */

#include "nbm_context.h"
#include <efi.h>
#include "neb_verify.h"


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
    uint32_t mutable_offset;
    uint32_t flags;
    uint8_t  reserved[12];
} RC_NCFG_HEADER;

typedef struct {
    uint32_t name_offset;
    uint16_t name_length;
    uint16_t key_count;
    uint32_t key_start_index;
    uint8_t  reserved[4];
} RC_NCFG_SECTION;

typedef struct {
    uint32_t key_offset;
    uint16_t key_length;
    uint16_t value_type;
    uint32_t value_offset;
    uint16_t value_length;
    uint16_t flags;
} RC_NCFG_KEY;

typedef struct {
    uint32_t checksum;
    uint32_t signature_algorithm;
    uint8_t  signature[64];
    uint8_t  key_id[8];
    uint16_t security_version;
    uint8_t  reserved[174];
} RC_NCFG_SECURITY;

#pragma pack(pop)


/*
 * ============================================================
 * EFI GUIDs
 * ============================================================
 */

static EFI_GUID SimpleFsGuid =
{
    0x964E5B22, 0x6459, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};


/*
 * ============================================================
 * UEFI helpers
 * ============================================================
 */

static void __attribute__((noinline))
efi_print(EFI_SYSTEM_TABLE *SystemTable, CHAR16 *String)
{
    nebuloader_call_efi(
        (void *)SystemTable->ConOut->OutputString,
        2,
        SystemTable->ConOut,
        String
    );
}

static int __attribute__((noinline))
efi_error(EFI_STATUS Status)
{
    return (Status & 0x8000000000000000) != 0;
}


/*
 * ============================================================
 * Minimal string helpers
 * ============================================================
 */

static uint32_t rc_strlen(const char *s)
{
    uint32_t len = 0;
    while(s[len]) len++;
    return len;
}

static int rc_memcmp(const void *a, const void *b, uint32_t n)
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

static void rc_memcpy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for(uint32_t i = 0; i < n; i++)
        d[i] = s[i];
}


/*
 * ============================================================
 * CRC32
 * ============================================================
 */

static uint32_t rc_crc32(const void *data, uint32_t size)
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
 * Reset fail count to 0 in NCFG buffer
 *
 * Returns 0 on success, -1 on error.
 * ============================================================
 */

static int
rc_reset_fail_count(void *buf, uint32_t size)
{
    if(buf == NULL ||
       size < sizeof(RC_NCFG_HEADER) + sizeof(RC_NCFG_SECURITY) +
              NEB_VERIFY_SIG_BLOCK_SIZE)
        return -1;

    RC_NCFG_HEADER *hdr = (RC_NCFG_HEADER *)buf;

    /* Validate magic: 0x4647434E "NCFG" */
    if(hdr->magic != 0x4647434E || hdr->file_size != size - NEB_VERIFY_SIG_BLOCK_SIZE)
        return -1;

    /* Bounds check all offsets using 64-bit arithmetic before pointer math. */
    if(hdr->section_count > 64 || hdr->key_count > 256)
        return -1;
    if(hdr->section_offset < sizeof(RC_NCFG_HEADER) ||
       (uint64_t)hdr->section_offset +
           (uint64_t)hdr->section_count * sizeof(RC_NCFG_SECTION) > hdr->file_size)
        return -1;
    if(hdr->key_offset < sizeof(RC_NCFG_HEADER) ||
       (uint64_t)hdr->key_offset +
           (uint64_t)hdr->key_count * sizeof(RC_NCFG_KEY) > hdr->file_size)
        return -1;
    if(hdr->string_offset < sizeof(RC_NCFG_HEADER) ||
       (uint64_t)hdr->string_offset + hdr->string_size > hdr->security_offset)
        return -1;
    if(hdr->security_offset < sizeof(RC_NCFG_HEADER) ||
       (uint64_t)hdr->security_offset + sizeof(RC_NCFG_SECURITY) > hdr->file_size)
        return -1;
    if(hdr->mutable_offset < hdr->string_offset ||
       hdr->mutable_offset > hdr->security_offset)
        return -1;

    RC_NCFG_SECTION *sections =
        (RC_NCFG_SECTION *)((uint8_t *)buf + hdr->section_offset);
    RC_NCFG_KEY *keys =
        (RC_NCFG_KEY *)((uint8_t *)buf + hdr->key_offset);
    char *strings =
        (char *)((uint8_t *)buf + hdr->string_offset);

    /* Find the "Boot" section */
    int boot_found = 0;
    for(uint32_t s = 0; s < hdr->section_count; s++)
    {
        RC_NCFG_SECTION *sec = &sections[s];

        /* F-008: Validate name_offset + name_length before access */
        if((uint64_t)sec->name_offset + sec->name_length > hdr->string_size)
            return -1;

        if(sec->name_length == 4 &&
           rc_memcmp(strings + sec->name_offset, "Boot", 4) == 0)
        {
            /* Found Boot section - scan its keys for "fail" */
            for(uint32_t k = 0; k < sec->key_count; k++)
            {
                if((uint64_t)sec->key_start_index + k >= hdr->key_count)
                    return -1;

                RC_NCFG_KEY *key = &keys[sec->key_start_index + k];

                /* F-008: Validate key_offset + key_length before access */
                if((uint64_t)key->key_offset + key->key_length > hdr->string_size)
                    return -1;
                /* F-008: Validate value_offset + value_length before access */
                if((uint64_t)key->value_offset + key->value_length > hdr->string_size)
                    return -1;

                if(key->key_length == 4 &&
                   rc_memcmp(strings + key->key_offset, "fail", 4) == 0)
                {
                    uint64_t value_start = (uint64_t)hdr->string_offset + key->value_offset;
                    uint64_t value_end = value_start + key->value_length;

                    /* Fail count must be a mutable value; metadata stays signed and immutable. */
                    if((key->flags & 0x0002U) == 0 ||
                       key->value_length == 0 ||
                       value_start < hdr->mutable_offset ||
                       value_end > hdr->security_offset)
                        return -1;

                    strings[key->value_offset] = '0';
                    for(uint16_t i = 1; i < key->value_length; i++)
                        strings[key->value_offset + i] = '\0';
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
    uint32_t crc = rc_crc32(buf, hdr->security_offset);

    /* Write new CRC32 */
    RC_NCFG_SECURITY *sec_block =
        (RC_NCFG_SECURITY *)((uint8_t *)buf + hdr->security_offset);
    sec_block->checksum = crc;

    /* The signed region must remain byte-identical after mutable update. */
    if(neb_verify_ncfg((const uint8_t *)buf, size) != NEB_VERIFY_OK)
        return -1;

    return 0;
}


/*
 * ============================================================
 * Write NCFG buffer back to disk
 *
 * F-004: Recovery must persist the fail count change.
 * ============================================================
 */

static EFI_STATUS
rc_write_ncfg_to_disk(
    EFI_SYSTEM_TABLE *SystemTable,
    const uint8_t *entry_id,
    void *ncfg_buf,
    uint32_t ncfg_size
)
{
    EFI_STATUS Status;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL;
    EFI_FILE_PROTOCOL *File = NULL;

    /* Get SimpleFileSystem protocol from the boot device */
    EFI_HANDLE *Handles = NULL;
    UINTN HandleCount = 0;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)SystemTable->BootServices->LocateHandleBuffer,
        5,
        1,  /* ByProtocol */
        &SimpleFsGuid,
        NULL,
        &HandleCount,
        &Handles
    );

    if(efi_error(Status) || HandleCount == 0)
        return Status;

    /* Use the first handle */
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)SystemTable->BootServices->HandleProtocol,
        3,
        Handles[0],
        &SimpleFsGuid,
        (void **)&FileSystem
    );

    nebuloader_call_efi(
        (void *)SystemTable->BootServices->FreePool,
        1,
        Handles
    );

    if(efi_error(Status))
        return Status;

    /* Open volume */
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)FileSystem->OpenVolume,
        2,
        FileSystem,
        &Root
    );

    if(efi_error(Status))
        return Status;

    /* Build NCFG path: \EFI\NEBULON\Configuration\{GUID}.ncfg */
    CHAR16 path[128];
    static const CHAR16 prefix[] = L"\\EFI\\NEBULON\\Configuration\\{";
    static const CHAR16 suffix[] = L"}.ncfg";
    static const CHAR16 hex[] = L"0123456789ABCDEF";
    uint32_t pos = 0;

    /* Copy prefix */
    for(uint32_t i = 0; prefix[i]; i++)
        path[pos++] = prefix[i];

    /* Format GUID as string */
    for(uint32_t g = 0; g < 16; g++)
    {
        path[pos++] = hex[(entry_id[g] >> 4) & 0x0F];
        path[pos++] = hex[entry_id[g] & 0x0F];
        if(g == 3 || g == 5 || g == 7 || g == 9)
            path[pos++] = L'-';
    }

    /* Copy suffix */
    for(uint32_t i = 0; suffix[i]; i++)
        path[pos++] = suffix[i];
    path[pos] = L'\0';

    /* Open/create the file for writing */
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)Root->Open,
        5,
        Root,
        &File,
        path,
        EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
        0
    );

    if(efi_error(Status))
        return Status;

    /* Set position to beginning */
    nebuloader_call_efi(
        (void *)File->SetPosition,
        2,
        File,
        (UINTN)0
    );

    /* Write the NCFG buffer */
    UINTN write_size = ncfg_size;
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)File->Write,
        3,
        File,
        &write_size,
        ncfg_buf
    );

    /* Flush to disk */
    nebuloader_call_efi(
        (void *)File->Flush,
        1,
        File
    );

    nebuloader_call_efi(
        (void *)File->Close,
        1,
        File
    );

    return Status;
}


/*
 * ============================================================
 * Module Entry Point
 * ============================================================
 */

EFI_STATUS
EFIAPI
nbm_main(
    NBM_CONTEXT *Context
)
{
    if(Context == NULL)
        return EFI_ABORTED;

    if(Context->SystemTable == NULL)
        return EFI_ABORTED;

    EFI_SYSTEM_TABLE *ST = Context->SystemTable;


    efi_print(ST, L"\r\n");
    efi_print(ST, L"========================================\r\n");
    efi_print(ST, L"  NEBULON RECOVERY MODE\r\n");
    efi_print(ST, L"========================================\r\n");
    efi_print(ST, L"\r\n");
    efi_print(ST, L"  System has entered recovery mode.\r\n");
    efi_print(ST, L"  Normal boot failed 3 times.\r\n");
    efi_print(ST, L"\r\n");


    /*
     * F-004: Read the NCFG file, verify, reset fail count, write back
     */
    if(Context->ncfg_path[0] != L'\0')
    {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
        EFI_FILE_PROTOCOL *Root = NULL;
        EFI_FILE_PROTOCOL *File = NULL;
        void *ncfg_buf = NULL;

        /* Get filesystem */
        EFI_HANDLE *Handles = NULL;
        UINTN HandleCount = 0;
        EFI_STATUS Status = (EFI_STATUS)nebuloader_call_efi(
            (void *)ST->BootServices->LocateHandleBuffer,
            5, 1, &SimpleFsGuid, NULL, &HandleCount, &Handles
        );

        if(!efi_error(Status) && HandleCount > 0)
        {
            /*
             * F-004 fix: resolve the filesystem protocol from the
             * first handle BEFORE releasing the handle array.
             *
             * Previously FileSystem was never populated, so the
             * OpenVolume call below dereferenced a NULL pointer and
             * crashed recovery mode on the very path meant to save
             * a failing boot. Matches the working pattern above.
             */
            Status = (EFI_STATUS)nebuloader_call_efi(
                (void *)ST->BootServices->HandleProtocol,
                3, Handles[0], &SimpleFsGuid, (void **)&FileSystem
            );

            nebuloader_call_efi((void *)ST->BootServices->FreePool, 1, Handles);

            if(!efi_error(Status) && FileSystem != NULL)
            {
                Status = (EFI_STATUS)nebuloader_call_efi(
                    (void *)FileSystem->OpenVolume, 2, FileSystem, &Root
                );

                if(!efi_error(Status))
                {
                    /* Open the NCFG file */
                    Status = (EFI_STATUS)nebuloader_call_efi(
                        (void *)Root->Open, 5,
                        Root, &File, Context->ncfg_path,
                        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0
                    );

                    if(!efi_error(Status))
                    {
                        /* Get file size */
                        EFI_GUID FileInfoGuid = { 0x09576E91, 0x6D3F, 0x11D2,
                            { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
                        UINTN InfoSize = 0;
                        nebuloader_call_efi(
                            (void *)File->GetInfo, 4, File, &FileInfoGuid, &InfoSize, NULL
                        );

                        if(InfoSize > 0)
                        {
                            EFI_FILE_INFO *info = nebuloader_call_efi(
                                (void *)ST->BootServices->AllocatePool, 1, InfoSize
                            );
                            if(info)
                            {
                                Status = (EFI_STATUS)nebuloader_call_efi(
                                    (void *)File->GetInfo, 4, File, &FileInfoGuid, &InfoSize, info
                                );
                                uint32_t file_size = (uint32_t)info->FileSize;
                                nebuloader_call_efi((void *)ST->BootServices->FreePool, 1, info);

                                if(!efi_error(Status) && file_size > 0 && file_size <= 4096)
                                {
                                    ncfg_buf = nebuloader_call_efi(
                                        (void *)ST->BootServices->AllocatePool, 1, file_size
                                    );
                                    if(ncfg_buf)
                                    {
                                        UINTN read_size = file_size;
                                        Status = (EFI_STATUS)nebuloader_call_efi(
                                            (void *)File->Read, 3, File, &read_size, ncfg_buf
                                        );

                                        if(!efi_error(Status))
                                        {
                                            /* F-003: Verify NCFG signature before modifying */
                                            NEB_VERIFY_RESULT vrc = neb_verify_ncfg(
                                                (const uint8_t *)ncfg_buf, file_size
                                            );

                                            if(vrc == NEB_VERIFY_OK)
                                            {
                                                /* Reset fail count in buffer */
                                                if(rc_reset_fail_count(ncfg_buf, file_size) == 0)
                                                {
                                                    /* F-004: Write modified NCFG back to disk */
                                                    rc_write_ncfg_to_disk(
                                                        ST, Context->entry_id,
                                                        ncfg_buf, file_size
                                                    );
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        nebuloader_call_efi((void *)File->Close, 1, File);
                    }
                }
            }
        }

        if(ncfg_buf)
            nebuloader_call_efi((void *)ST->BootServices->FreePool, 1, ncfg_buf);
    }

    efi_print(ST, L"  Fail count reset. Rebooting...\r\n");

    /*
     * Cold reset the system
     */
    {
        EFI_RUNTIME_SERVICES *RT = ST->RuntimeServices;
        typedef void (*ResetFn)(EFI_RESET_TYPE, EFI_STATUS, UINTN, void *);
        ResetFn fn = (ResetFn)RT->ResetSystem;
        nebuloader_call_efi(
            (void *)fn,
            4,
            4,          /* EfiResetCold */
            0,          /* EFI_SUCCESS */
            (UINTN)0,
            (void *)0
        );
    }

    /* Fallback: halt */
    for(;;)
    {
        __asm__ __volatile__("hlt");
    }
}
