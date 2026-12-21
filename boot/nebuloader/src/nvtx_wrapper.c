/*
 * nvtx_wrapper.c - NVTX UEFI Wrapper for Nebuloader
 *
 * Provides timestamp provider, UUID generator, UEFI file I/O callbacks,
 * and convenience logging functions. All NVTX plumbing lives here;
 * boot.c calls only NvtxInit / NvtxLog / NvtxLogFail / NvtxShutdown.
 */

#include <efi.h>
#include <efilib.h>
#include <string.h>
#include <stdarg.h>

#include "nvtx_wrapper.h"
#include "debug.h"
#include "neb_tpm.h"
#include "sha256.h"


/* ================================================================
 *  libc allocator shims for UEFI
 *
 *  NVTX's runtime lifecycle currently requires calloc/free only.
 *  Use the firmware pool allocator directly: the previous size-header
 *  shim returned an interior pointer and made allocator ownership
 *  dependent on every linked libc symbol resolving to this object.
 *  That is unsafe across the GNU-EFI link boundary.
 * ================================================================ */

void *calloc(size_t nmemb, size_t size)
{
    if (size != 0 && nmemb > ((size_t)-1) / size)
        return NULL;
    size_t total = nmemb * size;
    if (total == 0)
        total = 1;
    void *p = AllocatePool(total);
    if (p)
        memset(p, 0, total);
    return p;
}

void *malloc(size_t size)
{
    return AllocatePool(size ? size : 1);
}

/* NVTX does not currently call realloc. Refuse unsupported resizing
 * rather than guessing an allocation size or corrupting pool metadata. */
void *realloc(void *ptr, size_t size)
{
    (void)ptr;
    (void)size;
    return NULL;
}

void free(void *ptr)
{
    if (ptr)
        FreePool(ptr);
}


/* ================================================================
 *  libc string/math shims for UEFI (nvtx library links libc symbols)
 * ================================================================ */

/*
 * The Stage-2 PE is relocated by GNU-EFI before normal OS runtime services
 * exist. NVTX's separately compiled object references memcpy/memset through
 * its GOT; that external slot can resolve to the invalid low address 0x30000.
 * Provide local, freestanding implementations so the linker binds these
 * operations to executable Stage-2 code. Volatile byte accesses prevent GCC
 * from rewriting these loops into calls to the same library routines.
 */
void *memcpy(void *destination, const void *source, size_t size)
{
    volatile unsigned char *dst = (volatile unsigned char *)destination;
    const volatile unsigned char *src =
        (const volatile unsigned char *)source;
    for (size_t i = 0; i < size; ++i)
        dst[i] = src[i];
    return destination;
}

void *memset(void *destination, int value, size_t size)
{
    volatile unsigned char *dst = (volatile unsigned char *)destination;
    for (size_t i = 0; i < size; ++i)
        dst[i] = (unsigned char)value;
    return destination;
}

