/*
 * Nebulon Boot Transferer
 *
 * Minimal EFI application that serves as the UEFI standard
 * boot entry point (EFI/BOOT/BOOTX64.EFI). Its purpose is to:
 *
 *   1. Verify the signature of nebuloader.efi against nebuloader.efi.sig
 *   2. Load and transfer control to the verified nebuloader
 *   3. Enforce encrypted-only booting — reject unencrypted files
 *
 * The transferer itself is not signed by Nebulon. It is trusted only
 * when platform firmware authenticates BOOTX64.EFI through UEFI Secure Boot.
 * QEMU CI enrolls an ephemeral test certificate; consumer firmware enrollment
 * and production signing-key custody remain release provisioning requirements.
 */

#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>

#include "neb_verify.h"
#include "neb_firmware_policy.h"
#include "neb_enc_boot.h"
#include "neb_tpm.h"
#include "sha256.h"
#include "nba_display.h"

/* Forward declarations for the early staging cleanup diagnostics. */
void neb_serial_puts(const char *message);
void neb_serial_puthex64(uint64_t value);

/* Local freestanding zeroization for plaintext staging buffers.
 * This must not depend on a host crypto helper or an unresolved symbol. */
static void neb_secure_zero(void *ptr, size_t length)
{
    volatile uint8_t *bytes = (volatile uint8_t *)ptr;
    if (bytes == NULL)
        return;
    while (length-- != 0)
        *bytes++ = 0;
}

#define NEB_MAX_LOADER_SIZE (32U * 1024U * 1024U)
#define NEB_PAGE_SIZE 4096ULL
#define NEB_MEMORY_XP 0x0000000000004000ULL
#define NEB_MEMORY_RO 0x0000000000020000ULL

typedef struct _NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL;
typedef EFI_STATUS (EFIAPI *NEB_SET_MEMORY_ATTRIBUTES)(
    NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);
typedef EFI_STATUS (EFIAPI *NEB_CLEAR_MEMORY_ATTRIBUTES)(
    NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);

struct _NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL {
    VOID *GetMemoryAttributes;
    NEB_SET_MEMORY_ATTRIBUTES SetMemoryAttributes;
    NEB_CLEAR_MEMORY_ATTRIBUTES ClearMemoryAttributes;
};

static EFI_GUID gNebMemoryAttributeProtocolGuid = {
    0xf4560cf6, 0x40ec, 0x4b4a,
    { 0xa1, 0x92, 0xbf, 0x1d, 0x57, 0xd0, 0xb1, 0x89 }
};

/* Older OVMF builds expose memory protection through CPU Arch rather than
 * EFI_MEMORY_ATTRIBUTE_PROTOCOL. Keep the ABI layout of EFI_CPU_ARCH_PROTOCOL
 * through its SetMemoryAttributes member. */
typedef struct _NEB_EFI_CPU_ARCH_PROTOCOL NEB_EFI_CPU_ARCH_PROTOCOL;
typedef EFI_STATUS (EFIAPI *NEB_CPU_SET_MEMORY_ATTRIBUTES)(
    NEB_EFI_CPU_ARCH_PROTOCOL *, EFI_PHYSICAL_ADDRESS, UINT64, UINT64);

struct _NEB_EFI_CPU_ARCH_PROTOCOL {
    VOID *FlushDataCache;
    VOID *EnableInterrupt;
    VOID *DisableInterrupt;
    VOID *GetInterruptState;
    VOID *Init;
    VOID *RegisterInterruptHandler;
    VOID *GetTimerValue;
    NEB_CPU_SET_MEMORY_ATTRIBUTES SetMemoryAttributes;
    UINT32 NumberOfTimers;
    UINT32 DmaBufferAlignment;
};

static EFI_GUID gNebCpuArchProtocolGuid = {
    0x26baccb1, 0x6f42, 0x11d4,
    { 0xbc, 0xe7, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 }
};

static EFI_STATUS neb_cpu_set_memory_attributes(
    EFI_PHYSICAL_ADDRESS base, UINT64 length, UINT64 attributes)
{
    NEB_EFI_CPU_ARCH_PROTOCOL *cpu = NULL;
    EFI_STATUS status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNebCpuArchProtocolGuid, NULL, (VOID **)&cpu);
    if (EFI_ERROR(status))
        return status;
    if (cpu == NULL || cpu->SetMemoryAttributes == NULL)
        return EFI_UNSUPPORTED;
    return uefi_call_wrapper(
        cpu->SetMemoryAttributes, 4,
        cpu, base, length, attributes);
}

