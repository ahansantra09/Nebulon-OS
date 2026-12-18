/*
 * ncfg.c - NCFG Operations for Nebuloader
 *
 * Handles reading and writing NCFG files from the EFI System Partition.
 * Uses direct in-place binary patching (no malloc/calloc/free) to avoid
 * hangs in UEFI pool allocator when called from the library API.
 */

#include <efi.h>
#include <efilib.h>
#include <string.h>

#include "../../ncfg/include/ncfg_types.h"
#include "neb_verify.h"

#define MAX_NCFG_FILE_SIZE  4096


/*
 * ============================================================
 * GUID Helpers
 * ============================================================
 */

static void
guid_to_string(
    const uint8_t *guid,
    CHAR16 *out,
    uint32_t max_chars
)
{
    if(max_chars < 37)
    {
        out[0] = L'\0';
        return;
    }

    static const CHAR16 hex[] = L"0123456789ABCDEF";
    uint32_t pos = 0;

    out[pos++] = hex[(guid[3] >> 4) & 0x0F];
    out[pos++] = hex[guid[3] & 0x0F];
    out[pos++] = hex[(guid[2] >> 4) & 0x0F];
    out[pos++] = hex[guid[2] & 0x0F];
    out[pos++] = hex[(guid[1] >> 4) & 0x0F];
    out[pos++] = hex[guid[1] & 0x0F];
    out[pos++] = hex[(guid[0] >> 4) & 0x0F];
    out[pos++] = hex[guid[0] & 0x0F];
    out[pos++] = L'-';

    out[pos++] = hex[(guid[5] >> 4) & 0x0F];
    out[pos++] = hex[guid[5] & 0x0F];
    out[pos++] = hex[(guid[4] >> 4) & 0x0F];
    out[pos++] = hex[guid[4] & 0x0F];
    out[pos++] = L'-';

    out[pos++] = hex[(guid[7] >> 4) & 0x0F];
    out[pos++] = hex[guid[7] & 0x0F];
    out[pos++] = hex[(guid[6] >> 4) & 0x0F];
    out[pos++] = hex[guid[6] & 0x0F];
    out[pos++] = L'-';

    out[pos++] = hex[(guid[8] >> 4) & 0x0F];
    out[pos++] = hex[guid[8] & 0x0F];
    out[pos++] = hex[(guid[9] >> 4) & 0x0F];
    out[pos++] = hex[guid[9] & 0x0F];
    out[pos++] = L'-';

    out[pos++] = hex[(guid[10] >> 4) & 0x0F];
    out[pos++] = hex[guid[10] & 0x0F];
    out[pos++] = hex[(guid[11] >> 4) & 0x0F];
    out[pos++] = hex[guid[11] & 0x0F];
    out[pos++] = hex[(guid[12] >> 4) & 0x0F];
    out[pos++] = hex[guid[12] & 0x0F];
    out[pos++] = hex[(guid[13] >> 4) & 0x0F];
    out[pos++] = hex[guid[13] & 0x0F];
    out[pos++] = hex[(guid[14] >> 4) & 0x0F];
    out[pos++] = hex[guid[14] & 0x0F];
    out[pos++] = hex[(guid[15] >> 4) & 0x0F];
    out[pos++] = hex[guid[15] & 0x0F];

    out[pos] = L'\0';
}


static void
guid_to_path(
    const uint8_t *guid,
    CHAR16 *out
)
{
    CHAR16 guid_str[40];
    guid_to_string(guid, guid_str, 40);

    StrCpy(out, L"\\EFI\\NEBULON\\Configuration\\{");
    StrCat(out, guid_str);
    StrCat(out, L"}.ncfg");
}


void
NcfgGuidToPath(
    const uint8_t *guid,
    CHAR16 *out
)
{
    guid_to_path(guid, out);
}


/*
 * ============================================================
 * NCFG File I/O
 * ============================================================
 */

