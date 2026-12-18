/*
 * nba.c - Nebulon Boot Animation Display v2.0
 *
 * Loads .nba v2 files, decodes dirty-rectangle RLE frames,
 * and renders to the UEFI GOP framebuffer.
 *
 * Features:
 *   - No PNG decoding (NBA format is self-contained)
 *   - Dirty rectangle RLE decode (only changed pixels)
 *   - Resolution-independent scaling (aspect-ratio preserving)
 *   - Pixel format auto-detection (BGRA, RGBA, BitMask)
 *   - FPS throttling via TSC + Stall
 *   - Periodic keyframe support
 *   - Embedded and disk-based playback modes
 *
 * Nebulon Engineering Standard - Phase 2.0
 */

#include <efi.h>
#include <efilib.h>
#include <string.h>

#include "nba_wrapper.h"
#include "neb_verify.h"
#include "neb_tpm.h"
#include "debug.h"


#define NBA_MAX_FILE_SIZE (256U * 1024U * 1024U)
#define NBA_FILE_INFO_MAX_SIZE 4096U


/* ================================================================
 * HELPERS
 * ================================================================ */

static EFI_STATUS
open_file(
    EFI_FILE_PROTOCOL *Root,
    CHAR16 *Path,
    EFI_FILE_PROTOCOL **File
)
{
    return uefi_call_wrapper(
        Root->Open, 5,
        Root, File, Path,
        EFI_FILE_MODE_READ, 0
    );
}


static int
ctz32(uint32_t v)
{
    if(v == 0) return 0;
    int n = 0;
    if((v & 0x0000FFFF) == 0) { n += 16; v >>= 16; }
    if((v & 0x000000FF) == 0) { n += 8;  v >>= 8; }
    if((v & 0x0000000F) == 0) { n += 4;  v >>= 4; }
    if((v & 0x00000003) == 0) { n += 2;  v >>= 2; }
    if((v & 0x00000001) == 0) { n += 1; }
    return n;
}

/*
 * Exact fixed-point interpolation for 8-bit channels.
 * The difference form uses one multiply instead of two weighted
 * multiplies while producing the same floor-rounded 16.16 result.
 */
static inline uint32_t
nba_lerp_u8(uint32_t a, uint32_t b, uint32_t weight)
{
    return (uint32_t)((int32_t)a +
        (((int32_t)b - (int32_t)a) * (int32_t)weight >> 16));
}


/* ================================================================
 * SCALE + PIXEL FORMAT CONVERSION
 * ================================================================ */

static void
scale_and_convert(
    const uint8_t *src,
    uint32_t src_w, uint32_t src_h,
    uint8_t *dst,
    uint32_t dst_w, uint32_t dst_h,
    uint32_t dst_stride,
    EFI_GRAPHICS_PIXEL_FORMAT pixel_fmt,
    EFI_PIXEL_BITMASK *bitmask
)
{
    uint32_t x_step = (src_w << 16) / dst_w;
    uint32_t y_step = (src_h << 16) / dst_h;

    /* Fast path: BGRA source, BGRA screen */
    if(pixel_fmt == PixelBlueGreenRedReserved8BitPerColor)
    {
        uint32_t fy = 0;
        for(uint32_t dy = 0; dy < dst_h; dy++)
        {
            uint32_t sy = fy >> 16;
            fy += y_step;
            const uint32_t *src_row = (const uint32_t *)(src + sy * src_w * 4);
            uint32_t *dst_row = (uint32_t *)(dst + dy * dst_stride);
            uint32_t fx = 0;
            for(uint32_t dx = 0; dx < dst_w; dx++)
            {
                uint32_t sx = fx >> 16;
                fx += x_step;
                dst_row[dx] = src_row[sx];
            }
        }
        return;
    }

    /* Fast path: BGRA source, RGBA screen */
    if(pixel_fmt == PixelRedGreenBlueReserved8BitPerColor)
    {
        uint32_t fy = 0;
        for(uint32_t dy = 0; dy < dst_h; dy++)
        {
            uint32_t sy = fy >> 16;
            fy += y_step;
            const uint8_t *src_row = src + sy * src_w * 4;
            uint8_t *dst_row = dst + dy * dst_stride;
            uint32_t fx = 0;
            for(uint32_t dx = 0; dx < dst_w; dx++)
            {
                uint32_t sx = fx >> 16;
                fx += x_step;
                const uint8_t *sp = src_row + sx * 4;
                uint8_t *dp = dst_row + dx * 4;
                dp[0] = sp[2]; dp[1] = sp[1]; dp[2] = sp[0]; dp[3] = sp[3];
            }
        }
        return;
    }

    /* Slow path: BitMask format */
    int rm_shift = 0, gm_shift = 0, bm_shift = 0;
    if(bitmask->RedMask)   rm_shift = ctz32(bitmask->RedMask);
    if(bitmask->GreenMask) gm_shift = ctz32(bitmask->GreenMask);
    if(bitmask->BlueMask)  bm_shift = ctz32(bitmask->BlueMask);

    uint32_t fy = 0;
    for(uint32_t dy = 0; dy < dst_h; dy++)
    {
        uint32_t sy = fy >> 16;
        fy += y_step;
        const uint8_t *src_row = src + sy * src_w * 4;
        uint8_t *dst_row = dst + dy * dst_stride;
        uint32_t fx = 0;
        for(uint32_t dx = 0; dx < dst_w; dx++)
        {
            uint32_t sx = fx >> 16;
            fx += x_step;
            const uint8_t *sp = src_row + sx * 4;
            uint8_t *dp = dst_row + dx * 4;
            uint32_t pixel = ((uint32_t)sp[2] << rm_shift)
                           | ((uint32_t)sp[1] << gm_shift)
                           | ((uint32_t)sp[0] << bm_shift);
            dp[0] = pixel & 0xFF;
            dp[1] = (pixel >> 8) & 0xFF;
            dp[2] = (pixel >> 16) & 0xFF;
            dp[3] = (pixel >> 24) & 0xFF;
        }
    }
}


