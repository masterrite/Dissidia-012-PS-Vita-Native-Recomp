// The held 2D draws' depth-write decision (gxm_renderer.cpp, flush_held), as a function of the draws' keys.
//
// A held draw that is a candidate (alpha-tested, blended, depth-writing, one depth) loses its depth write when,
// searching forward from it, a depth clear that covers it comes before any draw whose depth test could come out
// otherwise (one that overlaps it, by a pixel's margin, with a test that is not never/always and does not pass
// at its depth). Only draws before the last depth clear are searched.
//
// dead_exact() is that search on the keys, draw by draw: test 258's loop. decide() gives the same answers
// without searching every later draw for every candidate (test 276): character select holds 1,175 draws a
// frame and a depth clear at the end, so the search was 690,000 steps a frame through a 1 MiB array, about
// 100 ms of the drawing thread. decide() first asks whether any draw between the candidate and a clear could
// stop the search at all (ignoring where it is: the least depth of the draws testing greater-or-equal and
// greater, and whether there is any other test), per run of draws between two clears; only then does it fall
// back to dead_exact(). tests/held_depth_test.cpp checks it against dead_exact() and against test 258's loop.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace portablekit::gpu::held {

enum Kind : std::uint8_t {
    kIgnore = 0,  // a clear without depth, no depth test, or a test of never or always
    kClear = 1,   // a clear with depth (flag 4)
    kGreaterEqual = 2,
    kGreater = 3,
    kOther = 4,   // equal, not equal, less, less or equal
};

struct Key {
    float x0, y0, x1, y1;      // the vertices' rectangle
    float sx0, sy0, sx1, sy1;  // that rectangle within the draw's own scissor
    float z;                   // the vertices' greatest depth
    float z_min;               // and least
    std::uint8_t kind;
    bool candidate;
};

constexpr float kMargin = 1.0f;

inline bool covers(const Key &clear, const Key &a) {
    return clear.sx0 <= a.sx0 && clear.sx1 >= a.sx1 && clear.sy0 <= a.sy0 && clear.sy1 >= a.sy1;
}

// Test 258's search for the candidate at i, on the keys.
inline bool dead_exact(const std::vector<Key> &k, std::size_t i, std::size_t end) {
    const Key &a = k[i];
    for (std::size_t j = i + 1; j < end; ++j) {
        const Key &b = k[j];
        if (b.kind == kIgnore) continue;
        if (b.kind == kClear) {
            if (covers(b, a)) return true;
            continue;
        }
        if (!(a.x0 - kMargin < b.x1 && b.x0 - kMargin < a.x1 && a.y0 - kMargin < b.y1 && b.y0 - kMargin < a.y1)) continue;
        if (b.kind == kGreaterEqual && b.z_min >= a.z) continue;
        if (b.kind == kGreater && b.z_min > a.z) continue;
        return false;
    }
    return false;
}

// What the draws of a range could do to a search: the least depth of those testing greater-or-equal and of
// those testing greater, and whether any tests otherwise (or has no depth to compare: NaN).
struct Range {
    float ge = std::numeric_limits<float>::infinity();
    float gt = std::numeric_limits<float>::infinity();
    bool other = false;
    void add(const Key &b) {
        if (b.kind == kGreaterEqual || b.kind == kGreater) {
            if (std::isnan(b.z_min)) other = true;
            else if (b.kind == kGreaterEqual) ge = std::min(ge, b.z_min);
            else gt = std::min(gt, b.z_min);
        } else if (b.kind == kOther) {
            other = true;
        }
    }
    void add(const Range &r) {
        ge = std::min(ge, r.ge);
        gt = std::min(gt, r.gt);
        other = other || r.other;
    }
    // No draw of the range can stop a search for a candidate at depth z, wherever it is.
    [[nodiscard]] bool passes(float z) const { return !other && ge >= z && gt > z; }
};

// The decisions for draws [0, size), searching [0, end): dead[i] is 1 when draw i loses its depth write.
struct Scratch {
    std::vector<Range> suffix;        // suffix[j]: draws [j, the next clear at or after j)
    std::vector<std::size_t> clears;  // the clears' places, in order
    std::vector<Range> runs;          // runs[t]: the draws between clear t-1 (or the start) and clear t
};

inline void decide(const std::vector<Key> &k, std::size_t end, std::vector<std::uint8_t> &dead, Scratch &s) {
    const std::size_t n = k.size();
    dead.assign(n, 0u);
    end = std::min(end, n);
    if (end == 0u) return;
    s.suffix.resize(end + 1u);
    s.clears.clear();
    s.suffix[end] = Range{};
    Range current;
    for (std::size_t j = end; j-- > 0u;) {
        if (k[j].kind == kClear) current = Range{};
        else current.add(k[j]);
        s.suffix[j] = current;
    }
    for (std::size_t j = 0; j < end; ++j)
        if (k[j].kind == kClear) s.clears.push_back(j);
    s.runs.resize(s.clears.size());
    for (std::size_t t = 0; t < s.clears.size(); ++t) {
        const std::size_t start = t == 0u ? 0u : s.clears[t - 1u] + 1u;
        s.runs[t] = start < s.clears[t] ? s.suffix[start] : Range{};
    }
    std::size_t first = 0;  // the first clear after the candidate
    for (std::size_t i = 0; i < end; ++i) {
        while (first < s.clears.size() && s.clears[first] <= i) ++first;
        const Key &a = k[i];
        if (!a.candidate || first == s.clears.size()) continue;
        Range range = s.suffix[i + 1u];  // (i, the next clear)
        for (std::size_t t = first; t < s.clears.size(); ++t) {
            if (t > first) range.add(s.runs[t]);  // now (i, clear t)
            if (!range.passes(a.z)) {
                dead[i] = dead_exact(k, i, end) ? 1u : 0u;
                break;
            }
            if (covers(k[s.clears[t]], a)) {
                dead[i] = 1u;
                break;
            }
        }
    }
}

}  // namespace portablekit::gpu::held
