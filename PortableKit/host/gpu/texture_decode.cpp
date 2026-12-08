#include "../profile.hpp"
#include "texture_decode.hpp"

#include "perf/frame_stats.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace portablekit::gpu {
namespace {

namespace {
struct ChannelTables {
    std::uint8_t five[32];
    std::uint8_t six[64];
    ChannelTables() {
        for (std::uint32_t v = 0; v < 32u; ++v) five[v] = static_cast<std::uint8_t>(v * 255u / 31u);
        for (std::uint32_t v = 0; v < 64u; ++v) six[v] = static_cast<std::uint8_t>(v * 255u / 63u);
    }
};
const ChannelTables g_channel;
} // namespace

std::uint32_t expand_5650(std::uint16_t value) {
    const std::uint32_t r = g_channel.five[value & 0x1Fu];
    const std::uint32_t g = g_channel.six[(value >> 5u) & 0x3Fu];
    const std::uint32_t b = g_channel.five[(value >> 11u) & 0x1Fu];
    return 0xFF000000u | (b << 16u) | (g << 8u) | r;
}

std::uint32_t expand_5551(std::uint16_t value) {
    const std::uint32_t r = g_channel.five[value & 0x1Fu];
    const std::uint32_t g = g_channel.five[(value >> 5u) & 0x1Fu];
    const std::uint32_t b = g_channel.five[(value >> 10u) & 0x1Fu];
    const std::uint32_t a = ((value >> 15u) & 1u) * 255u;
    return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

std::uint32_t expand_4444(std::uint16_t value) {
    const std::uint32_t r = (value & 0xFu) * 17u;
    const std::uint32_t g = ((value >> 4u) & 0xFu) * 17u;
    const std::uint32_t b = ((value >> 8u) & 0xFu) * 17u;
    const std::uint32_t a = ((value >> 12u) & 0xFu) * 17u;
    return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

// Bits per texel for the format, or 0 for the block-compressed ones.
std::uint32_t bits_per_texel(TextureFormat format) {
    switch (format) {
    case TextureFormat::Clut4: return 4u;
    case TextureFormat::Clut8: return 8u;
    case TextureFormat::Rgba5650:
    case TextureFormat::Rgba5551:
    case TextureFormat::Rgba4444:
    case TextureFormat::Clut16: return 16u;
    case TextureFormat::Rgba8888:
    case TextureFormat::Clut32: return 32u;
    default: return 0u;
    }
}

bool fast_decode() {
    static const bool fast = portablekit::env("NO_FAST_TEXTURE_DECODE") == nullptr;
    return fast;
}

bool reuse_buffers() {
    static const bool no_reuse = portablekit::env("NO_BUFFER_REUSE") != nullptr;
    return !no_reuse && !perf::alternate_off(perf::NewPath::Reuse);
}

// Swizzled textures are stored as 16-byte wide, 8-row blocks.
bool unswizzle_from(const std::uint8_t *source, std::size_t size, std::uint8_t *data, std::uint32_t row_bytes,
                    std::uint32_t rows) {
    if (row_bytes % 16u != 0u || rows % 8u != 0u) return false;
    const std::uint32_t block_columns = row_bytes / 16u;
    std::size_t offset = 0u;
    for (std::uint32_t block_row = 0; block_row < rows / 8u; ++block_row) {
        for (std::uint32_t block_column = 0; block_column < block_columns; ++block_column) {
            std::uint8_t *to = data + static_cast<std::size_t>(block_row * 8u) * row_bytes +
                               static_cast<std::size_t>(block_column) * 16u;
            if (offset + 128u > size) return true;  // (as unswizzle: what is there)
            for (std::uint32_t row = 0; row < 8u; ++row, offset += 16u, to += row_bytes) std::memcpy(to, source + offset, 16u);
        }
    }
    return true;
}

void unswizzle(std::vector<std::uint8_t> &data, std::uint32_t row_bytes, std::uint32_t rows) {
    if (row_bytes % 16u != 0u || rows % 8u != 0u) return;
    thread_local std::vector<std::uint8_t> kept;
    std::vector<std::uint8_t> fresh;
    std::vector<std::uint8_t> &source = reuse_buffers() ? kept : fresh;
    source.assign(data.begin(), data.end());
    const std::uint32_t block_columns = row_bytes / 16u;
    std::size_t offset = 0u;
    for (std::uint32_t block_row = 0; block_row < rows / 8u; ++block_row) {
        for (std::uint32_t block_column = 0; block_column < block_columns; ++block_column) {
            for (std::uint32_t row = 0; row < 8u; ++row) {
                const std::size_t destination = static_cast<std::size_t>(block_row * 8u + row) * row_bytes +
                                                static_cast<std::size_t>(block_column) * 16u;
                if (offset + 16u > source.size() || destination + 16u > data.size()) return;
                std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(offset), 16u,
                            data.begin() + static_cast<std::ptrdiff_t>(destination));
                offset += 16u;
            }
        }
    }
}

std::uint32_t read_clut(const GuestMemory &memory, const TextureState &texture, std::uint32_t index) {
    const std::uint32_t entry = ((index >> texture.clut_shift) & texture.clut_mask) | texture.clut_offset << 4u;
    switch (texture.clut_format) {
    case 0u: return expand_5650(memory.load16(texture.clut_address + entry * 2u));
    case 1u: return expand_5551(memory.load16(texture.clut_address + entry * 2u));
    case 2u: return expand_4444(memory.load16(texture.clut_address + entry * 2u));
    default: return memory.load32(texture.clut_address + entry * 4u);
    }
}

// read_clut over a copy of the CLUT's first 512 entries.
std::uint32_t read_clut_copy(const std::vector<std::uint8_t> &clut, const TextureState &texture, std::uint32_t index) {
    const std::uint32_t entry = ((index >> texture.clut_shift) & texture.clut_mask) | texture.clut_offset << 4u;
    const std::size_t size = texture.clut_format == 3u ? 4u : 2u;
    const std::size_t at = static_cast<std::size_t>(entry) * size;
    if (at + size > clut.size()) return 0xFF000000u;  // not reached: entries stay below 512
    std::uint32_t value = 0u;
    std::memcpy(&value, clut.data() + at, size);
    switch (texture.clut_format) {
    case 0u: return expand_5650(static_cast<std::uint16_t>(value));
    case 1u: return expand_5551(static_cast<std::uint16_t>(value));
    case 2u: return expand_4444(static_cast<std::uint16_t>(value));
    default: return value;
    }
}

// A DXT endpoint colour: RGB565 with red in the top bits, the block formats' own order, unlike the GE's 5650
// texels, which keep red in the low bits.
std::uint32_t expand_dxt_565(std::uint16_t value) {
    const std::uint32_t r = ((value >> 11u) & 0x1Fu) * 255u / 31u;
    const std::uint32_t g = ((value >> 5u) & 0x3Fu) * 255u / 63u;
    const std::uint32_t b = (value & 0x1Fu) * 255u / 31u;
    return (b << 16u) | (g << 8u) | r;
}

// One 4x4 block as the PSP stores it, which is not the PC's DXT layout:
//
// colour part, 8 bytes: 4 bytes of 2-bit indices, one byte per row with the leftmost texel in the low bits,
// then the two RGB565 endpoints DXT3, 8 more bytes:  4-bit alphas, one 16-bit word per row DXT5, 8 more
// bytes:  48 bits of 3-bit alpha indices, then the two alpha endpoints
//
// The DXT1 layout is traced from the game: The Boss Face's 64x128 and The Boss Body's 256x128 DXT1 textures,
// read as PC blocks with the endpoints first, came out as coloured 4x4 noise, and read as her face and suit
// this way.
void decode_dxt_block(const std::uint8_t *block, TextureFormat format, std::uint32_t *out, std::uint32_t stride) {
    const std::uint8_t *indices = block;
    const std::uint8_t *alphas = block + 8u;
    const auto color0 = static_cast<std::uint16_t>(block[4] | (block[5] << 8));
    const auto color1 = static_cast<std::uint16_t>(block[6] | (block[7] << 8));
    std::array<std::uint32_t, 4> palette{};
    palette[0] = expand_dxt_565(color0);
    palette[1] = expand_dxt_565(color1);
    const auto lerp = [](std::uint32_t a, std::uint32_t b, std::uint32_t numerator, std::uint32_t denominator) {
        std::uint32_t result = 0u;
        for (std::uint32_t shift = 0; shift < 24u; shift += 8u) {
            const std::uint32_t left = (a >> shift) & 0xFFu;
            const std::uint32_t right = (b >> shift) & 0xFFu;
            result |= (((left * (denominator - numerator)) + right * numerator) / denominator) << shift;
        }
        return result;
    };
    const bool one_bit_alpha = format == TextureFormat::Dxt1 && color0 <= color1;
    palette[2] = one_bit_alpha ? lerp(palette[0], palette[1], 1u, 2u) : lerp(palette[0], palette[1], 1u, 3u);
    palette[3] = one_bit_alpha ? 0u : lerp(palette[0], palette[1], 2u, 3u);

    for (std::uint32_t row = 0; row < 4u; ++row) {
        const std::uint8_t bits = indices[row];
        for (std::uint32_t column = 0; column < 4u; ++column) {
            const std::uint32_t selector = (bits >> (column * 2u)) & 3u;
            std::uint32_t alpha = 0xFFu;
            if (format == TextureFormat::Dxt1) {
                if (one_bit_alpha && selector == 3u) alpha = 0u;
            } else if (format == TextureFormat::Dxt3) {
                const std::uint32_t nibble_index = row * 4u + column;
                const std::uint8_t byte = alphas[nibble_index / 2u];
                alpha = ((nibble_index & 1u) != 0u ? (byte >> 4u) : (byte & 0xFu)) * 17u;
            } else {  // DXT5
                const std::uint32_t alpha0 = alphas[6];
                const std::uint32_t alpha1 = alphas[7];
                std::uint64_t codes = 0u;
                for (std::uint32_t i = 0; i < 6u; ++i) codes |= static_cast<std::uint64_t>(alphas[i]) << (i * 8u);
                const std::uint32_t code = static_cast<std::uint32_t>((codes >> ((row * 4u + column) * 3u)) & 7u);
                if (code == 0u) alpha = alpha0;
                else if (code == 1u) alpha = alpha1;
                else if (alpha0 > alpha1) alpha = ((8u - code) * alpha0 + (code - 1u) * alpha1) / 7u;
                else if (code < 6u) alpha = ((6u - code) * alpha0 + (code - 1u) * alpha1) / 5u;
                else alpha = code == 6u ? 0u : 255u;
            }
            out[row * stride + column] = (palette[selector] & 0x00FFFFFFu) | (alpha << 24u);
        }
    }
}

bool decode_texels_slow(const GuestMemory &memory, const TextureState &texture, std::uint32_t width,
                        std::uint32_t height, std::uint32_t row_bytes, std::vector<std::uint8_t> &data,
                        std::vector<std::uint32_t> &out) {
    const std::size_t total = data.size();
    for (std::size_t i = 0; i < total; ++i) data[i] = memory.load8(texture.address + static_cast<std::uint32_t>(i));
    if (texture.swizzled) unswizzle(data, row_bytes, height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t row_offset = static_cast<std::size_t>(y) * row_bytes;
            std::uint32_t color = 0xFF000000u;
            switch (texture.format) {
            case TextureFormat::Rgba5650:
            case TextureFormat::Rgba5551:
            case TextureFormat::Rgba4444: {
                const std::size_t at = row_offset + static_cast<std::size_t>(x) * 2u;
                if (at + 1u >= data.size()) break;
                const auto value = static_cast<std::uint16_t>(data[at] | (data[at + 1u] << 8));
                color = texture.format == TextureFormat::Rgba5650 ? expand_5650(value)
                      : texture.format == TextureFormat::Rgba5551 ? expand_5551(value)
                                                                  : expand_4444(value);
                break;
            }
            case TextureFormat::Rgba8888: {
                const std::size_t at = row_offset + static_cast<std::size_t>(x) * 4u;
                if (at + 3u >= data.size()) break;
                color = static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at + 1u]) << 8u) |
                        (static_cast<std::uint32_t>(data[at + 2u]) << 16u) |
                        (static_cast<std::uint32_t>(data[at + 3u]) << 24u);
                break;
            }
            case TextureFormat::Clut4: {
                const std::size_t at = row_offset + static_cast<std::size_t>(x) / 2u;
                if (at >= data.size()) break;
                const std::uint32_t index = (x & 1u) != 0u ? (data[at] >> 4u) : (data[at] & 0xFu);
                color = read_clut(memory, texture, index);
                break;
            }
            case TextureFormat::Clut8: {
                const std::size_t at = row_offset + x;
                if (at >= data.size()) break;
                color = read_clut(memory, texture, data[at]);
                break;
            }
            case TextureFormat::Clut16: {
                const std::size_t at = row_offset + static_cast<std::size_t>(x) * 2u;
                if (at + 1u >= data.size()) break;
                color = read_clut(memory, texture, static_cast<std::uint32_t>(data[at] | (data[at + 1u] << 8)));
                break;
            }
            case TextureFormat::Clut32: {
                const std::size_t at = row_offset + static_cast<std::size_t>(x) * 4u;
                if (at + 3u >= data.size()) break;
                color = read_clut(memory, texture,
                                  static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at + 1u]) << 8u) |
                                      (static_cast<std::uint32_t>(data[at + 2u]) << 16u) |
                                      (static_cast<std::uint32_t>(data[at + 3u]) << 24u));
                break;
            }
            default:
                break;
            }
            out[static_cast<std::size_t>(y) * width + x] = color;
        }
    }
    return true;
}

