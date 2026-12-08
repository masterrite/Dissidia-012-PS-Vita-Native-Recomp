#pragma once

#include "gpu/ge_state.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace portablekit::gpu {

// Indices on their way into the frame's index buffer: made here, in a block that stays in the first-level
// cache, and copied over a block at a time.
class IndexOut {
public:
    explicit IndexOut(std::uint16_t *to) : to_(to) {}
    void triangle(std::uint16_t a, std::uint16_t b, std::uint16_t c) {
        if (n_ + 3u > kChunk) flush();
        block_[n_] = a;
        block_[n_ + 1u] = b;
        block_[n_ + 2u] = c;
        n_ += 3u;
    }
    void one(std::uint16_t a) {
        if (n_ == kChunk) flush();
        block_[n_++] = a;
    }
    std::uint32_t finish() {
        flush();
        return written_;
    }

private:
    static constexpr std::uint32_t kChunk = 510u;  // (a whole number of triangles)
    void flush() {
        if (n_ == 0u) return;
        std::memcpy(to_ + written_, block_, n_ * sizeof(std::uint16_t));
        written_ += n_;
        n_ = 0u;
    }
    alignas(8) std::uint16_t block_[kChunk];
    std::uint32_t n_{}, written_{};
    std::uint16_t *to_;
};

// The triangles of `count` vertices drawn as `primitive`, as a triangle list numbered from `base`; returns
// how many indices it wrote.
inline std::uint32_t triangle_list(PrimitiveType primitive, const std::uint16_t *indices, std::uint32_t count,
                                   std::uint32_t base, std::uint16_t *to) {
    const auto at = [indices, base](std::uint32_t k) {
        return static_cast<std::uint16_t>(base + (indices != nullptr ? indices[k] : k));
    };
    IndexOut out(to);
    if (primitive == PrimitiveType::TriangleStrip) {
        for (std::uint32_t k = 0; k + 2u < count; ++k) {
            // Every other triangle of a strip is wound the other way round.
            out.triangle(at(k + (k & 1u)), at(k + 1u - (k & 1u)), at(k + 2u));
        }
    } else if (primitive == PrimitiveType::TriangleFan) {
        for (std::uint32_t k = 1; k + 1u < count; ++k) out.triangle(at(0u), at(k), at(k + 1u));
    } else {
        for (std::uint32_t k = 0; k + 2u < count; k += 3u) out.triangle(at(k), at(k + 1u), at(k + 2u));
    }
    return out.finish();
}

inline std::uint32_t triangle_list_size(PrimitiveType primitive, std::uint32_t count) {
    if (count < 3u) return 0u;
    if (primitive == PrimitiveType::TriangleStrip || primitive == PrimitiveType::TriangleFan) return (count - 2u) * 3u;
    return count / 3u * 3u;
}

// A strip's list repeats every two triangles, + base + k, three words a pair; a list without indices is base
// + 0, 1, 2...; with indices, base + each.
inline std::uint32_t lane_add(std::uint32_t a, std::uint32_t b) {
    return ((a & 0x7FFF7FFFu) + (b & 0x7FFF7FFFu)) ^ ((a ^ b) & 0x80008000u);
}