static EFI_STATUS neb_mark_loader_staging(EFI_PHYSICAL_ADDRESS base, UINTN pages)
{
    NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL *protocol = NULL;
    EFI_STATUS status;
    UINT64 length = (UINT64)pages * NEB_PAGE_SIZE;

    if (pages == 0 || length == 0)
        return EFI_INVALID_PARAMETER;
    status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNebMemoryAttributeProtocolGuid, NULL, (VOID **)&protocol);
    if (!EFI_ERROR(status) && protocol != NULL &&
        protocol->SetMemoryAttributes != NULL &&
        protocol->ClearMemoryAttributes != NULL) {
        status = uefi_call_wrapper(
            protocol->SetMemoryAttributes, 4,
            protocol, base, length, NEB_MEMORY_XP);
        if (EFI_ERROR(status))
            return status;
        return uefi_call_wrapper(
            protocol->ClearMemoryAttributes, 4,
            protocol, base, length, NEB_MEMORY_RO);
    }

    /* EfiLoaderData pages are writable by default. CPU Arch supplies the
     * NX transition on firmware that does not publish Memory Attribute. */
    return neb_cpu_set_memory_attributes(base, length, NEB_MEMORY_XP);
}

static EFI_STATUS neb_free_loader_staging(EFI_PHYSICAL_ADDRESS base, UINTN pages)
{
    NEB_EFI_MEMORY_ATTRIBUTE_PROTOCOL *protocol = NULL;
    EFI_STATUS status;
    UINT64 length;

    if (base == 0 || pages == 0)
        return EFI_SUCCESS;
    length = (UINT64)pages * NEB_PAGE_SIZE;

    neb_serial_puts("[NBLD] cleanup: locate memory attribute protocol\\n");
    status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gNebMemoryAttributeProtocolGuid, NULL, (VOID **)&protocol);
    neb_serial_puts("[NBLD] cleanup: memory attribute locate status ");
    neb_serial_puthex64((uint64_t)status);
    neb_serial_puts(" protocol ");
    neb_serial_puthex64((uint64_t)(UINTN)protocol);
    neb_serial_puts("\\n");
    if (!EFI_ERROR(status) && protocol != NULL &&
        protocol->SetMemoryAttributes != NULL &&
        protocol->ClearMemoryAttributes != NULL) {
        neb_serial_puts("[NBLD] cleanup: protocol SetMemoryAttributes XP\\n");
        status = uefi_call_wrapper(
            protocol->SetMemoryAttributes, 4,
            protocol, base, length, NEB_MEMORY_XP);
        neb_serial_puts("[NBLD] cleanup: SetMemoryAttributes status ");
        neb_serial_puthex64((uint64_t)status);
        neb_serial_puts("\\n");
        if (EFI_ERROR(status))
            return status;
        neb_serial_puts("[NBLD] cleanup: protocol ClearMemoryAttributes RO\\n");
        status = uefi_call_wrapper(
            protocol->ClearMemoryAttributes, 4,
            protocol, base, length, NEB_MEMORY_RO);
        neb_serial_puts("[NBLD] cleanup: ClearMemoryAttributes RO status ");
        neb_serial_puthex64((uint64_t)status);
        neb_serial_puts("\\n");
        if (EFI_ERROR(status))
            return status;

        neb_serial_puts("[NBLD] cleanup: protocol zero pages\\n");
        neb_secure_zero((void *)(UINTN)base, (UINTN)length);
        neb_serial_puts("[NBLD] cleanup: protocol zero complete\\n");
        status = uefi_call_wrapper(
            protocol->ClearMemoryAttributes, 4,
            protocol, base, length, NEB_MEMORY_XP | NEB_MEMORY_RO);
        neb_serial_puts("[NBLD] cleanup: clear XP/RO status ");
        neb_serial_puthex64((uint64_t)status);
        neb_serial_puts("\\n");
        if (EFI_ERROR(status))
            return status;
    } else {
        /* CPU Arch SetMemoryAttributes replaces the page attribute mask.
         * Clear it after zeroing so freed pages return to the default state. */
        neb_serial_puts("[NBLD] cleanup: CPU Arch set XP\\n");
        status = neb_cpu_set_memory_attributes(base, length, NEB_MEMORY_XP);
        neb_serial_puts("[NBLD] cleanup: CPU Arch XP status ");
        neb_serial_puthex64((uint64_t)status);
        neb_serial_puts("\\n");
        if (EFI_ERROR(status))
            return status;
        neb_serial_puts("[NBLD] cleanup: CPU Arch zero pages\\n");
        neb_secure_zero((void *)(UINTN)base, (UINTN)length);
        neb_serial_puts("[NBLD] cleanup: CPU Arch zero complete\\n");
        status = neb_cpu_set_memory_attributes(base, length, 0);
        neb_serial_puts("[NBLD] cleanup: CPU Arch reset status ");
        neb_serial_puthex64((uint64_t)status);
        neb_serial_puts("\\n");
        if (EFI_ERROR(status))
            return status;
    }

    neb_serial_puts("[NBLD] cleanup: FreePages\\n");
    status = uefi_call_wrapper(BS->FreePages, 2, base, pages);
    neb_serial_puts("[NBLD] cleanup: FreePages status ");
    neb_serial_puthex64((uint64_t)status);
    neb_serial_puts("\\n");
    return status;
}

