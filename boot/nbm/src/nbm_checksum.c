/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_checksum.c
 *
 * Purpose:
 * Compute and verify the strict CRC-64 checksum over the NBM
 * image.
 *
 * Strictness contract (NBM v1.1 onwards, still in force at v2.3):
 *
 *   - The checksum ALWAYS covers the whole signed region. A zero
 *     checksum field is an error, never a bypass.
 *   - The region is the image described by NBM_HEADER.image_size,
 *     which by definition excludes any externally appended
 *     160-byte NEB_SIG_BLOCK trailer.
 *   - Both the checksum and the internal Ed25519 signature are
 *     computed over one canonical form of the image in which the
 *     checksum field and the signature bytes read as zero, so
 *     neither can invalidate the other.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include <stddef.h>
#include <string.h>


/*
 * CRC-64 polynomial (reflected). Kept identical to the original
 * implementation so any image already produced still matches.
 */
#define NBM_CRC64_POLY    0x95AC3B5BC4724A02ULL
#define NBM_CRC64_INIT    0xFFFFFFFFFFFFFFFFULL


static uint64_t nbm_crc64_table[256];
static int      nbm_crc64_ready = 0;


static void
nbm_crc64_init(void)
{
    uint64_t crc;
    uint32_t i;
    int j;

    for(i = 0; i < 256; i++)
    {
        crc = (uint64_t)i;

        for(j = 0; j < 8; j++)
        {
            if(crc & 1)
            {
                crc = (crc >> 1) ^ NBM_CRC64_POLY;
            }
            else
            {
                crc = crc >> 1;
            }
        }

        nbm_crc64_table[i] = crc;
    }

    nbm_crc64_ready = 1;
}


/*
 * Streaming CRC-64. Lets nbm_image_checksum() skip over the
 * header checksum field without materialising a copy of the
 * image.
 */
static uint64_t
nbm_crc64_update(
    uint64_t State,
    const uint8_t *Data,
    uint64_t Length
)
{
    uint64_t i;

    if(!nbm_crc64_ready)
    {
        nbm_crc64_init();
    }

    for(i = 0; i < Length; i++)
    {
        State = nbm_crc64_table[(State ^ Data[i]) & 0xFF] ^ (State >> 8);
    }

    return State;
}


/*
 * ------------------------------------------------------------
 * Signed region size
 * ------------------------------------------------------------
 *
 * NBM_HEADER.image_size describes the module image proper. Any
 * external NEB_SIG_BLOCK sits beyond it, appended by the host
 * `nbm-sign` tool, so it is outside both the checksum and the
 * internal signature.
 */
uint64_t
nbm_image_region_size(
    const void *Image,
    size_t Size
)
{
    const NBM_HEADER *Header = (const NBM_HEADER *)Image;

    if(Image == NULL || Size < sizeof(NBM_HEADER))
    {
        return 0;
    }

    if(Header->magic != NBM_MAGIC)
    {
        return 0;
    }

    if(Header->image_size < (uint64_t)sizeof(NBM_HEADER))
    {
        return 0;
    }

    /*
     * The declared image must actually be present in the buffer.
     */
    if(Header->image_size > (uint64_t)Size)
    {
        return 0;
    }

    return Header->image_size;
}


/*
 * ------------------------------------------------------------
 * Locate the internal signature block
 * ------------------------------------------------------------
 *
 * Returns the file offset of the NBM_SECTION_SIGNATURE block, or
 * 0 if there is none (or the section table is malformed). 0 can
 * never be a legitimate offset because the 256-byte header
 * occupies it.
 */
uint64_t
nbm_signature_offset(
    const void *Image,
    uint64_t Region
)
{
    const NBM_HEADER *Header = (const NBM_HEADER *)Image;
    const NBM_SECTION *Sections;
    uint32_t i;

    if(Image == NULL || Region < (uint64_t)sizeof(NBM_HEADER))
    {
        return 0;
    }

    if(Header->section_count == 0)
    {
        return 0;
    }

    if(!nbm_range_ok(Header->section_table_offset,
                     Header->section_count,
                     sizeof(NBM_SECTION),
                     Region))
    {
        return 0;
    }

    Sections = (const NBM_SECTION *)
               ((const uint8_t *)Image + Header->section_table_offset);

    for(i = 0; i < Header->section_count; i++)
    {
        if(Sections[i].type != NBM_SECTION_SIGNATURE)
        {
            continue;
        }

        /* A signature block overlapping the header is nonsense. */
        if(Sections[i].file_offset < (uint64_t)sizeof(NBM_HEADER))
        {
            return 0;
        }

        if(!nbm_fits(Sections[i].file_offset,
                     sizeof(NBM_SIGNATURE), Region))
        {
            return 0;
        }

        return Sections[i].file_offset;
    }

    return 0;
}


