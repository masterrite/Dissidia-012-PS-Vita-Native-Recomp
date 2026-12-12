// The SELECT menu's timed tests (host/bench/timed_tests.cpp) on a simulated
// clock: no renderer, no Vita. The game "runs" at a frame time that depends on
// the loop setting it has applied and drifts steadily upwards, as a warming
// console's might; the A/B must still measure the setting's own difference.
#include "bench/timed_tests.hpp"
#include "psprecomp/runtime.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace bench = portablekit::bench;

static std::vector<std::string> g_log;
static std::vector<std::string> g_actions;

static void require(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        for (const auto &line : g_log) std::fprintf(stderr, "  log: %s\n", line.c_str());
        std::exit(1);
    }
}

static double number_after(const std::string &line, const char *key) {
    const auto at = line.find(key);
    require(at != std::string::npos, key);
    return std::atof(line.c_str() + at + std::strlen(key));
}

int main() {
    bench::TimedTestHost host;
    host.log = [](const char *line) { g_log.emplace_back(line); };
    host.finish_gpu = [] { g_actions.emplace_back("finish"); };
    host.set_gpu_draws_off = [](bool off) { g_actions.emplace_back(off ? "draws off" : "draws on"); };
    host.start_cpu_profile = [](const char *label) { g_actions.emplace_back(std::string("profile ") + label); };
    host.stop_cpu_profile = [] { g_actions.emplace_back("profile stop"); };
    host.start_block_samples = [](const char *label) { g_actions.emplace_back(std::string("samples ") + label); };
    host.stop_block_samples = [] { g_actions.emplace_back("samples stop"); };
    bench::set_timed_test_host(host);

    psprecomp::Runtime rt;
    rt.fast_loops_ = true;

    // The A/B: new loops 20 ms a frame, old 22 ms, both drifting by 2 ms a
    // minute. The game takes a setting at its next display list, 3 frames on;
    // until then frames run, and cost, as before.
    {
        bench::request_loops_ab();
        std::uint64_t now = 0u;
        int lag = 0;
        for (int frame = 0; frame < 20000 && (frame < 10 || bench::running()); ++frame) {
            bench::on_flip(now);
            if (++lag >= 3) {
                lag = 0;
                bench::apply_game_thread_requests(rt);
            }
            const double drift = 2000.0 * (static_cast<double>(now) / 60e6);
            now += static_cast<std::uint64_t>((rt.fast_loops_ ? 20000.0 : 22000.0) + drift);
        }
        bench::apply_game_thread_requests(rt);
        require(!bench::running(), "the A/B finished");
        require(rt.fast_loops_, "the A/B leaves the new loops on");
        const std::string &done = g_log.back();
        require(done.rfind("[loops-ab] complete (order old, new, new, old)", 0) == 0, "an A/B summary");
        const double difference = number_after(done, "new is ");
        // Old minus new is 2 ms; old/new/new/old cancels the steady drift
        // (old/new/old/new would read about 1 ms too little here).
        require(std::fabs(difference - 2.0) < 0.15, "the A/B measures the 2 ms difference despite the drift");
        require(done.find("faster") != std::string::npos, "new loops reported faster");
        int phases = 0;
        for (const auto &line : g_log) phases += line.find("[map-draw] loops ") != std::string::npos;
        require(phases == 4, "four measured phases");
        require(g_log[2].find("loops NEW") != std::string::npos && g_log[3].find("loops NEW") != std::string::npos,
                "the middle two phases are the new loops");
        std::printf("loops A/B: %s\n", done.c_str());
    }

    // The map drawing test: its phases in order, with the renderer's actions
    // between them, and drawing suspended exactly in the drawing-off phases.
    {
        g_log.clear();
        g_actions.clear();
        bench::request_map_draw_test();
        std::uint64_t now = 1'000'000'000u;
        unsigned suspended = 0u, frames = 0u;
        for (int frame = 0; frame < 20000 && (frame < 10 || bench::running()); ++frame) {
            bench::on_flip(now);
            suspended += bench::drawing_suspended();
            ++frames;
            now += bench::drawing_suspended() ? 10000u : 25000u;
        }
        require(!bench::running(), "the map test finished");
        const std::vector<std::string> want = {"samples drawing on", "samples stop", "finish", "samples drawing off",
                                               "samples stop", "draws off", "draws on", "finish", "finish",
                                               "profile drawing off", "profile stop", "profile drawing on",
                                               "profile stop"};
        require(g_actions == want, "the map test's renderer actions, in order");
        require(g_log.back() == "[map-draw] complete (the [cpu-profile] lines follow)", "the map test's end");
        require(suspended >= 2u * 2900u && suspended <= 2u * 3100u, "two 30 s phases with drawing off");
        std::printf("map test: %zu report lines, %u of %u frames undrawn\n", g_log.size() - 2u, suspended, frames);
    }

    // The CPU profile alone (in battle, anywhere): settling, then one profiled
    // phase, then its own complete line.
    {
        g_log.clear();
        g_actions.clear();
        bench::request_cpu_profile_here();
        std::uint64_t now = 800000000u;
        for (int i = 0; i < 2000 && (i < 5 || bench::running()); ++i) {
            now += 33333u;
            bench::on_flip(now);
        }
        require(!bench::running(), "the profile test ends by itself");
        const std::vector<std::string> want = {"profile here", "profile stop"};
        std::vector<std::string> profile_actions;
        for (const auto &a : g_actions) if (a.rfind("profile", 0) == 0) profile_actions.push_back(a);
        require(profile_actions == want, "one profile, started and stopped");
        require(g_log.back() == "[cpu-profile-test] complete (the [cpu-profile] lines follow)", "its complete line");
        std::printf("profile test: %zu log lines, profile here then stop\n", g_log.size());
    }

    // A map test the game stops in for 2 s during its second phase (the menu,
    // a dialog, a load): that phase is reported as discarded, the others are
    // not; and the test logs its configuration as it starts.
    {
        host.describe_config = [] { return "test config"; };
        bench::set_timed_test_host(host);
        g_log.clear();
        g_actions.clear();
        bench::request_map_draw_test();
        std::uint64_t now = 900000000u;
        bool stopped = false;
        while (true) {
            now += 50000u;
            // 5 s settling, then 30 s drawing on: the stop is 10 s into drawing off.
            if (!stopped && now >= 900000000u + 46000000u) {
                now += 2000000u;
                stopped = true;
            }
            bench::on_flip(now);
            if (!bench::running() && now > 900000000u + 1000000u) break;
        }
        require(!g_log.empty() && g_log[0] == "[bench-config] test config", "the configuration line first");
        int discarded = 0, reports = 0;
        for (const auto &line : g_log) {
            if (line.find("DISCARDED") != std::string::npos) {
                ++discarded;
                require(line.find("drawing off:") != std::string::npos, "the phase with the stop is the one discarded");
                require(line.find("stopped for 2.") != std::string::npos, "the stop's length is reported");
            } else if (line.find(" guest flips in ") != std::string::npos) {
                ++reports;
            }
        }
        require(discarded == 1, "exactly one phase discarded");
        require(reports == 5, "the other five phases reported");
        std::printf("paused phase: discarded (%d), %d phases reported\n", discarded, reports);
    }

    // The game thread's own time a frame and how often its core was taken,
    // over each phase: here it runs 18 ms of a 25 ms frame drawing and 9 ms of
    // 10 undrawn, and loses its core 3 times a frame to threads, once to an
    // interrupt.
    {
        static std::uint64_t run_us = 0u;
        static std::uint32_t interrupts = 0u, threads = 0u;
        host.game_thread_times = [](std::uint64_t &run, std::uint32_t &interrupt_preempts, std::uint32_t &thread_preempts) {
            run = run_us;
            interrupt_preempts = interrupts;
            thread_preempts = threads;
            return true;
        };
        bench::set_timed_test_host(host);
        g_log.clear();
        bench::request_map_draw_test();
        std::uint64_t now = 2'000'000'000u;
        for (int frame = 0; frame < 20000 && (frame < 10 || bench::running()); ++frame) {
            bench::on_flip(now);
            const bool undrawn = bench::drawing_suspended();
            now += undrawn ? 10000u : 25000u;
            run_us += undrawn ? 9000u : 18000u;
            threads += 3u;
            interrupts += 1u;
        }
        require(!bench::running(), "the map test with thread times finished");
        int seen = 0;
        for (const auto &line : g_log) {
            if (line.find(" guest flips in ") == std::string::npos) continue;
            const bool off = line.find("drawing off") != std::string::npos;
            const double ran = number_after(line, "game thread ran ");
            require(std::fabs(ran - (off ? 9.0 : 18.0)) < 0.1, "the game thread's run time a frame");
            require(std::fabs(number_after(line, "taken ") - 3.0) < 0.05, "preemptions by threads a frame");
            require(std::fabs(number_after(line, "other threads, ") - 1.0) < 0.05, "preemptions by interrupts a frame");
            ++seen;
        }
        require(seen == 6, "every phase reports the game thread");
        std::printf("game thread times: in all %d phases\n", seen);
    }
    // The renderer A/B test (test 104's table, the contention test: A the
    // renderer whole; on every other frame B no draws reaching the GPU, C the
    // drawing thread dropping every draw, D the list reader dropping every
    // draw) on a game whose frame time is 25 ms less 2, 1.5 and 1 ms as each
    // is taken away, drifting up 3 ms a minute.
    {
        static std::vector<std::string> moves;
        static portablekit::bench::RenderMemory in_effect{};
        static bool restored = false;
        host.set_render_memory = [](const portablekit::bench::RenderMemory *memory) {
            if (memory == nullptr) {
                restored = true;
                moves.emplace_back("settings");
                return;
            }
            in_effect = *memory;
            moves.emplace_back("work " + std::to_string(memory->cpu_work));
        };
        host.render_memory = [](portablekit::bench::RenderMemory &out) {
            out = in_effect;
            return true;
        };
        bench::set_timed_test_host(host);
        g_log.clear();
        bench::request_render_memory_test();
        std::uint64_t now = 3'000'000'000u;
        const std::uint64_t start = now;
        for (int frame = 0; frame < 40000 && (frame < 10 || bench::running()); ++frame) {
            bench::on_flip(now);

            double ms = 25.0;
            // (Each step of the renderer's work taken away: 2, then 1.5, then 1 ms.)
            if (in_effect.cpu_work >= 1u) ms -= 2.0;
            if (in_effect.cpu_work >= 2u) ms -= 1.5;
            if (in_effect.cpu_work >= 3u) ms -= 1.0;
            ms += 3.0 * (static_cast<double>(now - start) / 60e6);
            now += static_cast<std::uint64_t>(ms * 1000.0);
        }
        require(!bench::running(), "the renderer A/B test finished");
        const std::vector<std::string> want = {"work 0", "work 1", "work 2", "work 3",
                                               "work 3", "work 2", "work 1", "work 0", "settings"};
        require(moves == want, "the renderer switches A B C D D C B A, then back to the settings");
        require(restored, "the settings' choice is put back");
        int phases = 0;
        bool order_logged = false;
        for (const auto &line : g_log) {
            if (line.rfind("[render-memory] ", 0) == 0 && line.find(" guest flips in ") != std::string::npos) ++phases;
            if (line.find("in the order A B C D D C B A") != std::string::npos && line.find("about 2 minutes") != std::string::npos)
                order_logged = true;
            require(line.find("NOT IN EFFECT") == std::string::npos, "every phase ran as asked");
        }
        require(phases == 8, "eight measured phases");
        require(order_logged, "the start line gives the order and the time");
        const auto find = [](const char *start_text) {
            for (const auto &line : g_log)
                if (line.rfind(start_text, 0) == 0) return line;
            return std::string();
        };
        const struct { const char *start, *key; double faster; } checks[] = {
            {"[render-memory] B against A", "half of the GPU's draws: ", 2.0},
            {"[render-memory] C against A", "the GPU's draws with it: ", 3.5},
            {"[render-memory] D against A", "the lists still read): ", 4.5}};
        for (const auto &check : checks) {
            const std::string line = find(check.start);
            require(!line.empty(), "a line for each comparison");
            require(line.find("faster") != std::string::npos, "B faster");
            require(std::fabs(number_after(line, check.key) - check.faster) < 0.1, "each change's difference despite the drift");
        }
        std::printf("renderer A/B: %s\n", find("[render-memory] B against A").c_str());
    }
    // The status screen's lines: during a map test, its step and phase; after
    // it, none running and its complete line as the notification.
    {
        g_log.clear();
        bench::request_map_draw_test();
        std::uint64_t now = 2000000000u;
        std::string during;
        for (int i = 0; i < 200000 && (i < 5 || bench::running()); ++i) {
            now += 33333u;
            bench::on_flip(now);
            // 5 s settling + 2 phases of 30 s + 10 s: step 4 of 7, the GPU-off phase, 10 s in.
            if (during.empty() && now >= 2000000000u + 75'000'000u) during = bench::test_status(now).line1;
        }
        const auto after = bench::test_status(now);
        // (A phase starts at the first frame after the one before ends: 9 or 10 s in.)
        require(during.find("world map test, step 4/7 drawing core on, GPU draws off, ") != std::string::npos &&
                    (during.find(", 9/30 s") != std::string::npos || during.find(", 10/30 s") != std::string::npos) &&
                    during.find("s left)") != std::string::npos,
                "the running test's step, phase and time");
        require(!after.running && after.line1.find("none running") != std::string::npos, "none running after it");
        require(after.kind == bench::TestStatus::Kind::Done && after.line2.find("complete") != std::string::npos,
                "its complete line as the notification");
        std::printf("status lines: \"%s\" / \"%s\"\n", during.c_str(), after.line2.substr(0, 60).c_str());
    }

    std::puts("timed tests passed");
}
