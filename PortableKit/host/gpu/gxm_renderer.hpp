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
// The game showed the frame buffer at `displayed_address`: the frame ends and goes to the screen. `pad_us`:
// when the game read the pad for the picture this flip shows, for the input-to-screen latency.
void flip(std::uint32_t displayed_address, std::uint64_t pad_us = 0u);

// The clock the renderer's times are in.
[[nodiscard]] std::uint64_t clock_us();

// Rendering on a core of its own: wanted or not, and the times it reports.
[[nodiscard]] bool render_thread();
void set_render_thread(bool on);
void note_worker_busy(std::uint64_t us);
void note_game_wait(std::uint64_t us);

// The host wrote into memory a texture may be made of: textures that overlap it are checked in full for the
// next frames.
void note_texture_write(std::uint32_t address, std::uint32_t size);

// A block transfer the game made: when it copies out of a buffer the game drew, the same copy between the
// drawn surfaces.
void block_transfer(const BlockTransfer &transfer);

// Whether transformed draws should reach submit as the game's own vertex bytes, for the GPU to transform.
[[nodiscard]] bool gpu_vertices();

// What the renderer's thread is doing, for the sampler on another core: one byte store per stage, no clock on
// the renderer's own thread.
enum class Stage : std::uint8_t {
    Idle, List, Handoff, Enter, Prepare, Programs, Texture, State, Uniforms, Set, Copy, Indices, Issue, Scene, Flip, Queue, Recycle, DisplayQueue, GpuFinish, Count
};
// Bytes the drawer copied out of a pipe slot into the draw it submits.
void note_handoff_bytes(std::size_t bytes) noexcept;
// The list reader's time on each job, the part of that spent waiting for room in the ring, and each time it
// woke the drawer: reported by the timed map test.
void note_reader_job(std::uint64_t us) noexcept;
void note_reader_blocked(std::uint64_t us) noexcept;
void note_drawer_wake() noexcept;
void set_stage(Stage stage) noexcept;
void sample_stage() noexcept;
// Whether the thread reading the display lists has a job.
void set_reader_busy(bool busy) noexcept;
[[nodiscard]] std::string take_stage_report();

// 4x multisampling for the Settings page, and what it is set to.
[[nodiscard]] bool msaa();
void set_msaa(bool on);
// Later screen layers moved a fraction of a PSP depth step forward (PSP depth ties); on by default.
[[nodiscard]] bool depth_ties();
void set_depth_ties(bool on);
// Of those, only draws that do not write depth (on by default).
[[nodiscard]] bool depth_ties_overlays();
void set_depth_ties_overlays(bool on);
// Whether the screen's 2D draws may be held to drop HUD depth writes (on by default; D012: in the battle overlay).
void set_hold_allowed(bool on);

// Whether the GE pipe's list reader and drawing thread each keep a copy of the other's index, reading it
// again only when the ring looks full or empty: in effect, and the Settings page's choice.
[[nodiscard]] bool pipe_index_cache();
[[nodiscard]] bool pipe_index_cache_wanted();
void set_pipe_index_cache(bool on);
[[nodiscard]] bool grouped_draws();
[[nodiscard]] bool grouped_draws_wanted();
void set_grouped_draws(bool on);
void note_followers(std::uint32_t count) noexcept;
[[nodiscard]] std::uint8_t cpu_work();
[[nodiscard]] bool odd_frame();
// "Record GPU profile": for 40 s, a probe frame every two seconds, each draw's pixels worked out and logged
// with the GPU's time for each scene.
void request_gpu_profile();
// Logs the draws of the next `frames` frames ("effect draw" lines: target,
// texture, blend, texture function, vertex and material colours), from the
// next flip on, and writes those frames' pictures and off-screen buffers to
// ux0:data/D012/draw_log_*.ppm. For a picture that is wrong only for a moment:
// asked for by a tap on the touch screen while it is up.
void request_draw_log(unsigned frames);
// When the GPU profile's recording ends (the renderer's clock), 0 when none is recording.
[[nodiscard]] std::uint64_t gpu_profile_until_us();
// Taken at the next frame.
[[nodiscard]] bool half_shading_wanted();
void set_half_shading(bool on);
[[nodiscard]] bool exact_alpha_wanted();
void set_exact_alpha(bool on);
[[nodiscard]] bool short_offscreen_wanted();
void set_short_offscreen(bool on);
[[nodiscard]] bool direct_reads_wanted();
void set_direct_reads(bool on);
[[nodiscard]] bool strip_batches_wanted();
void set_strip_batches(bool on);
[[nodiscard]] bool batch_census_wanted();
void set_batch_census(bool on);
[[nodiscard]] bool opaque_draws_wanted();
void set_opaque_draws(bool on);
[[nodiscard]] bool opaque_vertices_wanted();
void set_opaque_vertices(bool on);
[[nodiscard]] bool trim_effects_wanted();
void set_trim_effects(bool on);
[[nodiscard]] bool expand_palettes_wanted();
void set_expand_palettes(bool on);

// Read on another thread while the renderer goes on: a picture being replaced may come out torn.
bool last_picture(const std::uint32_t *&pixels, unsigned &stride);

// The input-to-screen latency over the last second or so, for the status screen.
[[nodiscard]] std::string latency_line();

// One line for the status screen.
[[nodiscard]] std::string status_line();

} // namespace portablekit::gpu::gxm

#endif