inline std::uint32_t triangle_list_fast(PrimitiveType primitive, const std::uint16_t *indices, std::uint32_t count,
                                        std::uint32_t base, std::uint16_t *to) {
    constexpr std::uint32_t kBlock = 504u;  // a whole number of 6-index pairs (and of 12)
    alignas(8) std::uint16_t block[kBlock];
    std::uint32_t n = 0u, written = 0u;
    const auto flush = [&] {
        std::memcpy(to + written, block, n * sizeof(std::uint16_t));
        written += n;
        n = 0u;
    };
    const auto word = [&](std::uint32_t w) {  // two indices; n is even here
        std::memcpy(block + n, &w, sizeof w);
        n += 2u;
    };
    const auto one = [&](std::uint32_t i) { block[n++] = static_cast<std::uint16_t>(i); };
    const std::uint32_t b16 = base & 0xFFFFu, both = b16 * 0x00010001u;
    const auto pair = [](std::uint32_t lo, std::uint32_t hi) { return (lo & 0xFFFFu) | (hi << 16u); };
    if (primitive == PrimitiveType::TriangleStrip) {
        if (count < 3u) return 0u;
        const std::uint32_t triangles = count - 2u;
        std::uint32_t k = 0u;
        for (; k + 1u < triangles; k += 2u) {  // triangles k and k+1 (k even)
            if (n + 6u > kBlock) flush();
            if (indices == nullptr) {
                const std::uint32_t v = lane_add(both, (k & 0xFFFFu) * 0x00010001u);
                word(lane_add(v, 0x00010000u));
                word(lane_add(v, 0x00020002u));
                word(lane_add(v, 0x00030001u));
            } else {
                const std::uint32_t i0 = indices[k], i1 = indices[k + 1u], i2 = indices[k + 2u], i3 = indices[k + 3u];
                word(lane_add(pair(i0, i1), both));
                word(lane_add(pair(i2, i2), both));
                word(lane_add(pair(i1, i3), both));
            }
        }
        if (k < triangles) {  // the last, k even: wound as it comes
            if (n + 3u > kBlock) flush();
            for (std::uint32_t j = 0; j < 3u; ++j) one(base + (indices != nullptr ? indices[k + j] : k + j));
        }
    } else if (primitive == PrimitiveType::TriangleFan) {
        for (std::uint32_t k = 1; k + 1u < count; ++k) {
            if (n + 3u > kBlock) flush();
            one(base + (indices != nullptr ? indices[0] : 0u));
            one(base + (indices != nullptr ? indices[k] : k));
            one(base + (indices != nullptr ? indices[k + 1u] : k + 1u));
        }
    } else {
        const std::uint32_t total = count / 3u * 3u;
        std::uint32_t i = 0u;
        for (; i + 6u <= total; i += 6u) {  // two triangles
            if (n + 6u > kBlock) flush();
            if (indices == nullptr) {
                const std::uint32_t v = lane_add(both, (i & 0xFFFFu) * 0x00010001u);
                word(lane_add(v, 0x00010000u));
                word(lane_add(v, 0x00030002u));
                word(lane_add(v, 0x00050004u));
            } else {
                for (std::uint32_t j = 0; j < 6u; j += 2u) {
                    std::uint32_t source;
                    std::memcpy(&source, indices + i + j, sizeof source);
                    word(lane_add(source, both));
                }
            }
        }
        if (i < total) {  // one triangle left
            if (n + 3u > kBlock) flush();
            for (std::uint32_t j = 0; j < 3u; ++j) one(base + (indices != nullptr ? indices[i + j] : i + j));
        }
    }
    flush();
    return written;
}


// Here the source is asked for 256 bytes ahead, and 64 bytes go at a time as four 16-byte NEON loads then
// four stores, so the waits on memory overlap and the stores leave in bursts.
inline void copy_vertices(void *to, const void *from, std::size_t n) {
    auto *d = static_cast<unsigned char *>(to);
    const auto *s = static_cast<const unsigned char *>(from);
    constexpr std::size_t kAhead = 256u, kLine = 32u;
    for (std::size_t a = 0; a < kAhead && a < n; a += kLine) __builtin_prefetch(s + a);
    std::size_t i = 0;
    for (; i + 64u <= n; i += 64u) {
        if (i + kAhead < n) {
            __builtin_prefetch(s + i + kAhead);
            __builtin_prefetch(s + i + kAhead + kLine);
        }
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint8x16_t a = vld1q_u8(s + i), b = vld1q_u8(s + i + 16u), c = vld1q_u8(s + i + 32u),
                         e = vld1q_u8(s + i + 48u);
        vst1q_u8(d + i, a);
        vst1q_u8(d + i + 16u, b);
        vst1q_u8(d + i + 32u, c);
        vst1q_u8(d + i + 48u, e);
#else
        unsigned char block[64];
        std::memcpy(block, s + i, 64u);
        std::memcpy(d + i, block, 64u);
#endif
    }
    for (; i + 16u <= n; i += 16u) {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        vst1q_u8(d + i, vld1q_u8(s + i));
#else
        std::memcpy(d + i, s + i, 16u);
#endif
    }
    if (i < n) std::memcpy(d + i, s + i, n - i);
}
// Where a draw's vertices go in the frame's ring, and whether they fit: a resident draw's go nowhere there; a
// ring draw that joins its batch goes after the batch's vertices, one that begins a batch at the ring's next
// 32-byte boundary.
inline std::size_t ring_vertex_at(bool resident, bool join, const std::uint8_t *batch_vertices, std::uint32_t batch_count,
                           std::uint32_t stride, const std::uint8_t *ring, std::size_t ring_used) {
    if (resident) return 0u;
    if (join) return static_cast<std::size_t>(batch_vertices + static_cast<std::size_t>(batch_count) * stride - ring);
    return (ring_used + 31u) & ~std::size_t{31u};
}
inline bool ring_fits(bool resident, std::size_t vertex_at, std::size_t vertex_bytes, std::size_t ring_bytes) {
    return resident || vertex_at + vertex_bytes <= ring_bytes;
}


inline bool render_read_size_ok(std::uint32_t texture_format, std::uint32_t buffer_format, bool palette_read) {
    if (palette_read) return buffer_format <= 2u;
    const auto bytes = [](std::uint32_t format) { return format == 3u ? 4u : 2u; };
    return texture_format <= 3u && buffer_format <= 3u && bytes(texture_format) == bytes(buffer_format);
}

} // namespace portablekit::gpu
