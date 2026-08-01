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
 *   1. Open the filesystem
 *   2. Load the kernel (.nkrn) from disk
 *   3. Collect UEFI firmware info (memory map, framebuffer, RSDP)
 *   4. Call ExitBootServices
 *   5. Set up the NKRN_BOOT_CONTEXT
 *   6. Jump to the kernel entry point
 *
 * All UEFI calls are routed through nebuloader_call_efi()
 * which handles the SysV -> MS x64 ABI conversion.
 *
 * ============================================================
 */

#include "nbm_context.h"
#include <efi.h>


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
    uint8_t   reserved[256];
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

#pragma pack()


/*
 * Minimal ELF64 types for kernel loading.
 */

#define PT_LOAD 1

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

#pragma pack()


/*
 * External ABI wrapper
 */

extern __attribute__((visibility("hidden")))
void *
nebuloader_call_efi(
    void *Function,
    unsigned long ArgCount,
    ...
);


/*
 * EFI GUIDs – defined here because we don't link gnu-efi lib.
 * The headers declare them extern, we provide the storage.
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
    { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0xC1, 0x41, 0x11 }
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


/*
 * Kernel path on EFI partition
 */

static CHAR16 KERNEL_PATH[] =
{
    '\\','E','F','I','\\','N','E','B','U','L','O','N',
    '\\','n','b','k','r','n','l','.','n','k','r','n', 0
};


/*
 * Memory map buffer
 */

#define MAX_MEMORY_MAP_SIZE  (1024 * 64)

static UINT8 memory_map_buffer[MAX_MEMORY_MAP_SIZE];


/*
 * Direct serial debug output (bypasses UEFI entirely)
 */

