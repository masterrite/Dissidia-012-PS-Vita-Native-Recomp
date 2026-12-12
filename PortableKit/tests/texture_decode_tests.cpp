// Test 136: the texture decoder's speedups (unswizzling straight from the
// game's memory, no fill where every texel is written, the 5- and 6-bit
// channels by table) change no texel: decode_texture against a reference
// written here with the original formulas and unswizzling, for every format,
// swizzled and not.
#include "gpu/texture_decode.hpp"
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include "psprecomp/guest_memory.hpp"
#include <cstdio>
#include <random>
#include <vector>

namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
} // namespace perf
} // namespace portablekit

using namespace portablekit::gpu;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}
// The original expansions.
std::uint32_t e5650(std::uint16_t v) {
    return 0xFF000000u | ((((v >> 11u) & 0x1Fu) * 255u / 31u) << 16u) | ((((v >> 5u) & 0x3Fu) * 255u / 63u) << 8u) |
           ((v & 0x1Fu) * 255u / 31u);
}
std::uint32_t e5551(std::uint16_t v) {
    return ((((v >> 15u) & 1u) * 255u) << 24u) | ((((v >> 10u) & 0x1Fu) * 255u / 31u) << 16u) |
           ((((v >> 5u) & 0x1Fu) * 255u / 31u) << 8u) | ((v & 0x1Fu) * 255u / 31u);
}
std::uint32_t e4444(std::uint16_t v) {
    return ((((v >> 12u) & 0xFu) * 17u) << 24u) | ((((v >> 8u) & 0xFu) * 17u) << 16u) | ((((v >> 4u) & 0xFu) * 17u) << 8u) |
           ((v & 0xFu) * 17u);
}
std::uint32_t bits_of(TextureFormat f) {
    switch (f) {
    case TextureFormat::Clut4: return 4u;
    case TextureFormat::Clut8: return 8u;
    case TextureFormat::Rgba8888: case TextureFormat::Clut32: return 32u;
    default: return 16u;
    }
}
// The reference: the bytes as stored (unswizzled the original way), then
// each texel by the original formulas.
std::vector<std::uint32_t> reference(const psprecomp::GuestMemory &memory, const TextureState &t) {
    const std::uint32_t bits = bits_of(t.format), stride = t.buffer_width != 0u ? t.buffer_width : t.width;
    const std::uint32_t row_bytes = stride * bits / 8u;
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(row_bytes) * t.height);
    for (std::size_t i = 0; i < raw.size(); ++i) raw[i] = memory.load8(t.address + static_cast<std::uint32_t>(i));
    std::vector<std::uint8_t> data = raw;
    if (t.swizzled && row_bytes % 16u == 0u && t.height % 8u == 0u) {
        std::size_t offset = 0u;
        for (std::uint32_t br = 0; br < t.height / 8u; ++br)
            for (std::uint32_t bc = 0; bc < row_bytes / 16u; ++bc)
                for (std::uint32_t r = 0; r < 8u; ++r, offset += 16u)
                    for (std::uint32_t k = 0; k < 16u; ++k)
                        data[(br * 8u + r) * row_bytes + bc * 16u + k] = raw[offset + k];
    }
    const auto clut = [&](std::uint32_t index) {
        const std::uint32_t entry = ((index >> t.clut_shift) & t.clut_mask) | t.clut_offset << 4u;
        switch (t.clut_format) {
        case 0u: return e5650(memory.load16(t.clut_address + entry * 2u));
        case 1u: return e5551(memory.load16(t.clut_address + entry * 2u));
        case 2u: return e4444(memory.load16(t.clut_address + entry * 2u));
        default: return memory.load32(t.clut_address + entry * 4u);
        }
    };
    std::vector<std::uint32_t> out(static_cast<std::size_t>(t.width) * t.height, 0xFF000000u);
    for (std::uint32_t y = 0; y < t.height; ++y)
        for (std::uint32_t x = 0; x < t.width; ++x) {
            const std::size_t r = static_cast<std::size_t>(y) * row_bytes;
            const auto u16 = [&](std::size_t at) { return static_cast<std::uint16_t>(data[at] | data[at + 1u] << 8); };
            const auto u32 = [&](std::size_t at) {
                return static_cast<std::uint32_t>(data[at] | data[at + 1u] << 8 | data[at + 2u] << 16 | static_cast<std::uint32_t>(data[at + 3u]) << 24);
            };
            std::uint32_t c = 0xFF000000u;
            switch (t.format) {
            case TextureFormat::Rgba5650: c = e5650(u16(r + x * 2u)); break;
            case TextureFormat::Rgba5551: c = e5551(u16(r + x * 2u)); break;
            case TextureFormat::Rgba4444: c = e4444(u16(r + x * 2u)); break;
            case TextureFormat::Rgba8888: c = u32(r + x * 4u); break;
            case TextureFormat::Clut4: {
                if (r + x / 2u >= data.size()) break;  // (a short row reads on into the next, as the decoder always has)
                const std::uint8_t b = data[r + x / 2u];
                c = clut((x & 1u) != 0u ? b >> 4u : b & 0xFu);
                break;
            }
            case TextureFormat::Clut8: c = clut(data[r + x]); break;
            case TextureFormat::Clut16: c = clut(u16(r + x * 2u)); break;
            case TextureFormat::Clut32: c = clut(u32(r + x * 4u)); break;
            default: break;
            }
            out[static_cast<std::size_t>(y) * t.width + x] = c;
        }
    return out;
}
} // namespace

