/*
 * nba_display.c - Stage-1 UEFI boot animation renderer.
 *
 * Linked only into BOOTX64.EFI. The signed, currently-unencrypted NBA
 * payload is embedded as read-only data and displayed before Stage-2.
 */
#include <efi.h>
#include <efilib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "nba.h"
#include "nba_manifest.h"
#include "nba_display.h"
#include "neb_verify.h"
#include "neb_tpm.h"

extern void neb_serial_puts(const char *message);
extern void neb_serial_puthex64(uint64_t value);

#define NBA_MAX_FILE_SIZE (512U * 1024U * 1024U)

/* Copy framebuffer spans with explicit qword streaming. GOP
 * framebuffer mappings are commonly write-combined; REP MOVSQ avoids the
 * byte-granular firmware CopyMem path while preserving every source pixel
 * exactly. The x86_64 UEFI ABI guarantees DF=0 on entry to C code, so avoid
 * executing CLD for every dirty-rectangle scanline. */
static inline void
nba_memory_copy(void *destination, const void *source, uint32_t bytes)
{
    uint64_t *dst = (uint64_t *)destination;
    const uint64_t *src = (const uint64_t *)source;
    uint32_t qwords = bytes / sizeof(uint64_t);
    uint32_t tail = bytes % sizeof(uint64_t);

    __asm__ __volatile__(
        "rep movsq"
        : "+D"(dst), "+S"(src), "+c"(qwords)
        :
        : "memory");

    if (tail != 0) {
        uint8_t *dst_tail = (uint8_t *)dst;
        const uint8_t *src_tail = (const uint8_t *)src;
        for (uint32_t i = 0; i < tail; ++i)
            dst_tail[i] = src_tail[i];
    }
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
static EFI_EVENT nba_frame_timer_event = NULL;
static uint64_t nba_wait_requested_ticks = 0;
static uint64_t nba_wait_actual_ticks = 0;
static uint64_t nba_wait_calls = 0;
static uint64_t nba_stall_requested_ticks = 0;
static uint64_t nba_stall_actual_ticks = 0;
static uint64_t nba_stall_calls = 0;
/* Q16 ratio of observed HPET-measured Stall duration to its request. */
static uint64_t stall_scale_q16 = 65536ULL;
static uint64_t nba_startup_ticks = 0;

/* --- TSC --- */

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    /* Match the lightweight timestamp path used by the earlier 57+ FPS
     * renderer. The compiler memory clobber keeps C memory operations from
     * crossing the sample without adding two serializing fences per read. */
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
    uint64_t           original_config;
    int                enabled_by_us;
} HPET_STATE;

static HPET_STATE hpet;

/* HPET register offsets: capabilities 0x000, configuration 0x010,
 * main counter 0x0F0.  The old counter offset (0x020) was the interrupt
 * status register, not a clock. */
static inline uint64_t hpet_read(void)
{
    if(hpet.base == NULL) return 0;
    return hpet.base[0x0F0 / 8];
}

static int hpet_detect(void)
{
    volatile uint64_t *base =
        (volatile uint64_t *)(uintptr_t)HPET_BASE_ADDR;
    uint64_t cap = base[HPET_GCAP_REG / 8];
    uint32_t period_fs = (uint32_t)(cap >> 32);

    if(period_fs == 0 || period_fs > 100000000)
        return 0;

    uint64_t cfg = base[0x10 / 8];
    hpet.base = base;
    hpet.period_fs = period_fs;
    hpet.ticks_per_us = 1000000000ULL / period_fs;
    hpet.original_config = cfg;
    hpet.enabled_by_us = 0;

    if(hpet.ticks_per_us == 0) {
        hpet.base = NULL;
        return 0;
    }

    /* General Configuration bit 0 is ENABLE_CNF. Bit 1 selects legacy
     * replacement routing; it does not mean that the HPET is enabled. */
    if((cfg & 1ULL) == 0) {
        base[0x0F0 / 8] = 0;
        base[0x10 / 8] = cfg | 1ULL;
        hpet.enabled_by_us = 1;
    }

    /* Verify that the main counter really advances before selecting it. */
    uint64_t before = hpet_read();
    int advancing = 0;
    for(uint32_t i = 0; i < 1000000U; ++i) {
        if(hpet_read() != before) {
            advancing = 1;
            break;
        }
        __asm__ __volatile__("pause" : : : "memory");
    }

    if(!advancing) {
        if(hpet.enabled_by_us)
            base[0x10 / 8] = hpet.original_config;
        hpet.base = NULL;
        hpet.enabled_by_us = 0;
        return 0;
    }

    return 1;
}