size_t strlen(const char *s)
{
    /* No NULL guard: strlen's prototype is marked nonnull, so the
     * compiler is entitled to assume s is valid and would optimize
     * the check away anyway. */
    size_t n = 0;
    while(s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while(*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i;
    for(i = 0; i < n && src[i]; i++)
        dst[i] = src[i];
    for(; i < n; i++)
        dst[i] = '\0';
    return dst;
}

void __stack_chk_fail(void)
{
    for(;;);
}

int snprintf(char *buf, size_t n, const char *fmt, ...)
{
    if(n == 0) return 0;

    va_list ap;
    va_start(ap, fmt);

    size_t pos = 0;
    const char *f = fmt;

    while(*f && pos < n - 1)
    {
        if(*f != '%')
        {
            buf[pos++] = *f++;
            continue;
        }

        f++;
        /* skip flags/width */
        while(*f == '-' || *f == '+' || *f == ' ' || *f == '#' || *f == '0')
            f++;
        while(*f >= '0' && *f <= '9') f++;

        /* handle %l, %z size modifiers */
        int is_long = 0;
        if(*f == 'l') { is_long = 1; f++; if(*f == 'l') { is_long = 2; f++; } }
        if(*f == 'z') { f++; }

        char spec = *f++;

        if(spec == 'x' || spec == 'X')
        {
            unsigned long val;
            if(is_long >= 2)
                val = va_arg(ap, unsigned long long);
            else
                val = va_arg(ap, unsigned int);

            /* count needed width */
            int width = 0;
            unsigned long tmp = val;
            do { width++; tmp >>= 4; } while(tmp);
            if(width == 0) width = 1;

            /* check for %02x style padding */
            const char *pf = f - 1;
            int pad = 0;
            {
                const char *p = fmt + 1;
                int w = 0;
                while(*p >= '0' && *p <= '9') { w = w * 10 + (*p - '0'); p++; }
                if(*p == 'l' || *p == 'z') p++;
                if(*p == 'l') p++;
                if(p == pf && w > pad) pad = w;
            }

            char tmpbuf[16];
            const char *hex = (spec == 'x') ? "0123456789abcdef" : "0123456789ABCDEF";
            for(int i = width - 1; i >= 0; i--)
                tmpbuf[i] = hex[(val >> (i * 4)) & 0xF];

            for(int i = 0; i < pad - width && pos < n - 1; i++)
                buf[pos++] = '0';
            for(int i = 0; i < width && pos < n - 1; i++)
                buf[pos++] = tmpbuf[i];
        }
        else if(spec == 'd' || spec == 'i')
        {
            long val = va_arg(ap, int);
            if(is_long) val = va_arg(ap, long);
            char tmpbuf[20];
            int neg = 0;
            unsigned long uval;
            if(val < 0) { neg = 1; uval = -val; } else { uval = val; }
            int i = 0;
            do { tmpbuf[i++] = '0' + (uval % 10); uval /= 10; } while(uval);
            if(neg) tmpbuf[i++] = '-';
            for(int j = i - 1; j >= 0 && pos < n - 1; j--)
                buf[pos++] = tmpbuf[j];
        }
        else if(spec == 's')
        {
            const char *s = va_arg(ap, const char *);
            if(!s) s = "(null)";
            while(*s && pos < n - 1)
                buf[pos++] = *s++;
        }
        else if(spec == 'u')
        {
            unsigned long val = va_arg(ap, unsigned int);
            char tmpbuf[20];
            int i = 0;
            do { tmpbuf[i++] = '0' + (val % 10); val /= 10; } while(val);
            for(int j = i - 1; j >= 0 && pos < n - 1; j--)
                buf[pos++] = tmpbuf[j];
        }
        else if(spec == 'c')
        {
            buf[pos++] = (char)va_arg(ap, int);
        }
        else
        {
            buf[pos++] = '%';
            buf[pos++] = spec;
        }
    }

    buf[pos] = '\0';
    va_end(ap);
    return (int)pos;
}

int __isoc99_sscanf(const char *str, const char *fmt, ...)
{
    if (!str || !fmt)
        return 0;

    va_list ap;
    va_start(ap, fmt);

    int matched = 0;
    const char *s = str;
    const char *f = fmt;

    while (*f) {
        if (*f != '%') {
            if (*s != *f)
                break;
            s++;
            f++;
            continue;
        }

        f++;
        /* skip width modifier */
        int width = 0;
        while (*f >= '0' && *f <= '9') {
            width = width * 10 + (*f - '0');
            f++;
        }

        if (*f == 'x' || *f == 'X') {
            /* %Nx — read up to N hex digits into unsigned int* */
            f++;
            unsigned int *dest = va_arg(ap, unsigned int *);
            unsigned int val = 0;
            int count = 0;
            while (*s && (width == 0 || count < width)) {
                char c = *s;
                unsigned int digit;
                if (c >= '0' && c <= '9')
                    digit = (unsigned int)(c - '0');
                else if (c >= 'a' && c <= 'f')
                    digit = (unsigned int)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F')
                    digit = (unsigned int)(c - 'A' + 10);
                else
                    break;
                val = (val << 4) | digit;
                s++;
                count++;
            }
            if (count > 0) {
                *dest = val;
                matched++;
            } else {
                break;
            }
        } else if (*f == 'd' || *f == 'i') {
            f++;
            int *dest = va_arg(ap, int *);
            int val = 0;
            int neg = 0;
            int count = 0;
            if (*s == '-') { neg = 1; s++; }
            else if (*s == '+') { s++; }
            while (*s >= '0' && *s <= '9') {
                val = val * 10 + (*s - '0');
                s++;
                count++;
            }
            if (count > 0) {
                *dest = neg ? -val : val;
                matched++;
            } else {
                break;
            }
        } else if (*f == 's') {
            f++;
            char *dest = va_arg(ap, char *);
            while (*s && *s != ' ' && *s != '\t' && *s != '\n') {
                *dest++ = *s++;
            }
            *dest = '\0';
            matched++;
        } else {
            break;
        }
    }

    va_end(ap);
    return matched;
}


/* ================================================================
 *  Global NVTX boot logger + filesystem root
 * ================================================================ */

static NVTX_LOGGER *g_nvtx_boot = NULL;
static EFI_FILE_PROTOCOL *g_nvtx_root = NULL;


/* ================================================================
 *  Timestamp Provider
 * ================================================================ */

static int g_time_available = 1;

static uint64_t
boot_get_time_us(void *ctx)
{
    (void)ctx;
    if(!g_time_available)
        return 0;

    EFI_TIME Time;
    EFI_STATUS Status = uefi_call_wrapper(gRT->GetTime, 2, &Time, NULL);
    if(EFI_ERROR(Status))
    {
        g_time_available = 0;
        return 0;
    }

    uint64_t us = 0;
    uint64_t days = 0;
    int y, m;

    for(y = 1970; y < Time.Year; y++)
    {
        int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        days += leap ? 366 : 365;
    }

    static const int mdays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    for(m = 1; m < Time.Month; m++)
    {
        int d = mdays[m - 1];
        if(m == 2 && (Time.Year % 4 == 0 && (Time.Year % 100 != 0 || Time.Year % 400 == 0)))
            d = 29;
        days += d;
    }
    days += Time.Day - 1;
    us = days * 86400ULL * 1000000ULL;
    us += Time.Hour * 3600ULL * 1000000ULL;
    us += Time.Minute * 60ULL * 1000000ULL;
    us += Time.Second * 1000000ULL;
    us += Time.Nanosecond / 1000;
    return us;
}


/* ================================================================
 *  UUID Provider
 * ================================================================ */

static void
boot_uuid_generate(uint8_t out[16], void *ctx)
{
    static uint64_t sequence = 1;
    (void)ctx;
    uint64_t t = boot_get_time_us(NULL);
    uint64_t seq = sequence++;
    for(int i = 0; i < 8; i++) {
        out[i] = (uint8_t)(t >> (i * 8));
        out[i + 8] = (uint8_t)(seq >> (i * 8));
    }
    /* RFC 4122 variant/version bits; this UUID is an identifier, not a key. */
    out[6] = (uint8_t)((out[6] & 0x0F) | 0x40);
    out[8] = (uint8_t)((out[8] & 0x3F) | 0x80);
}


/* ================================================================
 *  UEFI File Operations (wraps EFI_FILE_PROTOCOL)
 * ================================================================ */

typedef struct {
    EFI_FILE_PROTOCOL *handle;
    EFI_FILE_PROTOCOL *root;
    CHAR16             path[128];
} uefi_file_ctx;

static int uefi_file_open(const char *path_ascii, void **handle)
{
    if(!path_ascii || !handle || !g_nvtx_root)
        return -1;

    /* Convert ASCII path to CHAR16; accept either host-style separator. */
    CHAR16 path_wide[128];
    int i;
    for(i = 0; i < 127 && path_ascii[i]; i++)
        path_wide[i] = path_ascii[i] == '/' ? L'\\' : (CHAR16)path_ascii[i];
    if (path_ascii[i] != '\0')
        return -1;
    path_wide[i] = L'\0';

    /* Allocate file context */
    uefi_file_ctx *ctx = (uefi_file_ctx *)AllocatePool(sizeof(uefi_file_ctx));
    if(!ctx)
        return -1;

    ctx->root = g_nvtx_root;
    ctx->handle = NULL;

    /* Open file for read+write, create if missing */
    EFI_STATUS st = uefi_call_wrapper(
        g_nvtx_root->Open, 5,
        g_nvtx_root,
        &ctx->handle,
        path_wide,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        0
    );

    if(EFI_ERROR(st) || ctx->handle == NULL)
    {
        FreePool(ctx);
        return -1;
    }

    *handle = (void *)ctx;
    return 0;
}

static int uefi_file_read(void *handle, uint32_t offset, void *buf, uint32_t size)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx || !ctx->handle)
        return -1;
    EFI_STATUS st = uefi_call_wrapper(ctx->handle->SetPosition, 2,
                                      ctx->handle, (UINTN)offset);
    if (EFI_ERROR(st))
        return -1;
    UINTN read_size = size;
    st = uefi_call_wrapper(ctx->handle->Read, 3, ctx->handle, &read_size, buf);
    return (EFI_ERROR(st) || read_size != size) ? -1 : 0;
}

