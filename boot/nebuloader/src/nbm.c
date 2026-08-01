/*
 * Nebulon Boot Module Loader
 *
 * Debug Version
 */

#include <efi.h>
#include <efilib.h>

#include "nbm.h"


#define NBM_PATH_PREFIX L"\\EFI\\NEBULON\\"


static
EFI_STATUS
nbm_open_file(
    EFI_FILE_PROTOCOL *Root,
    CHAR16 *Path,
    EFI_FILE_PROTOCOL **File
)
{
    Print(L"[NBM] Opening file...\n");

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

    Print(L"[NBM] Open result: %r\n", Status);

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


    Print(L"[NBM] Getting file size...\n");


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
        Print(L"[NBM] GetInfo failed: %r\n", Status);
        return Status;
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


    *Size =
        (UINTN)Info->FileSize;


    Print(
        L"[NBM] File size: %lu\n",
        *Size
    );


    FreePool(Info);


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


    Print(L"[NBM] Reading file...\n");


    Status =
        nbm_get_file_size(
            File,
            Size
        );


    if(EFI_ERROR(Status))
    {
        return Status;
    }


    *Buffer =
        AllocatePool(
            *Size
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


    Print(
        L"[NBM] Read result: %r bytes=%lu\n",
        Status,
        *Size
    );



    return Status;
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



    Print(L"\n===== NBM LOAD START =====\n");



    if(Root == NULL ||
       RelativePath == NULL ||
       Handle == NULL)
    {
        Print(L"[NBM] Invalid parameter\n");
        return EFI_INVALID_PARAMETER;
    }



    Print(L"[NBM] Building path\n");


    StrCpy(
        FullPath,
        NBM_PATH_PREFIX
    );


    Length =
        StrLen(
            FullPath
        );


    while(*RelativePath)
    {
        CHAR8 c = *RelativePath++;
    
        if(c == '/')
        {
            c = '\\';
        }
    
        FullPath[Length++] =
            (CHAR16)c;
    
        FullPath[Length] = L'\0';
    }


    Print(
        L"[NBM] Path: %s\n",
        FullPath
    );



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


    Print(L"[NBM] File opened\n");



    Status =
        nbm_read_file(
            File,
            &ImageBuffer,
            &ImageSize
        );


    uefi_call_wrapper(
        File->Close,
        1,
        File
    );


    if(EFI_ERROR(Status))
    {
        Print(L"[NBM] Read failed\n");
        return Status;
    }


    Print(
        L"[NBM] Buffer=%lx Size=%lu\n",
        ImageBuffer,
        ImageSize
    );



    Pages =
        EFI_SIZE_TO_PAGES(
            ImageSize
        );


    Print(
        L"[NBM] Allocating %lu pages\n",
        Pages
    );



    Status =
        uefi_call_wrapper(
            BS->AllocatePages,
            4,
            AllocateAnyPages,
            EfiLoaderCode,
            Pages,
            &ImageAddress
        );


    Print(
        L"[NBM] Allocate result: %r Address=%lx\n",
        Status,
        ImageAddress
    );



    if(EFI_ERROR(Status))
    {
        FreePool(ImageBuffer);
        return Status;
    }



    Print(L"[NBM] Copying image\n");


    Print(L"\n[NBM] Source Buffer (first 32 bytes)\n");
    
    UINT8 *Src = (UINT8 *)ImageBuffer;
    
    for (UINTN i = 0; i < 32; i++)
    {
        Print(L"%02X ", Src[i]);
    
        if ((i + 1) % 16 == 0)
        {
            Print(L"\n");
        }
    }
    
    Print(L"\n");
    
    
    Print(L"[NBM] Copying image...\n");
    
    for (UINTN i = 0; i < ImageSize; i++)
    {
        ((UINT8 *)ImageAddress)[i] = ((UINT8 *)ImageBuffer)[i];
    }
    
    Print(L"[NBM] Copy complete\n");
    
    
    Print(L"\n[NBM] Destination Buffer (first 32 bytes)\n");
    
    UINT8 *Dst = (UINT8 *)ImageAddress;
    
    for (UINTN i = 0; i < 32; i++)
    {
        Print(L"%02X ", Dst[i]);
    
        if ((i + 1) % 16 == 0)
        {
            Print(L"\n");
        }
    }
    
    Print(L"\n");

	NBM_HEADER *Header =
	    (NBM_HEADER *)ImageAddress;
	
	Print(
	    L"Magic = 0x%08X\n",
	    Header->magic
	);
	Print(L"[NBM] Image base: %lx\n", ImageAddress);
	Print(L"[NBM] Offset: %lx\n", Header->entry_point);
	Print(L"[NBM] Entry addr: %lx\n", ImageAddress + Header->entry_point);
	
    FreePool(
        ImageBuffer
    );


    Print(L"[NBM] Calling nbm_open\n");


    Result =
        nbm_open(
            Handle,
            (VOID *)ImageAddress,
            ImageSize
        );


    Print(
        L"[NBM] nbm_open returned: %d\n",
        Result
    );



    if(Result != NBM_SUCCESS)
    {
    	uefi_call_wrapper(
    	        BS->FreePages,
    	        2,
    	        ImageAddress,
    	        Pages
    	    );
        return EFI_LOAD_ERROR;
    }



    Print(L"[NBM] Calling nbm_load\n");


    Result =
        nbm_load(
            Handle
        );


    Print(
        L"[NBM] nbm_load returned: %d\n",
        Result
    );
	
	if(Result != NBM_SUCCESS)
	    {
	    	Print(L"[NBM] LOAD FAILED\n");
	    	nbm_close(Handle);
	    	uefi_call_wrapper(
	    	        BS->FreePages,
    	        2,
    	        ImageAddress,
    	        Pages
	    	    );
	    	
	        return EFI_LOAD_ERROR;
	    }




    Handle->flags = Pages;



    Print(L"===== NBM LOAD COMPLETE =====\n");


    return EFI_SUCCESS;
}





EFI_STATUS
NbmExecuteModule(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
)
{
    NBM_ERROR_CODE Result;


    Print(L"\n===== NBM EXECUTE START =====\n");

    if(Handle == NULL ||
       Context == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }



    Print(L"[NBM] Calling nbm_execute\n");

	Print(L"Context       %p\r\n", Context);
	Print(L"SystemTable   %p\r\n", Context->SystemTable);
	Print(L"ConOut        %p\r\n", Context->SystemTable->ConOut);
	Print(L"OutputString  %p\r\n",
	      Context->SystemTable->ConOut->OutputString);

    Result =
        nbm_execute(
            Handle,
            Context
        );



    Print(
        L"[NBM] nbm_execute result: %d\n",
        Result
    );



    if(Result != NBM_SUCCESS)
    {
        return EFI_LOAD_ERROR;
    }



    Print(L"===== NBM EXECUTE DONE =====\n");


    return EFI_SUCCESS;
}




EFI_STATUS
NbmUnloadModule(
    NBM_HANDLE *Handle
)
{
    EFI_PHYSICAL_ADDRESS Address;

    UINTN Pages;


    Print(L"[NBM] Unload\n");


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