static void hpet_restore(void)
{
    if(hpet.base != NULL && hpet.enabled_by_us) {
        /* Restore the firmware's original enable/routing state. */
        hpet.base[0x10 / 8] = hpet.original_config;
    }
    hpet.base = NULL;
    hpet.enabled_by_us = 0;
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
                pit_accumulator += (uint64_t)(prev - val) * 1000ULL;
            else if(val > prev)
                pit_accumulator += (uint64_t)(prev + (0xFFFF - val + 1)) * 1000ULL;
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
        uefi_call_wrapper(BS->Stall, 1, 10000);  /* 10ms reference window */
        uint64_t t2 = timer_read();
        uint64_t delta = t2 - t1;

        /* Median-of-three short reference samples avoid the calibration
         * overhead of long firmware stalls while rejecting isolated jitter. */
        if(delta > 10)
        {
            samples[valid++] = delta / 10000;  /* calibrated timer ticks/us */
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

    /* HPET is the independent calibration reference.  Prefer invariant
     * TSC for the hot-path clock reads: RDTSC avoids repeated MMIO reads
     * while HPET remains available as the calibration/fallback source. */
    if(hpet_detect()) {
        uint64_t ratios[3];
        for(int i = 0; i < 3; ++i) {
            uint64_t before = hpet_read();
            uefi_call_wrapper(BS->Stall, 1, 10000);
            uint64_t elapsed = hpet_read() - before;
            uint64_t actual_us = elapsed / hpet.ticks_per_us;
            ratios[i] = (actual_us * 65536ULL) / 10000ULL;
        }
        for(int i = 0; i < 2; ++i)
            for(int j = i + 1; j < 3; ++j)
                if(ratios[j] < ratios[i]) {
                    uint64_t tmp = ratios[i];
                    ratios[i] = ratios[j];
                    ratios[j] = tmp;
                }
        if(ratios[1] >= 65536ULL && ratios[1] <= 8ULL * 65536ULL)
            stall_scale_q16 = ratios[1];

        if(tsc_supported()) {
            uint64_t rates[3];
            int valid_rates = 0;
            for(int i = 0; i < 3; ++i) {
                uint64_t hpet_before = hpet_read();
                uint64_t tsc_before = rdtsc();
                uefi_call_wrapper(BS->Stall, 1, 10000);
                uint64_t tsc_elapsed = rdtsc() - tsc_before;
                uint64_t hpet_elapsed = hpet_read() - hpet_before;
                if(hpet_elapsed != 0 && tsc_elapsed != 0) {
                    uint64_t rate = (tsc_elapsed * hpet.ticks_per_us) /
                                    hpet_elapsed;
                    if(rate != 0)
                        rates[valid_rates++] = rate;
                }
            }
            for(int i = 0; i < valid_rates - 1; ++i)
                for(int j = i + 1; j < valid_rates; ++j)
                    if(rates[j] < rates[i]) {
                        uint64_t tmp = rates[i];
                        rates[i] = rates[j];
                        rates[j] = tmp;
                    }
            if(valid_rates == 3 && rates[1] != 0 &&
               (rates[2] - rates[0]) <= (rates[1] / 100ULL)) {
                timer_type = NBA_TIMER_TSC;
                timer_ticks_per_us = rates[1];
                if(tsc_invariant())
                    neb_serial_puts("[NBA] timer source invariant TSC (HPET calibrated)\\n");
                else
                    neb_serial_puts("[NBA] timer source stable TSC (HPET calibrated)\\n");
                neb_serial_puts("[NBA] TSC ticks per us ");
                neb_serial_puthex64(timer_ticks_per_us);
                neb_serial_puts("\\n");
            }
        }

        if(timer_type != NBA_TIMER_TSC) {
            timer_type = NBA_TIMER_HPET;
            timer_ticks_per_us = hpet.ticks_per_us;
            neb_serial_puts("[NBA] timer source HPET\\n");
            neb_serial_puts("[NBA] HPET ticks per us ");
            neb_serial_puthex64(timer_ticks_per_us);
            neb_serial_puts("\\n");
        }
        neb_serial_puts("[NBA] HPET period fs ");
        neb_serial_puthex64(hpet.period_fs);
        neb_serial_puts("\\n[NBA] measured Stall scale Q16 ");
        neb_serial_puthex64(stall_scale_q16);
        neb_serial_puts("\\n");
        return;
    }
    neb_serial_puts("[NBA] HPET unavailable; using calibrated fallback timer\\n");

    /* 2. Try invariant TSC. The legacy fallback calibration is retained
     * for platforms without an accessible HPET. */
    if(tsc_supported() && tsc_invariant()) {
        timer_type = NBA_TIMER_TSC;
        if(timer_calibrate() == 0) return;
        timer_type = NBA_TIMER_NONE;
    }

    /* 3. Fallback: TSC even if not invariant */
    if(tsc_supported()) {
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
        if(before != after) {
            timer_type = NBA_TIMER_PIT;
            timer_ticks_per_us = 1193;
            return;
        }
    }

    /* 5. Last resort: use BS->Stall-only pacing */
    timer_type = NBA_TIMER_NONE;
    timer_ticks_per_us = 0;
}

/* --- Sleep helper --- */

static void timer_sleep_us(uint64_t us);

static void timer_wait_event_us(uint64_t us)
{
    if(us == 0) return;
    uint64_t wait_start_ticks = timer_read();
    nba_wait_requested_ticks += us * timer_ticks_per_us;
    nba_wait_calls++;
    if(us > 200000) us = 200000;

    /* A UEFI timer event yields the vCPU while waiting. Account for elapsed
     * time on every path so pacing can compensate for firmware/host wakeup
     * overshoot instead of blindly using a fixed spin guard. */
    if(nba_frame_timer_event == NULL)
    {
        EFI_STATUS status = uefi_call_wrapper(
            BS->CreateEvent, 5, EVT_TIMER, TPL_CALLBACK,
            NULL, NULL, &nba_frame_timer_event
        );
        if(EFI_ERROR(status) || nba_frame_timer_event == NULL)
        {
            timer_sleep_us(us);
            nba_wait_actual_ticks += timer_read() - wait_start_ticks;
            return;
        }
    }

    EFI_STATUS status = uefi_call_wrapper(
        BS->SetTimer, 3, nba_frame_timer_event, TimerRelative, us * 10ULL
    );
    if(EFI_ERROR(status))
    {
        timer_sleep_us(us);
        nba_wait_actual_ticks += timer_read() - wait_start_ticks;
        return;
    }

    UINTN event_index = 0;
    status = uefi_call_wrapper(
        BS->WaitForEvent, 3, 1, &nba_frame_timer_event, &event_index
    );
    if(EFI_ERROR(status))
        timer_sleep_us(us);
    nba_wait_actual_ticks += timer_read() - wait_start_ticks;
}

/* --- Sleep helper ---
 * Keep the firmware Stall request unmodified. Adaptive compensation
 * amplified scheduler jitter in QEMU and reduced measured throughput.
 * The absolute TSC deadline below provides the final precision wait. */
static void timer_sleep_us(uint64_t us)
{
    if(us == 0) return;
    if(us > 200000) us = 200000;

    /* Convert desired wall time into a firmware Stall request using the
     * independently measured overshoot ratio. The absolute HPET deadline
     * and final short spin still enforce the exact frame timeline. */
    uint64_t requested_us = us;
    if(hpet.base != NULL && stall_scale_q16 > 65536ULL) {
        requested_us = (us * 65536ULL) / stall_scale_q16;
        if(requested_us == 0) requested_us = 1;
    }

    /* Long OVMF Stall calls are prone to host-scheduler overshoot under TCG.
     * Cap the predicted *actual* stall, not merely the firmware request.
     * HPET deadline polling accounts for the remaining interval without
     * changing rendered frames. */
    if(hpet.base != NULL) {
        uint64_t max_request_us = (1000ULL * 65536ULL) / stall_scale_q16;
        if(max_request_us == 0) max_request_us = 1;
        if(requested_us > max_request_us)
            requested_us = max_request_us;
    }

    uint64_t stall_start_ticks = timer_read();
    nba_stall_requested_ticks += requested_us * timer_ticks_per_us;
    nba_stall_calls++;
    uefi_call_wrapper(BS->Stall, 1, (UINTN)requested_us);
    uint64_t actual_ticks = timer_read() - stall_start_ticks;
    nba_stall_actual_ticks += actual_ticks;

    /* Stall latency varies with QEMU host scheduling and is not a fixed
     * multiplier. Track the observed ratio online using the independent
     * HPET clock. Increase quickly after an oversleep; decay slowly when
     * subsequent calls are shorter. The final absolute deadline spin remains
     * authoritative, so under-sleep cannot drop or advance a frame. */
    if(hpet.base != NULL && requested_us >= 100ULL) {
        uint64_t actual_us = actual_ticks / timer_ticks_per_us;
        uint64_t observed_q16 = (actual_us * 65536ULL) / requested_us;
        if(observed_q16 >= 65536ULL && observed_q16 <= 8ULL * 65536ULL) {
            if(observed_q16 > stall_scale_q16) {
                stall_scale_q16 = (stall_scale_q16 + observed_q16) / 2ULL;
            } else {
                stall_scale_q16 =
                    (stall_scale_q16 * 7ULL + observed_q16) / 8ULL;
                if(stall_scale_q16 < 65536ULL)
                    stall_scale_q16 = 65536ULL;
            }
        }
    }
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
 * NBA CORE PLAYBACK ENGINE
 * ================================================================ */

/* Low-overhead streaming diagnostics: distinguish cache reuse from actual
 * storage reads so performance changes are based on measured I/O behavior. */
static uint64_t nba_cache_hits;
static uint64_t nba_cache_fills;
static uint64_t nba_cache_bytes_read;
static uint64_t nba_direct_reads;
static uint64_t nba_direct_bytes_read;

static EFI_STATUS
nba_read_frame_payload(EFI_FILE_PROTOCOL *file,
                       const NBA_INDEX_ENTRY *entry,
                       uint8_t *buffer, size_t capacity,
                       uint64_t *stream_position)
{
    EFI_STATUS status;
    UINTN done = 0;

    if (file == NULL || entry == NULL || buffer == NULL ||
        stream_position == NULL || entry->size == 0 ||
        entry->size > capacity)
        return EFI_BAD_BUFFER_SIZE;

    if (*stream_position != entry->offset) {
        status = uefi_call_wrapper(file->SetPosition, 2, file,
                                   (UINT64)entry->offset);
        if (EFI_ERROR(status))
            return status;
    }

    while (done < entry->size) {
        UINTN amount = (UINTN)entry->size - done;
        status = uefi_call_wrapper(file->Read, 3, file, &amount,
                                   buffer + done);
        if (EFI_ERROR(status) || amount == 0)
            return EFI_DEVICE_ERROR;
        done += amount;
    }
    *stream_position = (uint64_t)entry->offset + entry->size;
    return EFI_SUCCESS;
}

static EFI_STATUS
nba_read_cache_window(EFI_FILE_PROTOCOL *file, uint64_t offset,
                      size_t length, uint8_t *buffer,
                      uint64_t *stream_position)
{
    EFI_STATUS status;
    UINTN done = 0;

    if (file == NULL || buffer == NULL || stream_position == NULL ||
        length == 0)
        return EFI_INVALID_PARAMETER;
    if (*stream_position != offset) {
        status = uefi_call_wrapper(file->SetPosition, 2, file,
                                   (UINT64)offset);
        if (EFI_ERROR(status))
            return status;
    }
    while (done < length) {
        UINTN amount = (UINTN)(length - done);
        status = uefi_call_wrapper(file->Read, 3, file, &amount,
                                   buffer + done);
        if (EFI_ERROR(status) || amount == 0)
            return EFI_DEVICE_ERROR;
        done += amount;
    }
    *stream_position = offset + length;
    return EFI_SUCCESS;
}

static EFI_STATUS
nba_get_frame_data(EFI_FILE_PROTOCOL *file,
                   const NBA_INDEX_ENTRY *entry, size_t image_size,
                   uint8_t *cache, size_t cache_capacity,
                   uint64_t *cache_start, size_t *cache_valid,
                   uint64_t *stream_position,
                   uint8_t *scratch, size_t scratch_capacity,
                   size_t window_limit,
                   const uint8_t **frame_data)
{
    uint64_t frame_end;

    if (file == NULL || entry == NULL || cache == NULL ||
        cache_start == NULL || cache_valid == NULL ||
        stream_position == NULL || frame_data == NULL)
        return EFI_INVALID_PARAMETER;
    frame_end = (uint64_t)entry->offset + entry->size;
    if (frame_end > image_size || entry->size == 0)
        return EFI_BAD_BUFFER_SIZE;

    if (entry->size > cache_capacity) {
        nba_direct_reads++;
        nba_direct_bytes_read += entry->size;
        EFI_STATUS status = nba_read_frame_payload(
            file, entry, scratch, scratch_capacity, stream_position);
        if (EFI_ERROR(status))
            return status;
        *frame_data = scratch;
        return EFI_SUCCESS;
    }

    if (*cache_valid != 0 &&
        (uint64_t)entry->offset >= *cache_start &&
        frame_end <= *cache_start + *cache_valid) {
        nba_cache_hits++;
        *frame_data = cache + ((size_t)entry->offset - (size_t)*cache_start);
        return EFI_SUCCESS;
    }

    /* The caller may cap a fill to the exact first-frame payload.
     * This gets the first authenticated frame visible without reading an
     * entire cache window. Later fills use the bounded streaming window. */
    size_t window_size = window_limit;
    if (window_size == 0 || window_size > cache_capacity)
        window_size = cache_capacity;
    if (window_size > image_size - (size_t)entry->offset)
        window_size = image_size - (size_t)entry->offset;
    if (window_size < entry->size)
        return EFI_BAD_BUFFER_SIZE;

    nba_cache_fills++;
    nba_cache_bytes_read += window_size;
    EFI_STATUS status = nba_read_cache_window(
        file, entry->offset, window_size, cache, stream_position);
    if (EFI_ERROR(status))
        return status;
    *cache_start = entry->offset;
    *cache_valid = window_size;
    *frame_data = cache;
    return EFI_SUCCESS;
}


/*
 * Double-buffered UEFI file prefetch. ReadEx is used only when the current
 * cache window is still being consumed; the spare buffer is never exposed to
 * the decoder until the I/O token has completed. Unsupported firmware keeps
 * the existing synchronous path.
 */
typedef struct {
    EFI_EVENT event;
    EFI_FILE_IO_TOKEN token;
    uint64_t offset;
    size_t size;
    int pending;
} NBA_ASYNC_CACHE_READ;

static EFI_STATUS
nba_async_cache_start(EFI_FILE_PROTOCOL *file, uint64_t offset,
                      size_t image_size, size_t window_size,
                      uint8_t *buffer, NBA_ASYNC_CACHE_READ *async,
                      uint64_t *stream_position)
{
    if (file == NULL || buffer == NULL || async == NULL ||
        stream_position == NULL || window_size == 0 ||
        offset >= image_size || async->pending)
        return EFI_INVALID_PARAMETER;
    if (file->Revision < EFI_FILE_PROTOCOL_REVISION2 ||
        file->ReadEx == NULL)
        return EFI_UNSUPPORTED;

    size_t length = window_size;
    if (length > image_size - (size_t)offset)
        length = image_size - (size_t)offset;
    if (length == 0)
        return EFI_END_OF_FILE;

    if (async->event == NULL) {
        EFI_STATUS event_status = uefi_call_wrapper(
            BS->CreateEvent, 5, 0, TPL_APPLICATION,
            NULL, NULL, &async->event);
        if (EFI_ERROR(event_status) || async->event == NULL)
            return EFI_UNSUPPORTED;
    }

    EFI_STATUS status = uefi_call_wrapper(
        file->SetPosition, 2, file, (UINT64)offset);
    *stream_position = UINT64_MAX;
    if (EFI_ERROR(status)) {
        (void)uefi_call_wrapper(BS->CloseEvent, 1, async->event);
        async->event = NULL;
        return status;
    }

    async->token.Event = async->event;
    async->token.Status = EFI_NOT_READY;
    async->token.BufferSize = (UINTN)length;
    async->token.Buffer = buffer;
    status = uefi_call_wrapper(file->ReadEx, 2, file, &async->token);
    if (EFI_ERROR(status)) {
        async->token.Event = NULL;
        *stream_position = UINT64_MAX;
        (void)uefi_call_wrapper(BS->CloseEvent, 1, async->event);
        async->event = NULL;
        return status;
    }

    async->offset = offset;
    async->size = length;
    async->pending = 1;
    *stream_position = UINT64_MAX;
    return EFI_SUCCESS;
}

static EFI_STATUS
nba_async_cache_finish(NBA_ASYNC_CACHE_READ *async,
                       uint64_t *stream_position)
{
    if (async == NULL || stream_position == NULL || !async->pending ||
        async->event == NULL)
        return EFI_NOT_READY;

    UINTN event_index = 0;
    EFI_STATUS status = uefi_call_wrapper(
        BS->WaitForEvent, 3, 1, &async->event, &event_index);
    if (EFI_ERROR(status)) {
        /*
         * Do not release or reuse the spare buffer while firmware may still
         * be writing it. A failed event wait falls back to the token's
         * completion status before ownership is returned to the caller.
         */
        while (async->token.Status == EFI_NOT_READY)
            __asm__ __volatile__("pause" : : : "memory");
        status = async->token.Status;
    }
    if (!EFI_ERROR(status) &&
        async->token.BufferSize != (UINTN)async->size)
        status = EFI_DEVICE_ERROR;

    if (EFI_ERROR(status))
        *stream_position = UINT64_MAX;
    else
        *stream_position = async->offset + async->size;

    async->pending = 0;
    async->token.Event = NULL;
    (void)uefi_call_wrapper(BS->CloseEvent, 1, async->event);
    async->event = NULL;
    return status;
}


static EFI_STATUS
play_nba_core(const uint8_t *blob, uint32_t blob_size, size_t prefix_size,
              uint32_t target_fps, const uint8_t *manifest,
              size_t manifest_size, EFI_FILE_PROTOCOL *stream_file,
              uint8_t *frame_buffer, size_t frame_buffer_size,
              uint8_t *cache_buffer, size_t cache_buffer_size,
              uint8_t *cache_prefetch_buffer, size_t cache_window_size)
{
    const NBA_HEADER *hdr = (const NBA_HEADER *)blob;

    const char *validation_reason = NULL;
    /* Legacy files are fully validated in memory. The streaming path first
     * authenticates the compact header/index, then hashes each frame before
     * the decoder sees it. */
    if (manifest == NULL &&
        nba_validate(blob, (size_t)blob_size, &validation_reason) != NBA_SUCCESS)
        return EFI_LOAD_ERROR;
    if (stream_file != NULL &&
        (manifest == NULL || frame_buffer == NULL || frame_buffer_size == 0 ||
         cache_buffer == NULL || cache_buffer_size == 0))
        return EFI_INVALID_PARAMETER;

    EFI_STATUS Status;
    EFI_STATUS playback_status = EFI_SUCCESS;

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
    int direct_framebuffer =
        Gop->Mode->FrameBufferBase != 0 &&
        pixel_fmt == PixelBlueGreenRedReserved8BitPerColor &&
        Gop->Mode->Info->PixelsPerScanLine >= scr_w &&
        Gop->Mode->FrameBufferSize >=
            (UINT64)Gop->Mode->Info->PixelsPerScanLine * scr_h * 4;

    /* The authenticated prefix contains every index entry. */
    size_t index_size = (size_t)hdr->frame_count * NBA_INDEX_ENTRY_SIZE;
    if (hdr->index_offset > prefix_size ||
        index_size > prefix_size - hdr->index_offset)
        return EFI_UNSUPPORTED;
    const uint8_t *idx = blob + hdr->index_offset;
    const NBA_INDEX_ENTRY *index_entries =
        (const NBA_INDEX_ENTRY *)idx;
    int first_frame_keyframe =
        index_entries[0].frame_type == NBA_FRAME_KEYFRAME;

    /*
     * Native-resolution presentation only: never resample NBA frames.
     * Center smaller sources; center-crop only when the GOP is smaller.
     * A 2560x1440 GOP therefore displays a 2K source pixel-for-pixel.
     */
    uint32_t dst_w = img_w;
    uint32_t dst_h = img_h;
    uint32_t dst_x = scr_w > img_w ? (scr_w - img_w) / 2u : 0u;
    uint32_t dst_y = scr_h > img_h ? (scr_h - img_h) / 2u : 0u;
    uint32_t src_x = img_w > scr_w ? (img_w - scr_w) / 2u : 0u;
    uint32_t src_y = img_h > scr_h ? (img_h - scr_h) / 2u : 0u;
    uint32_t blt_w = img_w < scr_w ? img_w : scr_w;
    uint32_t blt_h = img_h < scr_h ? img_h : scr_h;

    /* Calibrate timer (TSC → HPET → PIT fallback). Pace according to
     * the source FPS when it is below the display target; faster sources
     * are sampled evenly down to target_fps while every delta is decoded. */
    /* Timer was calibrated once by NbaDisplayFromFile before asset I/O. */
    nba_stall_requested_ticks = 0;
    nba_stall_actual_ticks = 0;
    nba_stall_calls = 0;
    nba_wait_requested_ticks = 0;
    nba_wait_actual_ticks = 0;
    nba_wait_calls = 0;
    uint32_t pace_fps = hdr->fps;
    if (pace_fps == 0 || pace_fps > target_fps)
        pace_fps = target_fps;
    uint64_t frame_interval = ticks_per_frame(pace_fps);

    /* Allocate intermediate buffer (animation resolution) */
    uint8_t *anim_buf = AllocatePool(raw_frame_size);
    if(anim_buf == NULL)
        return EFI_OUT_OF_RESOURCES;
    /* A keyframe resets the canvas before decoding. Avoid an unnecessary
     * full-buffer clear here when frame zero is already a keyframe. */
    if (!first_frame_keyframe)
        SetMem(anim_buf, raw_frame_size, 0);

    /* Keep the fallback conversion buffer, but do not clear it on the direct
     * framebuffer path where it is never read. */
    uint32_t dst_buf_size = dst_w * dst_h * 4;
    uint8_t *dst_bgra = AllocatePool(dst_buf_size);
    if(dst_bgra == NULL)
    {
        FreePool(anim_buf);
        return EFI_OUT_OF_RESOURCES;
    }
    if (!direct_framebuffer)
        SetMem(dst_bgra, dst_buf_size, 0);

    /* Allocate rectangle decode buffer (max size = full frame) */
    uint8_t *rect_buf = AllocatePool(raw_frame_size);
    if(rect_buf == NULL)
    {
        FreePool(anim_buf);
        FreePool(dst_bgra);
        return EFI_OUT_OF_RESOURCES;
    }

    /* One packed [min_x,max_x) dirty span per source scanline.
     * Merging spans after decode cuts thousands of tiny framebuffer writes
     * down to at most one exact-content-preserving copy per row. */
    uint64_t *row_bounds = AllocatePool((UINTN)img_h * sizeof(uint64_t));
    if(row_bounds == NULL)
    {
        FreePool(anim_buf);
        FreePool(dst_bgra);
        FreePool(rect_buf);
        return EFI_OUT_OF_RESOURCES;
    }

    nba_cache_hits = 0;
    nba_cache_fills = 0;
    nba_cache_bytes_read = 0;
    nba_direct_reads = 0;
    nba_direct_bytes_read = 0;
    uint64_t stream_position = prefix_size;
    uint64_t cache_start = 0;
    size_t cache_valid = 0;
    uint8_t *active_cache = cache_buffer;
    uint8_t *spare_cache = cache_prefetch_buffer;
    NBA_ASYNC_CACHE_READ async_cache = { 0 };
    int async_cache_enabled = spare_cache != NULL;
    const uint8_t *preloaded_frame_data = NULL;

    /* Scaling maps removed: frames are presented at native resolution. */

    uint32_t render_accumulator = 0;

    /* Clear the initial firmware image. Direct writes to the GOP-defined
     * linear framebuffer avoid the slow firmware Blt path on compatible GOPs. */
    if (direct_framebuffer) {
        SetMem((void *)(uintptr_t)Gop->Mode->FrameBufferBase,
               (UINTN)Gop->Mode->FrameBufferSize, 0);
    } else {
        EFI_GRAPHICS_OUTPUT_BLT_PIXEL black_pixel = {0, 0, 0, 0};
        (void)uefi_call_wrapper(
            Gop->Blt, 10,
            Gop, &black_pixel, EfiBltVideoFill,
            0, 0, 0, 0, scr_w, scr_h, 0
        );
    }

    /* ===== PLAYBACK LOOP ===== */
    uint64_t playback_start_ticks = timer_read();
    uint32_t rendered_frames = 0;
    uint64_t decode_ticks_total = 0;
    uint64_t frame_read_ticks_total = 0;
    uint64_t frame_hash_ticks_total = 0;
    uint64_t render_ticks_total = 0;
    uint64_t pre_decode_ticks_total = 0;
    uint64_t decode_render_gap_ticks_total = 0;
    uint64_t pacing_ticks_total = 0;
    uint64_t dirty_pixels_total = 0;
    uint64_t decoded_rectangles_total = 0;
    uint64_t framebuffer_copy_calls = 0;
    uint64_t framebuffer_copy_bytes = 0;
    /* The first frame is authenticated independently for minimum startup.
     * Later groups use the existing four-lane verifier when all payloads
     * are resident in the bounded sequential cache. */
    uint32_t batch_verified_until = 0;
    /* Start the first render immediately; subsequent frames follow the
     * absolute frame timeline. */
    uint64_t next_deadline = playback_start_ticks + frame_interval;

    for(uint32_t fi = 0; fi < hdr->frame_count; fi++)
    {
        uint64_t frame_start_ticks = timer_read();
        const NBA_INDEX_ENTRY *entry = (const NBA_INDEX_ENTRY *)(idx + fi * NBA_INDEX_ENTRY_SIZE);

        /* The signed index is bounds-checked before playback. */
        if ((size_t)entry->offset > blob_size ||
            (size_t)entry->size > (size_t)blob_size - entry->offset ||
            entry->rect_count > NBA_MAX_RECTS) {
            playback_status = EFI_LOAD_ERROR;
            break;
        }

        /* Complete and rotate a prefetched window only when the next frame
         * no longer fits in the active window. Until then the BSP consumes
         * the old cache while firmware fills the spare buffer. */
        if (stream_file != NULL && async_cache.pending) {
            uint64_t entry_end = (uint64_t)entry->offset + entry->size;
            int entry_cached = cache_valid != 0 &&
                (uint64_t)entry->offset >= cache_start &&
                entry_end <= cache_start + cache_valid;
            if (!entry_cached) {
                uint64_t wait_start = timer_read();
                EFI_STATUS async_status =
                    nba_async_cache_finish(&async_cache, &stream_position);
                frame_read_ticks_total += timer_read() - wait_start;
                if (EFI_ERROR(async_status)) {
                    playback_status = async_status;
                    break;
                }
                uint8_t *swap = active_cache;
                active_cache = spare_cache;
                spare_cache = swap;
                cache_start = async_cache.offset;
                cache_valid = async_cache.size;
            }
        }

        /* Authenticate groups of four independent frames in parallel
         * before any frame in that group is decoded or displayed. */
        if (stream_file == NULL && manifest != NULL && (fi & 3U) == 0) {
            uint32_t batch_count = hdr->frame_count - fi;
            if (batch_count > 4U)
                batch_count = 4U;
            uint64_t frame_hash_start = timer_read();
            if (nba_manifest_verify_frames(blob, blob_size, manifest,
                                           manifest_size, fi,
                                           batch_count) != 0) {
                playback_status = EFI_SECURITY_VIOLATION;
                break;
            }
            frame_hash_ticks_total += timer_read() - frame_hash_start;
        }

        const uint8_t *frame_data;
        if (stream_file != NULL) {
            if (preloaded_frame_data != NULL) {
                frame_data = preloaded_frame_data;
                preloaded_frame_data = NULL;
            } else {
                uint64_t read_start = timer_read();
                EFI_STATUS read_status = nba_get_frame_data(
                    stream_file, entry, blob_size,
                    active_cache, cache_buffer_size,
                    &cache_start, &cache_valid, &stream_position,
                    frame_buffer, frame_buffer_size,
                    fi == 0 ? (size_t)entry->size : cache_window_size,
                    &frame_data);
                frame_read_ticks_total += timer_read() - read_start;
                if (EFI_ERROR(read_status)) {
                    playback_status = read_status;
                    break;
                }
            }

            /* Authenticate regardless of whether this payload was read now
             * or supplied by the one-frame prefetch. Previously the preloaded
             * branch bypassed the four-frame verifier entirely, forcing a
             * scalar hash for every streamed frame. */
            if (fi >= batch_verified_until) {
                int batch_done = 0;
                /* Keep frame zero on the single-frame fast-start path.
                 * Starting at frame one, authenticate up to four
                 * consecutive cached payloads before decoding any of
                 * them. If a group crosses a cache boundary, retain the
                 * normal per-frame verification path. */
                if (fi != 0 && ((fi - 1U) & 3U) == 0U) {
                    const uint8_t *batch_data[4] = { NULL, NULL, NULL, NULL };
                    size_t batch_sizes[4] = { 0, 0, 0, 0 };
                    uint32_t batch_count = hdr->frame_count - fi;
                    if (batch_count > 4U)
                        batch_count = 4U;
                    int batch_cached = 1;
                    for (uint32_t bi = 0; bi < batch_count; ++bi) {
                        const NBA_INDEX_ENTRY *be = &index_entries[fi + bi];
                        uint64_t bend = (uint64_t)be->offset + be->size;
                        if (be->size < 2 || be->offset < cache_start ||
                            bend > cache_start + cache_valid) {
                            batch_cached = 0;
                            break;
                        }
                        batch_data[bi] = active_cache +
                            ((size_t)be->offset - (size_t)cache_start);
                        batch_sizes[bi] = be->size;
                    }
                    if (batch_cached) {
                        uint64_t hash_start = timer_read();
                        int verify = nba_manifest_verify_frame_data_batch(
                            manifest, manifest_size, fi, batch_data,
                            batch_sizes, batch_count);
                        frame_hash_ticks_total += timer_read() - hash_start;
                        if (verify != 0) {
                            playback_status = verify == -2
                                ? EFI_SECURITY_VIOLATION : EFI_LOAD_ERROR;
                            break;
                        }
                        batch_verified_until = fi + batch_count;
                        batch_done = 1;
                    }
                }
                if (!batch_done) {
                    uint64_t hash_start = timer_read();
                    int verify = nba_manifest_verify_frame_data(
                        manifest, manifest_size, fi, frame_data, entry->size);
                    frame_hash_ticks_total += timer_read() - hash_start;
                    if (verify != 0) {
                        playback_status = verify == -2
                            ? EFI_SECURITY_VIOLATION : EFI_LOAD_ERROR;
                        break;
                    }
                }
            }
        } else {
            /* The signed in-memory batch was authenticated above. */
            frame_data = blob + entry->offset;
        }

        if (manifest != NULL && fi == 0 && timer_ticks_per_us != 0 &&
            nba_startup_ticks != 0) {
            neb_serial_puts("[NBA] first authenticated frame us ");
            neb_serial_puthex64((timer_read() - nba_startup_ticks) /
                                timer_ticks_per_us);
            neb_serial_puts("\n");
        }

        uint64_t decode_start_ticks = timer_read();
        pre_decode_ticks_total += decode_start_ticks - frame_start_ticks;

        /* Decode and validate the rectangle count before touching the canvas. */
        if (entry->size < 2) {
            playback_status = EFI_LOAD_ERROR;
            break;
        }
        uint16_t rect_count;
        rect_count = (uint16_t)frame_data[0] | ((uint16_t)frame_data[1] << 8);
        if (rect_count > NBA_MAX_RECTS || rect_count != entry->rect_count) {
            playback_status = EFI_LOAD_ERROR;
            break;
        }

        /* Frame zero is emitted as a full-canvas keyframe by the packer.
         * When its single rectangle covers the canvas, decoding overwrites
         * every pixel, so neither a pre-clear nor a keyframe clear is needed. */
        int first_full_canvas = 0;
        if (fi == 0 && entry->frame_type == NBA_FRAME_KEYFRAME &&
            rect_count == 1 && entry->size >= 2U + NBA_RECT_HEADER_SIZE) {
            const NBA_RECT_HEADER *first_rect =
                (const NBA_RECT_HEADER *)(frame_data + 2U);
            uint64_t first_rect_end =
                2ULL + NBA_RECT_HEADER_SIZE + (uint64_t)first_rect->data_size;
            if (first_rect->x == 0 && first_rect->y == 0 &&
                first_rect->width == img_w && first_rect->height == img_h &&
                first_rect_end <= entry->size)
                first_full_canvas = 1;
        }

        /* Reset row spans for this delta frame. */
        if (entry->frame_type == NBA_FRAME_KEYFRAME) {
            if (!first_full_canvas)
                SetMem(anim_buf, raw_frame_size, 0);
            for (uint32_t y = 0; y < img_h; ++y)
                row_bounds[y] = (uint64_t)img_w;
        } else {
            for (uint32_t y = 0; y < img_h; ++y)
                row_bounds[y] = (uint64_t)UINT32_MAX << 32;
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
                            nba_memory_copy(dst_row, src_row, (uint32_t)rh->width * 4);
                        }
                    }
                }

                if(decomp_len < 0 || (uint32_t)decomp_len != raw_pixel_size)
                {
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

            /* Merge this rectangle into one horizontal span per row.
             * Gaps are safe to include: anim_buf retains the exact previous
             * frame pixels there, so the resulting framebuffer bytes match. */
            uint32_t rect_x1 = (uint32_t)rh->x + rh->width;
            for(uint32_t y = rh->y; y < (uint32_t)rh->y + rh->height; ++y)
            {
                uint32_t min_x = (uint32_t)(row_bounds[y] >> 32);
                uint32_t max_x = (uint32_t)row_bounds[y];
                if(rh->x < min_x) min_x = rh->x;
                if(rect_x1 > max_x) max_x = rect_x1;
                row_bounds[y] = ((uint64_t)min_x << 32) | max_x;
            }

            dirty_pixels_total += (uint64_t)rh->width * rh->height;
            decoded_rectangles_total++;
            data_pos = rect_data_offset + rh->data_size;
        }

        uint64_t decode_end_ticks = timer_read();
        decode_ticks_total += decode_end_ticks - decode_start_ticks;
        if(!decode_ok)
            continue;

        /* Downsample only after decoding each source frame. This preserves
         * the full dirty-rectangle history while rendering at <= target FPS. */
        if (hdr->fps > target_fps && fi != 0) {
            render_accumulator += target_fps;
            if (render_accumulator < hdr->fps) {
                continue;
            }
            render_accumulator -= hdr->fps;
        }

        uint64_t render_start_ticks = timer_read();
        decode_render_gap_ticks_total += render_start_ticks - decode_end_ticks;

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
        if(direct_framebuffer)
        {
            uint8_t *framebuffer =
                (uint8_t *)(uintptr_t)Gop->Mode->FrameBufferBase;
            uint32_t framebuffer_stride =
                Gop->Mode->Info->PixelsPerScanLine * 4u;

            /* Present one merged dirty span per visible source row. The
             * span may include unchanged pixels between rectangles, but those
             * bytes come from anim_buf's retained prior-frame content. This
             * preserves the exact image while avoiding thousands of tiny
             * REP MOVSQ invocations per frame. */
            uint32_t visible_x1 = src_x + blt_w;
            uint32_t visible_y1 = src_y + blt_h;
            for(uint32_t sy = src_y; sy < visible_y1; ++sy)
            {
                uint32_t min_x = (uint32_t)(row_bounds[sy] >> 32);
                uint32_t max_x = (uint32_t)row_bounds[sy];
                if(min_x == UINT32_MAX || max_x <= min_x)
                    continue;
                uint32_t cx0 = min_x > src_x ? min_x : src_x;
                uint32_t cx1 = max_x < visible_x1 ? max_x : visible_x1;
                if(cx0 >= cx1)
                    continue;

                uint32_t copy_bytes = (cx1 - cx0) * 4u;
                const uint8_t *src_row =
                    anim_buf + ((UINTN)sy * img_w + cx0) * 4u;
                uint8_t *dst_row =
                    framebuffer
                    + (UINTN)(dst_y + sy - src_y) * framebuffer_stride
                    + (UINTN)(dst_x + cx0 - src_x) * 4u;
                nba_memory_copy(dst_row, src_row, copy_bytes);
                framebuffer_copy_calls++;
                framebuffer_copy_bytes += copy_bytes;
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
                    Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)dst_bgra, EfiBltBufferToVideo,
                    src_x, src_y, dst_x, dst_y, blt_w, blt_h, dst_w * 4
                );
            }
        }

        /* Keep letterbox/pillarbox margins black after the first frame. */
        if (rendered_frames == 0) {
            if (Gop->Mode->FrameBufferBase != 0 &&
                pixel_fmt == PixelBlueGreenRedReserved8BitPerColor &&
                Gop->Mode->Info->PixelsPerScanLine >= scr_w &&
                Gop->Mode->FrameBufferSize >=
                    (UINT64)Gop->Mode->Info->PixelsPerScanLine * scr_h * 4) {
                uint8_t *fb = (uint8_t *)(uintptr_t)Gop->Mode->FrameBufferBase;
                UINTN stride = (UINTN)Gop->Mode->Info->PixelsPerScanLine * 4;
                /* Clear only the letterbox/pillarbox margins; the rendered
                 * frame has already replaced its own native-resolution area. */
                if (dst_x != 0 || dst_y != 0 ||
                    dst_w < scr_w || dst_h < scr_h) {
                    for (uint32_t y = 0; y < scr_h; ++y) {
                        if (y < dst_y || y >= dst_y + blt_h) {
                            SetMem(fb + (UINTN)y * stride, stride, 0);
                        } else {
                            if (dst_x)
                                SetMem(fb + (UINTN)y * stride, (UINTN)dst_x * 4, 0);
                            uint32_t right = dst_x + blt_w;
                            if (right < scr_w)
                                SetMem(fb + (UINTN)y * stride + (UINTN)right * 4,
                                       (UINTN)(scr_w - right) * 4, 0);
                        }
                    }
                }
            }
        }

        render_ticks_total += timer_read() - render_start_ticks;
        rendered_frames++;
        if (rendered_frames == 1 && timer_ticks_per_us != 0 &&
            nba_startup_ticks != 0) {
            neb_serial_puts("[NBA] first visible frame us ");
            neb_serial_puthex64((timer_read() - nba_startup_ticks) /
                                timer_ticks_per_us);
            neb_serial_puts("\n");
        }


        /*
         * Begin the next sequential cache read before the active window is
         * exhausted. The current frame remains visible while ReadEx fills the
         * spare window, and every frame is still authenticated before decode.
         */
        if (stream_file != NULL && fi + 1U < hdr->frame_count) {
            const NBA_INDEX_ENTRY *next_entry = &index_entries[fi + 1U];
            uint64_t next_end = (uint64_t)next_entry->offset +
                                next_entry->size;
            int next_is_cached = cache_valid != 0 &&
                (uint64_t)next_entry->offset >= cache_start &&
                next_end <= cache_start + cache_valid;

            if (next_is_cached) {
                const uint8_t *next_frame_data = active_cache +
                    ((size_t)next_entry->offset - (size_t)cache_start);
                uint32_t next_fi = fi + 1U;
                int next_is_batch_start =
                    next_fi != 0 && ((next_fi - 1U) & 3U) == 0U;
                if (next_fi >= batch_verified_until && !next_is_batch_start) {
                    uint64_t frame_hash_start = timer_read();
                    if (nba_manifest_verify_frame_data(
                            manifest, manifest_size, next_fi,
                            next_frame_data, next_entry->size) != 0) {
                        playback_status = EFI_SECURITY_VIOLATION;
                        break;
                    }
                    frame_hash_ticks_total += timer_read() - frame_hash_start;
                }
                preloaded_frame_data = next_frame_data;
            }

            if (async_cache_enabled && !async_cache.pending &&
                cache_valid != 0 && cache_start + cache_valid < blob_size &&
                next_entry->offset + next_entry->size >=
                    cache_start + cache_valid -
                    (cache_valid < 8U * 1024U * 1024U
                        ? cache_valid / 2U : 8U * 1024U * 1024U)) {
                uint64_t active_end = cache_start + cache_valid;
                uint32_t prefetch_index = fi + 1U;
                /* Start at the first complete frame that crosses the active
                 * window edge. This avoids losing a frame that straddles it. */
                while (prefetch_index < hdr->frame_count) {
                    const NBA_INDEX_ENTRY *candidate =
                        &index_entries[prefetch_index];
                    uint64_t candidate_end =
                        (uint64_t)candidate->offset + candidate->size;
                    if (candidate_end > active_end)
                        break;
                    ++prefetch_index;
                }
                if (prefetch_index < hdr->frame_count) {
                    const NBA_INDEX_ENTRY *candidate =
                        &index_entries[prefetch_index];
                    if (candidate->size <= cache_buffer_size) {
                        uint64_t start_ticks = timer_read();
                        EFI_STATUS async_status = nba_async_cache_start(
                            stream_file, candidate->offset, blob_size,
                            cache_window_size, spare_cache, &async_cache,
                            &stream_position);
                        frame_read_ticks_total += timer_read() - start_ticks;
                        if (!EFI_ERROR(async_status)) {
                            nba_cache_fills++;
                            nba_cache_bytes_read += async_cache.size;
                        } else {
                            async_cache_enabled = 0;
                        }
                    }
                }
            }

            /* If ReadEx is unavailable, retain the proven synchronous path
             * exactly at the point where the next frame leaves the cache. */
            if (!next_is_cached && !async_cache.pending) {
                uint64_t frame_read_start = timer_read();
                EFI_STATUS read_status = nba_get_frame_data(
                    stream_file, next_entry, blob_size,
                    active_cache, cache_buffer_size,
                    &cache_start, &cache_valid, &stream_position,
                    frame_buffer, frame_buffer_size, cache_window_size,
                    &preloaded_frame_data);
                frame_read_ticks_total += timer_read() - frame_read_start;
                if (EFI_ERROR(read_status)) {
                    playback_status = read_status;
                    break;
                }
                uint32_t next_fi = fi + 1U;
                int next_is_batch_start =
                    next_fi != 0 && ((next_fi - 1U) & 3U) == 0U;
                if (next_fi >= batch_verified_until && !next_is_batch_start) {
                    uint64_t frame_hash_start = timer_read();
                    if (nba_manifest_verify_frame_data(
                            manifest, manifest_size, next_fi,
                            preloaded_frame_data, next_entry->size) != 0) {
                        playback_status = EFI_SECURITY_VIOLATION;
                        break;
                    }
                    frame_hash_ticks_total += timer_read() - frame_hash_start;
                }
            }
        }

        /* Keep subsequent fills bounded. Reading the entire cache
         * allocation on each miss caused severe I/O stalls in QEMU and on
         * slower firmware storage paths. */

        /* Frame pacing - absolute deadline. Sleep through most of the
         * remaining interval, then use a short calibrated spin window.
         * This avoids burning the QEMU vCPU for an entire frame and reduces
         * host scheduling delays while preserving every source frame. */
        uint64_t pacing_start_ticks = timer_read();
        if(timer_ticks_per_us > 0)
        {
            uint64_t now = timer_read();
            if(frame_interval > 0 && now < next_deadline)
            {
                uint64_t slack = next_deadline - now;
                uint64_t slack_us = slack / timer_ticks_per_us;
                uint64_t max_frame_sleep_us = 1000000ULL / pace_fps;
                if(slack_us > max_frame_sleep_us)
                    slack_us = max_frame_sleep_us;
                /* UEFI timer wakeups can overshoot their requested delay
                 * by several milliseconds on virtualized/older firmware.
                 * Measure that overshoot and leave enough of the frame budget
                 * for a short TSC spin. On precise firmware this naturally
                 * falls back to the original 1.5 ms guard. */
                uint64_t spin_guard_us = 1500;
                if (nba_wait_calls >= 4 &&
                    nba_wait_actual_ticks > nba_wait_requested_ticks) {
                    uint64_t overshoot_ticks =
                        (nba_wait_actual_ticks - nba_wait_requested_ticks) /
                        nba_wait_calls;
                    uint64_t overshoot_us =
                        overshoot_ticks / timer_ticks_per_us;
                    if (overshoot_us > 7500)
                        overshoot_us = 7500;
                    spin_guard_us += overshoot_us;
                }
                if (spin_guard_us > 9000)
                    spin_guard_us = 9000;
                /*
                 * When an AP is hashing the next frame, keep the BSP active
                 * on its second core and spin to the absolute deadline. A
                 * firmware timer wake can overshoot by multiple milliseconds
                 * and erase the benefit of parallel authentication.
                 */
                if (slack_us > spin_guard_us + 500)
                    timer_wait_event_us(slack_us - spin_guard_us);
                while(timer_read() < next_deadline)
                    __asm__ __volatile__("pause" : : : "memory");
            }
            /* Keep the playback deadline absolute even after a late frame.
             * Do not rebase it to now: that would add an entire extra frame
             * interval after a scheduling hiccup and permanently lower FPS.
             * Late frames are rendered normally; subsequent frames catch up
             * without dropping or skipping any source frame. */
            next_deadline += frame_interval;
        }
        else
        {
            timer_sleep_us(1000000 / pace_fps);
        }
        pacing_ticks_total += timer_read() - pacing_start_ticks;

    }

    /* Report measured throughput through serial; never draw debug text over NBA. */
    if (timer_ticks_per_us != 0 && rendered_frames != 0) {
        uint64_t elapsed_ticks = timer_read() - playback_start_ticks;
        uint64_t elapsed_us = elapsed_ticks / timer_ticks_per_us;
        uint64_t measured_fps_x100 = elapsed_us
            ? ((uint64_t)rendered_frames * 100000000ULL) / elapsed_us : 0;
        neb_serial_puts("[NBA] source FPS ");
        neb_serial_puthex64(hdr->fps);
        neb_serial_puts("\n[NBA] pacing FPS ");
        neb_serial_puthex64(pace_fps);
        neb_serial_puts("\n[NBA] frame interval us ");
        neb_serial_puthex64(frame_interval / timer_ticks_per_us);
        neb_serial_puts("\n[NBA] average elapsed us per rendered frame ");
        neb_serial_puthex64(elapsed_us / rendered_frames);
        neb_serial_puts("\n[NBA] rendered frames ");
        neb_serial_puthex64(rendered_frames);
        neb_serial_puts("\n[NBA] measured average FPS x100 ");
        neb_serial_puthex64(measured_fps_x100);
        neb_serial_puts("\n[NBA] average frame read us ");
        neb_serial_puthex64((frame_read_ticks_total / hdr->frame_count) /
                            timer_ticks_per_us);
        neb_serial_puts("\n[NBA] cache hits ");
        neb_serial_puthex64(nba_cache_hits);
        neb_serial_puts("\n[NBA] cache fills ");
        neb_serial_puthex64(nba_cache_fills);
        neb_serial_puts("\n[NBA] cache bytes read ");
        neb_serial_puthex64(nba_cache_bytes_read);
        neb_serial_puts("\n[NBA] direct frame reads ");
        neb_serial_puthex64(nba_direct_reads);
        neb_serial_puts("\n[NBA] direct frame bytes read ");
        neb_serial_puthex64(nba_direct_bytes_read);
        neb_serial_puts("\n[NBA] average frame hash us ");
        neb_serial_puthex64((frame_hash_ticks_total / hdr->frame_count) /
                            timer_ticks_per_us);
        neb_serial_puts("\n[NBA] average pre-decode us ");
        neb_serial_puthex64((pre_decode_ticks_total / timer_ticks_per_us) / rendered_frames);
        neb_serial_puts("\n[NBA] average decode us ");
        neb_serial_puthex64((decode_ticks_total / timer_ticks_per_us) / hdr->frame_count);
        neb_serial_puts("\n[NBA] average decode-render gap us ");
        neb_serial_puthex64((decode_render_gap_ticks_total / timer_ticks_per_us) / rendered_frames);
        neb_serial_puts("\n[NBA] average render us ");
        neb_serial_puthex64((render_ticks_total / timer_ticks_per_us) / rendered_frames);
        neb_serial_puts("\n[NBA] average pacing us ");
        neb_serial_puthex64((pacing_ticks_total / timer_ticks_per_us) / rendered_frames);
        neb_serial_puts("\n[NBA] timer ticks per us ");
        neb_serial_puthex64(timer_ticks_per_us);
        neb_serial_puts("\n[NBA] stall calls ");
        neb_serial_puthex64(nba_stall_calls);
        neb_serial_puts("\n[NBA] average requested stall us ");
        neb_serial_puthex64(nba_stall_calls ? (nba_stall_requested_ticks / timer_ticks_per_us) / nba_stall_calls : 0);
        neb_serial_puts("\n[NBA] average actual stall us ");
        neb_serial_puthex64(nba_stall_calls ? (nba_stall_actual_ticks / timer_ticks_per_us) / nba_stall_calls : 0);
        neb_serial_puts("\n[NBA] timer wait calls ");
        neb_serial_puthex64(nba_wait_calls);
        neb_serial_puts("\n[NBA] average requested wait us ");
        neb_serial_puthex64(nba_wait_calls ? (nba_wait_requested_ticks / timer_ticks_per_us) / nba_wait_calls : 0);
        neb_serial_puts("\n[NBA] average actual wait us ");
        neb_serial_puthex64(nba_wait_calls ? (nba_wait_actual_ticks / timer_ticks_per_us) / nba_wait_calls : 0);
        neb_serial_puts("\n[NBA] average dirty pixels per frame ");
        neb_serial_puthex64(dirty_pixels_total / rendered_frames);
        neb_serial_puts("\n[NBA] average rectangles per frame ");
        neb_serial_puthex64(decoded_rectangles_total / hdr->frame_count);
        neb_serial_puts("\n[NBA] framebuffer copy calls ");
        neb_serial_puthex64(framebuffer_copy_calls);
        neb_serial_puts("\n[NBA] framebuffer copy bytes ");
        neb_serial_puthex64(framebuffer_copy_bytes);
        neb_serial_puts("\n");
    }
    /* Keep the UEFI console clear: the boot display is animation-only. */

    if (async_cache.pending)
        (void)nba_async_cache_finish(&async_cache, &stream_position);
    else if (async_cache.event != NULL)
        (void)uefi_call_wrapper(BS->CloseEvent, 1, async_cache.event);

    FreePool(row_bounds);
    FreePool(rect_buf);
    FreePool(dst_bgra);
    FreePool(anim_buf);


    return playback_status;
}