// The same texels as decode_texels_slow, a format's loop at a time: a row's texels that lie within the data
// are decoded without a test each, and a palette entry is read from guest memory the first time a texel names
// it.
template <typename ReadClut>
void decode_texels(ReadClut read_entry, const TextureState &texture, std::uint32_t width, std::uint32_t height,
                   std::uint32_t row_bytes, const std::vector<std::uint8_t> &data, std::vector<std::uint32_t> &out) {
    const std::size_t size = data.size();
    const std::uint8_t *bytes = data.data();
    // Palette entries by their index into the CLUT: | offset << 4 is below 512 for every mask and offset the
    // GE takes.
    std::array<std::uint32_t, 512> palette{};
    std::array<std::uint8_t, 512> known{};
    const auto clut = [&](std::uint32_t index) {
        const std::uint32_t entry = ((index >> texture.clut_shift) & texture.clut_mask) | texture.clut_offset << 4u;
        if (entry >= palette.size()) return read_entry(index);
        if (known[entry] == 0u) {
            palette[entry] = read_entry(index);
            known[entry] = 1u;
        }
        return palette[entry];
    };
    const auto texels_in_row = [&](std::size_t row_offset, std::uint32_t bytes_per_texel_times_two) {
        // Texels x with row_offset + x * size <= data.size - size, in the units the format addresses bytes
        // by.
        if (row_offset >= size) return std::uint32_t{0};
        const std::size_t room = (size - row_offset) * 2u;
        const std::size_t fits = room / bytes_per_texel_times_two;
        return static_cast<std::uint32_t>(std::min<std::size_t>(fits, width));
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row_offset = static_cast<std::size_t>(y) * row_bytes;
        const std::uint8_t *row = bytes + row_offset;
        std::uint32_t *line = out.data() + static_cast<std::size_t>(y) * width;
        switch (texture.format) {
        case TextureFormat::Rgba5650: {
            const std::uint32_t count = texels_in_row(row_offset, 4u);
            for (std::uint32_t x = 0; x < count; ++x)
                line[x] = expand_5650(static_cast<std::uint16_t>(row[x * 2u] | (row[x * 2u + 1u] << 8)));
            break;
        }
        case TextureFormat::Rgba5551: {
            const std::uint32_t count = texels_in_row(row_offset, 4u);
            for (std::uint32_t x = 0; x < count; ++x)
                line[x] = expand_5551(static_cast<std::uint16_t>(row[x * 2u] | (row[x * 2u + 1u] << 8)));
            break;
        }
        case TextureFormat::Rgba4444: {
            const std::uint32_t count = texels_in_row(row_offset, 4u);
            for (std::uint32_t x = 0; x < count; ++x)
                line[x] = expand_4444(static_cast<std::uint16_t>(row[x * 2u] | (row[x * 2u + 1u] << 8)));
            break;
        }
        case TextureFormat::Rgba8888: {
            const std::uint32_t count = texels_in_row(row_offset, 8u);
            std::memcpy(line, row, static_cast<std::size_t>(count) * 4u);
            break;
        }
        case TextureFormat::Clut4: {
            const std::uint32_t count = texels_in_row(row_offset, 1u);
            for (std::uint32_t x = 0; x < count; ++x) {
                const std::uint8_t byte = row[x / 2u];
                line[x] = clut((x & 1u) != 0u ? (byte >> 4u) : (byte & 0xFu));
            }
            break;
        }
        case TextureFormat::Clut8: {
            const std::uint32_t count = texels_in_row(row_offset, 2u);
            for (std::uint32_t x = 0; x < count; ++x) line[x] = clut(row[x]);
            break;
        }
        case TextureFormat::Clut16: {
            const std::uint32_t count = texels_in_row(row_offset, 4u);
            for (std::uint32_t x = 0; x < count; ++x)
                line[x] = clut(static_cast<std::uint32_t>(row[x * 2u] | (row[x * 2u + 1u] << 8)));
            break;
        }
        case TextureFormat::Clut32: {
            const std::uint32_t count = texels_in_row(row_offset, 8u);
            for (std::uint32_t x = 0; x < count; ++x) {
                std::uint32_t index{};
                std::memcpy(&index, row + x * 4u, sizeof(index));
                line[x] = clut(index);
            }
            break;
        }
        default:
            break;
        }
    }
}

} // namespace

