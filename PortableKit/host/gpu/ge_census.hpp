#pragma once

#include "ge_state.hpp"

#include <array>
#include <cstdint>
#include <string>

// <prefix>_GE_CENSUS=<file>: a census of the GE features a game's draws use that this renderer does not
// reproduce exactly.
//
// Scenes: `<prefix>_GE_CENSUS_SCENE` names the first one; the input script's `scene NAME` step starts the
// next.
//
// Nothing here changes what is drawn.
namespace portablekit::gpu::census {

[[nodiscard]] bool enabled() noexcept;

// The scene the counts from here on belong to.
void set_scene(const std::string &name);
void note_frame(std::uint32_t display_address);
void note_draw(const psprecomp::GuestMemory &memory, const DrawCall &call,
               const std::array<std::uint32_t, 256> &registers);
// The renderer's choice of texture source for the draw just noted: the render target or guest memory.
void note_texture_source(const DrawCall &call, bool from_target, std::uint32_t x, std::uint32_t y);
void note_palette_view(const DrawCall &call, std::uint32_t target, std::uint32_t format,
                       std::uint32_t palette_target);
// A GE block transfer.
void note_transfer(const BlockTransfer &transfer, const std::array<std::uint32_t, 256> &registers);
// A command the GE state machine ignored.
void note_unhandled(std::uint32_t command, std::uint32_t data);
// A DMA copy out of or into VRAM.
void note_vram_copy(std::uint32_t destination, std::uint32_t source, std::uint32_t size);
// Something the renderer dropped or replaced for the draw being recorded.
void note_renderer(const char *feature);
void write();

} // namespace portablekit::gpu::census
