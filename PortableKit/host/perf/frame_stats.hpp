#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace portablekit::perf {

using Clock = std::chrono::steady_clock;

// What the performance setting asks for (<prefix>_PERF, or the in-game menu):
// the log line, the overlay or both. The overlay can also be toggled at run
// time (F3).
struct Options {
    bool log{};
    bool overlay{};
};
[[nodiscard]] Options options();
// The last [perf] line's average frame and guest (game code) time, in ms.
[[nodiscard]] double last_frame_ms();
[[nodiscard]] double last_guest_ms();

// Host frame statistics, cheap enough to collect all the time.
//
// A frame is the interval between two guest flips (sceDisplaySetFrameBuf),
// which is also where the renderer presents; with frame interpolation it
// presents between flips instead, and `fps`, the frame times and the graph
// follow the presents while `game` and the time split follow the flips, the
// presents' own time included. Within it, time spent turning
// display lists into Vulkan commands and recording the present is "render",
// time blocked on the GPU — the frame fence, swapchain acquire, queue submit
// and present, and texture uploads waiting for the queue — or holding the
// game to real time is "wait", and
// everything else — recompiled code, HLE, the kernel, input — is "guest".
// Render includes the GPU waits that happen inside it; the summary subtracts
// those, and only those, from it.
void add_render_time(Clock::duration duration);

// Where the render thread stops, for <prefix>_TRACE_STALLS. The waits count
// towards "wait"; the copies are CPU work inside "render" that reads memory
// the GPU wrote, which can be slow when that memory is not cached.
enum class Stall : std::uint8_t {
    Fence,     // the frame fence, before recording the next frame
    Acquire,   // vkAcquireNextImageKHR
    Submit,    // the frame's vkQueueSubmit (MoltenVK waits for a drawable here)
    Present,   // vkQueuePresentKHR
    Upload,    // a texture upload waiting for the queue to go idle
    Evict,     // the queue idle wait before a cached texture is destroyed
    Readback,  // a framebuffer read back for a GE block transfer
    Idle,      // other device or queue idle waits: settings changes, captures
    Pacing,    // the kernel holding the game to real time
    Copy,      // copying the written-back frame out of mapped memory
    Store,     // converting that frame into guest memory (store_frame)
    Pipeline,  // creating a graphics pipeline the frame needs (CPU work inside "render")
    Decode,    // waiting at the frame's submit for textures decoded in the background
    Count,
};
[[nodiscard]] const char *stall_name(Stall kind);

// Time blocked on the GPU inside a render call.
void add_wait_time(Clock::duration duration, Stall kind);
// CPU work that reads GPU-written memory; only traced, it is already part of
// the render call it happens in.
void note_stall(Stall kind, Clock::duration duration);
// GPU execution time of the frame recorded before this one, measured with
// timestamp queries, in milliseconds.
void add_gpu_time(double milliseconds);
// The device cannot time the GPU (no timestamp support, or turned off).
void set_gpu_time_unavailable();
// Time spent holding the game to real time, outside any render call.
void add_pacing_time(Clock::duration duration);
void add_overlay_time(Clock::duration duration);
void count_display_list();
// A draw the GE made, and a draw call the renderer recorded: fewer when
// consecutive draws are merged.
void count_draw();
void count_recorded_draws(std::uint32_t count);
// A render pass begun, and a full-size copy of a render target (for sampling
// it as a texture, for frame interpolation's pictures, for the write-back),
// shown per frame on the perf line: on a tiled GPU (phones) each pass loads
// and stores its attachments, and each copy moves a whole target.
void count_render_pass();
void count_target_copy();
// A copy between a target's stencil and its alpha channel (the GE keeps the
// stencil in the alpha bits; see the renderer's stored_stencil).
void count_stencil_copy();
// A render pass begun without loading what its first draw, a clear, writes.
void count_cleared_pass();
// Bytes of the vertex and index buffers one frame's draws took; the perf line
// shows the most a frame took in the second, against the room each frame has.
void note_frame_space(std::uint64_t vertex_bytes, std::uint64_t index_bytes);