namespace {
// Two rectangles grown texel by texel, written as the renderer's contributing_boxes writes them.
struct Boxes {
    int ax0 = 0x7FFF, ay0 = 0x7FFF, ax1 = -1, ay1 = -1, lx0 = 0x7FFF, ly0 = 0x7FFF, lx1 = -1, ly1 = -1;
    void row(std::uint32_t y, int afirst, int alast, int lfirst, int llast) {
        const int iy = static_cast<int>(y);
        if (alast >= 0) {
            ax0 = std::min(ax0, afirst); ax1 = std::max(ax1, alast); ay0 = std::min(ay0, iy); ay1 = std::max(ay1, iy);
        }
        if (llast >= 0) {
            lx0 = std::min(lx0, lfirst); lx1 = std::max(lx1, llast); ly0 = std::min(ly0, iy); ly1 = std::max(ly1, iy);
        }
    }
    static void put(std::int16_t *box, int x0, int y0, int x1, int y1) {
        box[0] = static_cast<std::int16_t>(x1 < 0 ? 0 : x0);
        box[1] = static_cast<std::int16_t>(y1 < 0 ? 0 : y0);
        box[2] = static_cast<std::int16_t>(x1);
        box[3] = static_cast<std::int16_t>(y1);
    }
    void write(std::int16_t *alpha_box, std::int16_t *lit_box) const {
        put(alpha_box, ax0, ay0, ax1, ay1);
        put(lit_box, lx0, ly0, lx1, ly1);
    }
};
} // namespace