static EFI_STATUS neb_erase_loader_plaintext(EFI_PHYSICAL_ADDRESS base, UINTN pages)
{
    if (base != 0 && pages != 0) {
        neb_serial_puts("[NBLD] cleanup: initial plaintext zero begin\\n");
        neb_secure_zero((void *)(UINTN)base, (UINTN)pages * NEB_PAGE_SIZE);
        neb_serial_puts("[NBLD] cleanup: initial plaintext zero complete\\n");
    }
    /* The pages are still writable/NX from neb_mark_loader_staging().
       Erase before any firmware attribute transition can fail. */
    return neb_free_loader_staging(base, pages);
}


#define NEB_SERIAL_PORT 0x3F8

static uint8_t neb_serial_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void neb_serial_outb(uint8_t value, uint16_t port)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void neb_serial_init(void)
{
    neb_serial_outb(0x00, NEB_SERIAL_PORT + 1);
    neb_serial_outb(0x80, NEB_SERIAL_PORT + 3);
    neb_serial_outb(0x03, NEB_SERIAL_PORT + 0);
    neb_serial_outb(0x00, NEB_SERIAL_PORT + 1);
    neb_serial_outb(0x03, NEB_SERIAL_PORT + 3);
    neb_serial_outb(0xC7, NEB_SERIAL_PORT + 2);
    neb_serial_outb(0x0B, NEB_SERIAL_PORT + 4);
}

static int neb_serial_available = 1;

static void neb_serial_putc_fast(uint8_t ch)
{
    /* Debugcon is non-blocking; a missing COM1 must not stall startup. */
    neb_serial_outb(ch, 0xE9);
    if (!neb_serial_available)
        return;

    unsigned int timeout = 256;
    while (!(neb_serial_inb(NEB_SERIAL_PORT + 5) & 0x20) && timeout != 0)
        --timeout;
    if (timeout == 0) {
        neb_serial_available = 0;
        return;
    }
    neb_serial_outb(ch, NEB_SERIAL_PORT);
}

void neb_serial_puts(const char *message)
{
    while (*message)
        neb_serial_putc_fast((uint8_t)*message++);
}

void neb_serial_puthex64(uint64_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4)
        neb_serial_putc_fast((uint8_t)digits[(value >> shift) & 0x0F]);
}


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
    if (malloc_offset > sizeof(malloc_pool) ||
        size > sizeof(malloc_pool) - malloc_offset)
        return NULL;

    unsigned long next_offset =
        (malloc_offset + size + 15UL) & ~15UL;
    if (next_offset > sizeof(malloc_pool))
        return NULL;

    void *ptr = &malloc_pool[malloc_offset];
    malloc_offset = (uint32_t)next_offset;
    return ptr;
}

