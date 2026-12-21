/*
 * sha256.c - Freestanding SHA-256 Implementation
 *
 * FIPS 180-4 compliant SHA-256 for UEFI boot environment.
 * No libc dependencies beyond basic operations.
 *
 * Nebulon Security Module v3.0
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "sha256.h"

/* SHA-256 Constants */
static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
    0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
    0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
    0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR32(x, n)  (((x) >> (n)) | ((x) << (32 - (n))))
#define CH(x,y,z)    (((x) & (y)) ^ (~(x) & (z)))
#define MAJ(x,y,z)   (((x) & (y)) ^ ((x) & (z)) ^ ((y) & (z)))
#define EP0(x)        (ROR32(x, 2) ^ ROR32(x, 13) ^ ROR32(x, 22))
#define EP1(x)        (ROR32(x, 6) ^ ROR32(x, 11) ^ ROR32(x, 25))
#define SIG0(x)       (ROR32(x, 7) ^ ROR32(x, 18) ^ ((x) >> 3))
#define SIG1(x)       (ROR32(x, 17) ^ ROR32(x, 19) ^ ((x) >> 10))

static void
sha256_transform_portable(uint32_t state[8], const uint8_t block[64])
{
    uint32_t W[64];
    uint32_t a, b, c, d, e, f, g, h, t1, t2;
    int i;

    for(i = 0; i < 16; i++)
    {
        W[i] = ((uint32_t)block[i*4] << 24) |
               ((uint32_t)block[i*4+1] << 16) |
               ((uint32_t)block[i*4+2] << 8) |
               ((uint32_t)block[i*4+3]);
    }

    for(i = 16; i < 64; i++)
        W[i] = SIG1(W[i-2]) + W[i-7] + SIG0(W[i-15]) + W[i-16];

    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];

    for(i = 0; i < 64; i++)
    {
        t1 = h + EP1(e) + CH(e,f,g) + K256[i] + W[i];
        t2 = EP0(a) + MAJ(a,b,c);
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}


/*
 * Optional Intel SHA Extensions path.
 *
 * Only the compression rounds use SHA-NI instructions. The message schedule
 * remains scalar so this implementation has a small, auditable surface.
 * The target attribute confines SHA instructions to this function; the rest
 * of the crypto library remains baseline x86-64 code.
 */
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(NEB_SHA256_FORCE_PORTABLE)
#include <immintrin.h>

static int
sha256_cpu_has_sha(void)
{
    uint32_t eax, ebx, ecx, edx;

    eax = 0;
    ecx = 0;
    __asm__ volatile ("cpuid"
                      : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(eax), "c"(ecx));
    (void)ebx;
    (void)ecx;
    (void)edx;
    if (eax < 7)
        return 0;

    eax = 7;
    ecx = 0;
    __asm__ volatile ("cpuid"
                      : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(eax), "c"(ecx));
    (void)ecx;
    (void)edx;
    return (ebx & (1U << 29)) != 0;
}

__attribute__((target("sha")))
static void
sha256_transform_sha_ni(uint32_t state[8], const uint8_t block[64])
{
    uint32_t w[64];
    uint32_t a, b;
    __m128i state0, state1, message;
    uint32_t lanes0[4], lanes1[4];
    int i;

    for (i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 64; ++i) {
        a = w[i - 15];
        b = w[i - 2];
        w[i] = w[i - 16] +
               (ROR32(a, 7) ^ ROR32(a, 18) ^ (a >> 3)) +
               w[i - 7] +
               (ROR32(b, 17) ^ ROR32(b, 19) ^ (b >> 10));
    }

    /* Intrinsic lane order: ABEF and CDGH, from most to least significant. */
    state0 = _mm_set_epi32((int)state[0], (int)state[1],
                           (int)state[4], (int)state[5]);
    state1 = _mm_set_epi32((int)state[2], (int)state[3],
                           (int)state[6], (int)state[7]);

    for (i = 0; i < 64; i += 4) {
        message = _mm_set_epi32(0, 0,
            (int)(w[i + 1] + K256[i + 1]),
            (int)(w[i] + K256[i]));
        state1 = _mm_sha256rnds2_epu32(state1, state0, message);

        message = _mm_set_epi32(0, 0,
            (int)(w[i + 3] + K256[i + 3]),
            (int)(w[i + 2] + K256[i + 2]));
        state0 = _mm_sha256rnds2_epu32(state0, state1, message);
    }

    _mm_storeu_si128((__m128i *)lanes0, state0);
    _mm_storeu_si128((__m128i *)lanes1, state1);

    state[0] += lanes0[3];
    state[1] += lanes0[2];
    state[2] += lanes1[3];
    state[3] += lanes1[2];
    state[4] += lanes0[1];
    state[5] += lanes0[0];
    state[6] += lanes1[1];
    state[7] += lanes1[0];
}
#endif