void paletted_boxes(const std::uint8_t *rows, std::uint32_t row_bytes, std::uint32_t width, std::uint32_t height,
                    bool four, const std::uint32_t *palette, std::int16_t *alpha_box, std::int16_t *lit_box) {
    // Each entry: 1 with alpha, 2 with alpha and colour.
    std::uint8_t flag[256];
    const std::uint32_t entries = four ? 16u : 256u;
    for (std::uint32_t i = 0; i < entries; ++i) {
        const std::uint32_t c = palette[i];
        flag[i] = static_cast<std::uint8_t>((c >> 24u) == 0u ? 0u : (c & 0xFFFFFFu) == 0u ? 1u : 3u);
    }
    Boxes boxes;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t *row = rows + static_cast<std::size_t>(y) * row_bytes;
        int af = -1, al = -1, lf = -1, ll = -1;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t index = four ? static_cast<std::uint8_t>((row[x / 2u] >> ((x & 1u) * 4u)) & 0xFu) : row[x];
            const std::uint8_t f = flag[index];
            if (f == 0u) continue;
            if (af < 0) af = static_cast<int>(x);
            al = static_cast<int>(x);
            if ((f & 2u) != 0u) {
                if (lf < 0) lf = static_cast<int>(x);
                ll = static_cast<int>(x);
            }
        }
        boxes.row(y, af, al, lf, ll);
    }
    boxes.write(alpha_box, lit_box);
}