/* UEFI protocol identities used to open the signed animation on the boot
 * volume. Graphics stay external; only renderer and decoder code are in
 * BOOTX64.EFI. */
static EFI_GUID gNebLoadedImageGuid = {
    0x5b1b31a1, 0x9562, 0x11d2,
    { 0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b }
};
static EFI_GUID gNebSimpleFileSystemGuid = {
    0x964e5b22, 0x6459, 0x11d2,
    { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b }
};
static EFI_GUID gNebFileInfoGuid = {
    0x09576e92, 0x6d3f, 0x11d2,
    { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b }
};

static EFI_STATUS
nba_read_exact(EFI_FILE_PROTOCOL *file, uint8_t *buffer, UINTN length)
{
    UINTN done = 0;
    while (done < length) {
        UINTN amount = length - done;
        EFI_STATUS status = uefi_call_wrapper(file->Read, 3, file, &amount,
                                               buffer + done);
        if (EFI_ERROR(status) || amount == 0)
            return EFI_DEVICE_ERROR;
        done += amount;
    }
    return EFI_SUCCESS;
}

EFI_STATUS
NbaDisplayFromFile(EFI_HANDLE ImageHandle)
{
    EFI_STATUS status = EFI_SUCCESS;
    EFI_LOADED_IMAGE *loaded = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_FILE_PROTOCOL *manifest_file = NULL;
    void *info = NULL;
    void *manifest_info = NULL;
    uint8_t *blob = NULL;
    uint8_t *full_image = NULL;
    uint8_t *manifest = NULL;
    uint8_t *frame_buffer = NULL;
    uint8_t *cache_buffer = NULL;
    uint8_t *cache_prefetch_buffer = NULL;
    /* Retain the 16 MiB sequential window from the faster measured run.
     * Larger 32 MiB refills regressed QEMU frame-read and hash throughput. */
    size_t cache_buffer_size = 16U * 1024U * 1024U;
    size_t cache_window_size = 16U * 1024U * 1024U;
    uint32_t blob_size = 0;       /* NBA payload size, excluding trailer */
    uint32_t manifest_size = 0;
    uint64_t file_size = 0;       /* Signed .nba file size */
    size_t prefix_size = 0;
    size_t frame_buffer_size = 0;
    UINTN info_size = 0;
    UINTN manifest_info_size = 0;
    uint64_t read_start = 0;
    uint64_t verify_start = 0;
    uint64_t read_us = 0;
    uint64_t verify_us = 0;
    NBA_HEADER header_copy;
    const NBA_HEADER *hdr;

    timer_init();

    status = uefi_call_wrapper(
        BS->HandleProtocol, 3, ImageHandle,
        &gNebLoadedImageGuid, (VOID **)&loaded);
    if (EFI_ERROR(status) || loaded == NULL || loaded->DeviceHandle == NULL) {
        status = EFI_NOT_FOUND;
        goto cleanup;
    }

    status = uefi_call_wrapper(
        BS->HandleProtocol, 3, loaded->DeviceHandle,
        &gNebSimpleFileSystemGuid, (VOID **)&fs);
    if (EFI_ERROR(status) || fs == NULL || fs->OpenVolume == NULL) {
        status = EFI_UNSUPPORTED;
        goto cleanup;
    }

    status = uefi_call_wrapper(fs->OpenVolume, 2, fs, &root);
    if (EFI_ERROR(status) || root == NULL) {
        status = EFI_NOT_FOUND;
        goto cleanup;
    }

    status = uefi_call_wrapper(
        root->Open, 5, root, &file,
        L"\\EFI\\NEBULON\\display\\logo_animation.nba",
        EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || file == NULL) {
        status = EFI_NOT_FOUND;
        goto cleanup;
    }

    status = uefi_call_wrapper(
        file->GetInfo, 4, file, &gNebFileInfoGuid, &info_size, NULL);
    if (status != EFI_BUFFER_TOO_SMALL || info_size < 16) {
        status = EFI_LOAD_ERROR;
        goto cleanup;
    }

    status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                               info_size, &info);
    if (EFI_ERROR(status) || info == NULL) {
        status = EFI_OUT_OF_RESOURCES;
        goto cleanup;
    }

    status = uefi_call_wrapper(
        file->GetInfo, 4, file, &gNebFileInfoGuid, &info_size, info);
    if (EFI_ERROR(status)) {
        status = EFI_LOAD_ERROR;
        goto cleanup;
    }

    nba_memory_copy(&file_size, (const uint8_t *)info + sizeof(uint64_t),
                    sizeof(file_size));
    if (file_size < NBA_HEADER_SIZE + NEB_VERIFY_SIG_BLOCK_SIZE ||
        file_size > NBA_MAX_FILE_SIZE || file_size > UINT32_MAX) {
        status = EFI_BAD_BUFFER_SIZE;
        goto cleanup;
    }

    read_start = timer_read();
    nba_startup_ticks = read_start;

    UINTN header_bytes = sizeof(header_copy);
    status = uefi_call_wrapper(file->Read, 3, file, &header_bytes,
                               &header_copy);
    if (EFI_ERROR(status) || header_bytes != sizeof(header_copy)) {
        status = EFI_LOAD_ERROR;
        goto cleanup;
    }
    if (header_copy.magic != NBA_MAGIC ||
        header_copy.version_major != NBA_VERSION_MAJOR ||
        header_copy.total_size != file_size - NEB_VERIFY_SIG_BLOCK_SIZE) {
        status = EFI_LOAD_ERROR;
        goto cleanup;
    }

    blob_size = header_copy.total_size;
    prefix_size = header_copy.data_offset;
    if (prefix_size < NBA_HEADER_SIZE || prefix_size > blob_size ||
        prefix_size > 16U * 1024U * 1024U) {
        status = EFI_BAD_BUFFER_SIZE;
        goto cleanup;
    }

    /*
     * The detached manifest lets Stage-1 authenticate the compact index and
     * then fetch only the frame it is about to display. Legacy files without
     * a manifest retain the original full-file signature path below.
     */
    status = uefi_call_wrapper(
        root->Open, 5, root, &manifest_file,
        L"\\EFI\\NEBULON\\display\\logo_animation.nbam",
        EFI_FILE_MODE_READ, 0);

    if (!EFI_ERROR(status) && manifest_file != NULL) {
        status = uefi_call_wrapper(
            manifest_file->GetInfo, 4, manifest_file,
            &gNebFileInfoGuid, &manifest_info_size, NULL);
        if (status != EFI_BUFFER_TOO_SMALL || manifest_info_size < 16) {
            status = EFI_LOAD_ERROR;
            goto cleanup;
        }

        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   manifest_info_size, &manifest_info);
        if (EFI_ERROR(status) || manifest_info == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }

        status = uefi_call_wrapper(
            manifest_file->GetInfo, 4, manifest_file,
            &gNebFileInfoGuid, &manifest_info_size, manifest_info);
        if (EFI_ERROR(status)) {
            status = EFI_LOAD_ERROR;
            goto cleanup;
        }

        uint64_t manifest_file_size = 0;
        nba_memory_copy(&manifest_file_size,
                        (const uint8_t *)manifest_info + sizeof(uint64_t),
                        sizeof(manifest_file_size));
        if (manifest_file_size < NBA_MANIFEST_HEADER_SIZE +
                                NBA_MANIFEST_SIG_SIZE ||
            manifest_file_size > 4U * 1024U * 1024U ||
            manifest_file_size > UINT32_MAX) {
            status = EFI_BAD_BUFFER_SIZE;
            goto cleanup;
        }

        manifest_size = (uint32_t)manifest_file_size;
        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   manifest_size, (VOID **)&manifest);
        if (EFI_ERROR(status) || manifest == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }

        status = nba_read_exact(manifest_file, manifest, manifest_size);
        if (EFI_ERROR(status))
            goto cleanup;
        status = uefi_call_wrapper(manifest_file->Close, 1, manifest_file);
        manifest_file = NULL;
        if (EFI_ERROR(status))
            goto cleanup;

        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   (UINTN)prefix_size, (VOID **)&blob);
        if (EFI_ERROR(status) || blob == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }
        status = uefi_call_wrapper(file->SetPosition, 2, file, (UINT64)0);
        if (EFI_ERROR(status))
            goto cleanup;
        status = nba_read_exact(file, blob, (UINTN)prefix_size);
        if (EFI_ERROR(status))
            goto cleanup;

        if (timer_ticks_per_us != 0)
            read_us = (timer_read() - read_start) / timer_ticks_per_us;
        neb_serial_puts("[NBA] authenticated index bytes ");
        neb_serial_puthex64(prefix_size);
        neb_serial_puts("\n[NBA] index read us ");
        neb_serial_puthex64(read_us);
        neb_serial_puts("\n");

        verify_start = timer_read();
        if (nba_manifest_verify_index(blob, prefix_size, blob_size,
                                      manifest, manifest_size) != 0) {
            status = EFI_SECURITY_VIOLATION;
            goto cleanup;
        }
        if (timer_ticks_per_us != 0)
            verify_us = (timer_read() - verify_start) / timer_ticks_per_us;
        neb_serial_puts("[NBA] manifest verify us ");
        neb_serial_puthex64(verify_us);
        neb_serial_puts("\n[NBA] signed frame manifest verified\n");

        uint64_t tpm_start_ticks = timer_read();
        status = NebTpmEnforceSecurityVersion(
            NEB_TPM_ARTIFACT_NBA,
            neb_verify_security_version(manifest, manifest_size));
        if (timer_ticks_per_us != 0) {
            neb_serial_puts("[NBA] TPM anti-rollback us ");
            neb_serial_puthex64((timer_read() - tpm_start_ticks) /
                                timer_ticks_per_us);
            neb_serial_puts("\n");
        }
        if (EFI_ERROR(status)) {
            status = EFI_SECURITY_VIOLATION;
            goto cleanup;
        }

        /*
         * Start playback from the authenticated index and stream bounded
         * cache windows. The former full-image preload delayed the first
         * visible frame by reading the entire 362 MiB asset first (about
         * 3.8 seconds in the QEMU reference run). The detached manifest
         * authenticates the index, and each frame is still authenticated
         * before decode/display. The streaming reader prefetches the next
         * frame while the current frame is on screen, so startup no longer
         * waits for the complete animation file.
         */


        /* A failed/too-large allocation or short read falls back to the
         * authenticated streaming path. Restore the exact file position. */
        status = uefi_call_wrapper(file->SetPosition, 2, file,
                                   (UINT64)prefix_size);
        if (EFI_ERROR(status))
            goto cleanup;

        hdr = (const NBA_HEADER *)blob;
        const NBA_INDEX_ENTRY *index =
            (const NBA_INDEX_ENTRY *)(blob + hdr->index_offset);
        for (uint32_t i = 0; i < hdr->frame_count; ++i) {
            if (index[i].size > frame_buffer_size)
                frame_buffer_size = index[i].size;
        }
        if (frame_buffer_size == 0 ||
            frame_buffer_size > 64U * 1024U * 1024U) {
            status = EFI_BAD_BUFFER_SIZE;
            goto cleanup;
        }
        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   (UINTN)frame_buffer_size,
                                   (VOID **)&frame_buffer);
        if (EFI_ERROR(status) || frame_buffer == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }
        while (cache_buffer_size >= 4U * 1024U * 1024U) {
            status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                       (UINTN)cache_buffer_size,
                                       (VOID **)&cache_buffer);
            if (!EFI_ERROR(status) && cache_buffer != NULL)
                break;
            cache_buffer = NULL;
            cache_buffer_size >>= 1;
        }
        if (cache_buffer == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }
        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   (UINTN)cache_window_size,
                                   (VOID **)&cache_prefetch_buffer);
        if (EFI_ERROR(status))
            cache_prefetch_buffer = NULL;
        if (cache_window_size > cache_buffer_size)
            cache_window_size = cache_buffer_size;

        neb_serial_puts("[NBA] cache capacity bytes ");
        neb_serial_puthex64(cache_buffer_size);
        neb_serial_puts("\n[NBA] active cache window bytes ");
        neb_serial_puthex64(cache_window_size);
        neb_serial_puts("\n");
        neb_serial_puts("[NBA] streaming authenticated frames\n");
        neb_serial_puts("[NBA] full-file hash skipped; signed frame hashes enforced\n");

        neb_serial_puts("[NBA] animation playback starting\n");
        status = play_nba_core(blob, blob_size, prefix_size, 60,
                               manifest, manifest_size, file,
                               frame_buffer, frame_buffer_size,
                               cache_buffer, cache_buffer_size,
                               cache_prefetch_buffer, cache_window_size);
        if (EFI_ERROR(status))
            goto cleanup;
    } else if (status == EFI_NOT_FOUND) {
        manifest_file = NULL;

        /* No manifest: preserve NBA v2 whole-file verification and playback. */
        status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
                                   (UINTN)file_size, (VOID **)&blob);
        if (EFI_ERROR(status) || blob == NULL) {
            status = EFI_OUT_OF_RESOURCES;
            goto cleanup;
        }
        status = uefi_call_wrapper(file->SetPosition, 2, file, (UINT64)0);
        if (EFI_ERROR(status))
            goto cleanup;
        status = nba_read_exact(file, blob, (UINTN)file_size);
        if (EFI_ERROR(status))
            goto cleanup;

        if (timer_ticks_per_us != 0)
            read_us = (timer_read() - read_start) / timer_ticks_per_us;
        neb_serial_puts("[NBA] legacy full asset read us ");
        neb_serial_puthex64(read_us);
        neb_serial_puts("\n");

        status = uefi_call_wrapper(file->Close, 1, file);
        file = NULL;
        if (EFI_ERROR(status))
            goto cleanup;
        status = uefi_call_wrapper(root->Close, 1, root);
        root = NULL;
        if (EFI_ERROR(status))
            goto cleanup;

        neb_serial_puts("[NBA] verifying legacy signed animation\n");
        verify_start = timer_read();
        if (neb_verify_nba(blob, (size_t)file_size) != NEB_VERIFY_OK) {
            status = EFI_SECURITY_VIOLATION;
            goto cleanup;
        }
        if (timer_ticks_per_us != 0)
            verify_us = (timer_read() - verify_start) / timer_ticks_per_us;
        neb_serial_puts("[NBA] legacy signature verify us ");
        neb_serial_puthex64(verify_us);
        neb_serial_puts("\n");

        neb_serial_puts("[NBA] animation playback starting\n");
        status = play_nba_core(blob, blob_size, blob_size, 60,
                               NULL, 0, NULL, NULL, 0, NULL, 0, NULL, 0);
        if (EFI_ERROR(status))
            goto cleanup;

        status = NebTpmEnforceSecurityVersion(
            NEB_TPM_ARTIFACT_NBA,
            neb_verify_security_version(blob, (size_t)file_size));
        if (EFI_ERROR(status))
            status = EFI_SECURITY_VIOLATION;
    } else if (EFI_ERROR(status)) {
        goto cleanup;
    } else {
        status = EFI_LOAD_ERROR;
        goto cleanup;
    }

cleanup:
    hpet_restore();
    if (file != NULL)
        (void)uefi_call_wrapper(file->Close, 1, file);
    if (manifest_file != NULL)
        (void)uefi_call_wrapper(manifest_file->Close, 1, manifest_file);
    if (root != NULL)
        (void)uefi_call_wrapper(root->Close, 1, root);
    if (info != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, info);
    if (manifest_info != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, manifest_info);
    if (full_image != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, full_image);
    if (manifest != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, manifest);
    if (frame_buffer != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, frame_buffer);
    if (cache_prefetch_buffer != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, cache_prefetch_buffer);
    if (cache_buffer != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, cache_buffer);
    if (blob != NULL)
        (void)uefi_call_wrapper(BS->FreePool, 1, blob);
    return status;
}