/* ================================================================
 * FRAME PACING - Multi-timer with fallback chain
 *
 * Priority: TSC (invariant) → HPET → PIT
 * Calibration: BS->Stall() reference with multi-sample median.
 * ================================================================ */

/* --- Timer type selection --- */

typedef enum {
    NBA_TIMER_TSC = 0,
    NBA_TIMER_HPET,
    NBA_TIMER_PIT,
    NBA_TIMER_NONE
} NBA_TIMER_TYPE;

static NBA_TIMER_TYPE timer_type = NBA_TIMER_NONE;
static uint64_t timer_ticks_per_us = 0;

/* --- TSC --- */

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    /* The memory clobber keeps TSC reads ordered around firmware Stall calls. */
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    return ((uint64_t)hi << 32) | lo;
}

static inline uint64_t rdtscp(void)
{
    uint32_t lo, hi, aux;
    __asm__ __volatile__("rdtscp" : "=a"(lo), "=d"(hi), "=c"(aux) : : "memory");
    return ((uint64_t)hi << 32) | lo;
}

static int tsc_supported(void)
{
    uint32_t eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    return (edx >> 4) & 1;  /* CPUID.1H:EDX bit 4 = TSC */
}

static int tsc_invariant(void)
{
    uint32_t eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000007));
    return (edx >> 8) & 1;  /* CPUID.80000007H:EDX bit 8 = Invariant TSC */
}

/* --- HPET --- */

#define HPET_BASE_ADDR  0xFED00000
#define HPET_GCAP_REG   0x00

typedef struct {
    volatile uint64_t *base;
    uint32_t           period_fs;
    uint32_t           ticks_per_us;
} HPET_STATE;

static HPET_STATE hpet;

static int hpet_detect(void)
{
    volatile uint64_t *base = (volatile uint64_t *)(uintptr_t)HPET_BASE_ADDR;

    uint64_t cap = base[HPET_GCAP_REG / 8];
    uint32_t period_fs = (uint32_t)(cap >> 32);

    if(period_fs == 0 || period_fs > 100000000)
        return 0;

    /* Check if clock is enabled (bit 1 of general config) */
    uint64_t cfg = base[0x10 / 8];
    if(cfg & 2)
    {
        /* Clock already enabled - can't safely use it (might interfere with OS) */
        return 0;
    }

    hpet.base = base;
    hpet.period_fs = period_fs;
    hpet.ticks_per_us = 1000000000UL / period_fs;
    if(hpet.ticks_per_us == 0) hpet.ticks_per_us = 1;

    return 1;
}

static inline uint64_t hpet_read(void)
{
    if(hpet.base == NULL) return 0;
    return hpet.base[HPET_GCAP_REG / 8 + 2];
}

/* --- PIT (8254) - x86 I/O port access --- */

#define PIT_CHANNEL0    0x40
#define PIT_COMMAND     0x43
#define PIT_FREQ        1193182

