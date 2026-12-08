#include <string>
#include <algorithm>
#include "bench/timed_tests.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace portablekit::bench {
namespace {

constexpr std::uint64_t kSettleUs = 5'000'000u, kPhaseUs = 30'000'000u, kSampleUs = 1'000'000u;
constexpr std::uint64_t kMemoryPhaseUs = 15'000'000u;  // (15 s from test 105: 30 s each was 4 minutes of play)

enum class Phase {
    Idle,
    Settling,
    // The map drawing test.
    Drawing, Skipping, GpuOff, DrawingAgain, ProfileOff, Profiling,
    // The loop A/B, in the order old, new, new, old: a steady drift over the
    // two minutes (heat, the scene) then weighs on both settings alike, where
    // old, new, old, new put the new phases 30 s later on average.
    LoopsOld1, LoopsNew1, LoopsNew2, LoopsOld2,
    // The renderer-memory test: one phase a step (g_memory_step).
    Memory,
};

bool is_loops(Phase p) { return p >= Phase::LoopsOld1 && p <= Phase::LoopsOld2; }

// The renderer A/B test's configurations, drawn in the order A B ... B A: a
// steady drift (heat, the scene) then weighs alike on every pair, and each
// comparison has two halves whose gap shows the drift (the wider, the further
// apart its phases). Each build sets what it compares. Test 104: how much the
// renderer's work slows the game's own code (contention for the caches and
// the memory bus, on the game thread's run time). Each of B, C and D leaves a
// part of it out on every other frame, so the picture still moves (at half the
// rate) and the player goes on playing where the effect is: B the GPU's draws,
// C the drawing thread's work, D the list reader handing draws over. A
// comparison is then half that part's cost, and says so with the whole.
struct MemoryConfig {
    char letter;
    const char *name;
    RenderMemory memory;
};
constexpr std::array<MemoryConfig, 4> kMemoryConfigs = {{
    {'A', "the renderer whole", {GeometryMemory::Uncached, true, true, true, 0u}},
    {'B', "every other frame no draws reaching the GPU", {GeometryMemory::Uncached, true, true, true, 1u}},
    {'C', "every other frame the drawing thread dropping every draw", {GeometryMemory::Uncached, true, true, true, 2u}},
    {'D', "every other frame the list reader dropping every draw", {GeometryMemory::Uncached, true, true, true, 3u}},
}};
// The comparisons the summary gives.
struct Comparison { char from, to; const char *what; };
constexpr std::array<Comparison, 3> kMemoryComparisons = {{
    {'A', 'B', "half of the GPU's draws"},
    {'A', 'C', "half of the drawing thread's work, and the GPU's draws with it"},
    {'A', 'D', "half of handing draws over, and all after it (the lists still read)"},
}};
constexpr unsigned kMemorySteps = 2u * kMemoryConfigs.size();
unsigned memory_config(unsigned step) { return step < kMemoryConfigs.size() ? step : kMemorySteps - 1u - step; }

// "A B B A": the order the configurations are drawn in.
std::string memory_order() {
    std::string order;
    for (unsigned step = 0; step < kMemorySteps; ++step) {
        if (step != 0u) order += ' ';
        order += kMemoryConfigs[memory_config(step)].letter;
    }
    return order;
}

std::string describe(const RenderMemory &m) {
    std::string text = "vertex buffers ";
    text += m.mixed ? "partly in the memory asked for"
            : m.geometry == GeometryMemory::Cached ? "cached"
            : m.geometry == GeometryMemory::Video  ? "in video memory"
                                                   : "uncached";
    text += m.depth_in_video ? ", depth buffer in video memory" : ", depth buffer in main memory";
    text += m.pipe_index_cache ? ", pipe indices kept by each side" : ", pipe indices read at every item";
    text += m.grouped_draws ? ", repeated draws grouped in the pipe" : ", a pipe item a draw";
    static const char *const work[] = {"", ", on every other frame no draws reaching the GPU",
                                       ", on every other frame the drawing thread dropping every draw",
                                       ", on every other frame the list reader dropping every draw"};
    text += work[m.cpu_work & 3u];
    return text;
}
bool loops_new(Phase p) { return p == Phase::LoopsNew1 || p == Phase::LoopsNew2; }

const char *name_of(Phase p) {
    switch (p) {
    case Phase::Drawing: return "drawing on";
    case Phase::Skipping: return "drawing off";
    case Phase::GpuOff: return "drawing core on, GPU draws off";
    case Phase::DrawingAgain: return "drawing on again";
    case Phase::ProfileOff: return "drawing off, CPU profile recording";
    case Phase::Profiling: return "drawing on, CPU profile recording";
    case Phase::LoopsOld1: case Phase::LoopsOld2: return "loops OLD (registers stored and reloaded at every block of a loop)";
    case Phase::LoopsNew1: case Phase::LoopsNew2: return "loops NEW (registers kept in locals across a loop's blocks)";
    case Phase::Memory: return "renderer memory";
    default: return "?";
    }
}

// One phase's measurement: all of it, and one-second samples for the spread.
struct Measure {
    std::uint64_t start{}, window_start{};
    unsigned frames{}, window_frames{};
    std::array<double, 64> samples{};  // ms per frame in each whole second
    unsigned sample_count{};
    void begin(std::uint64_t now) { *this = {}; start = window_start = now; }
    void flip(std::uint64_t now) {
        ++frames;
        ++window_frames;
        if (now - window_start >= kSampleUs) {
            if (sample_count < samples.size())
                samples[sample_count++] = static_cast<double>(now - window_start) / 1000.0 / window_frames;
            window_start = now;
            window_frames = 0u;
        }
    }
    double ms_per_frame(std::uint64_t now) const {
        return frames ? static_cast<double>(now - start) / 1000.0 / frames : 0.0;
    }
    double sample_sd() const {
        if (sample_count < 2u) return 0.0;
        double mean = 0.0, sum = 0.0;
        for (unsigned i = 0; i < sample_count; ++i) mean += samples[i];
        mean /= sample_count;
        for (unsigned i = 0; i < sample_count; ++i) sum += (samples[i] - mean) * (samples[i] - mean);
        return std::sqrt(sum / (sample_count - 1u));
    }
};

TimedTestHost g_host;
std::atomic<bool> g_map_requested{false}, g_loops_requested{false}, g_profile_requested{false};
bool g_profile_test = false;  // the profile alone (request_cpu_profile_here)
// The loop setting a phase asked the game thread for (-1: none outstanding).
std::atomic<int> g_fast_loops_request{-1};
std::atomic<std::uint64_t> g_reader_job_us{0u}, g_reader_blocked_us{0u}, g_drawer_wakes{0u};

// Only the renderer's thread touches these (on_flip), and drawing_suspended()
// is asked on that thread too.
Phase g_phase = Phase::Idle;
bool g_loops_test = false;
bool g_waiting_for_setting = false;
Measure g_measure;
struct LoopsResult { double ms{}, sd{}; unsigned samples{}; };
std::array<LoopsResult, 4> g_loops{};
bool g_memory_test = false;
unsigned g_memory_step = 0u;
// What each step measured; thread_ms < 0: not known.
struct PhaseResult { double ms{}, sd{}, thread_ms{-1.0}; unsigned samples{}; bool discarded{}, not_in_effect{}; };
std::array<PhaseResult, kMemorySteps> g_memory_results{};
std::atomic<bool> g_memory_requested{false};

// What the status screen shows (test_status): written here on the drawing
// thread, read on the status screen's.
std::mutex g_status_lock;
struct {
    std::string test, phase;
    unsigned step = 0, steps = 0;
    std::uint64_t phase_start = 0, phase_us = 0, step_us = 0;
    bool running = false;
    std::string result;
    TestStatus::Kind kind = TestStatus::Kind::None;
} g_status;

void log(const char *line) {
    if (g_host.log) g_host.log(line);
    const std::string text(line);
    const bool done = text.find("] complete") != std::string::npos || text.find(" against ") != std::string::npos;
    const bool discarded = text.find("DISCARDED") != std::string::npos;
    if (!done && !discarded) return;
    std::lock_guard guard(g_status_lock);
    // (Past the "[tag] " a line starts with, so that the screen shows the news.)
    const auto tag = text.find("] ");
    g_status.result = tag != std::string::npos && text[0] == '[' ? text.substr(tag + 2) : text;
    g_status.kind = discarded ? TestStatus::Kind::Discarded : TestStatus::Kind::Done;
    if (text.find("] complete") != std::string::npos) g_status.running = false;
}

// The longest gap between two flips in the current phase: a menu, a dialog or
// a load that stopped the game makes the phase's numbers meaningless.
std::uint64_t g_last_flip_us = 0u, g_longest_gap_us = 0u;
constexpr std::uint64_t kPausedGapUs = 1000000u;

// The game thread's totals as the phase began (TimedTestHost::game_thread_times).
struct ThreadTotals {
    bool valid{};
    std::uint64_t run_us{};
    std::uint32_t interrupts{}, threads{};
};
ThreadTotals game_thread_totals() {
    ThreadTotals t;
    if (g_host.game_thread_times) t.valid = g_host.game_thread_times(t.run_us, t.interrupts, t.threads);
    return t;
}
ThreadTotals g_thread_start;

void begin(Phase phase, std::uint64_t now) {
    g_phase = phase;
    {
        std::lock_guard guard(g_status_lock);
        if (phase == Phase::Settling) {
            g_status.test = g_memory_test ? "renderer test" : g_loops_test ? "loops A/B" : g_profile_test ? "CPU profile"
                                                                                                     : "world map test";
            g_status.steps = g_memory_test ? 1u + kMemorySteps : g_loops_test ? 5u : g_profile_test ? 2u : 7u;
            g_status.step = 0u;
            g_status.result.clear();
            g_status.kind = TestStatus::Kind::None;
        }
        ++g_status.step;
        g_status.phase = phase == Phase::Settling ? "settling" : name_of(phase);
        g_status.phase_start = now;
        g_status.phase_us = phase == Phase::Settling ? kSettleUs : phase == Phase::Memory ? kMemoryPhaseUs : kPhaseUs;
        g_status.step_us = phase == Phase::Memory ? kMemoryPhaseUs : kPhaseUs;
        g_status.running = phase != Phase::Idle;
    }
    g_thread_start = game_thread_totals();
    g_longest_gap_us = 0u;
    if (g_host.start_block_samples && (phase == Phase::Drawing || phase == Phase::Skipping))
        g_host.start_block_samples(phase == Phase::Drawing ? "drawing on" : "drawing off");
    g_measure.begin(now);
    g_reader_job_us = g_reader_blocked_us = g_drawer_wakes = 0u;
    if (is_loops(phase)) {
        g_fast_loops_request = loops_new(phase) ? 1 : 0;
        g_waiting_for_setting = true;
    }
    if (phase == Phase::Memory) {
        // The buffers move now, between frames; the GPU's wait for the frames
        // before and the cold caches after are left out: measuring starts at
        // the next flip.
        const MemoryConfig &config = kMemoryConfigs[memory_config(g_memory_step)];
        g_host.set_render_memory(&config.memory);
        g_waiting_for_setting = true;
    }
}

// The phase's label: a renderer-memory step's configuration, with what is in
// effect when that is not what was asked for.
std::string phase_label(Phase phase) {
    if (phase != Phase::Memory) return name_of(phase);
    const MemoryConfig &config = kMemoryConfigs[memory_config(g_memory_step)];
    std::string label = std::string(1, config.letter) + ", " + config.name;
    RenderMemory now{};
    if (g_host.render_memory && g_host.render_memory(now) &&
        (now.mixed || now.geometry != config.memory.geometry || now.depth_in_video != config.memory.depth_in_video ||
         now.pipe_index_cache != config.memory.pipe_index_cache || now.grouped_draws != config.memory.grouped_draws ||
         now.cpu_work != config.memory.cpu_work))
        label += " (NOT IN EFFECT: " + describe(now) + ")";
    return label;
}

PhaseResult report(Phase phase, std::uint64_t now) {
    PhaseResult result;
    if (g_host.stop_block_samples && (phase == Phase::Drawing || phase == Phase::Skipping)) g_host.stop_block_samples();
    const std::uint64_t job = g_reader_job_us.exchange(0u), blocked = g_reader_blocked_us.exchange(0u),
                        wakes = g_drawer_wakes.exchange(0u);
    const Measure &m = g_measure;
    const double frames = m.frames ? static_cast<double>(m.frames) : 1.0, seconds = (now - m.start) / 1e6;
    // The game thread's own time on its core over the phase. (Its start is
    // taken when the phase begins, its measured frames a moment later, at the
    // next flip: a frame's worth of difference at most, over 30 s.)
    char thread_part[160] = "";
    if (const ThreadTotals end = game_thread_totals(); end.valid && g_thread_start.valid && end.run_us >= g_thread_start.run_us) {
        result.thread_ms = static_cast<double>(end.run_us - g_thread_start.run_us) / 1000.0 / frames;
        std::snprintf(thread_part, sizeof thread_part,
                      "; game thread ran %.2f ms a frame, its core taken %.1f times a frame by other threads, %.1f by "
                      "interrupts",
                      static_cast<double>(end.run_us - g_thread_start.run_us) / 1000.0 / frames,
                      static_cast<double>(end.threads - g_thread_start.threads) / frames,
                      static_cast<double>(end.interrupts - g_thread_start.interrupts) / frames);
    }
    const char *prefix = phase == Phase::Memory ? "[render-memory]" : "[map-draw]";
    const std::string label = phase_label(phase);
    result.not_in_effect = label.find("NOT IN EFFECT") != std::string::npos;
    char line[640];
    std::snprintf(line, sizeof line,
                  "%s %s: %u guest flips in %.2f s, %.2f fps, %.2f ms/frame (one-second samples: sd %.2f "
                  "ms, %u of them); list reader %.2f ms a frame working, %.2f ms waiting for room, %.1f drawer "
                  "wake-ups a frame%s",
                  prefix, label.c_str(), m.frames, seconds, m.frames / seconds, m.ms_per_frame(now), m.sample_sd(),
                  m.sample_count, static_cast<double>(job > blocked ? job - blocked : 0u) / 1000.0 / frames,
                  static_cast<double>(blocked) / 1000.0 / frames, static_cast<double>(wakes) / frames, thread_part);
    result.ms = m.ms_per_frame(now);
    result.sd = m.sample_sd();
    result.samples = m.sample_count;
    if (g_longest_gap_us >= kPausedGapUs) {
        result.discarded = true;
        std::snprintf(line, sizeof line,
                      "%s %s: DISCARDED, the game stopped for %.1f s during it (the menu, a dialog or a "
                      "load); run the test again",
                      prefix, label.c_str(), static_cast<double>(g_longest_gap_us) / 1e6);
    }
    log(line);
    return result;
}

// The renderer-memory test's summary: each configuration's two phases
// averaged, then the comparisons (kMemoryComparisons), each with its two
// halves (first phases, second phases) and a rough margin. A configuration
// whose phases ran with other memory than asked (NOT IN EFFECT) is marked.
void memory_complete() {
    char line[520];
    std::snprintf(line, sizeof line,
                  "[render-memory] complete (order %s, %u s each; a configuration's ms/frame is the mean of its two "
                  "phases):",
                  memory_order().c_str(), static_cast<unsigned>(kMemoryPhaseUs / 1'000'000u));
    log(line);
    const auto index = [](char letter) { return static_cast<unsigned>(letter - 'A'); };
    const auto first = [](unsigned c) -> const PhaseResult & { return g_memory_results[c]; };
    const auto second = [](unsigned c) -> const PhaseResult & { return g_memory_results[kMemorySteps - 1u - c]; };
    const auto mean = [&](unsigned c) { return (first(c).ms + second(c).ms) / 2.0; };
    bool any_discarded = false;
    for (unsigned c = 0; c < kMemoryConfigs.size(); ++c) {
        const PhaseResult &r1 = first(c), &r2 = second(c);
        any_discarded = any_discarded || r1.discarded || r2.discarded;
        char thread[96] = "";
        if (r1.thread_ms >= 0.0 && r2.thread_ms >= 0.0)
            std::snprintf(thread, sizeof thread, "; game thread ran %.2f ms a frame", (r1.thread_ms + r2.thread_ms) / 2.0);
        std::snprintf(line, sizeof line, "[render-memory] %c, %s: %.2f ms/frame (%.2f and %.2f)%s%s",
                      kMemoryConfigs[c].letter, kMemoryConfigs[c].name, mean(c), r1.ms, r2.ms, thread,
                      r1.not_in_effect || r2.not_in_effect ? " (NOT AS ASKED: see its phases)" : "");
        log(line);
    }
    const auto var = [](const PhaseResult &r) { return r.samples ? r.sd * r.sd / r.samples : 0.0; };
    for (const Comparison &k : kMemoryComparisons) {
        const unsigned a = index(k.from), b = index(k.to);
        const double from = mean(a), to = mean(b);
        const double margin = 1.96 * std::sqrt((var(first(a)) + var(second(a)) + var(first(b)) + var(second(b))) / 4.0);
        // (And the game thread's own run time: what contention slows, test 104.)
        char thread[200] = "";
        if (first(a).thread_ms >= 0.0 && second(a).thread_ms >= 0.0 && first(b).thread_ms >= 0.0 &&
            second(b).thread_ms >= 0.0)
        {
            const double delta =
                ((first(b).thread_ms + second(b).thread_ms) - (first(a).thread_ms + second(a).thread_ms)) / 2.0;
            std::snprintf(thread, sizeof thread,
                          "; the game thread's own time %+.2f ms a frame (halves %+.2f and %+.2f; on every frame about "
                          "%+.2f)",
                          delta, first(b).thread_ms - first(a).thread_ms, second(b).thread_ms - second(a).thread_ms,
                          2.0 * delta);
        }
        std::snprintf(line, sizeof line,
                      "[render-memory] %c against %c, %s: %.2f ms/frame %s (%.1f%%), +/- %.2f (rough 95%%); halves "
                      "%+.2f and %+.2f ms (%c minus %c)%s",
                      k.to, k.from, k.what, std::fabs(from - to), to <= from ? "faster" : "slower",
                      from > 0.0 ? 100.0 * (from - to) / from : 0.0, margin, first(a).ms - first(b).ms,
                      second(a).ms - second(b).ms, k.from, k.to, thread);
        log(line);
    }
    if (any_discarded) log("[render-memory] a phase was DISCARDED (the game stopped during it): run the test again");
}

void loops_complete() {
    const LoopsResult &o1 = g_loops[0], &n1 = g_loops[1], &n2 = g_loops[2], &o2 = g_loops[3];
    const double o = (o1.ms + o2.ms) / 2.0, n = (n1.ms + n2.ms) / 2.0;
    // A rough 95% margin from the one-second samples' spread. Neighbouring
    // seconds of one scene are not independent, so it is a lower bound on the
    // uncertainty. The halves (old 1 - new 1, old 2 - new 2) carry the drift
    // with opposite signs: their mean is the result, their gap is twice the
    // drift between neighbouring phases.
    const auto var = [](const LoopsResult &r) { return r.samples ? r.sd * r.sd / r.samples : 0.0; };
    const double margin = 1.96 * std::sqrt((var(o1) + var(o2) + var(n1) + var(n2)) / 4.0);
    char line[420];
    std::snprintf(line, sizeof line,
                  "[loops-ab] complete (order old, new, new, old): old %.2f and %.2f ms/frame, new %.2f and %.2f; "
                  "new is %.2f ms/frame %s on average (%.1f%%), +/- %.2f ms (rough 95%%, one-second samples); "
                  "halves %+.2f and %+.2f ms (old minus new; their gap is drift). Only code generated with loop locals "
                  "is affected (the D012 overlays are not)",
                  o1.ms, o2.ms, n1.ms, n2.ms, std::fabs(o - n), n <= o ? "faster" : "slower",
                  o > 0.0 ? 100.0 * (o - n) / o : 0.0, margin, o1.ms - n1.ms, o2.ms - n2.ms);
    log(line);
}

// The map test's step from one phase to the next, with what it does to the
// renderer in between.
void advance_map(Phase phase, std::uint64_t now) {
    const auto finish = [] { if (g_host.finish_gpu) g_host.finish_gpu(); };
    const auto draws_off = [](bool off) { if (g_host.set_gpu_draws_off) g_host.set_gpu_draws_off(off); };
    const auto profile = [](const char *label) {
        if (label == nullptr) { if (g_host.stop_cpu_profile) g_host.stop_cpu_profile(); }
        else if (g_host.start_cpu_profile) g_host.start_cpu_profile(label);
    };
    // The comparison first, none of it with the call chain kept (it costs the
    // game code time: test 70 kept it in three of four phases and its
    // comparison meant nothing); drawing on again last of them, to show how
    // far the same scene drifts within the run. Then the two profiles.
    switch (phase) {
    case Phase::Drawing: finish(); begin(Phase::Skipping, now); break;
    case Phase::Skipping: begin(Phase::GpuOff, now); draws_off(true); break;
    case Phase::GpuOff: draws_off(false); finish(); begin(Phase::DrawingAgain, now); break;
    case Phase::DrawingAgain: finish(); begin(Phase::ProfileOff, now); profile("drawing off"); break;
    case Phase::ProfileOff: profile(nullptr); begin(Phase::Profiling, now); profile("drawing on"); break;
    default:
        profile(nullptr);
        g_phase = Phase::Idle;
        log(g_profile_test ? "[cpu-profile-test] complete (the [cpu-profile] lines follow)"
                           : "[map-draw] complete (the [cpu-profile] lines follow)");
        g_profile_test = false;
        break;
    }
}

}  // namespace