EFI_STATUS
NcfgReadFromFile(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    void **out_buffer,
    uint32_t *out_size
)
{
    EFI_STATUS Status;
    CHAR16 path[128];
    EFI_FILE_PROTOCOL *file = NULL;

    guid_to_path(guid, path);

    Status =
        uefi_call_wrapper(
            Root->Open,
            5,
            Root,
            &file,
            path,
            EFI_FILE_MODE_READ,
            0
        );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;
    UINTN InfoSize = 0;

    Status =
        uefi_call_wrapper(
            file->GetInfo,
            4,
            file,
            &FileInfoGuid,
            &InfoSize,
            NULL
        );

    if(Status != EFI_BUFFER_TOO_SMALL ||
       InfoSize < sizeof(EFI_FILE_INFO) ||
       InfoSize > 4096)
    {
        uefi_call_wrapper(file->Close, 1, file);
        return EFI_DEVICE_ERROR;
    }

    EFI_FILE_INFO *info = AllocatePool(InfoSize);
    if(info == NULL)
    {
        uefi_call_wrapper(file->Close, 1, file);
        return EFI_OUT_OF_RESOURCES;
    }

    Status =
        uefi_call_wrapper(
            file->GetInfo,
            4,
            file,
            &FileInfoGuid,
            &InfoSize,
            info
        );

    if(EFI_ERROR(Status))
    {
        FreePool(info);
        uefi_call_wrapper(file->Close, 1, file);
        return Status;
    }

    UINT64 file_size64 = info->FileSize;
    FreePool(info);

    if(file_size64 < NCFG_HEADER_SIZE + NCFG_SECURITY_SIZE + NEB_VERIFY_SIG_BLOCK_SIZE ||
       file_size64 > MAX_NCFG_FILE_SIZE)
    {
        uefi_call_wrapper(file->Close, 1, file);
        return EFI_BAD_BUFFER_SIZE;
    }

    UINTN expected_size = (UINTN)file_size64;
    void *buffer = AllocatePool(expected_size);
    if(buffer == NULL)
    {
        uefi_call_wrapper(file->Close, 1, file);
        return EFI_OUT_OF_RESOURCES;
    }

    UINTN read_size = expected_size;
    Status =
        uefi_call_wrapper(
            file->Read,
            3,
            file,
            &read_size,
            buffer
        );

    uefi_call_wrapper(file->Close, 1, file);

    if(EFI_ERROR(Status) || read_size != expected_size)
    {
        FreePool(buffer);
        return EFI_LOAD_ERROR;
    }

    *out_buffer = buffer;
    *out_size = (uint32_t)expected_size;

    return EFI_SUCCESS;
}


static EFI_STATUS
NcfgWriteToFile(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    void *ncfg_buf,
    uint32_t ncfg_size
)
{
    CHAR16 path[128];
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS Status;

    guid_to_path(guid, path);

    Status = uefi_call_wrapper(
        Root->Open, 5,
        Root, &file, path,
        EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
        0
    );

    if(EFI_ERROR(Status))
    {
        return Status;
    }

    uefi_call_wrapper(file->SetPosition, 2, file, 0);

    UINTN write_size = ncfg_size;
    Status = uefi_call_wrapper(
        file->Write, 3,
        file, &write_size, ncfg_buf
    );

    uefi_call_wrapper(file->Close, 1, file);

    return Status;
}


/*
 * ============================================================
 * CRC32 for NCFG integrity
 * ============================================================
 */

static uint32_t ncfg_crc_table[256];
static uint8_t ncfg_crc_computed = 0;

static void ncfg_make_crc_table(void)
{
    for(uint32_t i = 0; i < 256; i++)
    {
        uint32_t c = i;
        for(int j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320 ^ (c >> 1)) : (c >> 1);
        ncfg_crc_table[i] = c;
    }
    ncfg_crc_computed = 1;
}

static uint32_t ncfg_compute_crc32(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFF;

    if(!ncfg_crc_computed)
        ncfg_make_crc_table();

    for(uint32_t i = 0; i < length; i++)
        crc = ncfg_crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);

    return crc ^ 0xFFFFFFFF;
}


/*
 * ============================================================
 * NCFG Fail Count (in-place binary patching)
 * ============================================================
 */

