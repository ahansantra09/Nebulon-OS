#include "nbt.h"
#include "neb_verify.h"
#include "neb_tpm.h"

#define NEB_NBT_MAX_FILE_SIZE (1024U * 1024U)
#define NEB_FILE_INFO_MAX_SIZE 4096U

#include <efi.h>
#include <efilib.h>
EFI_STATUS
NbtOpenFromFile(
    EFI_FILE_PROTOCOL *File,
    NBT_HANDLE *Handle
)
{
    EFI_STATUS Status;

    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;

    EFI_FILE_INFO *Info;

    UINTN InfoSize = 0;

    UINTN Size;


    /*
     * Determine required
     * EFI_FILE_INFO size.
     */

    Status =
        uefi_call_wrapper(
            File->GetInfo,
            4,
            File,
            &FileInfoGuid,
            &InfoSize,
            NULL
        );

    if(Status != EFI_BUFFER_TOO_SMALL ||
       InfoSize < sizeof(EFI_FILE_INFO) ||
       InfoSize > NEB_FILE_INFO_MAX_SIZE)
    {
        return EFI_BAD_BUFFER_SIZE;
    }



    /*
     * Allocate EFI_FILE_INFO
     */

    Info =
        AllocatePool(
            InfoSize
        );

    if(Info == NULL)
    {
        return EFI_OUT_OF_RESOURCES;
    }



    /*
     * Read file information
     */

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



    /*
     * Bound the file before allocating or reading untrusted disk data.
     */
    if(Info->FileSize < sizeof(NBT_HEADER) + NEB_VERIFY_SIG_BLOCK_SIZE ||
       Info->FileSize > NEB_NBT_MAX_FILE_SIZE)
    {
        FreePool(Info);
        return EFI_BAD_BUFFER_SIZE;
    }

    /*
     * Allocate buffer for raw file data
     */
    VOID *RawBuffer = NULL;
    RawBuffer = AllocatePool((UINTN)Info->FileSize);

    if(RawBuffer == NULL)
    {
        FreePool(Info);

        return EFI_OUT_OF_RESOURCES;
    }



    Size = (UINTN)Info->FileSize;
    UINTN ExpectedSize = Size;



    /*
     * Read file into raw buffer
     */

    Status =
        uefi_call_wrapper(
            File->Read,
            3,
            File,
            &Size,
            RawBuffer
        );

    FreePool(Info);

    if(EFI_ERROR(Status) || Size != ExpectedSize)
    {
        FreePool(RawBuffer);
        return EFI_LOAD_ERROR;
    }



    /*
     * ================================================
     * Verify the boot-table signature (fail closed)
     * ================================================
     *
     * neb_verify_nbt() checks the trailing 160-byte
     * NEB_SIG_BLOCK against the embedded
     * NBT_TRUSTED_PUBKEY - the exact check nbt-verify
     * runs by default.  Unsigned, tampered or
     * foreign-key-signed tables are refused here,
     * before a single byte is parsed.
     */

    if(neb_verify_nbt(
            (const uint8_t *)RawBuffer,
            (size_t)Size)
       != NEB_VERIFY_OK)
    {
        FreePool(RawBuffer);
        return EFI_SECURITY_VIOLATION;
    }

    {
        EFI_STATUS rollback_status = NebTpmEnforceSecurityVersion(
            NEB_TPM_ARTIFACT_NBT,
            neb_verify_security_version((const uint8_t *)RawBuffer, Size));
        if (EFI_ERROR(rollback_status)) {
            FreePool(RawBuffer);
            return EFI_SECURITY_VIOLATION;
        }
    }

    {
        EFI_STATUS tpm_status = NebTpmMeasureVerifiedImage(
            RawBuffer, Size, "Nebulon: verified NBT table");
        if (EFI_ERROR(tpm_status) && tpm_status != EFI_NOT_FOUND) {
            FreePool(RawBuffer);
            return EFI_SECURITY_VIOLATION;
        }
    }



    /*
     * Parse raw NBT data
     */

    NBT_ERROR_CODE Result =
        nbt_open(
            Handle,
            RawBuffer,
            Size
        );

    if(Result != NBT_SUCCESS)
    {
        FreePool(RawBuffer);
        return EFI_LOAD_ERROR;
    }



    /*
     * Parse NBT structure
     */

    Result = nbt_parse(Handle);

    if(Result != NBT_SUCCESS)
    {
        FreePool(RawBuffer);
        return EFI_LOAD_ERROR;
    }



    /*
     * Validate NBT
     */

    Result = nbt_validate(Handle);

    if(Result != NBT_SUCCESS)
    {
        FreePool(RawBuffer);
        return EFI_LOAD_ERROR;
    }



    /*
     * ================================================
     * Copy NBT table into dedicated buffer
     * ================================================
     *
     * Copy the raw file data into a new allocated
     * buffer using manual byte-by-byte copy.
     * This allows closing the file handle while
     * keeping the table data valid.
     */

    uint32_t EntryCount =
        Handle->table->header.entry_count;

    uint32_t StringTableSize =
        Handle->table->header.string_table_size;

    uint64_t StringTableOffset =
        Handle->table->header.string_table_offset;

    UINTN TableSize = Handle->size;



    /*
     * Allocate dedicated table buffer
     */

    VOID *TableBuffer =
        AllocatePool(
            TableSize
        );

    if(TableBuffer == NULL)
    {
        FreePool(RawBuffer);
        return EFI_OUT_OF_RESOURCES;
    }



    /*
     * Manual byte-by-byte copy
     * (CopyMem unreliable in OVMF)
     */

    uint8_t *dst = (uint8_t *)TableBuffer;
    uint8_t *src = (uint8_t *)RawBuffer;

    for(UINTN i = 0; i < TableSize; i++)
    {
        dst[i] = src[i];
    }



    /*
     * Verify copy succeeded
     */

    uint32_t VerifyCount =
        ((NBT_TABLE *)TableBuffer)->header.entry_count;

    if(VerifyCount != EntryCount)
    {
        FreePool(TableBuffer);
        FreePool(RawBuffer);
        return EFI_LOAD_ERROR;
    }



    /*
     * Free original raw buffer
     */

    FreePool(RawBuffer);



    /*
     * Update handle to point to copied data
     */

    Handle->table =
        (NBT_TABLE *)TableBuffer;

    Handle->strings.data =
        (char *)((uint8_t *)TableBuffer +
         (UINTN)StringTableOffset);

    Handle->strings.size = StringTableSize;
    Handle->strings.capacity = StringTableSize;



    return EFI_SUCCESS;
}