static void
sha256_transform(uint32_t state[8], const uint8_t block[64], int use_sha_ni)
{
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(NEB_SHA256_FORCE_PORTABLE)
    if (use_sha_ni) {
        sha256_transform_sha_ni(state, block);
        return;
    }
#else
    (void)use_sha_ni;
#endif
    sha256_transform_portable(state, block);
}

void
sha256_init(SHA256_CTX *ctx)
{
    ctx->state[0] = 0x6a09e667;
    ctx->state[1] = 0xbb67ae85;
    ctx->state[2] = 0x3c6ef372;
    ctx->state[3] = 0xa54ff53a;
    ctx->state[4] = 0x510e527f;
    ctx->state[5] = 0x9b05688c;
    ctx->state[6] = 0x1f83d9ab;
    ctx->state[7] = 0x5be0cd19;
    ctx->count = 0;
    ctx->buf_len = 0;
}

void
sha256_update(SHA256_CTX *ctx, const uint8_t *data, size_t len)
{
    size_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(NEB_SHA256_FORCE_PORTABLE)
    int use_sha_ni = sha256_cpu_has_sha();
#else
    int use_sha_ni = 0;
#endif

    ctx->count += len;

    /* If we have buffered data, try to fill the buffer to 64 bytes */
    if(ctx->buf_len > 0)
    {
        size_t need = 64 - ctx->buf_len;
        if(len < need)
        {
            memcpy(ctx->buffer + ctx->buf_len, data, len);
            ctx->buf_len += (uint32_t)len;
            return;
        }
        memcpy(ctx->buffer + ctx->buf_len, data, need);
        sha256_transform(ctx->state, ctx->buffer, use_sha_ni);
        i = need;
        ctx->buf_len = 0;
    }

    /* Process complete 64-byte blocks */
    size_t remaining = len - i;
    size_t blocks = remaining / 64;
    for(size_t b = 0; b < blocks; b++)
    {
        sha256_transform(ctx->state, data + i, use_sha_ni);
        i += 64;
    }

    /* Buffer remaining bytes */
    ctx->buf_len = (uint32_t)(len - i);
    if(ctx->buf_len > 0)
        memcpy(ctx->buffer, data + i, ctx->buf_len);
}

void
sha256_final(SHA256_CTX *ctx, uint8_t hash[32])
{
    uint64_t bits = ctx->count * 8;
    size_t idx = (size_t)(ctx->count % 64);
    uint8_t pad[64];
    int padlen;

    /* Padding */
    padlen = (idx < 56) ? (int)(56 - idx) : (int)(120 - idx);

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;

    sha256_update(ctx, pad, (size_t)padlen);

    /* Append length in bits (big-endian) */
    uint8_t lenpad[8];
    for(int i = 7; i >= 0; i--)
        lenpad[7-i] = (uint8_t)(bits >> (i * 8));

    sha256_update(ctx, lenpad, 8);

    /* Output hash (big-endian) */
    for(int i = 0; i < 8; i++)
    {
        hash[i*4]   = (uint8_t)(ctx->state[i] >> 24);
        hash[i*4+1] = (uint8_t)(ctx->state[i] >> 16);
        hash[i*4+2] = (uint8_t)(ctx->state[i] >> 8);
        hash[i*4+3] = (uint8_t)(ctx->state[i]);
    }
}

/*
 * Public API: Single-shot SHA-256
 */
void
neb_sha256(const uint8_t *data, size_t len, uint8_t hash[32])
{
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, len);
    sha256_final(&ctx, hash);
}
