// Test 135: a model list's draws merged in the list reader: consecutive
// GPU-vertex triangle lists or strips in a called list, with the same state,
// vertex format and stride, whose vertices go on where the last one's ended,
// handed on as one indexed triangle list (the same triangles, the same
// winding, in the same order among the other draws).
#include "gpu/ge_state.hpp"
#include "gpu/gxm_geometry.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include "psprecomp/guest_memory.hpp"
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

// (The library's own, stood in as in ge_version_tests.cpp.)
namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; }
void add_split(Split, std::uint64_t) noexcept {}
} // namespace perf
} // namespace portablekit

using namespace portablekit::gpu;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}
struct Seen {
    PrimitiveType primitive{};
    std::uint32_t count{}, raw_count{};
    const std::uint8_t *raw{};
    std::vector<std::uint16_t> indices;
};
constexpr std::uint32_t kList = 0x08B00000u, kSub = 0x08B10000u, kVertices = 0x08B20000u, kOther = 0x08B30000u;
} // namespace

int main() {
    psprecomp::GuestMemory memory;
    for (unsigned i = 0; i < 64u; ++i) {
        const float v = static_cast<float>(i);
        std::uint32_t bits;
        std::memcpy(&bits, &v, 4u);
        memory.store32(kVertices + i * 4u, bits);
        memory.store32(kOther + i * 4u, bits);
    }
    std::uint32_t pc = 0u;
    const auto emit = [&](std::uint32_t command, std::uint32_t data) {
        memory.store32(pc, command << 24u | (data & 0xFFFFFFu));
        pc += 4u;
    };
    const std::uint32_t base = ((kList >> 24u) & 0xFu) << 16u;
    // What goes between the second and third strip: nothing, a bone write, a
    // vertex address elsewhere, a texture switched on.
    enum class Between { Nothing, Bone, Gap, State };
    const auto build = [&](Between between) {
        pc = kSub;
        emit(0x10, base);
        emit(0x12, 3u << 7u);                     // float positions: 12 bytes a vertex
        emit(0x01, kVertices & 0xFFFFFFu);
        emit(0x04, 4u << 16u | 4u);               // strip, 4 vertices
        emit(0x04, 4u << 16u | 4u);
        if (between == Between::Bone) { emit(0x2A, 0u); emit(0x2B, 0x3F8000u); }
        if (between == Between::Gap) emit(0x01, (kVertices + 12u * 20u) & 0xFFFFFFu);
        if (between == Between::State) emit(0x1E, 1u);
        emit(0x04, 4u << 16u | 4u);
        emit(0x0B, 0u);
        pc = kList;
        emit(0x10, base);
        emit(0x0A, kSub & 0xFFFFFFu);
        emit(0x12, 3u << 7u);
        emit(0x01, kOther & 0xFFFFFFu);
        emit(0x04, 3u << 16u | 3u);               // the caller's own: a triangle list
        emit(0x0C, 0u);
    };
    const auto run = [&](Between between, bool merge) {
        build(between);
        set_merge_draws(merge);
        std::vector<Seen> seen;
        GeState ge;
        ge.set_raw_vertices(true);
        ge.set_draw_sink([&](const DrawCall &c) {
            seen.push_back({c.primitive, c.primitive_count, c.raw_count, c.raw_vertices,
                            std::vector<std::uint16_t>(c.indices.begin(), c.indices.end())});
        });
        bool done = false;
        ge.execute(memory, kList, 0u, done);
        return seen;
    };
    (void)merge_counts_take();
    const std::vector<Seen> merged = run(Between::Nothing, true);
    const MergeCounts mc = merge_counts_take();
    std::vector<std::uint16_t> expect(64u);
    std::vector<std::uint16_t> want;
    for (std::uint32_t k = 0; k < 3u; ++k) {
        const std::uint32_t n = triangle_list_fast(PrimitiveType::TriangleStrip, nullptr, 4u, 4u * k, expect.data());
        want.insert(want.end(), expect.begin(), expect.begin() + n);
    }
    check(merged.size() == 2u, "three strips in a list and the caller's draw: two draws");
    if (merged.size() == 2u) {
        check(merged[0].primitive == PrimitiveType::Triangles && merged[0].raw_count == 12u &&
                  merged[0].raw == memory.raw_pointer(kVertices, 12u * 12u),
              "the first: a triangle list over all 12 vertices, from the first");
        check(merged[0].indices == want && merged[0].count == want.size(),
              "its indices: the three strips' triangles as the drawing thread lists them, in order");
        check(merged[1].primitive == PrimitiveType::Triangles && merged[1].raw_count == 3u &&
                  merged[1].raw == memory.raw_pointer(kOther, 36u) && merged[1].indices.empty(),
              "the second: the caller's own draw, after it");
    }
    check(mc.draws_in == 3u && mc.draws_out == 1u, "counted: three in, one out");
    check(run(Between::Nothing, false).size() == 4u, "merging off: four draws, as before");
    const std::vector<Seen> bone = run(Between::Bone, true);
    check(bone.size() == 3u && bone[0].raw_count == 8u && bone[1].raw_count == 4u,
          "a bone write between: the two before merged, the one after on its own");
    check(run(Between::Gap, true).size() == 3u, "vertices not going on: not merged");
    check(run(Between::State, true).size() == 3u, "a state change between: not merged");
    // The review's three (test 135): a sink that throws, the resident limit,
    // and a port marker between two draws.
    {
        set_merge_draws(true);
        build(Between::Nothing);
        GeState ge;
        ge.set_raw_vertices(true);
        int calls = 0;
        bool throwing = true;
        std::vector<Seen> seen;
        ge.set_draw_sink([&](const DrawCall &c) {
            ++calls;
            if (throwing) throw std::bad_alloc();
            seen.push_back({c.primitive, c.primitive_count, c.raw_count, c.raw_vertices,
                            std::vector<std::uint16_t>(c.indices.begin(), c.indices.end())});
        });
        bool done = false, threw = false;
        try {
            ge.execute(memory, kList, 0u, done);
        } catch (const std::bad_alloc &) {
            threw = true;
        }
        check(threw, "a sink that throws: the throw reaches execute's caller");
        throwing = false;
        // The caller's own draw alone, at the top level: what the sink gets
        // must be that, not a merged draw left waiting from before.
        pc = 0x08B40000u;
        emit(0x10, base);
        emit(0x12, 3u << 7u);
        emit(0x01, kOther & 0xFFFFFFu);
        emit(0x04, 3u << 16u | 3u);
        emit(0x0C, 0u);
        ge.execute(memory, 0x08B40000u, 0u, done);
        check(seen.size() == 1u && seen[0].raw == memory.raw_pointer(kOther, 36u),
              "after it, nothing left waiting: the next list's draw alone");
    }
    {
        // Two strips of 3,000 vertices, 12 bytes each: 72,000 bytes together,
        // past the resident limit: not merged.
        constexpr std::uint32_t kBig = 0x08C00000u, kBigList = 0x08B50000u, kBigSub = 0x08B60000u;
        for (std::uint32_t i = 0; i < 6000u * 3u; ++i) memory.store32(kBig + i * 4u, 0u);
        pc = kBigSub;
        emit(0x10, base);
        emit(0x12, 3u << 7u);
        emit(0x01, kBig & 0xFFFFFFu);
        emit(0x04, 4u << 16u | 3000u);
        emit(0x04, 4u << 16u | 3000u);
        emit(0x0B, 0u);
        pc = kBigList;
        emit(0x10, base);
        emit(0x0A, kBigSub & 0xFFFFFFu);
        emit(0x0C, 0u);
        GeState ge;
        ge.set_raw_vertices(true);
        std::vector<std::uint32_t> counts;
        ge.set_draw_sink([&](const DrawCall &c) { counts.push_back(c.raw_count); });
        bool done = false;
        ge.execute(memory, kBigList, 0u, done);
        check(counts.size() == 2u && counts[0] == 3000u && counts[1] == 3000u,
              "two runs past the resident limit together: not merged");
    }
    {
        // A port marker between two strips: after the first, before the second.
        pc = kSub;
        emit(0x10, base);
        emit(0x12, 3u << 7u);
        emit(0x01, kVertices & 0xFFFFFFu);
        emit(0x04, 4u << 16u | 4u);
        emit(0x00, GeState::kMarkerTag << 16u | 7u);
        emit(0x04, 4u << 16u | 4u);
        emit(0x0B, 0u);
        pc = kList;
        emit(0x10, base);
        emit(0x0A, kSub & 0xFFFFFFu);
        emit(0x0C, 0u);
        GeState ge;
        ge.set_raw_vertices(true);
        std::vector<std::string> order;
        ge.set_draw_sink([&](const DrawCall &c) { order.push_back("draw " + std::to_string(c.raw_count)); });
        ge.set_marker_sink([&](std::uint32_t m) { order.push_back("marker " + std::to_string(m)); });
        bool done = false;
        ge.execute(memory, kList, 0u, done);
        check(order.size() == 3u && order[0] == "draw 4" && order[1] == "marker 7" && order[2] == "draw 4",
              "a marker between two strips: after the first draw, before the second");
    }
    set_merge_draws(true);
    if (failures == 0) std::printf("merge draws tests passed\n");
    return failures == 0 ? 0 : 1;
}