void free(void *ptr)
{
    (void)ptr;
}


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

    UINTN info_size = 0;
    Status = uefi_call_wrapper(
        File->GetInfo, 4,
        File, &gEfiFileInfoGuid, &info_size, NULL
    );
    if (Status != EFI_BUFFER_TOO_SMALL ||
        info_size < sizeof(EFI_FILE_INFO) ||
        info_size > 4096) {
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

    if (file_size == 0 || file_size > NEB_MAX_LOADER_SIZE) {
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


/* Immediate Stage-1 graphical status screen. The signed NBA payload is
 * deliberately not decoded or displayed until its signature is verified.
 * This keeps the display alive during the large-file authentication step. */
static void neb_splash_fill(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop,
                            UINTN x, UINTN y, UINTN w, UINTN h,
                            EFI_GRAPHICS_OUTPUT_BLT_PIXEL color)
{
    if (gop == NULL || gop->Blt == NULL || w == 0 || h == 0)
        return;
    uefi_call_wrapper(gop->Blt, 10, gop, &color, EfiBltVideoFill,
                      0, 0, x, y, w, h, 0);
}

static void neb_show_boot_splash(void)
{
    static EFI_GRAPHICS_OUTPUT_BLT_PIXEL background = { 0x18, 0x0B, 0x05, 0 };
    static EFI_GRAPHICS_OUTPUT_BLT_PIXEL blue = { 0xD8, 0x72, 0x18, 0 };
    static EFI_GRAPHICS_OUTPUT_BLT_PIXEL cyan = { 0xF2, 0xC0, 0x36, 0 };
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    EFI_STATUS status = uefi_call_wrapper(
        BS->LocateProtocol, 3, &gEfiGraphicsOutputProtocolGuid,
        NULL, (VOID **)&gop);
    if (EFI_ERROR(status) || gop == NULL || gop->Mode == NULL ||
        gop->Mode->Info == NULL)
        return;

    UINTN sw = gop->Mode->Info->HorizontalResolution;
    UINTN sh = gop->Mode->Info->VerticalResolution;
    if (sw < 640 || sh < 480)
        return;

    neb_splash_fill(gop, 0, 0, sw, sh, background);

    /* Large geometric N mark, drawn with GOP fills (no unverified asset). */
    UINTN mark_h = sh < 900 ? sh / 3 : 300;
    UINTN mark_w = mark_h * 3 / 4;
    UINTN left = sw / 2 - mark_w / 2 - 260;
    UINTN top = sh / 2 - mark_h / 2;
    neb_splash_fill(gop, left, top, 26, mark_h, blue);
    neb_splash_fill(gop, left + mark_w - 26, top, 26, mark_h, blue);
    for (UINTN i = 0; i < mark_h; i += 12) {
        UINTN dx = (mark_w - 52) * i / mark_h;
        neb_splash_fill(gop, left + 26 + dx, top + i, 24, 14, cyan);
    }

    /* Restrained progress indicator: this phase is authenticating the
     * signed animation, not pretending that the kernel has started. */
    UINTN bar_w = sw < 1200 ? sw / 2 : 720;
    UINTN bar_x = (sw - bar_w) / 2 + 100;
    UINTN bar_y = sh / 2 + 125;
    neb_splash_fill(gop, bar_x, bar_y, bar_w, 5, cyan);
    neb_splash_fill(gop, bar_x, bar_y + 5, bar_w, 3, blue);
    neb_splash_fill(gop, bar_x + 3, bar_y + 3, bar_w * 3 / 10, 2, cyan);

    /* Firmware text console gives a readable status on GOP implementations
     * where the graphics mode is available but no bitmap font is supplied. */
    if (ST != NULL && ST->ConOut != NULL &&
        ST->ConOut->Mode != NULL && ST->ConOut->OutputString != NULL) {
        static CHAR16 title[] = L"NEBULON OS";
        static CHAR16 detail[] = L"AUTHENTICATING SIGNED BOOT ANIMATION";
        UINTN columns = 80;
        UINTN rows = 25;
        if (ST->ConOut->QueryMode != NULL) {
            UINTN queried_columns = 0;
            UINTN queried_rows = 0;
            EFI_STATUS query_status = uefi_call_wrapper(
                ST->ConOut->QueryMode, 4, ST->ConOut,
                ST->ConOut->Mode->Mode, &queried_columns, &queried_rows);
            if (!EFI_ERROR(query_status) &&
                queried_columns != 0 && queried_rows != 0) {
                columns = queried_columns;
                rows = queried_rows;
            }
        }
        if (ST->ConOut->SetAttribute != NULL)
            uefi_call_wrapper(ST->ConOut->SetAttribute, 2, ST->ConOut, 0x0F);
        if (ST->ConOut->SetCursorPosition != NULL) {
            uefi_call_wrapper(ST->ConOut->SetCursorPosition, 3, ST->ConOut,
                              columns > 10 ? (columns - 10) / 2 : 0,
                              rows > 4 ? rows / 2 - 2 : 0);
        }
        uefi_call_wrapper(ST->ConOut->OutputString, 2, ST->ConOut, title);
        if (ST->ConOut->SetCursorPosition != NULL) {
            uefi_call_wrapper(ST->ConOut->SetCursorPosition, 3, ST->ConOut,
                              columns > 36 ? (columns - 36) / 2 : 0,
                              rows > 3 ? rows / 2 : 0);
        }
        uefi_call_wrapper(ST->ConOut->OutputString, 2, ST->ConOut, detail);
    }
}

EFI_STATUS
efi_main(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;
    EFI_LOADED_IMAGE *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL;

    /* GNU-EFI's _entry trampoline invokes efi_main using the SysV
     * ABI. EFIAPI is reserved for firmware service function pointers. */
    neb_serial_init();
    neb_serial_puts("[NBLD] Transferer entry\n");

    InitializeLib(ImageHandle, SystemTable);

    /* Replace the tiny firmware logo/blank handoff with an immediate, honest
     * Stage-1 status screen while secure-boot and asset checks execute. */
    neb_show_boot_splash();
    neb_serial_puts("[NBLD] SystemTable ");
    neb_serial_puthex64((uint64_t)(UINTN)SystemTable);
    neb_serial_puts(" RuntimeServices ");
    neb_serial_puthex64((uint64_t)(UINTN)(SystemTable ? SystemTable->RuntimeServices : NULL));
    neb_serial_puts(" GetVariable ");
    neb_serial_puthex64((uint64_t)(UINTN)(SystemTable && SystemTable->RuntimeServices ? SystemTable->RuntimeServices->GetVariable : NULL));
    neb_serial_puts("\\n");

    Status = neb_require_firmware_secure_boot(SystemTable);
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] Firmware Secure Boot policy rejected; status ");
        neb_serial_puthex64((uint64_t)Status);
        neb_serial_puts("\\n");
        return EFI_SECURITY_VIOLATION;
    }
    neb_serial_puts("[NBLD] Firmware Secure Boot policy accepted\n");
    UINT64 firmware_unix_time = 0;
    Status = neb_firmware_get_unix_time(SystemTable, &firmware_unix_time);
    if (EFI_ERROR(Status) || firmware_unix_time == 0) {
        neb_serial_puts("[NBLD] Firmware clock unavailable; refusing signed boot artifacts\n");
        return EFI_SECURITY_VIOLATION;
    }
    neb_verify_set_time(firmware_unix_time);
    neb_serial_puts("[NBLD] Firmware signature time policy initialized\n");

    /* First visible Nebulon component: Stage-1 NBA in BOOTX64.EFI. */
    neb_serial_puts("[NBLD] NBA playback starting\n");
    Status = NbaDisplayFromFile(ImageHandle);
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] NBA verification/playback failed ");
        neb_serial_puthex64((uint64_t)Status);
        neb_serial_puts("\n");
        return EFI_SECURITY_VIOLATION;
    }
    neb_serial_puts("[NBLD] NBA playback complete\n");
    neb_serial_puts("[NBLD] Transferer started\n");

    Status = uefi_call_wrapper(
        BS->HandleProtocol, 3,
        ImageHandle,
        &gEfiLoadedImageProtocolGuid,
        (VOID **)&LoadedImage
    );
    if (EFI_ERROR(Status))
        return Status;

    Status = uefi_call_wrapper(
        BS->HandleProtocol, 3,
        LoadedImage->DeviceHandle,
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&FileSystem
    );
    if (EFI_ERROR(Status))
        return Status;

    Status = uefi_call_wrapper(
        FileSystem->OpenVolume, 2,
        FileSystem, &Root
    );
    if (EFI_ERROR(Status))
        return Status;

    neb_verify_init();

    UINTN neb_size = 0;
    void *neb_data = read_entire_file(Root, L"\\EFI\\NEBULON\\nebuloader.efi", &neb_size);
    if (!neb_data || neb_size == 0)
        return EFI_NOT_FOUND;

    void *plain_data = neb_data;
    UINTN plain_size = neb_size;

    if (neb_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
        neb_size > NEB_MAX_LOADER_SIZE ||
        neb_size > UINT32_MAX)
    {
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    const uint8_t *payload_data = (const uint8_t *)neb_data;
    UINTN payload_size = neb_size;
    uint8_t master_key[32] = {0};
    uint8_t master_salt[32] = {0};
    uint8_t nbkm[114] = {0};
    uint8_t key_hash[32] = {0};
    const NEB_ENC_BOOT_HEADER *hdr;
    uint32_t plain_size32;
    uint32_t bytes_written = 0;
    uint8_t *plain_buf = NULL;
    EFI_PHYSICAL_ADDRESS plain_address = 0;
    UINTN plain_pages = 0;
    int dec_rc;
    int is_nbde = 0;

    if (neb_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
        neb_size > NEB_MAX_LOADER_SIZE || neb_size > UINT32_MAX) {
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    if (memcmp(payload_data, "NBDE", 4) == 0) {
        uint64_t declared_payload_size = 0;
        uint16_t version = (uint16_t)(payload_data[4] | ((uint16_t)payload_data[5] << 8));
        uint16_t algorithm = (uint16_t)(payload_data[6] | ((uint16_t)payload_data[7] << 8));
        uint16_t artifact_type = (uint16_t)(payload_data[8] | ((uint16_t)payload_data[9] << 8));
        uint16_t header_size = (uint16_t)(payload_data[10] | ((uint16_t)payload_data[11] << 8));
        uint16_t wrapped_size = (uint16_t)(payload_data[28] | ((uint16_t)payload_data[29] << 8));

        if (neb_size < 448U + NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
            version != 1 || algorithm != 1 || artifact_type != 2 ||
            header_size != 64 || wrapped_size != 384 ||
            payload_data[30] != 0 || payload_data[31] != 0) {
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }
        for (UINTN i = 40; i < 64; ++i) {
            if (payload_data[i] != 0) {
                FreePool(neb_data);
                return EFI_SECURITY_VIOLATION;
            }
        }
        for (UINTN i = 0; i < 8; ++i)
            declared_payload_size |= ((uint64_t)payload_data[32 + i]) << (i * 8);
        if (declared_payload_size != (uint64_t)(neb_size - 448U)) {
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }

        neb_serial_puts("[NBLD] device-bound Stage-2 key lookup begin\n");
        Status = NebTpmUnwrapDeviceKey(payload_data + 64, wrapped_size,
                                       payload_data + 12, nbkm);
        if (EFI_ERROR(Status)) {
            neb_serial_puts("[NBLD] TPM encryption key not provisioned or PCR policy rejected\n");
            neb_serial_puts("[NBLD] device key lookup status ");
            neb_serial_puthex64(Status);
            neb_serial_puts("\n");
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }

        if (memcmp(nbkm, "NBKM", 4) != 0 ||
            nbkm[4] != 1 || nbkm[5] != 0 ||
            nbkm[6] != 1 || nbkm[7] != 0 ||
            nbkm[8] != 32 || nbkm[9] != 0) {
            memset(nbkm, 0, sizeof(nbkm));
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }
        for (UINTN i = 18; i < 50; ++i) {
            if (nbkm[i] != 0) {
                neb_secure_zero(nbkm, sizeof(nbkm));
                FreePool(neb_data);
                return EFI_SECURITY_VIOLATION;
            }
        }
        for (UINTN i = 82; i < sizeof(nbkm); ++i) {
            if (nbkm[i] != 0) {
                neb_secure_zero(nbkm, sizeof(nbkm));
                FreePool(neb_data);
                return EFI_SECURITY_VIOLATION;
            }
        }
        neb_sha256(nbkm + 50, 32, key_hash);
        if (memcmp(key_hash, nbkm + 10, 8) != 0) {
            memset(nbkm, 0, sizeof(nbkm));
            memset(key_hash, 0, sizeof(key_hash));
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }
        memcpy(master_salt, nbkm + 18, sizeof(master_salt));
        memcpy(master_key, nbkm + 50, sizeof(master_key));
        payload_data += 448;
        payload_size -= 448;
        is_nbde = 1;
        neb_serial_puts("[NBLD] device-bound Stage-2 key unwrapped\n");
    } else {
        /* Plain NBEN without a device-bound NBDE envelope is no longer accepted. */
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    if (payload_size < NEB_ENC_BOOT_HEADER_SIZE + NEB_ENC_BOOT_TAG_SIZE ||
        payload_size > UINT32_MAX) {
        memset(master_key, 0, sizeof(master_key));
        memset(master_salt, 0, sizeof(master_salt));
        memset(nbkm, 0, sizeof(nbkm));
        neb_serial_puts("[NBLD] Stage-2 NBEN payload length rejected\\n");
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    hdr = (const NEB_ENC_BOOT_HEADER *)payload_data;
    if (neb_enc_boot_validate_header(hdr, (uint32_t)payload_size) != NEB_ENC_OK ||
        hdr->file_type != NEB_ENC_FILE_EFI ||
        hdr->plaintext_size == 0 ||
        hdr->plaintext_size > NEB_MAX_LOADER_SIZE ||
        hdr->plaintext_size != hdr->ciphertext_size ||
        hdr->flags != 0x0001U ||
        hdr->reserved != 0 ||
        memcmp(hdr->key_id, nbkm + 10, 8) != 0) {
        memset(master_key, 0, sizeof(master_key));
        memset(master_salt, 0, sizeof(master_salt));
        memset(nbkm, 0, sizeof(nbkm));
        neb_serial_puts("[NBLD] Stage-2 NBEN header rejected\\n");
        neb_serial_puts("  version "); neb_serial_puthex64(hdr->version);
        neb_serial_puts(" type "); neb_serial_puthex64(hdr->file_type);
        neb_serial_puts(" flags "); neb_serial_puthex64(hdr->flags);
        neb_serial_puts(" plain "); neb_serial_puthex64(hdr->plaintext_size);
        neb_serial_puts(" cipher "); neb_serial_puthex64(hdr->ciphertext_size);
        neb_serial_puts(" tag "); neb_serial_puthex64(hdr->tag_size);
        neb_serial_puts("\\n");
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }
    for (UINTN i = 0; i < sizeof(hdr->reserved2); ++i) {
        if (hdr->reserved2[i] != 0) {
            memset(master_key, 0, sizeof(master_key));
            memset(master_salt, 0, sizeof(master_salt));
            memset(nbkm, 0, sizeof(nbkm));
            neb_serial_puts("[NBLD] Stage-2 NBEN reserved bytes rejected\\n");
            FreePool(neb_data);
            return EFI_SECURITY_VIOLATION;
        }
    }

    neb_serial_puts("[NBLD] Stage-2 NBEN header accepted\\n");
    plain_size32 = hdr->plaintext_size;
    plain_pages = EFI_SIZE_TO_PAGES(plain_size32);
    Status = uefi_call_wrapper(
        BS->AllocatePages, 4,
        AllocateAnyPages, EfiLoaderData, plain_pages, &plain_address);
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] Stage-2 plaintext AllocatePages failed ");
        neb_serial_puthex64(Status);
        neb_serial_puts("\\n");
        plain_pages = 0;
        memset(master_key, 0, sizeof(master_key));
        memset(master_salt, 0, sizeof(master_salt));
        memset(nbkm, 0, sizeof(nbkm));
        FreePool(neb_data);
        return Status;
    }
    plain_buf = (uint8_t *)(UINTN)plain_address;
    Status = neb_mark_loader_staging(plain_address, plain_pages);
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] Stage-2 plaintext NX/RW protection failed ");
        neb_serial_puthex64(Status);
        neb_serial_puts("\\n");
        EFI_STATUS cleanup = neb_free_loader_staging(plain_address, plain_pages);
        if (EFI_ERROR(cleanup))
            (void)uefi_call_wrapper(BS->FreePages, 2, plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        memset(master_key, 0, sizeof(master_key));
        memset(master_salt, 0, sizeof(master_salt));
        memset(nbkm, 0, sizeof(nbkm));
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    dec_rc = neb_enc_boot_decrypt(
        master_key, master_salt, payload_data, (uint32_t)payload_size,
        plain_buf, plain_size32, &bytes_written
    );
    for (UINTN key_i = 0; key_i < sizeof(master_key); ++key_i) {
        ((volatile uint8_t *)master_key)[key_i] = 0;
        ((volatile uint8_t *)master_salt)[key_i] = 0;
    }
    for (UINTN key_i = 0; key_i < sizeof(nbkm); ++key_i)
        ((volatile uint8_t *)nbkm)[key_i] = 0;
    for (UINTN key_i = 0; key_i < sizeof(key_hash); ++key_i)
        ((volatile uint8_t *)key_hash)[key_i] = 0;

    if (dec_rc != NEB_ENC_OK || bytes_written != plain_size32) {
        neb_serial_puts("[NBLD] Stage-2 decrypt result ");
        neb_serial_puthex64((UINT64)(INT64)dec_rc);
        neb_serial_puts(" bytes "); neb_serial_puthex64(bytes_written);
        neb_serial_puts("\\n");
        neb_serial_puts("[NBLD] Stage-2 decrypt/authentication failed\n");
        (void)neb_erase_loader_plaintext(plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    plain_data = plain_buf;
    plain_size = bytes_written;
    FreePool(neb_data);

    NEB_VERIFY_RESULT vrc = neb_verify_efi(
        (const uint8_t *)plain_data, plain_size
    );

    if (vrc != NEB_VERIFY_OK)
    {
        neb_serial_puts("[NBLD] Stage-2 signature verification failed\n");
        (void)neb_erase_loader_plaintext(plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        return EFI_SECURITY_VIOLATION;
    }

    Status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_TRUST_POLICY, NEB_VERIFY_TRUST_POLICY_VERSION);
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] trust policy rollback rejected\n");
        (void)neb_erase_loader_plaintext(plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        return EFI_SECURITY_VIOLATION;
    }

    Status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_STAGE2,
        neb_verify_security_version((const uint8_t *)plain_data, plain_size));
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] anti-rollback rejected Stage-2 image\n");
        (void)neb_erase_loader_plaintext(plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        return EFI_SECURITY_VIOLATION;
    }

    /*
     * The Nebulon detached NEBS trailer authenticates the recovered
     * PE image, but it is not part of the PE/COFF file. Strip exactly
     * that trailer before LoadImage so firmware Secure Boot evaluates
     * the Authenticode-signed PE bytes, not a PE plus trailing data.
     */
    if (plain_size <= NEB_VERIFY_SIG_BLOCK_SIZE) {
        (void)neb_erase_loader_plaintext(plain_address, plain_pages);
        plain_address = 0;
        plain_pages = 0;
        return EFI_SECURITY_VIOLATION;
    }
    plain_size -= NEB_VERIFY_SIG_BLOCK_SIZE;

    /*
     * OVMF/UEFI measured boot records PE/COFF images loaded through
     * LoadImage in PCR4. Do not issue a second TCG2 measurement here;
     * format-level NBT/NCFG/NBM measurements are performed by Stage-2.
     */

    /*
     * Stage-2 is supplied entirely from the authenticated plaintext buffer.
     * Do not associate that buffer with the on-disk path: the on-disk object
     * is an NBDE envelope, not a PE/COFF image. Passing its path alongside a
     * decrypted SourceBuffer can make firmware apply path-based image
     * authentication to the encrypted file instead of the supplied PE image.
     */
    EFI_HANDLE NebHandle = NULL;
    neb_serial_puts("[NBLD] Loading authenticated Stage-2 buffer\\n");
    Status = uefi_call_wrapper(
        BS->LoadImage, 6,
        FALSE,
        ImageHandle,
        NULL,
        plain_data, (UINTN)plain_size,
        &NebHandle
    );
    neb_serial_puts("[NBLD] Stage-2 LoadImage returned status ");
    neb_serial_puthex64((uint64_t)Status);
    neb_serial_puts("\n");

    /* The firmware has consumed the source buffer; erase decrypted PE bytes. */
    neb_serial_puts("[NBLD] Erasing decrypted Stage-2 staging pages\n");
    EFI_STATUS wipe_status = neb_erase_loader_plaintext(plain_address, plain_pages);
    neb_serial_puts("[NBLD] Stage-2 staging erase returned status ");
    neb_serial_puthex64((uint64_t)wipe_status);
    neb_serial_puts("\n");
    plain_address = 0;
    plain_pages = 0;
    if (EFI_ERROR(wipe_status))
        return EFI_SECURITY_VIOLATION;
    neb_serial_puts("[NBLD] Stage-2 plaintext staging pages NX and erased\n");

    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] Stage-2 LoadImage failed: ");
        neb_serial_puthex64(Status);
        neb_serial_puts("\\n");
        return Status;
    }
    neb_serial_puts("[NBLD] Stage-2 LoadImage accepted\\n");

    Status = uefi_call_wrapper(
        BS->StartImage, 3,
        NebHandle,
        NULL, NULL
    );

    return Status;
}