static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t val;
    __asm__ __volatile__("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static int pit_read_counter(uint16_t *out_val)
{
    /* Latch counter 0, then read low then high byte */
    outb(PIT_COMMAND, 0x00);
    uint8_t lo = inb(PIT_CHANNEL0);
    uint8_t hi = inb(PIT_CHANNEL0);
    *out_val = ((uint16_t)hi << 8) | lo;
    return 1;
}

/* --- Unified timer read --- */

static uint64_t pit_accumulator = 0;
static uint16_t pit_last_val = 0;

static inline uint64_t timer_read(void)
{
    switch(timer_type)
    {
        case NBA_TIMER_TSC:
            return rdtsc();
        case NBA_TIMER_HPET:
            return hpet_read();
        case NBA_TIMER_PIT:
        {
            /* PIT counts down at 1.193182 MHz; accumulate for monotonic reads */
            uint16_t val;
            pit_read_counter(&val);
            uint16_t prev = pit_last_val;
            pit_last_val = val;
            if(prev > val)
                pit_accumulator += (uint64_t)(prev - val);
            else if(val > prev)
                pit_accumulator += (uint64_t)(prev + (0xFFFF - val + 1));
            return pit_accumulator;
        }
        default:
            return 0;
    }
}

/* --- Calibration using BS->Stall reference --- */

static int
timer_calibrate(void)
{
    uint64_t samples[5];
    int valid = 0;


    for(int attempt = 0; attempt < 5; attempt++)
    {
        uint64_t t1 = timer_read();
        uefi_call_wrapper(BS->Stall, 1, 10000);  /* 10ms */
        uint64_t t2 = timer_read();
        uint64_t delta = t2 - t1;

        if(delta > 10)
        {
            samples[valid++] = delta / 10000;  /* ticks per us: delta over 10ms(=10000us) */
            if(valid >= 3) break;
        }
    }

    if(valid == 0)
    {
        return -1;
    }

    /* Sort and take median */
    for(int i = 0; i < valid - 1; i++)
        for(int j = i + 1; j < valid; j++)
            if(samples[j] < samples[i])
            {
                uint64_t tmp = samples[i];
                samples[i] = samples[j];
                samples[j] = tmp;
            }

    timer_ticks_per_us = samples[valid / 2];
    if(timer_ticks_per_us < 1) timer_ticks_per_us = 1;

    return 0;
}

/* --- Init timer with fallback chain --- */

static void timer_init(void)
{
    if(timer_type != NBA_TIMER_NONE)
        return;

    /* 1. Try invariant TSC */
    if(tsc_supported() && tsc_invariant())
    {
        timer_type = NBA_TIMER_TSC;
        if(timer_calibrate() == 0) return;
        timer_type = NBA_TIMER_NONE;
    }

    /* 2. Try HPET */
    if(hpet_detect())
    {
        timer_type = NBA_TIMER_HPET;
        if(timer_calibrate() == 0) return;
        timer_type = NBA_TIMER_NONE;
    }

    /* 3. Fallback: TSC even if not invariant */
    if(tsc_supported())
    {
        timer_type = NBA_TIMER_TSC;
        if(timer_calibrate() == 0) return;
        timer_type = NBA_TIMER_NONE;
    }

    /* 4. Try PIT (8254 timer chip) */
    {
        uint16_t before, after;
        pit_read_counter(&before);
        uefi_call_wrapper(BS->Stall, 1, 100000); /* 100ms */
        pit_read_counter(&after);

        /* PIT counts down; if it changed, PIT is accessible */
        if(before != after)
        {
            timer_type = NBA_TIMER_PIT;
            /* PIT ticks at 1.193182 MHz; ticks per 100ms = ~119318 */
            timer_ticks_per_us = 1193;
            return;
        }
    }

    /* 5. Last resort: use BS->Stall-only pacing */
    timer_type = NBA_TIMER_NONE;
    timer_ticks_per_us = 0;
}

/* --- Sleep helper --- */

static void timer_sleep_us(uint64_t us)
{
    if(us == 0) return;
    if(us > 200000) us = 200000;
    uefi_call_wrapper(BS->Stall, 1, (UINTN)us);
}

/* --- Compute ticks per frame --- */

static uint64_t ticks_per_frame(uint32_t target_fps)
{
    if(timer_ticks_per_us == 0)
        return 0;
    /* 1 frame = (1000000 / fps) us, times ticks per us */
    return (timer_ticks_per_us * 1000000) / target_fps;
}


/* ================================================================
 * EDID REFRESH RATE DETECTION
 * ================================================================ */

static uint32_t
parse_edidDTD_refresh(const uint8_t *dtd)
{
    uint32_t pclk = dtd[0] | ((uint32_t)dtd[1] << 8);
    if(pclk == 0) return 0;

    uint32_t h_active = dtd[2] | (((uint32_t)dtd[3] & 0x0F) << 8);
    uint32_t h_blanking = ((uint32_t)(dtd[3] >> 4) & 0x0F)
                        | (((uint32_t)dtd[9] & 0x0C) << 2);
    uint32_t v_active = dtd[4] | (((uint32_t)dtd[5] & 0x0F) << 8);
    uint32_t v_blanking = ((uint32_t)(dtd[5] >> 4) & 0x0F)
                        | (((uint32_t)dtd[9] & 0x02) << 2);

    uint32_t h_total = h_active + h_blanking + 1;
    uint32_t v_total = v_active + v_blanking + 1;

    if(h_total == 0 || v_total == 0) return 0;
    return (pclk * 10000) / (h_total * v_total);
}

static uint32_t
detect_refresh_rate(void)
{
    uint32_t rate = 0;

    EFI_EDID_ACTIVE_PROTOCOL *EdidActive = NULL;
    EFI_STATUS Status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gEfiEdidActiveProtocolGuid, NULL, (void**)&EdidActive
    );
    if(!EFI_ERROR(Status) && EdidActive && EdidActive->Edid && EdidActive->SizeOfEdid >= 128)
    {
        const uint8_t *edid = EdidActive->Edid;
        if(edid[0] == 0x00 && edid[1] == 0xFF)
        {
            for(int d = 0; d < 4; d++)
            {
                uint32_t off = 54 + d * 18;
                if(edid[off] == 0 && edid[off + 1] == 0) continue;
                uint32_t r = parse_edidDTD_refresh(edid + off);
                if(r > rate && r < 500) rate = r;
            }
        }
    }

    if(rate == 0)
    {
        EFI_EDID_DISCOVERED_PROTOCOL *EdidDisc = NULL;
        Status = uefi_call_wrapper(
            BS->LocateProtocol, 3,
            &gEfiEdidDiscoveredProtocolGuid, NULL, (void**)&EdidDisc
        );
        if(!EFI_ERROR(Status) && EdidDisc && EdidDisc->Edid && EdidDisc->SizeOfEdid >= 128)
        {
            const uint8_t *edid = EdidDisc->Edid;
            if(edid[0] == 0x00 && edid[1] == 0xFF)
            {
                for(int d = 0; d < 4; d++)
                {
                    uint32_t off = 54 + d * 18;
                    if(edid[off] == 0 && edid[off + 1] == 0) continue;
                    uint32_t r = parse_edidDTD_refresh(edid + off);
                    if(r > rate && r < 500) rate = r;
                }
            }
        }
    }

    return rate;
}


/* ================================================================
 * OBFUSCATION (for embedded blobs)
 * ================================================================ */

extern uint8_t _binary_splash_60_start[];
extern uint8_t _binary_splash_60_end[];

static const uint8_t obfuscation_key[32] = {
    0x4E, 0x65, 0x62, 0x75, 0x6C, 0x6F, 0x6E, 0x4F,
    0x53, 0x42, 0x6F, 0x6F, 0x74, 0x41, 0x6E, 0x69,
    0x6D, 0x4B, 0x65, 0x79, 0x32, 0x30, 0x32, 0x36,
    0x41, 0x45, 0x53, 0x32, 0x35, 0x36, 0x43, 0x42
};

static void
obfuscate_apply(uint8_t *data, uint32_t size)
{
    for(uint32_t i = 0; i < size; i++)
        data[i] ^= obfuscation_key[i & 31] ^ (uint8_t)(i * 0x97);
}


/* ================================================================
 * NBA CORE PLAYBACK ENGINE
 * ================================================================ */