int main() {
    psprecomp::GuestMemory memory;
    // Every 16-bit value, as a 1x1 texture of each 16-bit format, through
    // decode_texture (its tables) against the original formulas.
    {
        constexpr std::uint32_t kOne = 0x08900000u;
        bool same = true;
        std::vector<std::uint32_t> got;
        for (std::uint32_t v = 0; v < 65536u && same; ++v) {
            memory.store32(kOne, v);
            for (const TextureFormat f : {TextureFormat::Rgba5650, TextureFormat::Rgba5551, TextureFormat::Rgba4444}) {
                TextureState t{};
                t.address = kOne;
                t.width = t.height = 1u;
                t.buffer_width = 1u;
                t.format = f;
                const auto u = static_cast<std::uint16_t>(v);
                const std::uint32_t want = f == TextureFormat::Rgba5650 ? e5650(u) : f == TextureFormat::Rgba5551 ? e5551(u) : e4444(u);
                same = same && decode_texture(memory, t, got) && got.size() == 1u && got[0] == want;
            }
        }
        check(same, "every 16-bit value of each 16-bit format: the original formulas' colours");
    }
    // Test 150: the GPU's own 16-bit formats read the PSP's texels as they are.
    // Every 16-bit value read as U5U6U5_BGR, U1U5U5U5_ABGR and U4U4U4U4_ABGR
    // (red in the low bits, each field scaled to 0-255) against decode_texture:
    // the same colour within one step of 255 (the GPU scales a field exactly,
    // the decoder by its tables).
    {
        constexpr std::uint32_t kOne = 0x08900000u;
        bool same = true;
        std::vector<std::uint32_t> got;
        const auto scale = [](unsigned v, unsigned max) { return (v * 255u + max / 2u) / max; };
        for (std::uint32_t v = 0; v < 65536u && same; ++v) {
            memory.store32(kOne, v);
            for (const TextureFormat f : {TextureFormat::Rgba5650, TextureFormat::Rgba5551, TextureFormat::Rgba4444}) {
                TextureState t{};
                t.address = kOne;
                t.width = t.height = 1u;
                t.buffer_width = 1u;
                t.format = f;
                unsigned r, g, b, a;
                if (f == TextureFormat::Rgba5650) {
                    r = scale(v & 31u, 31u); g = scale((v >> 5u) & 63u, 63u); b = scale((v >> 11u) & 31u, 31u); a = 255u;
                } else if (f == TextureFormat::Rgba5551) {
                    r = scale(v & 31u, 31u); g = scale((v >> 5u) & 31u, 31u); b = scale((v >> 10u) & 31u, 31u);
                    a = (v & 0x8000u) != 0u ? 255u : 0u;
                } else {
                    r = scale(v & 15u, 15u); g = scale((v >> 4u) & 15u, 15u); b = scale((v >> 8u) & 15u, 15u);
                    a = scale((v >> 12u) & 15u, 15u);
                }
                if (!decode_texture(memory, t, got) || got.size() != 1u) { same = false; break; }
                const std::uint32_t c = got[0];
                const auto near = [](unsigned x, unsigned y) { return (x > y ? x - y : y - x) <= 1u; };
                same = same && near(c & 0xFFu, r) && near((c >> 8u) & 0xFFu, g) && near((c >> 16u) & 0xFFu, b) &&
                       near(c >> 24u, a);
            }
        }
        check(same, "every 16-bit value: the GPU's U5U6U5_BGR, U1U5U5U5_ABGR and U4U4U4U4_ABGR read it as decoded");
    }
    // Test 152: copy_rows16 against decode_texture for a 512 x 512 texture in
    // rows of 480 texels (each row reading on into the next), and in rows of
    // 512, each 16-bit format, random texels: each copied texel read as the GPU
    // reads its 16-bit format, the same colour as decoded (within 1/255).
    {
        constexpr std::uint32_t kAt = 0x09000000u;
        std::uint32_t seed = 152u;
        for (std::uint32_t i = 0; i < 512u * 512u; i += 2u) {
            seed = seed * 1664525u + 1013904223u;
            memory.store32(kAt + i * 2u, seed);
        }
        const auto scale = [](unsigned v, unsigned max) { return (v * 255u + max / 2u) / max; };
        const auto near = [](unsigned x, unsigned y) { return (x > y ? x - y : y - x) <= 1u; };
        bool same = true;
        for (const std::uint32_t rows : {480u, 512u})
            for (const TextureFormat f : {TextureFormat::Rgba5650, TextureFormat::Rgba5551, TextureFormat::Rgba4444}) {
                TextureState t{};
                t.address = kAt;
                t.width = t.height = 512u;
                t.buffer_width = rows;
                t.format = f;
                std::vector<std::uint32_t> decoded;
                std::vector<std::uint16_t> copied(512u * 512u);
                const std::size_t total = static_cast<std::size_t>(rows) * 512u * 2u;
                const auto *source = reinterpret_cast<const std::uint16_t *>(memory.raw_pointer(kAt, total));
                if (source == nullptr || !decode_texture(memory, t, decoded)) { same = false; continue; }
                copy_rows16(source, rows, 512u, 512u, copied.data(), 512u, f);
                for (std::size_t i = 0; i < copied.size() && same; ++i) {
                    const unsigned v = copied[i];
                    unsigned r, g, b, a;
                    if (f == TextureFormat::Rgba5650) {
                        r = scale(v & 31u, 31u); g = scale((v >> 5u) & 63u, 63u); b = scale((v >> 11u) & 31u, 31u); a = 255u;
                    } else if (f == TextureFormat::Rgba5551) {
                        r = scale(v & 31u, 31u); g = scale((v >> 5u) & 31u, 31u); b = scale((v >> 10u) & 31u, 31u);
                        a = (v & 0x8000u) != 0u ? 255u : 0u;
                    } else {
                        r = scale(v & 15u, 15u); g = scale((v >> 4u) & 15u, 15u); b = scale((v >> 8u) & 15u, 15u);
                        a = scale((v >> 12u) & 15u, 15u);
                    }
                    const std::uint32_t c = decoded[i];
                    same = near(c & 0xFFu, r) && near((c >> 8u) & 0xFFu, g) && near((c >> 16u) & 0xFFu, b) && near(c >> 24u, a);
                }
            }
        check(same, "copy_rows16: 512 x 512 in rows of 480 and of 512, each 16-bit format, as decode_texture decodes it");
    }
    // Test 154: the two rectangles (texels with alpha; with alpha and colour)
    // from copy_rows16 and from paletted_boxes, against those of the texels
    // decode_texture gives, for textures transparent outside a rectangle of
    // their own, with colourless texels inside.
    {
        const auto expected = [](const std::vector<std::uint32_t> &c, unsigned w, unsigned h, std::int16_t *a,
                                 std::int16_t *l) {
            int ax0 = 0x7FFF, ay0 = 0x7FFF, ax1 = -1, ay1 = -1, lx0 = 0x7FFF, ly0 = 0x7FFF, lx1 = -1, ly1 = -1;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x) {
                    const std::uint32_t v = c[static_cast<std::size_t>(y) * w + x];
                    if ((v >> 24u) == 0u) continue;
                    const int ix = static_cast<int>(x), iy = static_cast<int>(y);
                    ax0 = std::min(ax0, ix); ax1 = std::max(ax1, ix); ay0 = std::min(ay0, iy); ay1 = std::max(ay1, iy);
                    if ((v & 0xFFFFFFu) == 0u) continue;
                    lx0 = std::min(lx0, ix); lx1 = std::max(lx1, ix); ly0 = std::min(ly0, iy); ly1 = std::max(ly1, iy);
                }
            const auto put = [](std::int16_t *b, int x0, int y0, int x1, int y1) {
                b[0] = static_cast<std::int16_t>(x1 < 0 ? 0 : x0); b[1] = static_cast<std::int16_t>(y1 < 0 ? 0 : y0);
                b[2] = static_cast<std::int16_t>(x1); b[3] = static_cast<std::int16_t>(y1);
            };
            put(a, ax0, ay0, ax1, ay1);
            put(l, lx0, ly0, lx1, ly1);
        };
        constexpr std::uint32_t kAt = 0x09100000u, kClut = 0x09300000u;
        std::uint32_t seed = 154u;
        const auto next = [&seed]() { return seed = seed * 1664525u + 1013904223u; };
        bool same = true;
        int cases = 0;
        for (int round = 0; round < 24 && same; ++round) {
            const unsigned w = 512u, h = 256u;
            const unsigned x0 = next() % 300u, y0 = next() % 150u, x1 = x0 + 1u + next() % 200u, y1 = y0 + 1u + next() % 100u;
            // 16-bit, in rows of 480 and of 512.
            for (const std::uint32_t rows : {480u, 512u})
                for (const TextureFormat f : {TextureFormat::Rgba5551, TextureFormat::Rgba4444, TextureFormat::Rgba5650}) {
                    for (std::uint32_t y = 0; y < h; ++y)
                        for (std::uint32_t x = 0; x < rows; ++x) {
                            const std::uint32_t i = y * rows + x;
                            const bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
                            std::uint16_t v = static_cast<std::uint16_t>(next() >> 8u);
                            if (!inside) v = 0u;                                // transparent and colourless
                            else if ((next() & 7u) == 0u) v &= f == TextureFormat::Rgba5551 ? 0x8000u : 0xF000u;  // colourless
                            if (inside && f == TextureFormat::Rgba5551) v |= 0x8000u;
                            memory.store16(kAt + i * 2u, v);
                        }
                    TextureState t{};
                    t.address = kAt; t.width = w; t.height = h; t.buffer_width = rows; t.format = f;
                    std::vector<std::uint32_t> decoded;
                    std::vector<std::uint16_t> copied(static_cast<std::size_t>(w) * h);
                    const auto *source = reinterpret_cast<const std::uint16_t *>(
                        memory.raw_pointer(kAt, static_cast<std::size_t>(rows) * h * 2u));
                    std::int16_t a[4], l[4], ea[4], el[4];
                    if (source == nullptr || !decode_texture(memory, t, decoded)) { same = false; break; }
                    copy_rows16(source, rows, w, h, copied.data(), w, f, a, l);
                    expected(decoded, w, h, ea, el);
                    same = std::equal(a, a + 4, ea) && std::equal(l, l + 4, el);
                    ++cases;
                    if (!same) std::printf("  16-bit format %u rows %u: got %d %d %d %d / %d %d %d %d, wanted %d %d %d %d / %d %d %d %d\n",
                                           static_cast<unsigned>(f), rows, a[0], a[1], a[2], a[3], l[0], l[1], l[2], l[3],
                                           ea[0], ea[1], ea[2], ea[3], el[0], el[1], el[2], el[3]);
                }
            // A palette: entry 0 transparent, 1 colourless, the rest coloured,
            // a few more transparent; 4- and 8-bit indices.
            for (std::uint32_t i = 0; i < 256u; ++i) {
                std::uint32_t c = 0xFF000000u | (next() & 0xFFFFFFu) | 1u;
                if (i == 0u || (i > 1u && (next() & 15u) == 0u)) c = 0x00123456u;
                if (i == 1u) c = 0xFF000000u;
                memory.store32(kClut + i * 4u, c);
            }
            for (const bool four : {false, true}) {
                const std::uint32_t row_bytes = four ? w / 2u : w;
                for (std::uint32_t y = 0; y < h; ++y)
                    for (std::uint32_t x = 0; x < w; ++x) {
                        const bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
                        const std::uint8_t index = static_cast<std::uint8_t>(inside ? next() % (four ? 16u : 256u) : 0u);
                        const std::uint32_t at = kAt + y * row_bytes + (four ? x / 2u : x);
                        if (four) {
                            const std::uint8_t old_byte = memory.load8(at);
                            memory.store8(at, static_cast<std::uint8_t>((x & 1u) ? (old_byte & 0x0Fu) | index << 4u
                                                                               : (old_byte & 0xF0u) | index));
                        } else {
                            memory.store8(at, index);
                        }
                    }
                TextureState t{};
                t.address = kAt; t.width = w; t.height = h; t.buffer_width = w;
                t.format = four ? TextureFormat::Clut4 : TextureFormat::Clut8;
                t.clut_address = kClut; t.clut_format = 3u; t.clut_mask = 0xFFu; t.clut_shift = 0u; t.clut_offset = 0u;
                t.clut_load_bytes = 1024u;
                std::vector<std::uint32_t> decoded;
                if (!decode_texture(memory, t, decoded)) { same = false; break; }
                std::uint32_t palette[256];
                for (std::uint32_t i = 0; i < 256u; ++i) palette[i] = memory.load32(kClut + i * 4u);
                const auto *rows = memory.raw_pointer(kAt, static_cast<std::size_t>(row_bytes) * h);
                std::int16_t a[4], l[4], ea[4], el[4];
                paletted_boxes(rows, row_bytes, w, h, four, palette, a, l);
                expected(decoded, w, h, ea, el);
                same = same && std::equal(a, a + 4, ea) && std::equal(l, l + 4, el);
                ++cases;
                if (!same) std::printf("  palette %s: got %d %d %d %d / %d %d %d %d, wanted %d %d %d %d / %d %d %d %d\n",
                                       four ? "4-bit" : "8-bit", a[0], a[1], a[2], a[3], l[0], l[1], l[2], l[3],
                                       ea[0], ea[1], ea[2], ea[3], el[0], el[1], el[2], el[3]);
            }
        }
        std::printf("%d textures' rectangles compared with their decoded texels'\n", cases);
        check(same, "copy_rows16's and paletted_boxes' rectangles: those of decode_texture's texels");
    }
    std::mt19937 random(136u);
    constexpr std::uint32_t kTexture = 0x08800000u, kClut = 0x08A00000u;
    for (std::uint32_t i = 0; i < (1u << 20u); i += 4u) memory.store32(kTexture + i, random());
    for (std::uint32_t i = 0; i < 2048u; i += 4u) memory.store32(kClut + i, random());
    const TextureFormat formats[] = {TextureFormat::Rgba5650, TextureFormat::Rgba5551, TextureFormat::Rgba4444,
                                     TextureFormat::Rgba8888, TextureFormat::Clut4,    TextureFormat::Clut8,
                                     TextureFormat::Clut16,   TextureFormat::Clut32};
    struct Size {
        std::uint16_t w, h;
        std::uint32_t buffer;
    };
    const Size sizes[] = {{512, 512, 512}, {64, 32, 64}, {3, 8, 3}, {48, 16, 64}};
    int compared = 0;
    for (const TextureFormat f : formats)
        for (const Size z : sizes)
            for (int sw = 0; sw < 2; ++sw)
                for (std::uint32_t cf = 0; cf < 4u; ++cf) {
                    TextureState t{};
                    t.address = kTexture;
                    t.width = z.w;
                    t.height = z.h;
                    t.buffer_width = z.buffer;
                    t.format = f;
                    t.swizzled = sw != 0;
                    t.clut_address = kClut;
                    t.clut_format = cf;
                    t.clut_shift = 0u;
                    t.clut_mask = 0xFFu;
                    t.clut_offset = 0u;
                    std::vector<std::uint32_t> got;
                    if (!decode_texture(memory, t, got)) continue;
                    const std::vector<std::uint32_t> want = reference(memory, t);
                    ++compared;
                    if (got != want) {
                        std::printf("FAIL: format %d, %ux%u (buffer %u), %s, palette format %u\n", static_cast<int>(f), z.w,
                                    z.h, z.buffer, sw ? "swizzled" : "linear", cf);
                        ++failures;
                    }
                }
    std::printf("%d textures compared texel by texel\n", compared);
    if (failures == 0) std::printf("texture decode tests passed\n");
    return failures == 0 ? 0 : 1;
}