bool copy_rows16(const std::uint16_t *source, std::uint32_t row_texels, std::uint32_t width, std::uint32_t height,
                 std::uint16_t *out, std::uint32_t stride, TextureFormat format, std::int16_t *alpha_box,
                 std::int16_t *lit_box) {
    const std::uint16_t alpha_bits = format == TextureFormat::Rgba5650   ? 0u
                                     : format == TextureFormat::Rgba5551 ? 0x8000u
                                                                         : 0xF000u;
    const std::uint16_t colour_bits = static_cast<std::uint16_t>(~alpha_bits);
    Boxes boxes;
    bool opaque = true;
    const std::uint16_t full = format == TextureFormat::Rgba5551 ? 0x8000u : 0xF000u;
    const bool check = format != TextureFormat::Rgba5650;
    const std::size_t end = static_cast<std::size_t>(row_texels) * height;
    const std::uint16_t black = format == TextureFormat::Rgba5650 ? 0u : full;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t start = static_cast<std::size_t>(y) * row_texels;
        const std::uint32_t have = static_cast<std::uint32_t>(std::min<std::size_t>(width, end - start));
        const std::uint16_t *row = source + start;
        std::uint16_t *to = out + static_cast<std::size_t>(y) * stride;
        std::memcpy(to, row, static_cast<std::size_t>(have) * 2u);
        for (std::uint32_t x = have; x < width; ++x) to[x] = black;
        const std::uint16_t last = width - 1u < have ? row[width - 1u] : black;  // (not read back from `out`)
        for (std::uint32_t x = width; x < stride; ++x) to[x] = last;
        if (check && opaque)
            for (std::uint32_t x = 0; x < have; ++x)
                if ((row[x] & full) != full) {
                    opaque = false;
                    break;
                }
        if (alpha_box != nullptr) {
            int af = -1, al = -1, lf = -1, ll = -1;
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::uint16_t v = x < have ? row[x] : black;
                if (alpha_bits != 0u && (v & alpha_bits) == 0u) continue;
                if (af < 0) af = static_cast<int>(x);
                al = static_cast<int>(x);
                if ((v & colour_bits) != 0u) {
                    if (lf < 0) lf = static_cast<int>(x);
                    ll = static_cast<int>(x);
                }
            }
            boxes.row(y, af, al, lf, ll);
        }
    }
    if (alpha_box != nullptr && lit_box != nullptr) boxes.write(alpha_box, lit_box);
    return opaque;
}