static EFI_STATUS
play_nba_core(const uint8_t *blob, uint32_t blob_size, uint32_t target_fps)
{
    const NBA_HEADER *hdr = (const NBA_HEADER *)blob;

    const char *validation_reason = NULL;
    if(nba_validate(blob, (size_t)blob_size, &validation_reason) != NBA_SUCCESS)
        return EFI_LOAD_ERROR;

    EFI_STATUS Status;

    uint32_t img_w = hdr->width;
    uint32_t img_h = hdr->height;
    uint32_t raw_frame_size = img_w * img_h * 4;

    /* Get screen info */
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
    Status = uefi_call_wrapper(
        BS->LocateProtocol, 3,
        &gEfiGraphicsOutputProtocolGuid, NULL, (void**)&Gop
    );
    if(EFI_ERROR(Status) || Gop == NULL)
    {
        return EFI_UNSUPPORTED;
    }

    /*
     * Keep the firmware-selected GOP mode active for the entire animation.
     * Changing GOP modes here made the firmware/QEMU display path disagree
     * with the host capture surface: NBA reported rendered frames, but the
     * animation was not visible in the captured output.  The direct
     * framebuffer renderer below has an optimized 3:2 path for 1280x720
     * source frames on a 1920x1080 GOP, so no mode switch is needed.
     */

    uint32_t scr_w = Gop->Mode->Info->HorizontalResolution;
    uint32_t scr_h = Gop->Mode->Info->VerticalResolution;
    EFI_GRAPHICS_PIXEL_FORMAT pixel_fmt = Gop->Mode->Info->PixelFormat;

    /* Compute cover scale */
    uint32_t scale_x = ((uint32_t)scr_w << 16) / img_w;
    uint32_t scale_y = ((uint32_t)scr_h << 16) / img_h;
    uint32_t scale = (scale_x > scale_y) ? scale_x : scale_y;
    uint32_t dst_w = (img_w * scale) >> 16;
    uint32_t dst_h = (img_h * scale) >> 16;
    if(dst_w == 0) dst_w = 1;
    if(dst_h == 0) dst_h = 1;

    uint32_t dst_x = 0, dst_y = 0;
    if(dst_w <= scr_w) dst_x = (scr_w - dst_w) / 2;
    if(dst_h <= scr_h) dst_y = (scr_h - dst_h) / 2;

    uint32_t src_x = 0, src_y = 0;
    if(dst_w > scr_w) src_x = (dst_w - scr_w) / 2;
    if(dst_h > scr_h) src_y = (dst_h - scr_h) / 2;

    uint32_t blt_w = (dst_w > scr_w) ? scr_w : dst_w;
    uint32_t blt_h = (dst_h > scr_h) ? scr_h : dst_h;

    /* Calibrate timer (TSC → HPET → PIT fallback). Pace according to
     * the source FPS when it is below the display target; faster sources
     * are sampled evenly down to target_fps while every delta is decoded. */
    timer_init();
    uint32_t pace_fps = hdr->fps;
    if (pace_fps == 0 || pace_fps > target_fps)
        pace_fps = target_fps;
    uint64_t frame_interval = ticks_per_frame(pace_fps);
    Print(L"[NBA] timer: type=%u ticks/us=%u frame_ticks=%u\n",
          (UINT32)timer_type, (UINT32)timer_ticks_per_us,
          (UINT32)frame_interval);

    /* Allocate intermediate buffer (animation resolution) */
    uint8_t *anim_buf = AllocatePool(raw_frame_size);
    if(anim_buf == NULL)
    {
        return EFI_OUT_OF_RESOURCES;
    }
    SetMem(anim_buf, raw_frame_size, 0);

    /* Allocate scaled output buffer (use scaled dimensions, not screen) */
    uint32_t dst_buf_size = dst_w * dst_h * 4;
    uint8_t *dst_bgra = AllocatePool(dst_buf_size);
    if(dst_bgra == NULL)
    {
        FreePool(anim_buf);
        return EFI_OUT_OF_RESOURCES;
    }
    SetMem(dst_bgra, dst_buf_size, 0);

    /* Allocate rectangle decode buffer (max size = full frame) */
    uint8_t *rect_buf = AllocatePool(raw_frame_size);
    if(rect_buf == NULL)
    {
        FreePool(anim_buf);
        FreePool(dst_bgra);
        return EFI_OUT_OF_RESOURCES;
    }

    /* Validate index bounds */
    uint32_t index_size = hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    if(hdr->index_offset + index_size > blob_size)
    {
        FreePool(anim_buf);
        FreePool(dst_bgra);
        FreePool(rect_buf);
        return EFI_UNSUPPORTED;
    }

    const uint8_t *idx = blob + hdr->index_offset;

    /*
     * Horizontal bilinear coordinates depend only on image geometry. Build
     * this map once and reuse it for every rendered frame instead of
     * allocating and rebuilding it hundreds of times during playback.
     */
    typedef struct { uint32_t x0, x1, weight; } NBA_BILINEAR_X;
    NBA_BILINEAR_X *x_map = NULL;
    int use_bilinear_3to2 =
        (img_w & 1u) == 0 && (img_h & 1u) == 0 &&
        (uint64_t)dst_w * 2 == (uint64_t)img_w * 3 &&
        (uint64_t)dst_h * 2 == (uint64_t)img_h * 3 &&
        src_x == 0 && src_y == 0 &&
        blt_w == dst_w && blt_h == dst_h;
    if(use_bilinear_3to2)
    {
        x_map = AllocatePool((UINTN)blt_w * sizeof(NBA_BILINEAR_X));
        if(x_map != NULL)
        {
            const uint32_t map_step = (uint32_t)(((uint64_t)img_w << 16) / dst_w);
            const int64_t map_max = (int64_t)(img_w - 1u) << 16;
            int64_t map_fp = (int64_t)(((uint64_t)img_w << 15) / dst_w) - 32768;
            for(uint32_t col = 0; col < blt_w; col++, map_fp += map_step)
            {
                int64_t sx = map_fp;
                if(sx < 0) sx = 0;
                if(sx > map_max) sx = map_max;
                x_map[col].x0 = (uint32_t)(sx >> 16);
                x_map[col].x1 = (x_map[col].x0 + 1u < img_w) ? x_map[col].x0 + 1u : x_map[col].x0;
                x_map[col].weight = (uint32_t)sx & 0xffffu;
            }
        }
    }

    /* Rational frame selection avoids uneven integer-FPS truncation.
     * All frames are still decoded so dirty-rectangle deltas remain valid. */
    uint32_t render_accumulator = 0;

    Print(L"[NBA] playback loop started\n");
    /* ===== PLAYBACK LOOP ===== */
    uint64_t playback_start_ticks = timer_read();
    uint32_t rendered_frames = 0;
    uint64_t decode_ticks_total = 0;
    uint64_t render_ticks_total = 0;
    uint64_t dirty_pixels_total = 0;
    uint64_t decoded_rectangles_total = 0;
    uint64_t next_deadline = playback_start_ticks;

    for(uint32_t fi = 0; fi < hdr->frame_count; fi++)
    {
        const NBA_INDEX_ENTRY *entry = (const NBA_INDEX_ENTRY *)(idx + fi * NBA_INDEX_ENTRY_SIZE);

        /* Validate frame entry */
        if(entry->offset + entry->size > blob_size)
        {
            Print(L"[NBA] Frame %u extends beyond file (off=%u sz=%u)\n",
                  fi, entry->offset, entry->size);
            continue;
        }

        if(entry->rect_count > NBA_MAX_RECTS)
        {
            continue;
        }

        uint64_t decode_start_ticks = timer_read();
        const uint8_t *frame_data = blob + entry->offset;

        /* For keyframes, clear the animation buffer first */
        if(entry->frame_type == NBA_FRAME_KEYFRAME)
            SetMem(anim_buf, raw_frame_size, 0);

        /* Decode rectangle count (first 2 bytes of frame data) */
        if(entry->size < 2)
        {
            continue;
        }

        uint16_t rect_count;
        memcpy(&rect_count, frame_data, 2);

        if(rect_count > NBA_MAX_RECTS)
        {
            continue;
        }

        /* Validate rect_count matches index */
        if(rect_count != entry->rect_count)
        {
            Print(L"[NBA] Frame %u rect_count mismatch: idx=%u frame=%u\n",
                  fi, entry->rect_count, rect_count);
        }

        /* Decode each rectangle */
        uint32_t data_pos = 2;
        int decode_ok = 1;

        for(uint16_t r = 0; r < rect_count; r++)
        {
            /* Bounds check for rectangle header */
            if(data_pos + NBA_RECT_HEADER_SIZE > entry->size)
            {
                decode_ok = 0;
                break;
            }

            const NBA_RECT_HEADER *rh = (const NBA_RECT_HEADER *)(frame_data + data_pos);

            /* Validate rectangle */
            if(rh->x + rh->width > img_w || rh->y + rh->height > img_h)
            {
                Print(L"[NBA] Frame %u rect %u: exceeds image bounds (%u+%u>%u, %u+%u>%u)\n",
                      fi, r, rh->x, rh->width, img_w, rh->y, rh->height, img_h);
                decode_ok = 0;
                break;
            }

            uint32_t rect_data_offset = data_pos + NBA_RECT_HEADER_SIZE;
            if(rect_data_offset + rh->data_size > entry->size)
            {
                decode_ok = 0;
                break;
            }

            /* Decode rect pixels based on compression type */
            const uint8_t *src_data = frame_data + rect_data_offset;

            if(hdr->compression == NBA_COMP_DEFLATE)
            {
                /* DEFLATE: decompress raw BGRA pixel data */
                uint32_t raw_pixel_size = (uint32_t)rh->width * rh->height * 4;

                if(raw_pixel_size > raw_frame_size)
                {
                    Print(L"[NBA] Frame %u rect %u: decompressed size too large (%u)\n",
                          fi, r, raw_pixel_size);
                    decode_ok = 0;
                    break;
                }

                int decomp_len;

                /* Full-width rect: inflate directly into anim_buf (no copy needed) */
                if(rh->x == 0 && rh->width == img_w)
                {
                    uint32_t rect_off = (uint32_t)rh->y * img_w * 4;
                    decomp_len = nba_decode_deflate(
                        src_data, rh->data_size,
                        anim_buf + rect_off, raw_frame_size - rect_off
                    );
                }
                else
                {
                    /* Partial-width rect: inflate into rect_buf, copy row by row */
                    decomp_len = nba_decode_deflate(
                        src_data, rh->data_size,
                        rect_buf, raw_pixel_size
                    );

                    if(decomp_len >= 0)
                    {
                        for(uint16_t row = 0; row < rh->height; row++)
                        {
                            uint8_t *dst_row = anim_buf + ((uint32_t)(rh->y + row) * img_w + rh->x) * 4;
                            const uint8_t *src_row = rect_buf + (uint32_t)row * rh->width * 4;
                            memcpy(dst_row, src_row, (uint32_t)rh->width * 4);
                        }
                    }
                }

                if(decomp_len < 0 || (uint32_t)decomp_len != raw_pixel_size)
                {
                    Print(L"[NBA] Frame %u rect %u: DEFLATE decompress failed (err=%d, got %d, need %u)\n",
                          fi, r, nba_deflate_error_code, decomp_len, raw_pixel_size);
                    decode_ok = 0;
                    break;
                }
            }
            else
            {
                /* RLE decode directly into animation buffer at correct position */
                int ret = nba_decode_rle_rect(
                    src_data, rh->data_size,
                    anim_buf, raw_frame_size, img_w * 4,
                    rh->x, rh->y, rh->width, rh->height
                );

                if(ret != 0)
                {
                    decode_ok = 0;
                    break;
                }
            }

            dirty_pixels_total += (uint64_t)rh->width * rh->height;
            decoded_rectangles_total++;
            data_pos = rect_data_offset + rh->data_size;
        }

        decode_ticks_total += timer_read() - decode_start_ticks;
        if(!decode_ok)
            continue;

        /* Downsample only after decoding each source frame. This preserves
         * the full dirty-rectangle history while rendering at <= target FPS. */
        if (hdr->fps > target_fps && fi != 0) {
            render_accumulator += target_fps;
            if (render_accumulator < hdr->fps)
                continue;
            render_accumulator -= hdr->fps;
        }

        uint64_t render_start_ticks = timer_read();

        /*
         * Fast path for a native-size BGRA animation: the decoded frame is
         * already in the GOP's native pixel layout. Copy scanlines directly
         * into the linear framebuffer instead of running a per-pixel scaler
         * and the firmware's comparatively expensive GOP.Blt implementation.
         *
         * FrameBufferBase/FrameBufferSize are the GOP-defined linear
         * framebuffer mapping. Keep GOP.Blt as the compatibility fallback
         * for PixelBltOnly devices and for unusual GOP layouts.
         */
        int direct_framebuffer =
            Gop->Mode->FrameBufferBase != 0 &&
            Gop->Mode->Info->PixelFormat ==
                PixelBlueGreenRedReserved8BitPerColor &&
            Gop->Mode->Info->PixelsPerScanLine >= scr_w &&
            Gop->Mode->FrameBufferSize >=
                (UINT64)Gop->Mode->Info->PixelsPerScanLine * scr_h * 4;

        if(direct_framebuffer)
        {
            uint8_t *framebuffer =
                (uint8_t *)(uintptr_t)Gop->Mode->FrameBufferBase;
            uint32_t framebuffer_stride =
                Gop->Mode->Info->PixelsPerScanLine * 4;
            /*
             * High-quality 3:2 bilinear enlargement for 1280x720 source
             * frames on a 1920x1080 GOP. The old fast path duplicated
             * source pixels (2x horizontally and vertically), producing
             * visible jagged edges and broken-looking diagonal lines.
             *
             * NBA frames are lossless; preserve that decoded source and
             * interpolate only when the display is larger than the source.
             * Native-size playback below remains a byte-for-byte scanline
             * copy. This path prioritizes visual fidelity for user review.
             */
            if((img_w & 1u) == 0 && (img_h & 1u) == 0 &&
               (uint64_t)dst_w * 2 == (uint64_t)img_w * 3 &&
               (uint64_t)dst_h * 2 == (uint64_t)img_h * 3 &&
               src_x == 0 && src_y == 0 &&
               blt_w == dst_w && blt_h == dst_h)
            {
                if(fi == 0) Print(L"[NBA] renderer: high-quality 3:2 bilinear scaler\\n");
                /*
                 * Pixel-center bilinear coordinates advance by a constant
                 * 16.16 step. Compute each axis increment once; never divide
                 * inside the 2-million-pixel inner loop.
                 */
                const uint32_t x_step_fp = (uint32_t)(
                    ((uint64_t)img_w << 16) / dst_w
                );
                const uint32_t y_step_fp = (uint32_t)(
                    ((uint64_t)img_h << 16) / dst_h
                );
                const int64_t x_max_fp = (int64_t)(img_w - 1u) << 16;
                const int64_t y_max_fp = (int64_t)(img_h - 1u) << 16;
                int64_t y_fp = (int64_t)(
                    ((uint64_t)img_h << 15) / dst_h
                ) - 32768;

                for(uint32_t row = 0; row < blt_h; row++, y_fp += y_step_fp)
                {
                    int64_t sample_y = y_fp;
                    if(sample_y < 0) sample_y = 0;
                    if(sample_y > y_max_fp) sample_y = y_max_fp;
                    uint32_t y0 = (uint32_t)(sample_y >> 16);
                    uint32_t y1 = (y0 + 1u < img_h) ? y0 + 1u : y0;
                    uint32_t wy = (uint32_t)sample_y & 0xffffu;
                    uint32_t iy = 65536u - wy;
                    const uint32_t *src_row0 =
                        (const uint32_t *)(anim_buf + (UINTN)y0 * img_w * 4);
                    const uint32_t *src_row1 =
                        (const uint32_t *)(anim_buf + (UINTN)y1 * img_w * 4);
                    uint32_t *dst_row = (uint32_t *)(
                        framebuffer
                        + (UINTN)(dst_y + row) * framebuffer_stride
                        + (UINTN)dst_x * 4
                    );
                    int64_t x_fp = (int64_t)(
                        ((uint64_t)img_w << 15) / dst_w
                    ) - 32768;

                    for(uint32_t col = 0; col < blt_w; col++, x_fp += x_step_fp)
                    {
                        int64_t sample_x = x_fp;
                        uint32_t x0, x1, wx;
                        if(x_map != NULL)
                        {
                            x0 = x_map[col].x0;
                            x1 = x_map[col].x1;
                            wx = x_map[col].weight;
                        }
                        else
                        {
                            if(sample_x < 0) sample_x = 0;
                            if(sample_x > x_max_fp) sample_x = x_max_fp;
                            x0 = (uint32_t)(sample_x >> 16);
                            x1 = (x0 + 1u < img_w) ? x0 + 1u : x0;
                            wx = (uint32_t)sample_x & 0xffffu;
                        }
                        uint32_t ix = 65536u - wx;

                        uint32_t p00 = src_row0[x0];
                        uint32_t p10 = src_row0[x1];
                        uint32_t p01 = src_row1[x0];
                        uint32_t p11 = src_row1[x1];
                        uint32_t out = 0;

                        for(uint32_t shift = 0; shift < 32; shift += 8)
                        {
                            uint32_t c00 = (p00 >> shift) & 0xffu;
                            uint32_t c10 = (p10 >> shift) & 0xffu;
                            uint32_t c01 = (p01 >> shift) & 0xffu;
                            uint32_t c11 = (p11 >> shift) & 0xffu;
                            uint32_t top = nba_lerp_u8(c00, c10, wx);
                            uint32_t bottom = nba_lerp_u8(c01, c11, wx);
                            uint32_t value = nba_lerp_u8(top, bottom, wy);
                            out |= value << shift;
                        }
                        dst_row[col] = out;
                    }
                }
            }
            /*
             * Native-size frames need no scaling or per-pixel coordinate
             * arithmetic. Copy each contiguous BGRA scanline directly.
             */
            else if(img_w == dst_w && img_h == dst_h &&
                    src_x == 0 && src_y == 0 &&
                    blt_w == dst_w && blt_h == dst_h)
            {
                if(fi == 0) Print(L"[NBA] renderer: native scanline copy\n");
                for(uint32_t row = 0; row < blt_h; row++)
                {
                    const void *src_row =
                        anim_buf + (UINTN)row * img_w * 4;
                    void *dst_row =
                        framebuffer
                        + (UINTN)(dst_y + row) * framebuffer_stride
                        + (UINTN)dst_x * 4;
                    CopyMem(dst_row, src_row, (UINTN)blt_w * 4);
                }
            }
            else
            {
                if(fi == 0) Print(L"[NBA] renderer: generic direct framebuffer scaler\n");
                uint32_t x_step = (img_w << 16) / dst_w;
                uint32_t y_step = (img_h << 16) / dst_h;
                uint32_t fy = src_y << 16;

                for(uint32_t row = 0; row < blt_h; row++)
                {
                    uint32_t sy = fy >> 16;
                    fy += y_step;
                    const uint32_t *src_row =
                        (const uint32_t *)(anim_buf + (UINTN)sy * img_w * 4);
                    uint32_t *dst_row =
                        (uint32_t *)(framebuffer
                            + (UINTN)(dst_y + row) * framebuffer_stride
                            + (UINTN)dst_x * 4);
                    uint32_t fx = src_x << 16;

                    for(uint32_t col = 0; col < blt_w; col++)
                    {
                        dst_row[col] = src_row[fx >> 16];
                        fx += x_step;
                    }
                }
            }
        }
        else
        {
            /* Scale/convert once, then use linear framebuffer copies when
             * possible. This avoids GOP.Blt's per-pixel firmware overhead. */
            scale_and_convert(
                anim_buf, img_w, img_h,
                dst_bgra, dst_w, dst_h,
                dst_w * 4,
                pixel_fmt,
                &Gop->Mode->Info->PixelInformation
            );

            if(Gop->Mode->FrameBufferBase != 0 &&
               pixel_fmt != PixelBltOnly &&
               Gop->Mode->Info->PixelsPerScanLine >= scr_w &&
               Gop->Mode->FrameBufferSize >=
                   (UINT64)Gop->Mode->Info->PixelsPerScanLine * scr_h * 4)
            {
                uint8_t *framebuffer =
                    (uint8_t *)(uintptr_t)Gop->Mode->FrameBufferBase;
                uint32_t framebuffer_stride =
                    Gop->Mode->Info->PixelsPerScanLine * 4;
                for(uint32_t row = 0; row < blt_h; row++)
                    CopyMem(framebuffer + (UINTN)(dst_y + row) * framebuffer_stride
                                          + (UINTN)dst_x * 4,
                            dst_bgra + (UINTN)(src_y + row) * dst_w * 4
                                      + (UINTN)src_x * 4,
                            (UINTN)blt_w * 4);
            }
            else
            {
                uefi_call_wrapper(
                    Gop->Blt, 10,
                    Gop, dst_bgra, EfiBltBufferToVideo,
                    src_x, src_y, dst_x, dst_y, blt_w, blt_h, dst_w * 4
                );
            }
        }

        render_ticks_total += timer_read() - render_start_ticks;
        rendered_frames++;

        /*
         * Freeze after rendering the requested frame. The library owns
         * pause state; Nebuloader owns the UEFI wait. nba_play() can be
         * invoked by a Nebuloader event/callback while this loop waits.
         */
        if(nba_pause_checkpoint(fi))
        {
            while(nba_is_paused())
                timer_sleep_us(10000);

            /* Exclude paused time from frame pacing. */
            next_deadline = timer_read();
        }

        /* Frame pacing - absolute deadline */
        if(timer_ticks_per_us > 0)
        {
            uint64_t now = timer_read();
            if(frame_interval > 0 && now < next_deadline)
            {
                uint64_t slack = next_deadline - now;
                uint64_t slack_us = slack / timer_ticks_per_us;
                /* Use Stall only for the coarse portion. Firmware Stall can
                 * overshoot by a fraction of a millisecond, so reserve the
                 * final 500 us for a precise TSC spin to hold 60 FPS. */
                uint64_t max_frame_sleep_us = 1000000ULL / pace_fps;
                if(slack_us > max_frame_sleep_us)
                    slack_us = max_frame_sleep_us;
                if(slack_us > 1000)
                    timer_sleep_us(slack_us - 500);
                while(timer_read() < next_deadline)
                    __asm__ __volatile__("pause" : : : "memory");
            }
            next_deadline += frame_interval;
            /* Catch up if we fell behind */
            now = timer_read();
            if(now > next_deadline + frame_interval)
                next_deadline = now + frame_interval;
        }
        else
        {
            /* Stall-only fallback: sleep for full frame duration */
            timer_sleep_us(1000000 / target_fps);
        }

    }

    /* Report measured render throughput without printing inside the frame loop. */
    if (timer_ticks_per_us != 0) {
        uint64_t elapsed_ticks = timer_read() - playback_start_ticks;
        uint64_t elapsed_us = elapsed_ticks / timer_ticks_per_us;
        uint64_t measured_fps_x100 = elapsed_us
            ? ((uint64_t)rendered_frames * 100000000ULL) / elapsed_us : 0;
        Print(L"[NBA] rendered frames: %u\n", (UINT32)rendered_frames);
        Print(L"[NBA] measured average FPS x100: %u\n", (UINT32)measured_fps_x100);
        Print(L"[NBA] average decode us: %u\n",
              (UINT32)((decode_ticks_total / timer_ticks_per_us) / hdr->frame_count));
        Print(L"[NBA] average render us: %u\n",
              (UINT32)((render_ticks_total / timer_ticks_per_us) / rendered_frames));
        Print(L"[NBA] average dirty pixels per frame: %u\n",
              (UINT32)(dirty_pixels_total / rendered_frames));
        Print(L"[NBA] average rectangles per frame: %u\n",
              (UINT32)(decoded_rectangles_total / hdr->frame_count));
    }

    /* Keep the UEFI console clear: the boot display is animation-only. */

    if(x_map != NULL)
        FreePool(x_map);
    FreePool(rect_buf);
    FreePool(dst_bgra);
    FreePool(anim_buf);


    return EFI_SUCCESS;
}