static int uefi_file_write(void *handle, uint32_t offset, const void *buf, uint32_t size)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx || !ctx->handle)
        return -1;
    EFI_STATUS st = uefi_call_wrapper(ctx->handle->SetPosition, 2,
                                      ctx->handle, (UINTN)offset);
    if (EFI_ERROR(st))
        return -1;
    UINTN write_size = size;
    st = uefi_call_wrapper(ctx->handle->Write, 3, ctx->handle, &write_size, (VOID *)buf);
    return (EFI_ERROR(st) || write_size != size) ? -1 : 0;
}

static int uefi_file_sync(void *handle)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx || !ctx->handle)
        return -1;
    EFI_STATUS st = uefi_call_wrapper(ctx->handle->Flush, 1, ctx->handle);
    return EFI_ERROR(st) ? -1 : 0;
}

static int uefi_file_close(void *handle)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx)
        return -1;
    int result = 0;
    if(ctx->handle) {
        EFI_STATUS st = uefi_call_wrapper(ctx->handle->Close, 1, ctx->handle);
        if (EFI_ERROR(st))
            result = -1;
    }
    FreePool(ctx);
    return result;
}

static int uefi_file_get_size(void *handle, uint32_t *out_size)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx || !ctx->handle || !out_size)
        return -1;
    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;
    UINTN InfoSize = 0;
    uefi_call_wrapper(ctx->handle->GetInfo, 4, ctx->handle, &FileInfoGuid, &InfoSize, NULL);
    if(InfoSize == 0)
        return -1;
    EFI_FILE_INFO *info = (EFI_FILE_INFO *)AllocatePool(InfoSize);
    if(!info)
        return -1;
    EFI_STATUS st = uefi_call_wrapper(ctx->handle->GetInfo, 4,
        ctx->handle, &FileInfoGuid, &InfoSize, info);
    if(EFI_ERROR(st)) { FreePool(info); return -1; }
    if (info->FileSize > UINT32_MAX) {
        FreePool(info);
        return -1;
    }
    *out_size = (uint32_t)info->FileSize;
    FreePool(info);
    return 0;
}