bool decode_texture(const GuestMemory &memory, const TextureState &texture, std::vector<std::uint32_t> &out) {
    const std::uint32_t width = texture.width;
    const std::uint32_t height = texture.height;
    // The GE takes sizes up to 2^15, and games use up to 1024: Jhen Mohran's skin is a 1024x1024 CLUT8
    // texture.
    if (width == 0u || height == 0u || width > 1024u || height > 1024u) return false;
    if (texture.format == TextureFormat::Dxt1 || texture.format == TextureFormat::Dxt3 ||
        texture.format == TextureFormat::Dxt5) {
        out.assign(static_cast<std::size_t>(width) * height, 0xFF000000u);
        const std::uint32_t block_bytes = texture.format == TextureFormat::Dxt1 ? 8u : 16u;
        const std::uint32_t blocks_x = (width + 3u) / 4u;
        const std::uint32_t blocks_y = (height + 3u) / 4u;
        std::array<std::uint8_t, 16> block{};
        std::array<std::uint32_t, 16> texels{};
        for (std::uint32_t by = 0; by < blocks_y; ++by) {
            for (std::uint32_t bx = 0; bx < blocks_x; ++bx) {
                const std::uint32_t address = texture.address + (by * blocks_x + bx) * block_bytes;
                if (!memory.contains(address, block_bytes)) return false;
                for (std::uint32_t i = 0; i < block_bytes; ++i) block[i] = memory.load8(address + i);
                decode_dxt_block(block.data(), texture.format, texels.data(), 4u);
                for (std::uint32_t row = 0; row < 4u; ++row) {
                    for (std::uint32_t column = 0; column < 4u; ++column) {
                        const std::uint32_t x = bx * 4u + column;
                        const std::uint32_t y = by * 4u + row;
                        if (x < width && y < height) out[static_cast<std::size_t>(y) * width + x] = texels[row * 4u + column];
                    }
                }
            }
        }
        return true;
    }

    const std::uint32_t bits = bits_per_texel(texture.format);
    if (bits == 0u) return false;
    // The row stride is the texture buffer width, which is independent of the sampled size: a 512x512 texture
    // can live in a 480-texel-wide buffer, and sampling past the stride wraps into the next row exactly as on
    // hardware.
    const std::uint32_t stride_texels = texture.buffer_width != 0u ? texture.buffer_width : width;
    const std::uint32_t row_bytes = stride_texels * bits / 8u;
    const std::size_t total = static_cast<std::size_t>(row_bytes) * height;
    const bool covers_all = (texture.format == TextureFormat::Rgba5650 || texture.format == TextureFormat::Rgba5551 ||
                             texture.format == TextureFormat::Rgba4444 || texture.format == TextureFormat::Rgba8888 ||
                             texture.format == TextureFormat::Clut4 || texture.format == TextureFormat::Clut8 ||
                             texture.format == TextureFormat::Clut16 || texture.format == TextureFormat::Clut32) &&
                            static_cast<std::uint64_t>(row_bytes) * 8u >= static_cast<std::uint64_t>(width) * bits &&
                            fast_decode();
    if (covers_all) out.resize(static_cast<std::size_t>(width) * height);
    else out.assign(static_cast<std::size_t>(width) * height, 0xFF000000u);
    if (total == 0u || !memory.contains(texture.address, total)) return false;

    thread_local std::vector<std::uint8_t> kept;
    std::vector<std::uint8_t> fresh;
    std::vector<std::uint8_t> &data = reuse_buffers() ? kept : fresh;
    data.assign(total, 0u);
    static const bool slow = portablekit::env("NO_FAST_TEXTURE_DECODE") != nullptr;
    if (slow) return decode_texels_slow(memory, texture, width, height, row_bytes, data, out);
    // The texels as one run of host memory where they are one, else byte by byte.
    const std::uint8_t *source = memory.raw_pointer(texture.address, total);
    if (source != nullptr && texture.swizzled && unswizzle_from(source, total, data.data(), row_bytes, height)) {
    } else {
        if (source != nullptr) {
            std::memcpy(data.data(), source, total);
        } else {
            for (std::size_t i = 0; i < total; ++i) data[i] = memory.load8(texture.address + static_cast<std::uint32_t>(i));
        }
        if (texture.swizzled) unswizzle(data, row_bytes, height);
    }
    decode_texels([&](std::uint32_t index) { return read_clut(memory, texture, index); }, texture, width, height,
                  row_bytes, data, out);
    // <prefix>_CHECK_TEXTURE_DECODE: every texture decoded both ways, compared.
    static const bool check = portablekit::env("CHECK_TEXTURE_DECODE") != nullptr;
    if (check) {
        static std::uint64_t checked = 0u;
        static std::uint64_t differed = 0u;
        std::vector<std::uint8_t> again(total, 0u);
        std::vector<std::uint32_t> expected(out.size(), 0xFF000000u);
        decode_texels_slow(memory, texture, width, height, row_bytes, again, expected);
        ++checked;
        if (expected != out) ++differed;
        if (checked % 25u == 0u || expected != out)
            std::cout << "[texture-check] " << checked << " textures compared, " << differed << " differed"
                      << std::endl;
    }
    return true;
}

