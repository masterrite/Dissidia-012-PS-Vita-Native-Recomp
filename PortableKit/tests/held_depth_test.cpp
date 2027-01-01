// held_depth.hpp's decide() against the original loop (gxm_renderer.cpp's old flush_held, copied here on
// stand-in draws) and against dead_exact(), on random runs of held draws; then character select's shape
// (1,175 quads at one depth, a depth clear at the end), timed both ways.
// Build (in PortableKit): g++ -std=gnu++20 -O2 -Ihost tests/held_depth_test.cpp -o held_depth_test
// Run:   held_depth_test [runs] [seed]; exit status 1 if any decision differs.
#include "gpu/held_depth.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {

using namespace portablekit::gpu::held;

// The draw fields the original loop reads.
struct Draw {
    bool clear_mode = false;
    std::uint32_t clear_flags = 0;
    bool depth_test = false;
    std::uint32_t depth_function = 0;
    int scissor_x1 = 0, scissor_y1 = 0, scissor_x2 = 479, scissor_y2 = 271;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, z = 0, z_min = 0;
    bool candidate = false;
};

// The original loop, unchanged except that HeldDraw and DrawCall fields are replaced by Draw's.
std::vector<std::uint8_t> loop_258(const std::vector<Draw> &held, std::size_t end) {
    constexpr float kMargin258 = 1.0f;
    std::vector<std::uint8_t> out(held.size(), 0u);
    for (std::size_t i = 0; i < held.size(); ++i) {
        const Draw &a = held[i];
        if (!a.candidate) continue;
        bool dead = false;
        for (std::size_t j = i + 1; j < end; ++j) {
            const Draw &b = held[j];
            const Draw &c = b;
            if (c.clear_mode) {
                const float cx0 = std::max(b.x0, static_cast<float>(c.scissor_x1));
                const float cx1 = std::min(b.x1, static_cast<float>(c.scissor_x2) + 1.0f);
                const float cy0 = std::max(b.y0, static_cast<float>(c.scissor_y1));
                const float cy1 = std::min(b.y1, static_cast<float>(c.scissor_y2) + 1.0f);
                const float ax0 = std::max(a.x0, static_cast<float>(a.scissor_x1));
                const float ax1 = std::min(a.x1, static_cast<float>(a.scissor_x2) + 1.0f);
                const float ay0 = std::max(a.y0, static_cast<float>(a.scissor_y1));
                const float ay1 = std::min(a.y1, static_cast<float>(a.scissor_y2) + 1.0f);
                if ((c.clear_flags & 4u) != 0u && cx0 <= ax0 && cx1 >= ax1 && cy0 <= ay0 && cy1 >= ay1) {
                    dead = true;
                    break;
                }
                continue;
            }
            if (!c.depth_test) continue;
            if (!(a.x0 - kMargin258 < b.x1 && b.x0 - kMargin258 < a.x1 && a.y0 - kMargin258 < b.y1 && b.y0 - kMargin258 < a.y1))
                continue;
            const std::uint32_t f = c.depth_function;
            if (f == 0u || f == 1u) continue;
            const float bz = b.z_min;
            if (f == 7u && bz >= a.z) continue;
            if (f == 6u && bz > a.z) continue;
            break;
        }
        out[i] = dead ? 1u : 0u;
    }
    return out;
}

// gxm_renderer.cpp's held_key(), on a Draw.
Key key_of(const Draw &h) {
    Key k{};
    k.x0 = h.x0, k.y0 = h.y0, k.x1 = h.x1, k.y1 = h.y1;
    k.sx0 = std::max(h.x0, static_cast<float>(h.scissor_x1));
    k.sx1 = std::min(h.x1, static_cast<float>(h.scissor_x2) + 1.0f);
    k.sy0 = std::max(h.y0, static_cast<float>(h.scissor_y1));
    k.sy1 = std::min(h.y1, static_cast<float>(h.scissor_y2) + 1.0f);
    k.z = h.z;
    k.z_min = h.z_min;
    k.candidate = h.candidate;
    const std::uint32_t f = h.depth_function;
    k.kind = h.clear_mode                                ? ((h.clear_flags & 4u) != 0u ? kClear : kIgnore)
             : !h.depth_test || f == 0u || f == 1u        ? kIgnore
             : f == 7u                                    ? kGreaterEqual
             : f == 6u                                    ? kGreater
                                                          : kOther;
    return k;
}

std::size_t end_of(const std::vector<Draw> &held) {
    std::size_t end = 0;
    for (std::size_t i = 0; i < held.size(); ++i)
        if (held[i].clear_mode && (held[i].clear_flags & 4u) != 0u) end = i + 1u;
    return end;
}

struct Result {
    std::size_t decisions = 0, differ_258 = 0, differ_exact = 0, dead = 0;
};

void compare(const std::vector<Draw> &held, Result &r, Scratch &scratch) {
    const std::size_t end = end_of(held);
    std::vector<Key> keys;
    for (const Draw &d : held) keys.push_back(key_of(d));
    std::vector<std::uint8_t> fast;
    decide(keys, end, fast, scratch);
    const std::vector<std::uint8_t> old = loop_258(held, end);
    for (std::size_t i = 0; i < held.size(); ++i) {
        if (!held[i].candidate) continue;
        ++r.decisions;
        r.dead += fast[i];
        if (fast[i] != old[i]) ++r.differ_258;
        const std::uint8_t exact = i < end && dead_exact(keys, i, end) ? 1u : 0u;
        if (fast[i] != exact) ++r.differ_exact;
    }
}