EFI_STATUS
NcfgSetFailCount(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    void *ncfg_buf,
    uint32_t ncfg_size,
    uint32_t fail_count
)
{
    uint8_t *buf = (uint8_t *)ncfg_buf;
    EFI_STATUS write_status;
    char fail_str[12];
    uint32_t val = fail_count;
    uint32_t len = 0;
    uint32_t i = 0;

    if(ncfg_buf == NULL || ncfg_size < NCFG_HEADER_SIZE)
        return EFI_INVALID_PARAMETER;

    NCFG_HEADER *hdr = (NCFG_HEADER *)buf;

    if(hdr->magic != 0x4647434E)
        return EFI_INVALID_PARAMETER;

    if(hdr->section_offset + hdr->section_count * sizeof(NCFG_SECTION) > ncfg_size)
        return EFI_INVALID_PARAMETER;
    if(hdr->key_offset + hdr->key_count * sizeof(NCFG_KEY) > ncfg_size)
        return EFI_INVALID_PARAMETER;
    if(hdr->string_offset + hdr->string_size > ncfg_size)
        return EFI_INVALID_PARAMETER;
    if(hdr->security_offset + NCFG_SECURITY_SIZE > ncfg_size)
        return EFI_INVALID_PARAMETER;

    NCFG_SECTION *sections =
        (NCFG_SECTION *)(buf + hdr->section_offset);
    NCFG_KEY *keys =
        (NCFG_KEY *)(buf + hdr->key_offset);
    char *strings =
        (char *)(buf + hdr->string_offset);

    if(val == 0)
    {
        fail_str[0] = '0';
        len = 1;
    }
    else
    {
        char tmp[12];
        uint32_t pos = 0;
        while(val > 0)
        {
            tmp[pos++] = '0' + (val % 10);
            val /= 10;
        }
        len = pos;
        for(i = 0; i < len; i++)
            fail_str[i] = tmp[len - 1 - i];
    }
    fail_str[len] = '\0';

    int found = 0;
    for(uint32_t s = 0; s < hdr->section_count; s++)
    {
        NCFG_SECTION *sec = &sections[s];
        if(sec->name_length == 4 &&
           strings[sec->name_offset + 0] == 'B' &&
           strings[sec->name_offset + 1] == 'o' &&
           strings[sec->name_offset + 2] == 'o' &&
           strings[sec->name_offset + 3] == 't')
        {
            for(uint32_t k = 0; k < sec->key_count; k++)
            {
                NCFG_KEY *key = &keys[sec->key_start_index + k];
                if(key->key_length == 4 &&
                   strings[key->key_offset + 0] == 'f' &&
                   strings[key->key_offset + 1] == 'a' &&
                   strings[key->key_offset + 2] == 'i' &&
                   strings[key->key_offset + 3] == 'l')
                {
                    if(key->value_offset + key->value_length > hdr->string_size)
                        break;

                    /*
                     * The fail counter lives in the MUTABLE region:
                     * the signature covers [0..mutable_offset), so a
                     * key flagged NCFG_KEY_MUTABLE whose value sits
                     * inside that region is the only thing this
                     * routine may patch.  Anything else would break
                     * the signature on the next boot - refuse.
                     */
                    if(!(key->flags & NCFG_KEY_MUTABLE) ||
                       hdr->mutable_offset == 0 ||
                       (const uint8_t *)(strings + key->value_offset)
                           < buf + hdr->mutable_offset)
                    {
                        return EFI_ACCESS_DENIED;
                    }

                    char *dst = strings + key->value_offset;
                    uint32_t width = key->value_length;

                    if(width == 0)
                        return EFI_NOT_FOUND;

                    if(len > width)
                    {
                        /* Wider than the reserved width: saturate at
                         * the largest value the build left room for
                         * (the counter must never decrease). */
                        for(i = 0; i < width; i++)
                            dst[i] = '9';
                    }
                    else
                    {
                        for(i = 0; i < len; i++)
                            dst[i] = fail_str[i];

                        /* NUL-pad to the reserved width: the length
                         * field itself lives in the SIGNED key table
                         * and must not change. */
                        for(i = len; i < width; i++)
                            dst[i] = '\0';
                    }

                    found = 1;
                    break;
                }
            }
            break;
        }
    }

    if(!found)
        return EFI_NOT_FOUND;

    uint32_t crc = ncfg_compute_crc32(buf, hdr->security_offset);

    NCFG_SECURITY *sec_block =
        (NCFG_SECURITY *)(buf + hdr->security_offset);
    sec_block->checksum = crc;

    write_status = NcfgWriteToFile(Root, guid, ncfg_buf, ncfg_size);

    return write_status;
}