bool snapshot_texture(const GuestMemory &memory, const TextureState &texture, TextureSnapshot &snapshot) {
    const std::uint32_t width = texture.width;
    const std::uint32_t height = texture.height;
    if (width == 0u || height == 0u || width > 1024u || height > 1024u) return false;
    const std::uint32_t bits = bits_per_texel(texture.format);
    if (bits == 0u) return false;  // the block formats are decoded at once
    const std::uint32_t stride_texels = texture.buffer_width != 0u ? texture.buffer_width : width;
    const std::uint32_t row_bytes = stride_texels * bits / 8u;
    const std::size_t total = static_cast<std::size_t>(row_bytes) * height;
    if (total == 0u || !memory.contains(texture.address, total)) return false;
    const std::uint8_t *texels = memory.raw_pointer(texture.address, total);
    if (texels == nullptr) return false;
    const bool indexed = texture.format == TextureFormat::Clut4 || texture.format == TextureFormat::Clut8 ||
                         texture.format == TextureFormat::Clut16 || texture.format == TextureFormat::Clut32;
    snapshot.clut.clear();
    if (indexed) {
        const std::size_t clut_bytes = 512u * (texture.clut_format == 3u ? 4u : 2u);
        const std::uint8_t *clut = memory.raw_pointer(texture.clut_address, clut_bytes);
        if (clut == nullptr) return false;
        snapshot.clut.assign(clut, clut + clut_bytes);
    }
    snapshot.texture = texture;
    snapshot.row_bytes = row_bytes;
    snapshot.texels.assign(texels, texels + total);
    return true;
}

bool decode_snapshot(TextureSnapshot &snapshot, std::vector<std::uint32_t> &out) {
    const TextureState &texture = snapshot.texture;
    out.assign(static_cast<std::size_t>(texture.width) * texture.height, 0xFF000000u);
    if (texture.swizzled) unswizzle(snapshot.texels, snapshot.row_bytes, texture.height);
    decode_texels([&](std::uint32_t index) { return read_clut_copy(snapshot.clut, texture, index); }, texture,
                  texture.width, texture.height, snapshot.row_bytes, snapshot.texels, out);
    return true;
}

// Textures up to this size are keyed by all of their contents, larger ones by one word in every 256 bytes.
constexpr std::uint32_t kFullKeyBytes = 64u * 1024u;

