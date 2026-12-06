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
 * when the platform firmware authenticates BOOTX64.EFI through UEFI
 * Secure Boot. Nebulon does not yet provision/enroll its own Secure Boot
 * keys; with Secure Boot disabled, this chain has no authenticated root.
 */

#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>

#include "neb_verify.h"
#include "neb_enc_boot.h"
#include "neb_tpm.h"

#define NEB_MAX_LOADER_SIZE (32U * 1024U * 1024U)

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

static void neb_serial_puts(const char *message)
{
    while (*message) {
        int timeout = 100000;
        while (!(neb_serial_inb(NEB_SERIAL_PORT + 5) & 0x20) && --timeout) { }
        if (timeout > 0)
            neb_serial_outb((uint8_t)*message, NEB_SERIAL_PORT);
        message++;
    }
}
static void neb_serial_puthex64(uint64_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4) {
        int timeout = 100000;
        while (!(neb_serial_inb(NEB_SERIAL_PORT + 5) & 0x20) && --timeout) { }
        if (timeout > 0)
            neb_serial_outb((uint8_t)digits[(value >> shift) & 0x0F], NEB_SERIAL_PORT);
    }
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


EFI_STATUS EFIAPI
efi_main(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;
    EFI_LOADED_IMAGE *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL;

    /* SystemTable is required by the UEFI entry-point ABI but the
     * protocols below are all reached through the global BootServices
     * handle, so it is never referenced directly. */
    (void)SystemTable;
    (void)ImageHandle;

    neb_serial_init();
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

    const NEB_ENC_BOOT_HEADER *hdr =
        (const NEB_ENC_BOOT_HEADER *)neb_data;

    if (hdr->magic[0] != 'N' || hdr->magic[1] != 'B' ||
        hdr->magic[2] != 'E' || hdr->magic[3] != 'N' ||
        hdr->file_type != NEB_ENC_FILE_EFI ||
        hdr->plaintext_size == 0 ||
        hdr->plaintext_size > NEB_MAX_LOADER_SIZE ||
        hdr->plaintext_size != hdr->ciphertext_size ||
        hdr->ciphertext_size !=
            (uint32_t)neb_size - NEB_ENC_BOOT_HEADER_SIZE -
            NEB_ENC_BOOT_TAG_SIZE ||
        hdr->flags != 0x0001U ||
        hdr->reserved != 0 ||
        neb_enc_boot_validate_header(hdr, (uint32_t)neb_size) != NEB_ENC_OK)
    {
        /* Reject invalid or unencrypted loaders without modifying the ESP. */
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }

    uint32_t plain_size32 = hdr->plaintext_size;
    uint8_t *plain_buf = AllocatePool(plain_size32);
    if (!plain_buf)
    {
        FreePool(neb_data);
        return EFI_OUT_OF_RESOURCES;
    }

    uint8_t master_key[32];
    uint8_t master_salt[32];
    neb_serial_puts("[NBLD] TPM key lookup begin\n");
    Status = NebTpmReadEncryptionKey(master_key, master_salt);
    if (EFI_ERROR(Status))
    {
        neb_serial_puts("[NBLD] TPM key lookup status ");
        neb_serial_puthex64(Status);
        neb_serial_puts("\n");
        neb_serial_puts("[NBLD] TPM encryption key not provisioned or PCR policy rejected\n");
        for (UINTN i = 0; i < sizeof(master_key); i++) {
            ((volatile uint8_t *)master_key)[i] = 0;
            ((volatile uint8_t *)master_salt)[i] = 0;
        }
        FreePool(plain_buf);
        FreePool(neb_data);
        return EFI_SECURITY_VIOLATION;
    }
    neb_serial_puts("[NBLD] TPM encryption key and salt released\n");

    uint32_t bytes_written = 0;
    int dec_rc = neb_enc_boot_decrypt(
        master_key, master_salt, neb_data, (uint32_t)neb_size,
        plain_buf, plain_size32, &bytes_written
    );
    for (UINTN key_i = 0; key_i < sizeof(master_key); key_i++) {
        ((volatile uint8_t *)master_key)[key_i] = 0;
        ((volatile uint8_t *)master_salt)[key_i] = 0;
    }
    if (dec_rc != NEB_ENC_OK || bytes_written != plain_size32)
    {
        neb_serial_puts("[NBLD] Stage-2 decrypt/authentication failed\n");
        FreePool(plain_buf);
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
        FreePool(plain_data);
        return EFI_SECURITY_VIOLATION;
    }

    Status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_STAGE2,
        neb_verify_security_version((const uint8_t *)plain_data, plain_size));
    if (EFI_ERROR(Status)) {
        neb_serial_puts("[NBLD] anti-rollback rejected Stage-2 image\n");
        FreePool(plain_data);
        return EFI_SECURITY_VIOLATION;
    }

    /*
     * The Nebulon detached NEBS trailer authenticates the recovered
     * PE image, but it is not part of the PE/COFF file. Strip exactly
     * that trailer before LoadImage so firmware Secure Boot evaluates
     * the Authenticode-signed PE bytes, not a PE plus trailing data.
     */
    if (plain_size <= NEB_VERIFY_SIG_BLOCK_SIZE) {
        FreePool(plain_data);
        return EFI_SECURITY_VIOLATION;
    }
    plain_size -= NEB_VERIFY_SIG_BLOCK_SIZE;

    /*
     * OVMF/UEFI measured boot records PE/COFF images loaded through
     * LoadImage in PCR4. Do not issue a second TCG2 measurement here;
     * format-level NBT/NCFG/NBM measurements are performed by Stage-2.
     */

    EFI_DEVICE_PATH *NebPath = FileDevicePath(
        LoadedImage->DeviceHandle,
        L"\\EFI\\NEBULON\\nebuloader.efi"
    );
    if (NebPath == NULL)
    {
        FreePool(plain_data);
        return EFI_OUT_OF_RESOURCES;
    }

    EFI_HANDLE NebHandle = NULL;
    Status = uefi_call_wrapper(
        BS->LoadImage, 6,
        FALSE,
        ImageHandle,
        NebPath,
        plain_data, (UINTN)plain_size,
        &NebHandle
    );
    FreePool(plain_data);

    if (EFI_ERROR(Status))
        return Status;

    Status = uefi_call_wrapper(
        BS->StartImage, 3,
        NebHandle,
        NULL, NULL
    );

    return Status;
}