void set_timed_test_host(const TimedTestHost &host) { g_host = host; }
void request_map_draw_test() { g_map_requested.store(true); }
void request_cpu_profile_here() { g_profile_requested.store(true); }

TestStatus test_status(std::uint64_t now_us) {
    std::lock_guard guard(g_status_lock);
    TestStatus out;
    out.running = g_status.running;
    if (g_status.running) {
        const std::uint64_t into = now_us > g_status.phase_start ? now_us - g_status.phase_start : 0u;
        const unsigned seconds = static_cast<unsigned>(into / 1'000'000u);
        const unsigned phase_s = static_cast<unsigned>(g_status.phase_us / 1'000'000u);
        const unsigned left = (phase_s > seconds ? phase_s - seconds : 0u) +
                              (g_status.steps - std::min(g_status.step, g_status.steps)) *
                                  static_cast<unsigned>(g_status.step_us / 1'000'000u);
        char line[160];
        std::snprintf(line, sizeof line, "Test: %s, step %u/%u %s, %u/%u s (about %u s left)", g_status.test.c_str(),
                      g_status.step, g_status.steps, g_status.phase.c_str(), seconds, phase_s, left);
        out.line1 = line;
    } else {
        out.line1 = g_status.test.empty() ? "Test: none running (SELECT menu to start one)"
                                          : "Test: none running; the last, " + g_status.test + ", has finished";
    }
    out.line2 = g_status.result;
    out.kind = g_status.kind;
    return out;
}
void request_loops_ab() { g_loops_requested.store(true); }
void request_render_memory_test() { g_memory_requested.store(true); }
bool drawing_suspended() { return g_phase == Phase::Skipping || g_phase == Phase::ProfileOff; }
bool running() { return g_phase != Phase::Idle; }