std::uint64_t texture_key(const GuestMemory &memory, const TextureState &texture) {
    // Address, layout and a sample of the contents: guest textures are often rewritten in place, so the key
    // has to notice changed pixels.
    std::uint64_t key = 0xCBF29CE484222325ull;
    const auto mix = [&key](std::uint64_t value) {
        key ^= value;
        key *= 0x100000001B3ull;
    };
    mix(texture.address);
    mix(static_cast<std::uint64_t>(texture.width) << 16u | texture.height);
    mix(static_cast<std::uint64_t>(texture.format));
    mix(texture.buffer_width);
    mix(texture.swizzled ? 1u : 0u);
    // The palette only for the formats that read one: a direct colour or block texture is drawn with whatever
    // CLUT address the game left set, and The Boss Face's DXT1 texture is drawn with it at the framebuffer,
    // whose first word changes every frame.
    const bool indexed = texture.format == TextureFormat::Clut4 || texture.format == TextureFormat::Clut8 ||
                         texture.format == TextureFormat::Clut16 || texture.format == TextureFormat::Clut32;
    static const bool first_word_only = portablekit::env("CLUT_FIRST_WORD_KEY") != nullptr;
    if (indexed) {
        mix(texture.clut_address);
        mix(texture.clut_format);
        if (!first_word_only)
            mix(texture.clut_shift | texture.clut_mask << 8u | texture.clut_offset << 16u);
    }
    const std::uint32_t bits = bits_per_texel(texture.format);
    // DXT1 blocks hold half a byte per texel, DXT3 and DXT5 blocks a byte.
    const std::uint32_t size = bits != 0u                               ? texture.width * texture.height * bits / 8u
                               : texture.format == TextureFormat::Dxt1 ? texture.width * texture.height / 2u
                                                                       : texture.width * texture.height;
    // Resolve the texture once; this runs for every textured draw.
    if (const std::uint8_t *data = memory.raw_pointer(texture.address, static_cast<std::size_t>(size) + 3u)) {
        static const bool sampled = portablekit::env("SAMPLED_TEXTURE_KEYS") != nullptr;
        if (size <= kFullKeyBytes && !sampled) {
            // Small textures are read whole: the game's text atlas gains one glyph at a time, and a sample
            // misses most of them.
            std::uint64_t lanes[4] = {key, key ^ 0x9E3779B97F4A7C15ull, key ^ 0xC2B2AE3D27D4EB4Full,
                                      key ^ 0x165667B19E3779F9ull};
            std::uint32_t offset = 0;
            for (; offset + 32u <= size; offset += 32u) {
                for (int lane = 0; lane < 4; ++lane) {
                    std::uint64_t word{};
                    std::memcpy(&word, data + offset + static_cast<std::uint32_t>(lane) * 8u, sizeof(word));
                    lanes[lane] = (lanes[lane] ^ word) * 0x100000001B3ull;
                }
            }
            for (const std::uint64_t lane : lanes) mix(lane);
            for (; offset < size; ++offset) mix(data[offset]);
        } else {
            for (std::uint32_t offset = 0; offset < size; offset += 256u) {
                std::uint32_t word{};
                std::memcpy(&word, data + offset, sizeof(word));
                mix(word);
            }
        }
    } else {
        for (std::uint32_t offset = 0; offset < size; offset += 256u) {
            if (!memory.contains(texture.address + offset, 4u)) break;
            mix(memory.load32(texture.address + offset));
        }
    }
    if (indexed && texture.clut_address != 0u) {
        const std::uint32_t clut_bytes = std::max<std::uint32_t>(texture.clut_load_bytes, 4u);
        const std::uint8_t *clut = first_word_only ? nullptr : memory.raw_pointer(texture.clut_address, clut_bytes);
        if (clut != nullptr) {
            for (std::uint32_t offset = 0; offset + 8u <= clut_bytes; offset += 8u) {
                std::uint64_t word{};
                std::memcpy(&word, clut + offset, sizeof(word));
                mix(word);
            }
        } else if (memory.contains(texture.clut_address, 4u)) {
            mix(memory.load32(texture.clut_address));
        }
    }
    return key;
}

void decode_palette(const GuestMemory &memory, const TextureState &texture, std::uint32_t entries,
                    std::uint32_t *out) {
    const std::uint32_t size = texture.clut_format == 3u ? 4u : 2u;
    for (std::uint32_t entry = 0; entry < entries; ++entry) {
        const std::uint32_t address = texture.clut_address + entry * size;
        if (!memory.contains(address, size)) {
            out[entry] = 0u;
            continue;
        }
        switch (texture.clut_format) {
        case 0u: out[entry] = expand_5650(memory.load16(address)); break;
        case 1u: out[entry] = expand_5551(memory.load16(address)); break;
        case 2u: out[entry] = expand_4444(memory.load16(address)); break;
        default: out[entry] = memory.load32(address); break;
        }
    }
}

} // namespace portablekit::gpu
