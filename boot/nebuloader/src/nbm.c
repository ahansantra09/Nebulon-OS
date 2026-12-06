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
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }

            Status = NebTpmUnwrapDeviceKey(
                encrypted_data + 64, wrapped_size,
                encrypted_data + 12, nbkm);
            if (EFI_ERROR(Status)) {
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }

            /* Validate the exact NBKM v1 structure before using key material. */
            if (memcmp(nbkm, "NBKM", 4) != 0 ||
                nbkm[4] != 1 || nbkm[5] != 0 ||
                nbkm[6] != 1 || nbkm[7] != 0 ||
                nbkm[8] != 32 || nbkm[9] != 0) {
                memset(nbkm, 0, sizeof(nbkm));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            for (i = 82; i < sizeof(nbkm); ++i) {
                if (nbkm[i] != 0) {
                    memset(nbkm, 0, sizeof(nbkm));
                    FreePool(ImageBuffer);
                    return EFI_SECURITY_VIOLATION;
                }
            }
            neb_sha256(nbkm + 50, 32, key_hash);
            if (memcmp(key_hash, nbkm + 10, 8) != 0) {
                memset(nbkm, 0, sizeof(nbkm));
                memset(key_hash, 0, sizeof(key_hash));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
            memcpy(master_salt, nbkm + 18, 32);
            memcpy(master_key, nbkm + 50, 32);
            is_nbde = 1;
            encrypted_data += 448;
            encrypted_size -= 448;
        } else if (memcmp(encrypted_data, "NBEN", 4) == 0) {
            /* Development compatibility only; production migration removes this path. */
            Status = NebTpmReadEncryptionKey(master_key, master_salt);
            if (EFI_ERROR(Status)) {
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        } else {
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        if (encrypted_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
            encrypted_size > UINT32_MAX) {
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }

        ench = (const NEB_ENC_BOOT_HEADER *)encrypted_data;
        if (neb_enc_boot_validate_header(ench, (uint32_t)encrypted_size) != NEB_ENC_OK ||
            ench->file_type != NEB_ENC_FILE_NBM ||
            ench->flags != 0x0001U ||
            ench->reserved != 0) {
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }
        for (i = 0; i < sizeof(ench->reserved2); ++i) {
            if (ench->reserved2[i] != 0) {
                memset(master_key, 0, sizeof(master_key));
                memset(master_salt, 0, sizeof(master_salt));
                memset(nbkm, 0, sizeof(nbkm));
                FreePool(ImageBuffer);
                return EFI_SECURITY_VIOLATION;
            }
        }

        plain_size = ench->plaintext_size;
        if (plain_size == 0 || plain_size > NBM_MAX_FILE_SIZE) {
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_BAD_BUFFER_SIZE;
        }

        plain_buf = AllocatePool(plain_size);
        if (plain_buf == NULL) {
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(ImageBuffer);
            return EFI_OUT_OF_RESOURCES;
        }

        drc = neb_enc_boot_decrypt(
            master_key, master_salt,
            encrypted_data, (uint32_t)encrypted_size,
            (uint8_t *)plain_buf, plain_size,
            &bytes_written
        );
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
            FreePool(plain_buf);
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
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }
        DBG_PUTS("[NBLD] NBM signature verified\n");
        Status = NebTpmEnforceSecurityVersion(
            NEB_TPM_ARTIFACT_NBM,
            neb_verify_security_version((const uint8_t *)ImageBuffer, ImageSize));
        if (EFI_ERROR(Status)) {
            FreePool(ImageBuffer);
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
                FreePool(ImageBuffer);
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