/*
 * ------------------------------------------------------------
 * Compute the image CRC-64
 * ------------------------------------------------------------
 *
 * Segments the stream so the 8-byte checksum field contributes
 * as if it were zero:
 *
 *     [0, field) || 8 zero bytes || [field+8, Region)
 */
/*
 * ------------------------------------------------------------
 * Canonical hashed region
 * ------------------------------------------------------------
 *
 * The checksum and the internal Ed25519 signature must not fight
 * over the same bytes:
 *
 *   - the signature lives inside the region, so hashing it into
 *     the checksum would invalidate the checksum the moment the
 *     signature is written;
 *   - the checksum lives inside the region too.
 *
 * So both are computed over one canonical form of the image in
 * which the 8-byte checksum field AND the 512-byte
 * NBM_SIGNATURE.signature[] field read as zero:
 *
 *   [0, 0x58)  || 8 zero bytes  || [0x60, SigOff+8)
 *   || 512 zero bytes  || [SigOff+520, Region)
 *
 * algorithm and signature_size at SigOff..SigOff+8 stay REAL, so
 * the algorithm cannot be swapped after signing. Writing the
 * signature cannot perturb the checksum, and vice versa.
 */
uint64_t
nbm_image_checksum(
    const void *Image,
    uint64_t Region
)
{
    static const uint8_t Zeros8[8]   = { 0, 0, 0, 0, 0, 0, 0, 0 };
    static const uint8_t Zeros512[512] = { 0 };

    const uint8_t *Base = (const uint8_t *)Image;
    const uint64_t FieldOffset = offsetof(NBM_HEADER, checksum);
    uint64_t State;
    uint64_t SigOffset;
    uint64_t Tail;

    if(Base == NULL || Region < (uint64_t)sizeof(NBM_HEADER))
    {
        return 0;
    }

    State = NBM_CRC64_INIT;

    /* Header up to the checksum field. */
    State = nbm_crc64_update(State, Base, FieldOffset);

    /* The checksum field itself contributes as zero. */
    State = nbm_crc64_update(State, Zeros8, sizeof(Zeros8));

    Tail       = FieldOffset + sizeof(Zeros8);
    SigOffset  = nbm_signature_offset(Image, Region);

    if(SigOffset == 0)
    {
        /* No signature block: cover the remainder as-is. */
        if(Region > Tail)
        {
            State = nbm_crc64_update(State, Base + Tail, Region - Tail);
        }

        return State ^ NBM_CRC64_INIT;
    }

    /* Everything between the checksum field and signature[],
     * including algorithm and signature_size. */
    State = nbm_crc64_update(State, Base + Tail, SigOffset + 8 - Tail);

    /* The signature bytes contribute as zero. */
    State = nbm_crc64_update(State, Zeros512, sizeof(Zeros512));

    /* Everything after the signature block. */
    Tail = SigOffset + (uint64_t)sizeof(NBM_SIGNATURE);

    if(Region > Tail)
    {
        State = nbm_crc64_update(State, Base + Tail, Region - Tail);
    }

    return State ^ NBM_CRC64_INIT;
}


/*
 * ------------------------------------------------------------
 * Verify
 * ------------------------------------------------------------
 */
NBM_ERROR_CODE
nbm_checksum(
    NBM_HANDLE *Handle
)
{
    uint64_t Region;
    uint64_t Computed;

    if(Handle == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL || Handle->image == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    Region = nbm_image_region_size(Handle->image, Handle->image_size);

    if(Region == 0)
    {
        return NBM_ERROR_CORRUPTED;
    }

    /*
     * Strict: a missing checksum is corruption, not a licence to
     * skip verification.
     */
    if(Handle->header->checksum == 0)
    {
        return NBM_ERROR_CHECKSUM;
    }

    Computed = nbm_image_checksum(Handle->image, Region);

    if(Computed != Handle->header->checksum)
    {
        return NBM_ERROR_CHECKSUM;
    }

    return NBM_SUCCESS;
}


/*
 * ------------------------------------------------------------
 * Recompute and store (host-side tooling)
 * ------------------------------------------------------------
 */
NBM_ERROR_CODE
nbm_update_checksum(
    void *Image,
    size_t Size
)
{
    NBM_HEADER *Header = (NBM_HEADER *)Image;
    uint64_t Region;

    if(Image == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    Region = nbm_image_region_size(Image, Size);

    if(Region == 0)
    {
        return NBM_ERROR_CORRUPTED;
    }

    Header->checksum = nbm_image_checksum(Image, Region);

    return NBM_SUCCESS;
}