static int uefi_file_truncate(void *handle, uint32_t new_size)
{
    uefi_file_ctx *ctx = (uefi_file_ctx *)handle;
    if(!ctx || !ctx->handle)
        return -1;
    EFI_GUID FileInfoGuid = EFI_FILE_INFO_ID;
    UINTN InfoSize = 0;
    uefi_call_wrapper(ctx->handle->GetInfo, 4, ctx->handle, &FileInfoGuid, &InfoSize, NULL);
    if(InfoSize == 0)
        return -1;
    EFI_FILE_INFO *info = (EFI_FILE_INFO *)AllocatePool(InfoSize);
    if(!info)
        return -1;
    EFI_STATUS st = uefi_call_wrapper(ctx->handle->GetInfo, 4,
        ctx->handle, &FileInfoGuid, &InfoSize, info);
    if(EFI_ERROR(st)) { FreePool(info); return -1; }
    info->FileSize = (UINT64)new_size;
    st = uefi_call_wrapper(ctx->handle->SetInfo, 4,
        ctx->handle, &FileInfoGuid, InfoSize, info);
    FreePool(info);
    return EFI_ERROR(st) ? -1 : 0;
}


static int uefi_path_to_char16(const char *ascii, CHAR16 *wide, UINTN capacity)
{
    if (!ascii || !wide || capacity == 0)
        return -1;
    UINTN i = 0;
    while (ascii[i] && i + 1 < capacity) {
        wide[i] = ascii[i] == '/' ? L'\\' : (CHAR16)ascii[i];
        i++;
    }
    if (ascii[i] != '\0')
        return -1;
    wide[i] = L'\0';
    return 0;
}

