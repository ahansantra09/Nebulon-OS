/*
 * Nebulon Boot Transferer
 *
 * Minimal EFI application that serves as the UEFI standard
 * boot entry point (EFI/BOOT/BOOTX64.EFI). Its purpose is to:
 *
 *   1. Verify the signature of nebuloader.efi against nebuloader.efi.sig
 *   2. Load and transfer control to the verified nebuloader
 *
 * This is the root of trust for the boot chain.
 * The transferer itself is NOT signed (it is the trust anchor).
 */

#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>

#include "neb_verify.h"


#ifdef NEBULON_DEBUG

#define DBG_INIT()    ((void)0)
#define DBG_PUTS(s)   AsciiPrint("[TR] %a\n", s)

#else

#define DBG_INIT()    ((void)0)
#define DBG_PUTS(s)   ((void)0)

#endif /* NEBULON_DEBUG */

int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *p = a, *q = b;
    while (n--) {
        if (*p != *q) return *p - *q;
        p++; q++;
    }
    return 0;
}

static uint8_t malloc_pool[256 * 1024];
static uint32_t malloc_offset = 0;

void *malloc(unsigned long size)
{
    if (malloc_offset + size > sizeof(malloc_pool))
        return NULL;
    void *ptr = &malloc_pool[malloc_offset];
    malloc_offset = (malloc_offset + size + 15) & ~15UL;
    return ptr;
}

void free(void *ptr)
{
    (void)ptr;
}


/*
 * Read an entire file into a newly allocated buffer.
 * Returns NULL on failure.
 * Caller must FreePool() the result.
 */
static void *
read_entire_file(
    EFI_FILE_PROTOCOL *Root,
    wchar_t *path,
    UINTN *out_size
)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *File = NULL;

    *out_size = 0;

    Status = uefi_call_wrapper(
        Root->Open, 5,
        Root, &File, path, EFI_FILE_MODE_READ, 0
    );
    if (EFI_ERROR(Status) || File == NULL)
        return NULL;

    /* Get file size */
    UINTN info_size = 0;
    Status = uefi_call_wrapper(
        File->GetInfo, 4,
        File, &gEfiFileInfoGuid, &info_size, NULL
    );
    if (Status != EFI_BUFFER_TOO_SMALL) {
        uefi_call_wrapper(File->Close, 1, File);
        return NULL;
    }

    EFI_FILE_INFO *info = AllocatePool(info_size);
    if (!info) {
        uefi_call_wrapper(File->Close, 1, File);
        return NULL;
    }

    Status = uefi_call_wrapper(
        File->GetInfo, 4,
        File, &gEfiFileInfoGuid, &info_size, info
    );
    if (EFI_ERROR(Status)) {
        FreePool(info);
        uefi_call_wrapper(File->Close, 1, File);
        return NULL;
    }

    UINTN file_size = info->FileSize;
    FreePool(info);

    if (file_size == 0) {
        uefi_call_wrapper(File->Close, 1, File);
        return NULL;
    }

    void *buf = AllocatePool(file_size);
    if (!buf) {
        uefi_call_wrapper(File->Close, 1, File);
        return NULL;
    }

    UINTN read_size = file_size;
    Status = uefi_call_wrapper(
        File->Read, 3,
        File, &read_size, buf
    );
    uefi_call_wrapper(File->Close, 1, File);

    if (EFI_ERROR(Status) || read_size != file_size) {
        FreePool(buf);
        return NULL;
    }

    *out_size = file_size;
    return buf;
}


EFI_STATUS EFIAPI
efi_main(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable
)
{
    DBG_INIT();
    DBG_PUTS("[TR] Transferer starting\n");

    EFI_STATUS Status;
    EFI_LOADED_IMAGE *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL;

    /* Get the LoadedImage protocol */
    Status = uefi_call_wrapper(
        BS->HandleProtocol, 3,
        ImageHandle,
        &gEfiLoadedImageProtocolGuid,
        (VOID **)&LoadedImage
    );
    if (EFI_ERROR(Status))
    {
        DBG_PUTS("[TR] LoadedImage protocol failed\n");
        return Status;
    }
    DBG_PUTS("[TR] LoadedImage OK\n");
    Status = uefi_call_wrapper(
        BS->HandleProtocol, 3,
        LoadedImage->DeviceHandle,
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&FileSystem
    );
    if (EFI_ERROR(Status))
    {
        DBG_PUTS("[TR] FileSystem protocol failed\n");
        return Status;
    }
    DBG_PUTS("[TR] FileSystem OK\n");
    Status = uefi_call_wrapper(
        FileSystem->OpenVolume, 2,
        FileSystem, &Root
    );
    if (EFI_ERROR(Status))
    {
        DBG_PUTS("[TR] OpenVolume failed\n");
        return Status;
    }
    DBG_PUTS("[TR] Volume opened\n");

    DBG_PUTS("[TR] Initializing trust table...\n");
    neb_verify_init();
    DBG_PUTS("[TR] Trust table OK\n");

    DBG_PUTS("[TR] Reading nebuloader.efi...\n");
    UINTN neb_size = 0;
    void *neb_data = read_entire_file(Root, L"\\EFI\\NEBULON\\nebuloader.efi", &neb_size);
    if (!neb_data || neb_size == 0)
    {
        DBG_PUTS("[TR] nebuloader.efi NOT FOUND\n");
        return EFI_NOT_FOUND;
    }
    DBG_PUTS("[TR] nebuloader.efi loaded OK\n");

    DBG_PUTS("[TR] Verifying embedded signature...");
    AsciiPrint("[TR] file size = %lu\n", (unsigned long)neb_size);
    AsciiPrint("[TR] expected sig block size = %d\n", 160);
    NEB_VERIFY_RESULT vrc = neb_verify_efi(
        (const uint8_t *)neb_data, neb_size
    );

    AsciiPrint("[TR] verify result = %d\n", (int)vrc);
    if (vrc != NEB_VERIFY_OK) {
        AsciiPrint("[TR] SIGNATURE VERIFICATION FAILED: %a\n", neb_verify_result_str(vrc));
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }
    DBG_PUTS("[TR] Signature VERIFIED OK\n");

    DBG_PUTS("[TR] Building device path...\n");
    EFI_DEVICE_PATH *NebPath = FileDevicePath(
        LoadedImage->DeviceHandle,
        L"\\EFI\\NEBULON\\nebuloader.efi"
    );
    if (NebPath == NULL) {
        DBG_PUTS("[TR] FileDevicePath failed\n");
        FreePool(neb_data);
        return EFI_OUT_OF_RESOURCES;
    }

    DBG_PUTS("[TR] Loading nebuloader image...\n");
    EFI_HANDLE NebHandle = NULL;
    Status = uefi_call_wrapper(
        BS->LoadImage, 6,
        FALSE,
        ImageHandle,
        NebPath,
        NULL, 0,
        &NebHandle
    );
    FreePool(neb_data);

    if (EFI_ERROR(Status))
    {
        DBG_PUTS("[TR] LoadImage FAILED\n");
        return Status;
    }
    DBG_PUTS("[TR] LoadImage OK, starting nebuloader...\n");

    Status = uefi_call_wrapper(
        BS->StartImage, 3,
        NebHandle,
        NULL, NULL
    );
    DBG_PUTS("[TR] Nebuloader returned\n");

    return Status;
}