static inline void outb(unsigned short port, unsigned char val)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline unsigned char inb(unsigned short port)
{
    unsigned char val;
    __asm__ __volatile__("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void serial_putc(char c)
{
    while ((inb(0x3FD) & 0x20) == 0) {}
    outb(0x3F8, c);
}

static void serial_puts(const char *s)
{
    while (*s) serial_putc(*s++);
}

static void serial_puthex64(uint64_t val)
{
    const char hex[] = "0123456789ABCDEF";
    int i;
    serial_puts("0x");
    for (i = 60; i >= 0; i -= 4)
        serial_putc(hex[(val >> i) & 0xF]);
}

/*
 * Helper: print to console
 */

static void __attribute__((noinline))
efi_print(
    EFI_SYSTEM_TABLE *SystemTable,
    CHAR16 *String
)
{
    nebuloader_call_efi(
        (void *)SystemTable->ConOut->OutputString,
        2,
        SystemTable->ConOut,
        String
    );
}


/*
 * Helper: check UEFI error
 */

static int __attribute__((noinline))
efi_error(
    EFI_STATUS Status
)
{
    return (Status & 0x8000000000000000) != 0;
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
    EFI_STATUS Status;

    if(Context == NULL)
        return EFI_ABORTED;

    if(Context->SystemTable == NULL)
        return EFI_ABORTED;


    EFI_SYSTEM_TABLE *ST = Context->SystemTable;
    EFI_BOOT_SERVICES *BS = ST->BootServices;


    efi_print(ST, L"[NBM] A\r\n");
    efi_print(ST, L"[NBM] Kernel Loader starting...\r\n");
    efi_print(ST, L"[NBM] B\r\n");
    efi_print(ST, L"[NBM] Before HandleProtocol\r\n");

    serial_puts("[NBM-SERIAL] ST="); serial_puthex64((uint64_t)ST); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] ConOut="); serial_puthex64((uint64_t)ST->ConOut); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] OutputString="); serial_puthex64((uint64_t)ST->ConOut->OutputString); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] BS="); serial_puthex64((uint64_t)BS); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] HandleProtocol="); serial_puthex64((uint64_t)BS->HandleProtocol); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] ImageHandle="); serial_puthex64((uint64_t)Context->ImageHandle); serial_puts("\r\n");


    /*
     * =====================================================
     * Step 1: Open the filesystem
     * =====================================================
     */

    EFI_LOADED_IMAGE *LoadedImage = NULL;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->HandleProtocol,
        3,
        Context->ImageHandle,
        &LoadedImgGuid,
        &LoadedImage
    );
    efi_print(ST, L"[NBM] After HandleProtocol\r\n");

    serial_puts("[NBM-SERIAL] HandleProtocol Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] LoadedImage="); serial_puthex64((uint64_t)LoadedImage); serial_puts("\r\n");
    if (!efi_error(Status) && LoadedImage) {
        serial_puts("[NBM-SERIAL] DeviceHandle="); serial_puthex64((uint64_t)LoadedImage->DeviceHandle); serial_puts("\r\n");
    }
    serial_puts("[NBM-SERIAL] ConOut after HP="); serial_puthex64((uint64_t)ST->ConOut); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] OutputString after HP="); serial_puthex64((uint64_t)ST->ConOut->OutputString); serial_puts("\r\n");

    if(efi_error(Status))
    {
        serial_puts("[NBM-SERIAL] FAIL: LoadedImage, Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");
        efi_print(ST, L"[NBM] Failed to get LoadedImage\r\n");
        return Status;
    }

    serial_puts("[NBM-SERIAL] Step1 OK: LoadedImage obtained\r\n");

    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;

    serial_puts("[NBM-SERIAL] Calling HandleProtocol for FileSystem...\r\n");
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->HandleProtocol,
        3,
        LoadedImage->DeviceHandle,
        &SimpleFsGuid,
        &FileSystem
    );
    serial_puts("[NBM-SERIAL] FileSystem HandleProtocol Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");

    if(efi_error(Status))
    {
        serial_puts("[NBM-SERIAL] FAIL: FileSystem\r\n");
        efi_print(ST, L"[NBM] Failed to get FileSystem\r\n");
        return Status;
    }

    serial_puts("[NBM-SERIAL] Step2 OK: FileSystem obtained\r\n");

    EFI_FILE_PROTOCOL *Root = NULL;

    serial_puts("[NBM-SERIAL] FileSystem ptr="); serial_puthex64((uint64_t)FileSystem); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] FileSystem->OpenVolume="); serial_puthex64((uint64_t)FileSystem->OpenVolume); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] FileSystem->Revision="); serial_puthex64((uint64_t)FileSystem->Revision); serial_puts("\r\n");

    serial_puts("[NBM-SERIAL] Calling OpenVolume...\r\n");
    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)FileSystem->OpenVolume,
        2,
        FileSystem,
        &Root
    );
    serial_puts("[NBM-SERIAL] OpenVolume Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");

    if(efi_error(Status))
    {
        serial_puts("[NBM-SERIAL] FAIL: OpenVolume\r\n");
        efi_print(ST, L"[NBM] Failed to open volume\r\n");
        return Status;
    }

    serial_puts("[NBM-SERIAL] Step3 OK: Volume opened\r\n");
    efi_print(ST, L"[NBM] Filesystem opened.\r\n");


    /*
     * =====================================================
     * Step 2: Load the kernel (.nkrn) from disk
     * =====================================================
     */

    EFI_FILE_PROTOCOL *KernelFile = NULL;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)Root->Open,
        5,
        Root,
        &KernelFile,
        KERNEL_PATH,
        EFI_FILE_MODE_READ,
        (UINT64)0
    );

    if(efi_error(Status))
    {
        efi_print(ST, L"[NBM] Failed to open kernel file\r\n");
        return Status;
    }

    efi_print(ST, L"[NBM] Kernel file opened.\r\n");


    /*
     * Get file size by reading with a zero buffer.
     */

    /*
     * Get file size using GetInfo with EFI_FILE_INFO_ID.
     * Some UEFI implementations don't handle Read with NULL buffer.
     */

    static EFI_GUID FileInfoGuid =
    {
        0x09576E92, 0x6D3F, 0x11D2,
        { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
    };

    #define EFI_FILE_INFO_SIZEOF ((sizeof(UINT64) + 12 + 4 + 4 + 8 + 8 + 8 + 8 + 4 + 16))

    UINT8 FileInfoBuf[256];
    UINTN FileInfoSize = sizeof(FileInfoBuf);

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)KernelFile->GetInfo,
        4,
        KernelFile,
        &FileInfoGuid,
        &FileInfoSize,
        FileInfoBuf
    );

    if(efi_error(Status))
    {
        serial_puts("[NBM-SERIAL] GetInfo failed\r\n");
        efi_print(ST, L"[NBM] Failed to get kernel file info\r\n");
        return Status;
    }

    /* FileSize is at offset 8 in EFI_FILE_INFO (Size at offset 0 is struct size) */
    UINTN KernelFileSize = ((EFI_FILE_INFO *)FileInfoBuf)->FileSize;

    serial_puts("[NBM-SERIAL] GetInfo Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] KernelFileSize="); serial_puthex64((uint64_t)KernelFileSize); serial_puts("\r\n");

    if(KernelFileSize == 0)
    {
        efi_print(ST, L"[NBM] Kernel file is empty\r\n");
        return EFI_NOT_FOUND;
    }


    /*
     * Allocate memory for the kernel at preferred address 0x100000.
     */

    UINTN KernelPages = (KernelFileSize + 0xFFF) / 0x1000;
    void *KernelBuffer = (void *)0x100000;

    serial_puts("[NBM-SERIAL] KernelPages="); serial_puthex64((uint64_t)KernelPages); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] BS->AllocatePages="); serial_puthex64((uint64_t)BS->AllocatePages); serial_puts("\r\n");

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->AllocatePages,
        4,
        (UINTN)2,
        (UINTN)2,
        KernelPages,
        &KernelBuffer
    );

    serial_puts("[NBM-SERIAL] AllocatePages Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");

    if(efi_error(Status))
    {
        efi_print(ST, L"[NBM] Failed to allocate kernel memory\r\n");
        return Status;
    }


    /*
     * Read the kernel file into allocated memory.
     */

    UINTN ReadSize = KernelFileSize;

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)KernelFile->Read,
        3,
        KernelFile,
        &ReadSize,
        KernelBuffer
    );

    if(efi_error(Status))
    {
        efi_print(ST, L"[NBM] Failed to read kernel file\r\n");
        return Status;
    }


    /*
     * Close kernel file.
     */

    nebuloader_call_efi(
        (void *)KernelFile->Close,
        1,
        KernelFile
    );


    /*
     * Parse kernel as ELF64.
     */

    Elf64_Ehdr *ElfHdr = (Elf64_Ehdr *)KernelBuffer;

    if(ElfHdr->e_ident[0] != 0x7F || ElfHdr->e_ident[1] != 'E' ||
       ElfHdr->e_ident[2] != 'L'  || ElfHdr->e_ident[3] != 'F')
    {
        efi_print(ST, L"[NBM] Kernel is not a valid ELF file\r\n");
        return EFI_INVALID_PARAMETER;
    }

    uint64_t KernelEntryPoint = ElfHdr->e_entry;
    Elf64_Phdr *Phdrs = (Elf64_Phdr *)((uint8_t *)KernelBuffer + ElfHdr->e_phoff);

    serial_puts("[NBM-SERIAL] ELF entry=0x"); serial_puthex64(KernelEntryPoint); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] ELF phoff="); serial_puthex64(ElfHdr->e_phoff); serial_puts(" phnum="); serial_puthex64(ElfHdr->e_phnum); serial_puts("\r\n");

    for(uint16_t i = 0; i < ElfHdr->e_phnum; i++)
    {
        Elf64_Phdr *Ph = &Phdrs[i];

        if(Ph->p_type != PT_LOAD)
            continue;

        serial_puts("[NBM-SERIAL] LOAD seg "); serial_puthex64(i);
        serial_puts(" vaddr=0x"); serial_puthex64(Ph->p_vaddr);
        serial_puts(" filesz=0x"); serial_puthex64(Ph->p_filesz);
        serial_puts(" memsz=0x"); serial_puthex64(Ph->p_memsz);
        serial_puts("\r\n");

        uint8_t *Src = (uint8_t *)KernelBuffer + Ph->p_offset;
        uint8_t *Dst = (uint8_t *)(uintptr_t)Ph->p_vaddr;

        if(Ph->p_filesz > 0)
        {
            for(uint64_t j = 0; j < Ph->p_filesz; j++)
                Dst[j] = Src[j];
        }

        if(Ph->p_memsz > Ph->p_filesz)
        {
            for(uint64_t j = Ph->p_filesz; j < Ph->p_memsz; j++)
                Dst[j] = 0;
        }
    }

    serial_puts("[NBM-SERIAL] Kernel ELF loaded.\r\n");


    /*
     * =====================================================
     * Step 3: Get framebuffer information (before memory map!)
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

        efi_print(ST, L"[NBM] Framebuffer info obtained.\r\n");
    }
    else
    {
        efi_print(ST, L"[NBM] Warning: No GOP found.\r\n");
    }


    /*
     * =====================================================
     * Step 4: Find ACPI RSDP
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
        efi_print(ST, L"[NBM] ACPI RSDP found.\r\n");
    }
    else
    {
        efi_print(ST, L"[NBM] Warning: No ACPI RSDP found.\r\n");
    }


    /*
     * =====================================================
     * Step 5: Get memory map (MUST be last boot service call
     *         before ExitBootServices - no boot service calls
     *         allowed after this, including efi_print!)
     * =====================================================
     */

    UINTN MemoryMapSize = MAX_MEMORY_MAP_SIZE;
    UINTN MapKey = 0;
    UINTN DescriptorSize = 0;
    UINT32 DescriptorVersion = 0;

    serial_puts("[NBM-SERIAL] GetMemoryMap ptr="); serial_puthex64((uint64_t)BS->GetMemoryMap); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] MemoryMapSize="); serial_puthex64((uint64_t)MemoryMapSize); serial_puts("\r\n");

    Status = (EFI_STATUS)nebuloader_call_efi(
        (void *)BS->GetMemoryMap,
        5,
        &MemoryMapSize,
        (EFI_MEMORY_DESCRIPTOR *)memory_map_buffer,
        &MapKey,
        &DescriptorSize,
        &DescriptorVersion
    );

    serial_puts("[NBM-SERIAL] GetMemoryMap Status="); serial_puthex64((uint64_t)Status); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] MemoryMapSize after="); serial_puthex64((uint64_t)MemoryMapSize); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] DescriptorSize="); serial_puthex64((uint64_t)DescriptorSize); serial_puts("\r\n");
    serial_puts("[NBM-SERIAL] MapKey="); serial_puthex64((uint64_t)MapKey); serial_puts("\r\n");

    if(efi_error(Status))
    {
        for(;;) { __asm__ __volatile__("hlt"); }
    }


    /*
     * =====================================================
     * Step 6: Build the NKRN Boot Context
     * =====================================================
     */

    NKRN_BOOT_CONTEXT BootContext;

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


    /*
     * =====================================================
     * Step 7: ExitBootServices
     * =====================================================
     */

    serial_puts("[NBM-SERIAL] Calling ExitBootServices...\r\n");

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
     * Step 9: Jump to the kernel
     *
     * After ExitBootServices, UEFI frees boot services memory.
     * We save entry point and context pointer in callee-saved
     * registers BEFORE switching stacks, then jump via asm.
     * =====================================================
     */

    static uint8_t boot_stack[0x1000] __attribute__((aligned(16)));
    uint64_t boot_stack_end_val = (uint64_t)&boot_stack[sizeof(boot_stack)];

    __asm__ __volatile__(
        "cli\n"
        /* r12 = kernel entry point, r13 = &BootContext */
        "mov %0, %%r12\n"
        "mov %1, %%r13\n"
        /* Switch to boot stack */
        "mov %2, %%rsp\n"
        "xor %%rbp, %%rbp\n"
        /* Call kernel(boot_context) */
        "mov %%r13, %%rdi\n"
        "call *%%r12\n"
        "1: hlt\n"
        "jmp 1b\n"
        :
        : "r"(KernelEntryPoint), "r"(&BootContext), "r"(boot_stack_end_val)
        : "r12", "r13", "memory"
    );

    for(;;)
    {
        __asm__ __volatile__("hlt");
    }

    return EFI_SUCCESS;
}