/* ================================================================
 * DISK-BASED PLAYBACK
 * ================================================================ */

EFI_STATUS
NbaDisplayShow(
    EFI_FILE_PROTOCOL *Root
)
{
    EFI_STATUS Status;
    Print(L"[NBA] animation loading started\n");
    EFI_FILE_PROTOCOL *File = NULL;
    UINTN ReadSize;

    Status = open_file(Root, L"\\EFI\\NEBULON\\display\\logo_animation.nba", &File);
    if(EFI_ERROR(Status))
    {
        return Status;
    }

    /* Read header */
    uint8_t header_buf[NBA_HEADER_SIZE];
    ReadSize = NBA_HEADER_SIZE;
    Status = uefi_call_wrapper(File->Read, 3, File, &ReadSize, header_buf);
    if(EFI_ERROR(Status) || ReadSize != NBA_HEADER_SIZE)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_LOAD_ERROR;
    }

    const NBA_HEADER *hdr = (const NBA_HEADER *)header_buf;

    /* Validate magic and version */
    if(hdr->magic != NBA_MAGIC)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_LOAD_ERROR;
    }

    if(hdr->version_major != NBA_VERSION_MAJOR)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_UNSUPPORTED;
    }

    /*
     * Cross-check the on-disk file length before trusting total_size.
     * The signed NBA is exactly payload + trailing signature block.
     */
    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;
    UINTN info_size = 0;
    Status = uefi_call_wrapper(File->GetInfo, 4, File, &FileInfoGuid,
                               &info_size, NULL);
    if(Status != EFI_BUFFER_TOO_SMALL ||
       info_size < sizeof(EFI_FILE_INFO) ||
       info_size > NBA_FILE_INFO_MAX_SIZE)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_LOAD_ERROR;
    }

    EFI_FILE_INFO *file_info = AllocatePool(info_size);
    if(file_info == NULL)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_OUT_OF_RESOURCES;
    }

    Status = uefi_call_wrapper(File->GetInfo, 4, File, &FileInfoGuid,
                               &info_size, file_info);
    if(EFI_ERROR(Status))
    {
        FreePool(file_info);
        uefi_call_wrapper(File->Close, 1, File);
        return Status;
    }

    UINT64 file_size64 = file_info->FileSize;
    FreePool(file_info);

    if(file_size64 < NBA_HEADER_SIZE + NEB_VERIFY_SIG_BLOCK_SIZE ||
       file_size64 > NBA_MAX_FILE_SIZE ||
       (UINT64)hdr->total_size != file_size64 - NEB_VERIFY_SIG_BLOCK_SIZE)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_BAD_BUFFER_SIZE;
    }

    UINTN file_size = (UINTN)file_size64;
    uint8_t *blob = AllocatePool(file_size);
    if(blob == NULL)
    {
        uefi_call_wrapper(File->Close, 1, File);
        return EFI_OUT_OF_RESOURCES;
    }

    /* Copy header we already read */
    memcpy(blob, header_buf, NBA_HEADER_SIZE);

    /* Read rest of file */
    uefi_call_wrapper(File->SetPosition, 2, File, 0);
    ReadSize = file_size;
    Status = uefi_call_wrapper(File->Read, 3, File, &ReadSize, blob);

    uefi_call_wrapper(File->Close, 1, File);

    if(EFI_ERROR(Status) || ReadSize != file_size)
    {
        FreePool(blob);
        return EFI_LOAD_ERROR;
    }

    /*
     * Fail closed: the image must carry a valid NEB_SIG_BLOCK checked
     * against the embedded NBA_TRUSTED_PUBKEY - the exact check
     * nba-verify runs by default.  Unsigned, tampered or
     * foreign-key-signed animations are refused here, before a single
     * frame is decoded (same contract as .nbt in NbtOpenFromFile and
     * .ncfg in core/boot.c).
     */
    if(neb_verify_nba((const uint8_t *)blob, (size_t)ReadSize)
       != NEB_VERIFY_OK)
    {
        FreePool(blob);
        return EFI_SECURITY_VIOLATION;
    }

    Status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_NBA,
        neb_verify_security_version((const uint8_t *)blob, (size_t)ReadSize));
    if(EFI_ERROR(Status)) {
        FreePool(blob);
        return EFI_SECURITY_VIOLATION;
    }

    Print(L"[NBA] signature and TPM checks passed\n");

    /* Detect refresh rate and play */
    detect_refresh_rate();
    Print(L"[NBA] animation playback starting\n");


    Status = play_nba_core(blob, hdr->total_size, 60);
    Print(L"[NBA] animation playback finished\n");

    FreePool(blob);
    return Status;
}


