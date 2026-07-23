#include "nbt.h"

EFI_STATUS
NbtOpenFromFile(
    EFI_FILE_PROTOCOL *File,
    NBT_HANDLE *Handle,
    VOID **Buffer
)
{
    EFI_STATUS Status;

    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;

    EFI_FILE_INFO *Info;

    UINTN InfoSize = 0;

    UINTN Size;



    Print(L"[NBT] Loading Boot Table\n");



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

    if(Status != EFI_BUFFER_TOO_SMALL)
    {
        Print(L"GetInfo(1): %r\n", Status);
        return Status;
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
        Print(L"GetInfo(2): %r\n", Status);

        FreePool(Info);

        return Status;
    }



    Print(L"File Size : %lu\n",
        Info->FileSize);



    /*
     * Allocate buffer
     */

    *Buffer =
        AllocatePool(
            Info->FileSize
        );

    if(*Buffer == NULL)
    {
        FreePool(Info);

        return EFI_OUT_OF_RESOURCES;
    }



    Size =
        Info->FileSize;



    /*
     * Read file
     */

    Status =
        uefi_call_wrapper(
            File->Read,
            3,
            File,
            &Size,
            *Buffer
        );

    FreePool(Info);

    if(EFI_ERROR(Status))
    {
        FreePool(*Buffer);

        return Status;
    }



    Print(L"Read %lu bytes\n", Size);



    /*
     * Open NBT
     */

   Print(L"Before nbt_open\n");
    
    NBT_ERROR_CODE Result =
        nbt_open(
            Handle,
            *Buffer,
            Size
        );
    
    Print(L"After nbt_open\n");
    Print(L"Result = %d\n", Result);



    /*
     * Parse NBT
     */

    if(
        nbt_parse(
            Handle
        ) != NBT_SUCCESS)
    {
        Print(L"nbt_parse() failed\n");

        FreePool(*Buffer);

        return EFI_LOAD_ERROR;
    }



    /*
     * Validate NBT
     */

    if(
        nbt_validate(
            Handle
        ) != NBT_SUCCESS)
    {
        Print(L"nbt_validate() failed\n");

        FreePool(*Buffer);

        return EFI_LOAD_ERROR;
    }



    Print(L"NBT OK\n");
    Print(L"Entries : %u\n",
        Handle->table->header.entry_count);



    return EFI_SUCCESS;
}


