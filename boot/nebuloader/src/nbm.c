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


#define NBM_PATH_PREFIX L"\\EFI\\NEBULON\\"
#define NBM_MAX_FILE_SIZE (64U * 1024U * 1024U)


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
    CHAR8 *RelativePath,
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

    UINTN Pages;


    if(Root == NULL ||
       RelativePath == NULL ||
       Handle == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    DBG_PUTS("[NBLD] NBM loader entered\n");

    StrCpy(
        FullPath,
        NBM_PATH_PREFIX
    );
    DBG_PUTS("[NBLD] NBM prefix copied\n");

    Length =
        StrLen(
            FullPath
        );
    DBG_PUTS("[NBLD] NBM prefix length read\n");

    while(*RelativePath)
    {
        if(Length >= (sizeof(FullPath) / sizeof(FullPath[0])) - 1)
        {
            DBG_PUTS("[NBLD] NBM path too long\n");
            return EFI_BAD_BUFFER_SIZE;
        }

        CHAR8 c = *RelativePath++;

        if(c == '/')
        {
            c = '\\';
        }

        FullPath[Length++] =
            (CHAR16)c;

        FullPath[Length] = L'\0';
    }

    DBG_PUTS("[NBLD] NBM relative path appended\n");
    DBG_PUTS("[NBLD] NBM path prepared\n");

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
     * Encrypted-only policy: plaintext NBM fallback is forbidden.
     * Validate the complete fixed header and all allocation bounds
     * before trusting plaintext_size or allocating memory.
     */
    {
        const NEB_ENC_BOOT_HEADER *ench;
        uint8_t nben_magic[4] = { 'N', 'B', 'E', 'N' };
        uint32_t plain_size;
        uint32_t bytes_written = 0;
        VOID *plain_buf;
        int drc;
        UINTN i;

        if(ImageSize < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
           ImageSize > UINT32_MAX)
        {
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        ench = (const NEB_ENC_BOOT_HEADER *)ImageBuffer;
        for(i = 0; i < sizeof(nben_magic); i++)
        {
            if(ench->magic[i] != nben_magic[i])
            {
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }

        if(neb_enc_boot_validate_header(ench, (uint32_t)ImageSize) != NEB_ENC_OK ||
           ench->file_type != NEB_ENC_FILE_NBM ||
           ench->flags != 0x0001U ||
           ench->reserved != 0)
        {
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        for(i = 0; i < sizeof(ench->reserved2); i++)
        {
            if(ench->reserved2[i] != 0)
            {
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }

        plain_size = ench->plaintext_size;
        if(plain_size == 0 || plain_size > NBM_MAX_FILE_SIZE)
        {
            FreePool(ImageBuffer);
            return EFI_BAD_BUFFER_SIZE;
        }

        plain_buf = AllocatePool(plain_size);
        if(plain_buf == NULL)
        {
            FreePool(ImageBuffer);
            return EFI_OUT_OF_RESOURCES;
        }

        uint8_t master_key[32];
        uint8_t master_salt[32];
        Status = NebTpmReadEncryptionKey(master_key, master_salt);
        if(EFI_ERROR(Status))
        {
            FreePool(plain_buf);
            FreePool(ImageBuffer);
            DBG_PUTS("[NBLD] TPM encryption key unavailable or PCR policy rejected\n");
            return EFI_SECURITY_VIOLATION;
        }

        drc = neb_enc_boot_decrypt(
            master_key, master_salt,
            (const uint8_t *)ImageBuffer, (uint32_t)ImageSize,
            (uint8_t *)plain_buf, plain_size,
            &bytes_written
        );
        for(i = 0; i < sizeof(master_key); i++) {
            ((volatile uint8_t *)master_key)[i] = 0;
            ((volatile uint8_t *)master_salt)[i] = 0;
        }

        if(drc != NEB_ENC_OK || bytes_written != plain_size)
        {
            for(i = 0; i < plain_size; i++)
                ((volatile uint8_t *)plain_buf)[i] = 0;
            FreePool(plain_buf);
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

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
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }
        DBG_PUTS("[NBLD] NBM signature verified\n");
        Status = NebTpmEnforceSecurityVersion(
            neb_verify_security_version((const uint8_t *)ImageBuffer, ImageSize));
        if (EFI_ERROR(Status)) {
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }
        /*
         * Measure only after both AEAD decryption and Ed25519
         * verification. A missing TCG2 protocol is reported but does
         * not break legacy firmware until measured-boot policy is
         * explicitly provisioned as mandatory.
         */
        {
            EFI_STATUS tpm_status = NebTpmMeasureVerifiedImage(
                ImageBuffer, ImageSize, "Nebulon: verified NBM image");
            if (EFI_ERROR(tpm_status) && tpm_status != EFI_NOT_FOUND) {
                DBG_PUTS("[NBLD] TPM measurement failed\n");
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            if (!EFI_ERROR(tpm_status))
                DBG_PUTS("[NBLD] TPM PCR4 measurement extended\n");
            else
                DBG_PUTS("[NBLD] TPM2 TCG2 protocol unavailable\n");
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
        FreePool(ImageBuffer);
        return Status;
    }

    DBG_PUTS("[NBLD] NBM pages allocated\n");

    for(UINTN i = 0; i < ImageSize; i++)
    {
        ((UINT8 *)ImageAddress)[i] = ((UINT8 *)ImageBuffer)[i];
    }

    DBG_PUTS("[NBLD] NBM image copied\n");

    FreePool(
        ImageBuffer
    );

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

        uefi_call_wrapper(
                BS->FreePages,
                2,
                ImageAddress,
                Pages
            );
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
            uefi_call_wrapper(
                    BS->FreePages,
                    2,
                    ImageAddress,
                    Pages
                );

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
        uefi_call_wrapper(
                BS->FreePages,
                2,
                ImageAddress,
                Pages
            );

        return EFI_LOAD_ERROR;
    }

    DBG_PUTS("[NBLD] NBM relocation completed\n");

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

    /*
     * Keep the NBM entry boundary observable in the serial trace.
     * The loader has already authenticated, decrypted, parsed and
     * relocated the module; recording the exact target and its first
     * bytes distinguishes a bad entry offset/image layout from an
     * instruction-set or module-runtime fault.
     */
    if (Handle->header != NULL && Handle->entry != NULL &&
        Handle->header->entry_point < Handle->image_size) {
        const volatile uint8_t *entry_bytes =
            (const volatile uint8_t *)(uintptr_t)Handle->entry;
        DBG_PUTS("[NBLD] NBM entry image base ");
        DBG_PHEX64((uint64_t)(uintptr_t)Handle->image);
        DBG_PUTS(" offset ");
        DBG_PHEX64((uint64_t)Handle->header->entry_point);
        DBG_PUTS(" target ");
        DBG_PHEX64((uint64_t)(uintptr_t)Handle->entry);
        DBG_PUTS("\\n");
        for (UINTN i = 0; i < 16; ++i) {
            DBG_PUTS("[NBLD] NBM entry byte ");
            DBG_PHEX64((uint64_t)i);
            DBG_PUTS(" = ");
            DBG_PHEX64((uint64_t)entry_bytes[i]);
            DBG_PUTS("\\n");
        }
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



    nbm_close(
        Handle
    );



    if(Pages)
    {
        uefi_call_wrapper(
            BS->FreePages,
            2,
            Address,
            Pages
        );
    }


    return EFI_SUCCESS;
}