void on_flip(std::uint64_t now) {
    if (g_last_flip_us != 0u && now > g_last_flip_us) g_longest_gap_us = std::max(g_longest_gap_us, now - g_last_flip_us);
    g_last_flip_us = now;
    if (g_phase == Phase::Idle) {
        if (g_memory_requested.exchange(false)) {
            g_map_requested = g_loops_requested = g_profile_requested = false;
            if (g_host.set_render_memory == nullptr) {
                log("[render-memory] not in this build (the renderer cannot move its buffers)");
                return;
            }
            g_loops_test = false;
            g_memory_test = true;
            g_memory_results = {};
            begin(Phase::Settling, now);
            if (g_host.describe_config) {
                const std::string config = std::string("[bench-config] ") + g_host.describe_config();
                log(config.c_str());
            }
            {
                const unsigned seconds =
                    5u + static_cast<unsigned>(kMemorySteps * (kMemoryPhaseUs / 1'000'000u));
                const std::string start = "[render-memory] starting: 5 seconds settling, then " +
                                          std::to_string(kMemoryPhaseUs / 1'000'000u) + " seconds each with " +
                                          std::to_string(kMemoryConfigs.size()) + " renderer configurations in the order " +
                                          memory_order() + " (drawing on), about " + std::to_string((seconds + 30u) / 60u) +
                                          " minutes; wait for the [render-memory] complete line. The Settings page's "
                                          "choice is put back at the end";
                log(start.c_str());
            }
            for (const MemoryConfig &config : kMemoryConfigs)
                log(("[render-memory] " + std::string(1, config.letter) + ": " + config.name).c_str());
        } else if (g_loops_requested.exchange(false)) {
            g_map_requested = false;
            g_memory_test = false;
            g_loops_test = true;
            g_fast_loops_request = 0;  // settle with the first phase's setting
            begin(Phase::Settling, now);
            log("[loops-ab] starting: 5 seconds settling, then 30 seconds each with the generated loops old, new, "
                "new, old (drawing on, no call tracking); each phase is timed from when the game has switched");
        } else if (g_profile_requested.exchange(false)) {
            g_loops_test = false;
            g_memory_test = false;
            g_profile_test = true;
            begin(Phase::Settling, now);
            if (g_host.describe_config) {
                const std::string config = std::string("[bench-config] ") + g_host.describe_config();
                log(config.c_str());
            }
            log("[cpu-profile-test] starting: 5 seconds settling, then 30 seconds of play recorded with the call "
                "chain (keep playing; opening the menu discards it)");
        } else if (g_map_requested.exchange(false)) {
            g_loops_test = false;
            g_memory_test = false;
            g_profile_test = false;
            begin(Phase::Settling, now);
            if (g_host.describe_config) {
                const std::string config = std::string("[bench-config] ") + g_host.describe_config();
                log(config.c_str());
            }
            log("[map-draw] starting: 5 seconds settling; 30 seconds each: drawing on, drawing off, no draws "
                "reaching the GPU, drawing on again; then the CPU profile, drawing off and drawing on");
        }
        return;
    }
    if (g_waiting_for_setting) {
        // Frames run with the previous setting until the game thread takes the
        // new one (at its next display list): they belong to no phase.
        if (g_fast_loops_request.load() >= 0) {
            g_measure.begin(now);
            return;
        }
        g_waiting_for_setting = false;
        g_measure.begin(now);
        g_thread_start = game_thread_totals();
        return;
    }
    g_measure.flip(now);
    const std::uint64_t elapsed = now - g_measure.start;
    if (g_phase == Phase::Settling) {
        if (elapsed >= kSettleUs) {
            if (g_memory_test) {
                g_memory_step = 0u;
                begin(Phase::Memory, now);
            } else if (g_profile_test) {
                begin(Phase::Profiling, now);
                if (g_host.start_cpu_profile) g_host.start_cpu_profile("here");
            } else {
                begin(g_loops_test ? Phase::LoopsOld1 : Phase::Drawing, now);
            }
        }
        return;
    }
    if (elapsed < (g_phase == Phase::Memory ? kMemoryPhaseUs : kPhaseUs)) return;
    const Phase phase = g_phase;
    const PhaseResult result = report(phase, now);
    if (phase == Phase::Memory) {
        g_memory_results[g_memory_step] = result;
        if (++g_memory_step < kMemorySteps) {
            begin(Phase::Memory, now);
        } else {
            g_phase = Phase::Idle;
            g_memory_test = false;
            g_host.set_render_memory(nullptr);
            memory_complete();
        }
        return;
    }
    if (is_loops(phase)) {
        const unsigned index = static_cast<unsigned>(phase) - static_cast<unsigned>(Phase::LoopsOld1);
        g_loops[index] = {g_measure.ms_per_frame(now), g_measure.sample_sd(), g_measure.sample_count};
        if (phase != Phase::LoopsOld2) {
            begin(static_cast<Phase>(static_cast<unsigned>(phase) + 1u), now);
        } else {
            g_phase = Phase::Idle;
            g_fast_loops_request = 1;  // back to the default
            loops_complete();
        }
        return;
    }
    advance_map(phase, now);
}

void apply_game_thread_requests(psprecomp::CorpusRuntime &rt) {
    if (const int fast = g_fast_loops_request.exchange(-1); fast >= 0) rt.fast_loops_ = fast != 0;
}

void note_reader_job(std::uint64_t us) noexcept { g_reader_job_us.fetch_add(us, std::memory_order_relaxed); }
void note_reader_blocked(std::uint64_t us) noexcept { g_reader_blocked_us.fetch_add(us, std::memory_order_relaxed); }
void note_drawer_wake() noexcept { g_drawer_wakes.fetch_add(1u, std::memory_order_relaxed); }

}  // namespace portablekit::bench