static int uefi_read_exact_file(const char *path_ascii, uint8_t *buffer,
                                UINTN expected_size)
{
    CHAR16 path[128];
    if (!g_nvtx_root || !buffer ||
        uefi_path_to_char16(path_ascii, path, 128) != 0)
        return -1;
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS st = uefi_call_wrapper(g_nvtx_root->Open, 5,
        g_nvtx_root, &file, path, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(st) || !file)
        return -1;
    UINTN size = expected_size;
    st = uefi_call_wrapper(file->Read, 3, file, &size, buffer);
    uint8_t extra = 0;
    UINTN extra_size = 1;
    if (!EFI_ERROR(st) && size == expected_size) {
        st = uefi_call_wrapper(file->Read, 3, file, &extra_size, &extra);
        if (!EFI_ERROR(st) && extra_size != 0)
            st = EFI_COMPROMISED_DATA;
    } else {
        st = EFI_COMPROMISED_DATA;
    }
    EFI_STATUS close_status = uefi_call_wrapper(file->Close, 1, file);
    if (EFI_ERROR(st) || EFI_ERROR(close_status))
        return -1;
    return 0;
}

static int nvtx_bytes_are_zero(const uint8_t *bytes, UINTN size)
{
    uint8_t value = 0;
    for (UINTN i = 0; i < size; ++i)
        value |= bytes[i];
    return value == 0;
}

static void nvtx_secret_clear(uint8_t *bytes, UINTN size)
{
    volatile uint8_t *p = bytes;
    while (size--)
        *p++ = 0;
}

/* NVK1 = magic[4] || TPM device-key-id[16] || RSA-OAEP ciphertext[384].
 * The decrypted object is an NBKM v1 keyfile; only its 32-byte master key
 * becomes the independent NVTX HMAC key. */
