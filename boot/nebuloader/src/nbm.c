/*
 * Nebulon Boot Module Loader
 */

#include <efi.h>
#include <efilib.h>

#include "nbm.h"
#include "neb_verify.h"


#define NBM_PATH_PREFIX L"\\EFI\\NEBULON\\"

#define SERIAL_PORT 0x3F8
static uint8_t nbm_inb(uint16_t p) { uint8_t v; asm volatile("inb %1,%0":"=a"(v):"Nd"(p)); return v; }
static void nbm_outb(uint8_t v, uint16_t p) { asm volatile("outb %0,%1"::"a"(v),"Nd"(p)); }
static void nbm_sinit(void) { nbm_outb(0,SERIAL_PORT+1); nbm_outb(0x80,SERIAL_PORT+3); nbm_outb(0x03,SERIAL_PORT+0); nbm_outb(0,SERIAL_PORT+1); nbm_outb(0x03,SERIAL_PORT+3); nbm_outb(0xC7,SERIAL_PORT+2); nbm_outb(0x0B,SERIAL_PORT+4); }
static void nbm_sputc(char c) { while(!(nbm_inb(SERIAL_PORT+5)&0x20)); nbm_outb((uint8_t)c,SERIAL_PORT); }
static void nbm_sputs(const char *s) { while(*s) nbm_sputc(*s++); }
static void nbm_shex(uint32_t v) {
    const char h[] = "0123456789ABCDEF";
    int i;
    nbm_sputs("0x");
    for(i = 28; i >= 0; i -= 4) nbm_sputc(h[(v >> i) & 0xF]);
}
static void nbm_sdec(int v) {
    char buf[12]; int i = 0;
    if(v < 0) { nbm_sputc('-'); v = -v; }
    if(v == 0) { nbm_sputc('0'); return; }
    while(v > 0) { buf[i++] = '0' + (v % 10); v /= 10; }
    while(i > 0) nbm_sputc(buf[--i]);
}


static
EFI_STATUS
nbm_open_file(
    EFI_FILE_PROTOCOL *Root,
    CHAR16 *Path,
    EFI_FILE_PROTOCOL **File
)
{
    return
        uefi_call_wrapper(
            Root->Open,
            5,
            Root,
            File,
            Path,
            EFI_FILE_MODE_READ,
            0
        );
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

    Status =
        nbm_get_file_size(
            File,
            Size
        );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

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


    if(Root == NULL ||
       RelativePath == NULL ||
       Handle == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    nbm_sputs("[NBM] Loading: ");
    {
        const char *p = RelativePath;
        while(*p) nbm_sputc(*p++);
    }
    nbm_sputc('\n');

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


    Status =
        nbm_open_file(
            Root,
            FullPath,
            &File
        );

    if(EFI_ERROR(Status))
    {
        nbm_sputs("[NBM] File open FAILED\n");
        return Status;
    }
    nbm_sputs("[NBM] File opened, reading...\n");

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
        nbm_sputs("[NBM] File read FAILED\n");
        return Status;
    }
    nbm_sputs("[NBM] File read OK\n");


    /* Verify NBM signature before loading into executable pages */
    {
        nbm_sputs("[NBM] Verifying signature...\n");
        NEB_VERIFY_RESULT vrc = neb_verify_nbm(
            (const uint8_t *)ImageBuffer, ImageSize
        );
        if(vrc != NEB_VERIFY_OK)
        {
            nbm_sputs("[NBM] Signature FAILED\n");
            FreePool(ImageBuffer);
            return EFI_SECURITY_VIOLATION;
        }
        nbm_sputs("[NBM] Signature OK\n");
    }


    nbm_sputs("[NBM] Allocating pages...\n");
    Pages =
        EFI_SIZE_TO_PAGES(
            ImageSize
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

    if(EFI_ERROR(Status))
    {
        FreePool(ImageBuffer);
        return Status;
    }


    for(UINTN i = 0; i < ImageSize; i++)
    {
        ((UINT8 *)ImageAddress)[i] = ((UINT8 *)ImageBuffer)[i];
    }

    FreePool(
        ImageBuffer
    );


    Result =
        nbm_open(
            Handle,
            (VOID *)ImageAddress,
            ImageSize
        );

    if(Result != NBM_SUCCESS)
    {
        nbm_sputs("[NBM] nbm_open FAILED\n");
        uefi_call_wrapper(
                BS->FreePages,
                2,
                ImageAddress,
                Pages
            );
        return EFI_LOAD_ERROR;
    }
    nbm_sputs("[NBM] nbm_open OK\n");


    Result =
        nbm_load(
            Handle
        );

    if(Result != NBM_SUCCESS)
    {
        nbm_sputs("[NBM] nbm_load FAILED err=");
        nbm_shex((uint32_t)Result);
        nbm_sputs("\n");
        nbm_close(Handle);
        uefi_call_wrapper(
                BS->FreePages,
                2,
                ImageAddress,
                Pages
            );

        return EFI_LOAD_ERROR;
    }


    nbm_sputs("[NBM] nbm_load OK, executing...\n");

    Handle->flags = Pages;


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