// Closes the current frame. `virtual_us` is the kernel's clock, which the
// game's own frame rate and the emulation speed are measured against.
// `presented`: the flip also put a picture on the screen, which it does
// unless frame interpolation presents between flips.
void end_frame(std::uint64_t virtual_us, bool presented = true);

// A present between the game's flips (frame interpolation).
void count_present();
// note_present() and count_present() as one step, for a present made on the
// present thread while the emulation thread may note its own.
enum class PresentKind : std::uint8_t;
void count_noted_present(PresentKind kind, float t, std::uint32_t skipped, double late_ms);

// The calling thread is the renderer's present thread (presents on a thread
// of their own). Its waits, render time and split are not the game's frame
// time and are left out of them; its presents, passes, copies and GPU time
// still count. Every function here may be called from either thread.
void set_present_thread() noexcept;
[[nodiscard]] bool on_present_thread() noexcept;
// Held while reading last_second() or frame_history() on another thread than
// the one that ends frames (the overlay, drawn by the present thread).
[[nodiscard]] std::unique_lock<std::mutex> lock_stats();
// The rate frame interpolation presents at now and the one the setting asks
// for, shown on the perf line; 0 when it is off.
void set_frame_rate_info(double rate, double requested);

// Drops the frame and the second in progress, so time spent paused in the
// in-game menu shows up in neither the frame times nor the next log line.
void restart_measurement();

// Shown next to the numbers: the present mode, the swapchain size and the
// display's refresh rate (0 when SDL cannot tell).
void set_display_info(const std::string &present_mode, std::uint32_t width, std::uint32_t height, float refresh_hz);

// Averages over the last whole second of real time.
struct Summary {
    bool valid{};
    std::uint64_t second{};   // counts the summaries, so a reader can tell a new one
    double fps{};             // presents per real second
    double game_fps{};        // guest flips per emulated second
    double speed{};           // emulated time per real time, 1.0 = real time
    double lists{};           // display lists enqueued per real second
    double draws{};           // GE draws per frame
    double recorded_draws{};  // Vulkan draw calls per frame
    double passes{};          // render passes per frame, presents between flips included
    double cleared_passes{};  // of those, begun without loading what a clear overwrites
    double copies{};          // full-size render target copies and blits per frame
    double stencil_copies{};  // copies between stencil and alpha per frame
    double frame_avg_ms{};
    double frame_max_ms{};
    double guest_ms{};
    double render_ms{};
    double wait_ms{};
    double pacing_ms{};       // of wait: holding the game to real time, when it had nothing to do
    double overlay_ms{};
    double frame_rate{};      // frame interpolation's rate now and the setting's, 0 when off
    double requested_rate{};
    // GPU time per frame from timestamp queries, when the device has them.
    bool gpu_valid{};
    double gpu_avg_ms{};
    double gpu_max_ms{};
    std::string present_mode;
    std::uint32_t width{};
    std::uint32_t height{};
    float refresh_hz{};
    double vertex_mib{};      // the most one frame took of the vertex buffer, 0 when unknown
    double index_mib{};
};
[[nodiscard]] const Summary &last_second();

// <prefix>_PERF_ALTERNATE=name[,name...]: the named new renderer paths are
// turned off every other second, so one run measures them against the paths
// they replaced under the same load. Each [perf] line ends in "alt on" or
// "alt off" for the second it covers. Names: direct, lookup, reuse, merge,
// store, decode, alpha, uploads, clearload, gpudecode, texturedecode.
enum class NewPath : std::uint8_t {
    Direct, Lookup, Reuse, Merge, Store, Decode, Alpha, Uploads, ClearLoad, GpuDecode, TextureDecode, Count
};
// True while `path` is to take its old route this second.
[[nodiscard]] bool alternate_off(NewPath path);

