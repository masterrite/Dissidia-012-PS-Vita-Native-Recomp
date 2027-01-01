// The PS Vita's renderer: GE draw calls, prepared on the CPU, drawn with GXM at 960 x 544.
#pragma once

#if defined(__vita__)

#include "gpu/ge_state.hpp"

#include <cstdint>
#include <string>

namespace portablekit::gpu::gxm {

// Sets GXM up.
bool initialize(std::string &error);
[[nodiscard]] bool available();

// A draw of the frame being built.
void submit(const DrawCall &call, const psprecomp::GuestMemory &memory);
// Anything else goes through submit.
void submit_repeat(const DrawCall &call, const psprecomp::GuestMemory &memory);
// The game showed the frame buffer at `displayed_address`: the frame ends and goes to the screen.
void flip(std::uint32_t displayed_address);

// Rendering on a core of its own.
[[nodiscard]] bool render_thread();
void set_render_thread(bool on);

// The host wrote into memory a texture may be made of: textures that overlap it are checked in full for the
// next frames.
void note_texture_write(std::uint32_t address, std::uint32_t size);

// A save state was loaded, with nothing being drawn: what is kept by the guest's addresses is made again.
void guest_memory_replaced();

// A block transfer the game made: when it copies out of a buffer the game drew, the same copy between the
// drawn surfaces.
void block_transfer(const BlockTransfer &transfer, psprecomp::GuestMemory &memory);

// Whether transformed draws should reach submit as the game's own vertex bytes, for the GPU to transform.
[[nodiscard]] bool gpu_vertices();

// Multisampling (4x; 2x or none while the GPU is behind) for the Settings page, and what it is set to.
[[nodiscard]] bool msaa();
void set_msaa(bool on);
// The game's bloom: the screen, blurred, added to itself.
[[nodiscard]] bool bloom();
void set_bloom(bool on);
[[nodiscard]] bool bloom_half();  // at half its strength
void set_bloom_half(bool on);
#if defined(D012_RENDERER_TEST)
void set_msaa_most(unsigned most);  // 0 none, 1 2x, 2 4x
void hold_msaa(bool on);  // the multisampling asked for, in heavy moments too
void set_joined_screen(bool on);  // off: every pass of the game's its own (half_glow_test compares the pictures)
void set_half_glow(bool on);  // the half-size layer of heavy moments (half_glow_test compares it with none)
void set_copies_over(unsigned frames);  // swap_memory's kCopiesOver
void set_read_lately(unsigned frames);  // unshown_wanted's kReadLately
#endif
// Whether the screen's 2D draws may be held to drop HUD depth writes (on by default; D012: in the battle overlay).
void set_hold_allowed(bool on);

// Read on another thread while the renderer goes on: a picture being replaced may come out torn.
bool last_picture(const std::uint32_t *&pixels, unsigned &stride);

} // namespace portablekit::gpu::gxm

#endif