std::vector<Draw> random_run(std::mt19937 &rng) {
    std::uniform_int_distribution<int> count(1, 400), pct(0, 99), coord(-20, 500), size(1, 120), zpick(0, 5),
        func(0, 7), scissor(0, 40);
    const float zs[6] = {0.0f, 100.0f, 100.0f, 30000.0f, 65535.0f, NAN};
    const int n = count(rng);
    const int clear_pct = pct(rng) % 20 + 1;
    std::vector<Draw> held(static_cast<std::size_t>(n));
    for (Draw &d : held) {
        if (pct(rng) < clear_pct) {
            d.clear_mode = true;
            d.clear_flags = pct(rng) < 70 ? 7u : 3u;
            const bool whole = pct(rng) < 60;
            d.x0 = whole ? 0.0f : static_cast<float>(coord(rng));
            d.y0 = whole ? 0.0f : static_cast<float>(coord(rng) % 272);
            d.x1 = whole ? 512.0f : d.x0 + static_cast<float>(size(rng) * 3);
            d.y1 = whole ? 272.0f : d.y0 + static_cast<float>(size(rng) * 2);
        } else {
            d.x0 = static_cast<float>(coord(rng));
            d.y0 = static_cast<float>(coord(rng) % 272);
            d.x1 = d.x0 + static_cast<float>(size(rng));
            d.y1 = d.y0 + static_cast<float>(size(rng));
            d.depth_test = pct(rng) < 85;
            d.depth_function = pct(rng) < 60 ? 7u : static_cast<std::uint32_t>(func(rng));
            const float z0 = zs[zpick(rng)];
            const float z1 = pct(rng) < 80 ? z0 : zs[zpick(rng)];
            d.z_min = std::isnan(z0) || std::isnan(z1) ? NAN : std::min(z0, z1);
            d.z = std::isnan(z0) || std::isnan(z1) ? NAN : std::max(z0, z1);
            d.candidate = d.depth_test && pct(rng) < 80 && z0 == z1;
        }
        if (pct(rng) < 15) {
            d.scissor_x1 = scissor(rng);
            d.scissor_y1 = scissor(rng);
            d.scissor_x2 = 479 - scissor(rng);
            d.scissor_y2 = 271 - scissor(rng);
        }
    }
    return held;
}

}  // namespace

int main(int argc, char **argv) {
    const int runs = argc > 1 ? std::atoi(argv[1]) : 20000;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    std::mt19937 rng(seed);
    Result r;
    Scratch scratch;
    for (int k = 0; k < runs; ++k) compare(random_run(rng), r, scratch);
    std::printf("random: %d runs, %zu decisions (%zu dead), %zu differ from test 258's loop, %zu from dead_exact\n", runs,
                r.decisions, r.dead, r.differ_258, r.differ_exact);

    // Character select's shape: a grid of 1,175 alpha-tested quads at one depth (greater or equal), then a
    // depth clear over the screen.
    std::vector<Draw> select;
    for (int i = 0; i < 1175; ++i) {
        Draw d;
        d.x0 = static_cast<float>((i * 37) % 460);
        d.y0 = static_cast<float>((i * 13) % 250);
        d.x1 = d.x0 + 16.0f;
        d.y1 = d.y0 + 16.0f;
        d.depth_test = true;
        d.depth_function = 7u;
        d.z = d.z_min = 0.0f;
        d.candidate = true;
        select.push_back(d);
    }
    Draw clear;
    clear.clear_mode = true;
    clear.clear_flags = 7u;
    clear.x1 = 512.0f;
    clear.y1 = 272.0f;
    select.push_back(clear);
    Result s;
    compare(select, s, scratch);
    std::vector<Key> keys;
    for (const Draw &d : select) keys.push_back(key_of(d));
    std::vector<std::uint8_t> out;
    const std::size_t end = end_of(select);
    constexpr int kTimes = 50;
    auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < kTimes; ++k) decide(keys, end, out, scratch);
    auto t1 = std::chrono::steady_clock::now();
    std::size_t sink = 0;
    for (int k = 0; k < kTimes; ++k) sink += loop_258(select, end)[0];
    auto t2 = std::chrono::steady_clock::now();
    const double fast_us = std::chrono::duration<double, std::micro>(t1 - t0).count() / kTimes;
    const double old_us = std::chrono::duration<double, std::micro>(t2 - t1).count() / kTimes;
    std::printf("character select: %zu decisions (%zu dead), %zu differ from test 258's loop, %zu from dead_exact; "
                "a frame on this machine: decide %.1f us, test 258's loop %.1f us (%zu)\n",
                s.decisions, s.dead, s.differ_258, s.differ_exact, fast_us, old_us, sink);
    return r.differ_258 + r.differ_exact + s.differ_258 + s.differ_exact == 0u ? 0 : 1;
}