// <prefix>_TRACE_RENDER: where the render thread's CPU time goes, as a
// [render-split] line once a second in milliseconds per game frame. The parts
// are timed with the CPU's own counter (cntvct/rdtsc), cheap enough to leave
// the frame's timing nearly as it was; off, a scope costs one test of a flag.
//   Lists:     running display lists (GeState::execute), draws included
//   Decode:    reading a draw's indices and decoding its vertices
//   Draw:      the renderer's handling of a draw (VulkanRenderer::submit)
//   Texture:   of Draw, finding, decoding and uploading its texture
//   Record:    of Draw, recording the Vulkan state and draw commands
//   Interp:    frame interpolation's bookkeeping at the flip: matching the
//              frame's draws with the frame before's, copying its picture
//   Replay:    recording the draws of a blended present again
//   Present:   presents and submits, the flip's and those between flips
//              (MoltenVK's own encoding included when submits are synchronous)
//   Writeback: storing the shown frame into guest memory
//   Summary:   of Draw, what interpolation keeps of each draw
enum class Split : std::uint8_t {
    Lists, Decode, Draw, Texture, Record, Summary, Interp, Replay, Present, Writeback, Count
};
[[nodiscard]] bool split_enabled() noexcept;
[[nodiscard]] std::uint64_t split_ticks() noexcept;
void add_split(Split kind, std::uint64_t ticks) noexcept;
class SplitScope {
public:
    explicit SplitScope(Split kind) noexcept : kind_(kind), on_(split_enabled()) {
        if (on_) start_ = split_ticks();
    }
    ~SplitScope() {
        if (on_) add_split(kind_, split_ticks() - start_);
    }
    SplitScope(const SplitScope &) = delete;
    SplitScope &operator=(const SplitScope &) = delete;

private:
    Split kind_;
    bool on_;
    std::uint64_t start_{};
};

// <prefix>_PERF_CSV=<file>: one CSV row per present and one per game frame
// (flip), for frame-time statistics over a scripted run (1% lows, dips,
// hitches and what caused them). Off, every note below is one test of a flag.
// Present rows: when, the time since the present before, what it showed
// (PresentKind), the blend fraction, the grid moments skipped before it, how
// late it was and the rate. Frame rows: the frame's guest, render, wait,
// pacing and GPU time, and what happened in it: pipelines created and their
// time, pipelines the prewarm had ready, textures decoded and their time,
// texture-key hashing time, render-target snapshots and their size,
// interpolation's pairing (cut reason, matched of eligible draws) and the
// presents it could not make. The input script's `scene NAME` is a column.
[[nodiscard]] bool csv_enabled() noexcept;
enum class PresentKind : std::uint8_t {
    Flip,      // the game's frame at its flip, no interpolation
    Blended,   // an in-between frame drawn by interpolation
    Newest,    // the newer frame as it is (a present on a frame's own moment)
    Older,     // the older frame as it is (t = 0)
    Cut,       // interpolation refused: a camera cut, unmatched draws, no frame before
    Textures,  // a texture the older frame drew was dropped
    Other,
};
// The present about to be counted (count_present) showed `kind`.
void note_present(PresentKind kind, float t, std::uint32_t skipped, double late_ms) noexcept;
// A present due that was not made: the display had no image free
// (`blocked`), or the presents made while the game's code ran had taken half
// a frame (`over budget`).
void note_missed_present(bool blocked) noexcept;
void note_pipeline_created(double milliseconds) noexcept;
void note_pipeline_prewarmed() noexcept;
void note_texture_decoded(double milliseconds) noexcept;
void note_texture_key(double milliseconds) noexcept;
void note_snapshot(std::uint64_t bytes) noexcept;
void note_pairing(const char *cut, std::uint32_t matched, std::uint32_t eligible) noexcept;
// When the next present between flips is due (steady clock, microseconds;
// 0: none), for <prefix>_TRACE_STALL_SAMPLES=present, which samples the
// emulation thread while a present is overdue.
void note_present_due(std::int64_t steady_us) noexcept;
// The scene the input script names (also the census's).
void set_scene(const std::string &name);

// Frame times in milliseconds, a ring written at `history_cursor()`.
inline constexpr std::size_t kHistoryFrames = 192u;
[[nodiscard]] const std::array<float, kHistoryFrames> &frame_history();
[[nodiscard]] std::size_t history_cursor();

} // namespace portablekit::perf
