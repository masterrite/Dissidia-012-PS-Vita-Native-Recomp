// The inputs of every measurement, made the same way by the PSP program that records the results and by the tools that
// read them: the file holds results only.
#pragma once
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t s; } Rng;
static inline uint32_t rng_next(Rng *r) {
    uint32_t x = r->s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return r->s = x;
}
static inline uint32_t rng_mix(Rng *r) { return rng_next(r) * 0x9E3779B1u; }

enum { kClassPlain, kClassNear, kClassWide, kClassEdges, kClassCancel, kClassShort, kClasses };

static const uint32_t kEdges[32] = {
    0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x40000000u, 0xC0000000u, 0x7F800000u, 0xFF800000u,
    0x7FC00000u, 0xFFC00000u, 0x7F800001u, 0xFF800001u, 0x7FFFFFFFu, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x00800000u,
    0x80800000u, 0x00800001u, 0x007FFFFFu, 0x807FFFFFu, 0x00000001u, 0x80000001u, 0x3F7FFFFFu, 0x3F800001u,
    0x3F000000u, 0x7E800000u, 0x7F000000u, 0x01000000u, 0x1F800000u, 0x5F800000u, 0x4B000000u, 0x4F000000u};

static inline uint32_t make_float(uint32_t sign, uint32_t exponent, uint32_t mantissa) {
    return sign << 31 | exponent << 23 | (mantissa & 0x7FFFFFu);
}

// `count` inputs of one case.
static inline void make_case(Rng *r, int kind, uint32_t *v, int count) {
    for (int i = 0; i < count; ++i) {
        const uint32_t a = rng_mix(r), b = rng_mix(r);
        const uint32_t sign = b >> 31, m = a >> 9;
        switch (kind) {
        case kClassPlain: v[i] = make_float(sign, 118u + ((b >> 8) & 15u), m); break;
        case kClassNear: v[i] = make_float(sign, 126u + ((b >> 8) & 1u), m); break;
        case kClassWide: v[i] = make_float(sign, 1u + ((b >> 8) % 254u), m); break;
        case kClassEdges: v[i] = (b & 0x10000u) != 0u ? kEdges[(b >> 8) & 31u] : make_float(sign, 120u + ((b >> 8) & 15u), m); break;
        case kClassCancel: v[i] = make_float(sign, 124u + ((b >> 8) & 7u), m); break;
        default: v[i] = make_float(sign, 122u + ((b >> 8) & 7u), m & (0x7FFFFFu << ((b >> 16) % 23u))); break;
        }
    }
    if (kind == kClassCancel) {
        // The second half of each group of four undoes the first but for a few of the last bits.
        for (int i = 0; i + 1 < count; i += 2) {
            const uint32_t b = rng_mix(r);
            const int whole = (i >> 2) & 1;  // one factor with its sign turned, the other as it is
            v[i + 1] = v[i] ^ (whole ? 0u : 0x80000000u);
            if ((b & 0x300u) != 0u) v[i + 1] ^= (b >> 16) & ((1u << (1u + ((b >> 12) & 7u))) - 1u);
        }
    }
}

// The file: sections one after the other, each a name of 16 bytes, how it is kept, a count, two numbers of its own, then
// its data; a section named "end" closes it.
enum { kPlainWords = 1, kSmooth = 2 };  // kSmooth: bytes of the second difference, see put_smooth
typedef struct {
    char name[16];
    uint32_t kind, count, a, b;
} Section;
#define FILE_MAGIC "D012VFPU"
#define FILE_VERSION 1u

enum { kRawCases = 8192, kSumCases = 65536, kSumBlock = 1024 };

static inline uint32_t sum_word(uint32_t h, uint32_t v) {
    h = (h ^ v) * 0x01000193u;
    return h ^ (h >> 15);
}
