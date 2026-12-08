// The timed tests of the SELECT menu (the map drawing test and the A/B of the
// generator's loop code): their phases, measurements and reports, kept out of
// the renderer. Nothing here is platform code: the renderer hands in what the
// tests need from it (TimedTestHost), and tests/timed_tests_tests.cpp drives
// the whole of it on a desktop with a simulated clock.
#pragma once
#include <string>

#include <atomic>
#include <cstdint>

namespace psprecomp {
class CorpusRuntime;
}

namespace portablekit::bench {

// What the renderer test switches (its configurations): where the renderer
// keeps its vertex and index buffers and the screen's depth buffer, and this
// build's renderer changes still being measured.
enum class GeometryMemory : std::uint8_t { Cached, Uncached, Video };
struct RenderMemory {
    GeometryMemory geometry{GeometryMemory::Uncached};
    bool depth_in_video{true};
    bool pipe_index_cache{true};
    bool grouped_draws{true};
    // How much of the renderer's CPU work runs (test 104's contention test):
    // 0 all of it, 1 all but the GPU's draws, 2 the drawing thread drops
    // every draw it is handed, 3 the list reader drops every draw (lists
    // still read, flips and signals still handed over).
    std::uint8_t cpu_work{0};
    bool mixed{};  // (what is in effect only: the vertex buffers did not all get the memory asked for)
};

// What the tests need from the renderer and the platform. Any member may be
// null, and is then skipped.
struct TimedTestHost {
    void (*log)(const char *line) = nullptr;
    // Waits until the GPU has finished what was submitted and the display
    // queue is drained, so that no phase is charged for the previous one's work.
    void (*finish_gpu)() = nullptr;
    void (*set_gpu_draws_off)(bool off) = nullptr;
    void (*start_cpu_profile)(const char *label) = nullptr;
    void (*stop_cpu_profile)() = nullptr;
    // The settings a test runs with (build, renderer switches), logged as it
    // starts; nullptr: none.
    const char *(*describe_config)() = nullptr;
    // The block-sampling build: block samples over the map test's first
    // drawing-on and drawing-off phases (no-ops elsewhere).
    void (*start_block_samples)(const char *label) = nullptr;
    void (*stop_block_samples)() = nullptr;
    // The game's thread: microseconds it has run on its core and the times
    // an interrupt or another thread took the core from it, totals; false
    // when they cannot be read. With it, the map test's phases tell the game's
    // code running slower (run time up with the frame time) from the game's
    // thread being kept off its core (frame time up, run time not).
    bool (*game_thread_times)(std::uint64_t &run_us, std::uint32_t &interrupt_preempts,
                              std::uint32_t &thread_preempts) = nullptr;
    // Moves the renderer's buffers (the renderer-memory test), done when it
    // returns: called between frames on the renderer's thread. nullptr: back
    // to what the Settings page asks for.
    void (*set_render_memory)(const RenderMemory *memory) = nullptr;
    // Where they are now (no room in video memory leaves them in main memory).
    bool (*render_memory)(RenderMemory &out) = nullptr;
};
void set_timed_test_host(const TimedTestHost &host);

// The menu (any thread). A request made while a test runs is ignored.
void request_map_draw_test();
// For the status screen: line1 the running test (its name, step and phase,
// seconds into the phase and about how many are left) or that none is; line2
// the last notable result (a test's complete or result line, blue; a
// discarded phase, red), kept until the next test starts. Any thread.
struct TestStatus {
    std::string line1;
    bool running = false;
    std::string line2;
    enum class Kind { None, Done, Discarded } kind = Kind::None;
};
TestStatus test_status(std::uint64_t now_us);
// The CPU profile with the call chain kept, alone and anywhere (in battle):
// 5 seconds settling, then 30 seconds recorded, drawing on, as the map test's
// last phase (and discarded the same way if the game stops in it).
void request_cpu_profile_here();
void request_loops_ab();
// The renderer A/B test (SELECT menu "Test renderer changes"): the
// configurations a build compares (kMemoryConfigs in timed_tests.cpp), each
// drawn twice, in the order A B ... B A (needs set_render_memory).
void request_render_memory_test();

// The renderer's thread, once per guest flip, with a microsecond clock.
void on_flip(std::uint64_t now_us);
// Whether the frame now starting is to be left undrawn (the drawing-off phases).
[[nodiscard]] bool drawing_suspended();
[[nodiscard]] bool running();

// The game's thread, at each display list it queues: applies the loop setting
// an A/B phase asked for. A phase starts measuring only once this has run.
// Call it only from an HLE function (inside a call from generated code), never
// from another thread: see CorpusRuntime::fast_loops_.
void apply_game_thread_requests(psprecomp::CorpusRuntime &rt);

// The list reader's work over the current phase (the renderer's threads).
void note_reader_job(std::uint64_t us) noexcept;
void note_reader_blocked(std::uint64_t us) noexcept;
void note_drawer_wake() noexcept;

}  // namespace portablekit::bench