static EFI_STATUS nvtx_load_integrity_key(uint8_t out_key[32])
{
    uint8_t envelope[404];
    uint8_t nbkm[114];
    uint8_t digest[32];
    EFI_STATUS status = EFI_DEVICE_ERROR;
    memset(envelope, 0, sizeof(envelope));
    memset(nbkm, 0, sizeof(nbkm));
    memset(digest, 0, sizeof(digest));

    if (uefi_read_exact_file("\\EFI\\NEBULON\\crypto\\nvtx-integrity.nvk",
                             envelope, sizeof(envelope)) != 0)
        goto done;
    if (memcmp(envelope, "NVK1", 4) != 0)
        goto done;
    status = NebTpmUnwrapDeviceKey(envelope + 20, 384, envelope + 4, nbkm);
    if (EFI_ERROR(status))
        goto done;

    /* NBKM v1 packed layout: magic/version/algorithm/key-size/key-id/salt/key. */
    if (memcmp(nbkm, "NBKM", 4) != 0 ||
        nbkm[4] != 1 || nbkm[5] != 0 ||
        nbkm[6] != 1 || nbkm[7] != 0 ||
        nbkm[8] != 32 || nbkm[9] != 0 ||
        !nvtx_bytes_are_zero(nbkm + 82, 32))
    {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    neb_sha256(nbkm + 50, 32, digest);
    if (memcmp(digest, nbkm + 10, 8) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    memcpy(out_key, nbkm + 50, 32);
    status = EFI_SUCCESS;

done:
    nvtx_secret_clear(envelope, sizeof(envelope));
    nvtx_secret_clear(nbkm, sizeof(nbkm));
    nvtx_secret_clear(digest, sizeof(digest));
    return status;
}

static int uefi_ensure_directory(const char *path)
{
    CHAR16 wide[128];
    UINTN length = 0;

    if (!g_nvtx_root || uefi_path_to_char16(path, wide, 128) != 0 ||
        wide[0] != L'\\')
        return -1;

    while (wide[length] != L'\0' && length < 127)
        length++;
    if (length == 0 || length >= 127)
        return -1;

    /*
     * UEFI Simple File System does not create missing parent directories
     * when Open() is given a multi-component path. Create each component
     * from the ESP root downward so a clean install can create log/archive.
     */
    for (UINTN i = 1; i <= length; i++) {
        if (wide[i] != L'\\' && wide[i] != L'\0')
            continue;

        CHAR16 saved = wide[i];
        wide[i] = L'\0';
        if (wide[1] != L'\0') {
            EFI_FILE_PROTOCOL *dir = NULL;
            EFI_STATUS st = uefi_call_wrapper(g_nvtx_root->Open, 5,
                g_nvtx_root, &dir, wide,
                EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                EFI_FILE_DIRECTORY);
            if (EFI_ERROR(st) || dir == NULL) {
                st = uefi_call_wrapper(g_nvtx_root->Open, 5,
                    g_nvtx_root, &dir, wide,
                    EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
            }
            if (EFI_ERROR(st) || dir == NULL) {
                wide[i] = saved;
                return -1;
            }
            st = uefi_call_wrapper(dir->Close, 1, dir);
            if (EFI_ERROR(st)) {
                wide[i] = saved;
                return -1;
            }
        }
        wide[i] = saved;
    }
    return 0;
}

static int uefi_file_list_dir(const char *dir_path, const char *ext,
                              char names[][256], uint32_t max_names,
                              uint32_t *out_count)
{
    if (!g_nvtx_root || !names || !out_count || max_names == 0)
        return -1;
    CHAR16 wide[128];
    if (uefi_path_to_char16(dir_path, wide, 128) != 0)
        return -1;
    EFI_FILE_PROTOCOL *dir = NULL;
    EFI_STATUS st = uefi_call_wrapper(g_nvtx_root->Open, 5,
        g_nvtx_root, &dir, wide, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(st) || !dir)
        return -1;

    UINTN info_capacity = sizeof(EFI_FILE_INFO) + 256 * sizeof(CHAR16);
    EFI_FILE_INFO *info = (EFI_FILE_INFO *)AllocatePool(info_capacity);
    if (!info) {
        uefi_call_wrapper(dir->Close, 1, dir);
        return -1;
    }

    uint32_t count = 0;
    size_t ext_len = ext ? strlen(ext) : 0;
    int result = 0;
    for (;;) {
        UINTN info_size = info_capacity;
        st = uefi_call_wrapper(dir->Read, 3, dir, &info_size, info);
        if (EFI_ERROR(st)) { result = -1; break; }
        if (info_size == 0) break;
        if (info->Attribute & EFI_FILE_DIRECTORY)
            continue;

        char name[256];
        UINTN n = 0;
        while (info->FileName[n] && n < sizeof(name) - 1) {
            if (info->FileName[n] > 0x7F) { n = 0; break; }
            name[n] = (char)info->FileName[n];
            n++;
        }
        if (n == 0 || info->FileName[n] != L'\0')
            continue;
        name[n] = '\0';
        if (ext_len > n || (ext_len && strcmp(name + n - ext_len, ext) != 0))
            continue;

        /* Keep the lexicographically oldest bounded set. Backup names carry
         * sortable UTC timestamps, so retention remains deterministic. */
        uint32_t pos = 0;
        while (pos < count && strcmp(names[pos], name) <= 0)
            pos++;
        if (pos >= max_names)
            continue;
        if (count < max_names)
            count++;
        for (uint32_t j = count - 1; j > pos; j--)
            memcpy(names[j], names[j - 1], 256);
        memset(names[pos], 0, 256);
        memcpy(names[pos], name, n + 1);
    }

    FreePool(info);
    EFI_STATUS close_status = uefi_call_wrapper(dir->Close, 1, dir);
    if (EFI_ERROR(close_status))
        result = -1;
    *out_count = count;
    return result;
}

static int uefi_file_delete_file(const char *path)
{
    if (!g_nvtx_root)
        return -1;
    CHAR16 wide[128];
    if (uefi_path_to_char16(path, wide, 128) != 0)
        return -1;
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS st = uefi_call_wrapper(g_nvtx_root->Open, 5,
        g_nvtx_root, &file, wide,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    if (EFI_ERROR(st) || !file)
        return -1;
    st = uefi_call_wrapper(file->Delete, 1, file);
    return EFI_ERROR(st) ? -1 : 0;
}

/* ================================================================
 *  NvtxInit — open or create Boot.nvtx
 *  NOTE: nvtx_init() stores a POINTER to ops/ts/uuid, not a copy.
 *        These must be static (or heap-allocated) to survive past
 *        NvtxInit's return.
 * ================================================================ */

static nvtx_file_ops uefi_ops = {
    .open     = uefi_file_open,
    .read     = uefi_file_read,
    .write    = uefi_file_write,
    .truncate = uefi_file_truncate,
    .sync     = uefi_file_sync,
    .close    = uefi_file_close,
    .get_size = uefi_file_get_size,
    .list_dir = uefi_file_list_dir,
    .delete_file = uefi_file_delete_file,
};

static nvtx_timestamp_provider uefi_ts = {
    .get_utc_us = boot_get_time_us,
    .context    = NULL,
};

static nvtx_uuid_provider uefi_uuid = {
    .generate = boot_uuid_generate,
    .context  = NULL,
};

EFI_STATUS
NvtxInit(
    EFI_FILE_PROTOCOL *Root
)
{
    g_nvtx_root = Root;
    EFI_STATUS Status;
    DBG_PUTS("[NVTX] ensure archive directory\\n");
    if (!Root || uefi_ensure_directory("\\EFI\\NEBULON\\log\\archive") != 0) {
        DBG_PUTS("[NVTX] archive directory unavailable\\n");
        return EFI_DEVICE_ERROR;
    }
    DBG_PUTS("[NVTX] initialize logger\\n");
    Status = nvtx_init(&g_nvtx_boot, &uefi_ops, uefi_ts, uefi_uuid);
    if (Status != NVTX_STATUS_SUCCESS) {
        DBG_PUTS("[NVTX] logger object initialization failed\\n");
        g_nvtx_boot = NULL;
        return EFI_OUT_OF_RESOURCES;
    }
    DBG_PUTS("[NVTX] logger object initialized\\n");

    uint8_t integrity_key[32];
    Status = nvtx_load_integrity_key(integrity_key);
    if (EFI_ERROR(Status)) {
        DBG_PUTS("[NVTX] vTPM integrity key unavailable\\n");
        nvtx_discard(g_nvtx_boot);
        g_nvtx_boot = NULL;
        return EFI_DEVICE_ERROR;
    }
    DBG_PUTS(nvtx_bytes_are_zero(integrity_key, sizeof(integrity_key))
             ? "[NVTX] loaded integrity key is zero\\n"
             : "[NVTX] loaded integrity key is nonzero\\n");
    enum nvtx_status key_status = nvtx_set_integrity_key(g_nvtx_boot, integrity_key);
    nvtx_secret_clear(integrity_key, sizeof(integrity_key));
    if (key_status != NVTX_STATUS_SUCCESS) {
        DBG_PUTS(key_status == NVTX_STATUS_ERROR
                 ? "[NVTX] logger unexpectedly open before key install\\n"
                 : "[NVTX] integrity key rejected as zero or invalid\\n");
        nvtx_discard(g_nvtx_boot);
        g_nvtx_boot = NULL;
        return EFI_DEVICE_ERROR;
    }
    DBG_PUTS("[NVTX] integrity key accepted\\n");

    DBG_PUTS("[NVTX] open Boot.nvtx\\n");
    Status = nvtx_open(g_nvtx_boot, "\\EFI\\NEBULON\\log\\Boot.nvtx");
    DBG_PUTS("[NVTX] open returned\\n");
    if (Status == NVTX_STATUS_SUCCESS) DBG_PUTS("[NVTX] existing log validated\\n");
    else if (Status == NVTX_STATUS_NOT_FOUND) DBG_PUTS("[NVTX] log absent; create path\\n");
    else if (Status == NVTX_STATUS_CORRUPTED) DBG_PUTS("[NVTX] existing log corrupt\\n");
    else if (Status == NVTX_STATUS_IO_ERROR) DBG_PUTS("[NVTX] existing log I/O failure\\n");
    else DBG_PUTS("[NVTX] existing log rejected\\n");
    if (Status == NVTX_STATUS_NOT_FOUND) {
        DBG_PUTS("[NVTX] create Boot.nvtx\\n");
        nvtx_builder_config cfg = {
            .output_path       = "\\EFI\\NEBULON\\log\\Boot.nvtx",
            .file_ops          = &uefi_ops,
            .timestamp         = uefi_ts,
            .uuid              = uefi_uuid,
            .machine_uuid_str  = NULL,
            .registry_version  = 0,
        };
        Status = nvtx_create_file(g_nvtx_boot, &cfg);
        DBG_PUTS("[NVTX] create returned\\n");
    }

    if (Status != NVTX_STATUS_SUCCESS) {
        /* Preserve corrupt/unsupported logs. Logging must never prevent boot. */
        DBG_PUTS("[NVTX] discard failed logger begin\\n");
        nvtx_discard(g_nvtx_boot);
        DBG_PUTS("[NVTX] discard failed logger returned\\n");
        g_nvtx_boot = NULL;
        return EFI_DEVICE_ERROR;
    }

    DBG_PUTS("[NVTX] logger ready\\n");
    return EFI_SUCCESS;
}


/* ================================================================
 *  Rotation: keep single file, drop oldest records at 100 MB
 * ================================================================ */

static void
nvtx_check_rotate(void)
{
    if(!g_nvtx_boot)
        return;

    nvtx_rotation_policy policy = {
        .max_file_size = NVTX_MAX_FILE_SIZE,
        .max_records   = 0,
    };
    (void)nvtx_rotate_backup(g_nvtx_boot,
                             "\\EFI\\NEBULON\\log\\archive",
                             5, &policy);
}


/* ================================================================
 *  NvtxLog / NvtxLogFail — convenience wrappers
 * ================================================================ */

void
NvtxLog(
    const char *ev_code,
    enum nvtx_severity sev,
    const char *comp,
    const char *src,
    const char *task,
    const char *msg
)
{
    if(g_nvtx_boot)
    {
        nvtx_write_event(g_nvtx_boot, ev_code, sev, 0, 0,
            comp, src, task, 0, 0, NULL, msg);
        nvtx_check_rotate();
    }
}


void
NvtxLogFail(
    const char *ev_code,
    enum nvtx_severity sev,
    const char *comp,
    const char *src,
    const char *task,
    const char *msg,
    uint32_t err
)
{
    if(g_nvtx_boot)
    {
        nvtx_write_event(g_nvtx_boot, ev_code, sev, 1, err,
            comp, src, task, 0, 0, NULL, msg);
        nvtx_check_rotate();
    }
}


/* ================================================================
 *  NvtxShutdown — flush and destroy
 * ================================================================ */

void
NvtxShutdown(void)
{
    if(g_nvtx_boot)
    {
        nvtx_finalize(g_nvtx_boot);
        nvtx_destroy(g_nvtx_boot);
        g_nvtx_boot = NULL;
    }
}