/* ================================================================
 * EMBEDDED PLAYBACK
 * Weak fallbacks when splash_60.nba blob is absent at build time.
 * ================================================================ */

__attribute__((weak)) uint8_t _binary_splash_60_start[1] = {0};
__attribute__((weak)) uint8_t _binary_splash_60_end[1]   = {0};

EFI_STATUS
NbaDisplayEmbedded(void)
{
    uint8_t *blob = _binary_splash_60_start;
    uint32_t blob_size = (uint32_t)(_binary_splash_60_end - _binary_splash_60_start);
    const NBA_HEADER *hdr;

    if(!blob || blob_size < NBA_HEADER_SIZE + NEB_VERIFY_SIG_BLOCK_SIZE ||
       blob_size > NBA_MAX_FILE_SIZE)
    {
        return EFI_UNSUPPORTED;
    }

    /*
     * Fail closed: verify the embedded BYTES as they sit in the .efi,
     * BEFORE deobfuscation - the signature covers the final byte
     * form, so an embedded (obfuscated) splash is signed after
     * mknba --obfuscate.  Unsigned, tampered or foreign-key-signed
     * blobs are refused here, before playback (same contract as
     * NbaDisplayShow and the .nbt/.ncfg paths).
     */
    if(neb_verify_nba((const uint8_t *)blob, (size_t)blob_size)
       != NEB_VERIFY_OK)
    {
        return EFI_SECURITY_VIOLATION;
    }

    EFI_STATUS rollback_status = NebTpmEnforceSecurityVersion(
        NEB_TPM_ARTIFACT_NBA,
        neb_verify_security_version((const uint8_t *)blob, (size_t)blob_size));
    if(EFI_ERROR(rollback_status))
        return EFI_SECURITY_VIOLATION;

    /* The embedded header is obfuscated; verify bytes first, then decode it. */
    obfuscate_apply(blob, blob_size);
    hdr = (const NBA_HEADER *)blob;
    if(hdr->magic != NBA_MAGIC ||
       hdr->total_size < NBA_HEADER_SIZE ||
       hdr->total_size != blob_size - NEB_VERIFY_SIG_BLOCK_SIZE)
    {
        return EFI_LOAD_ERROR;
    }

    return play_nba_core(blob, hdr->total_size, 60);
}
