#pragma once

#include "ge_state.hpp"

#include <cstdint>
#include <vector>

namespace portablekit::gpu {

// Decodes a PSP texture into RGBA8888.
bool decode_texture(const GuestMemory &memory, const TextureState &texture, std::vector<std::uint32_t> &out);

// It reads the source buffer, `row_texels` x `height` texels, and no further: a texel past its end is opaque
// black, as decode_texture gives it.
bool copy_rows16(const std::uint16_t *source, std::uint32_t row_texels, std::uint32_t width, std::uint32_t height,
                 std::uint16_t *out, std::uint32_t stride, TextureFormat format, std::int16_t *alpha_box = nullptr,
                 std::int16_t *lit_box = nullptr);

void paletted_boxes(const std::uint8_t *rows, std::uint32_t row_bytes, std::uint32_t width, std::uint32_t height,
                    bool four, const std::uint32_t *palette, std::int16_t *alpha_box, std::int16_t *lit_box);

struct TextureSnapshot {
    TextureState texture;
    std::uint32_t row_bytes{};
    std::vector<std::uint8_t> texels;
    std::vector<std::uint8_t> clut;  // the palette's first 512 entries, for the indexed formats
};
// Copies what decode_texture would read; false for a texture it cannot copy that way, which is then decoded
// at once.
bool snapshot_texture(const GuestMemory &memory, const TextureState &texture, TextureSnapshot &snapshot);
// Decodes a snapshot to the texels decode_texture gives.
bool decode_snapshot(TextureSnapshot &snapshot, std::vector<std::uint32_t> &out);

// The first `entries` palette entries at the texture's CLUT address, decoded to RGBA8888 as the indexed
// formats decode them, in entry order: for a palette looked up on the GPU.
void decode_palette(const GuestMemory &memory, const TextureState &texture, std::uint32_t entries,
                    std::uint32_t *out);

// Key that identifies the decoded contents of a texture for caching.
[[nodiscard]] std::uint64_t texture_key(const GuestMemory &memory, const TextureState &texture);

} // namespace portablekit::gpu
