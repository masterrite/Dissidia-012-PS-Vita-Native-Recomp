// The list reader's state versions (host/gpu/ge_state.cpp). A draw whose
// state_version equals the draw before's keeps that draw's state, not filled
// in again (draw_primitive), and the drawing thread then reuses everything it
// worked out for it (gxm submit_repeat; the state handed over in pieces). So
// an unchanged version must mean an unchanged state.
//
// Random display lists, written as games write them (state set again before
// each draw, mostly to the values it already has; matrices uploaded again,
// often unchanged; palettes loaded, textures flushed, bones for some draws),
// run through two GeStates: one as the renderer runs it, one that fills in
// every draw's state afresh. Every draw's state must be the same in both, byte
// for byte apart from what each draw carries itself. Also counted: how many
// draws keep the version of the draw before (what the renderer's shortcuts
// work from).
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"

#include <psprecomp/guest_memory.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

// Stand-ins for the helpers ge_state.cpp calls (profile.cpp and frame_stats.cpp
// bring in the whole host): no environment switches, no timing splits.
namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; }
void add_split(Split, std::uint64_t) noexcept {}
} // namespace perf
} // namespace portablekit

namespace {

using portablekit::gpu::DrawCall;
using portablekit::gpu::GeState;

int g_failures = 0;
void check(bool condition, const char *what) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

constexpr std::uint32_t kVertices = 0x08100000u, kList = 0x08200000u;

struct Captured {
    std::vector<unsigned char> state;  // from `through` to the end, per-draw fields zeroed
    std::uint64_t version{};
};

// The bytes of a draw's state, the fields every draw carries itself zeroed.
std::vector<unsigned char> state_bytes(const DrawCall &call) {
    const auto *base = reinterpret_cast<const unsigned char *>(&call);
    const std::size_t at0 = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.through) - base);
    std::vector<unsigned char> bytes(base + at0, base + sizeof(DrawCall));
    const auto zero = [&](const auto &field) {
        const std::size_t at = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&field) - base) - at0;
        std::memset(bytes.data() + at, 0, sizeof field);
    };
    zero(call.vertex_address);
    zero(call.index_address);
    zero(call.primitive_count);
    zero(call.raw_vertices);
    zero(call.raw_count);
    zero(call.raw_stride);
    zero(call.bone_matrices);
    zero(call.state_version);  // (compared apart)
    zero(call.program_version);
    return bytes;
}

std::vector<Captured> run(psprecomp::GuestMemory &memory, bool fill_every_draw, bool by_change) {
    GeState ge;
    ge.set_raw_vertices(true);
    ge.set_version_by_change(by_change);
    ge.set_fill_every_draw(fill_every_draw);
    std::vector<Captured> draws;
    ge.set_draw_sink([&](const DrawCall &call) { draws.push_back({state_bytes(call), call.state_version}); });
    bool finished = false;
    ge.execute(memory, kList, 0u, finished);
    check(finished, "the list runs to its end");
    return draws;
}

struct Result {
    unsigned draws{}, kept{};
};

Result one_seed(unsigned seed, bool by_change) {
    psprecomp::GuestMemory memory;
    // Three vertices of floats (vertex type: float positions).
    const float triangle[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (unsigned i = 0; i < 9u; ++i) {
        std::uint32_t bits;
        std::memcpy(&bits, &triangle[i], 4u);
        memory.store32(kVertices + i * 4u, bits);
    }
    std::mt19937 random(seed);
    std::uint32_t pc = kList;
    const auto emit = [&](std::uint32_t command, std::uint32_t data) {
        memory.store32(pc, command << 24u | (data & 0xFFFFFFu));
        pc += 4u;
    };
    const auto pick = [&](std::initializer_list<std::uint32_t> values) {
        return *(values.begin() + random() % values.size());
    };
    // A 24-bit float's bits from a small set, so uploads often repeat.
    const auto float24 = [&] { return pick({0x3F8000u, 0x000000u, 0x400000u, 0xBF8000u, 0x3F0000u}) ; };
    emit(0x10, 0x080000u);  // BASE: addresses in 0x08xxxxxx
    emit(0x12, 3u << 7u);   // vertex type: float positions
    for (unsigned draw = 0; draw < 3000u; ++draw) {
        const unsigned commands = random() % 8u;
        for (unsigned c = 0; c < commands; ++c) {
            switch (random() % 22u) {
            case 0: emit(0xA0, pick({0x040000u, 0x050000u, 0x060000u})); break;      // texture address
            case 1: emit(0xB0, pick({0x070000u, 0x071000u})); break;                 // palette address
            case 2: emit(0xDF, pick({0x000100u, 0x000302u, 0x000A00u})); break;      // blend mode
            case 3: emit(0x21, pick({0u, 1u})); break;                               // blending on
            case 4: emit(0x23, pick({0u, 1u})); break;                               // depth test on
            case 5: emit(0x9B, pick({0u, 1u})); break;                               // cull direction
            case 6: emit(0x1E, pick({0u, 1u})); break;                               // texturing on
            case 7: emit(0x55, pick({0xFFFFFFu, 0x808080u})); break;                 // material ambient
            case 8: emit(0x56, pick({0xFFFFFFu, 0x404040u})); break;                 // material diffuse
            case 9: emit(0x5C, pick({0x202020u, 0x000000u})); break;                 // ambient colour
            case 10: emit(0x8F, pick({0xFFFFFFu, 0x101010u})); break;                // light 0's ambient
            case 11: emit(0x63, float24()); break;                                   // light 0's position x
            case 12: emit(0xCF, pick({0x000000u, 0x808080u})); break;                // fog colour
            case 13: emit(0x42, float24()); break;                                   // viewport x scale
            case 14: emit(0xC4, pick({0x000002u, 0x000004u})); break;               // load a palette
            case 15: emit(0xCB, 0u); break;                                          // texture flush
            case 16: case 17: {                                                      // world matrix
                emit(0x3A, 0u);
                for (unsigned i = 0; i < 12u; ++i) emit(0x3B, float24());
                break;
            }
            case 18: {                                                               // view matrix
                emit(0x3C, 0u);
                for (unsigned i = 0; i < 12u; ++i) emit(0x3D, float24());
                break;
            }
            case 19: {                                                               // projection
                emit(0x3E, 0u);
                for (unsigned i = 0; i < 16u; ++i) emit(0x3F, float24());
                break;
            }
            case 20: {                                                               // texture matrix
                emit(0x40, 0u);
                for (unsigned i = 0; i < 12u; ++i) emit(0x41, float24());
                break;
            }
            default: {                                                               // bones
                emit(0x2A, 0u);
                for (unsigned i = 0; i < 12u; ++i) emit(0x2B, float24());
                break;
            }
            }
        }
        // Some state is set again before most draws, to the value it has.
        if (random() % 2u) emit(0x21, 1u), emit(0x21, 1u);
        emit(0x01, kVertices & 0xFFFFFFu);  // vertex address
        emit(0x04, 3u << 16u | 3u);         // three vertices as triangles
    }
    emit(0x0C, 0u);  // END
    const std::vector<Captured> normal = run(memory, false, by_change), fresh = run(memory, true, by_change);
    check(normal.size() == fresh.size() && normal.size() == 3000u, "every draw reaches the sink");
    Result result;
    unsigned wrong = 0u;
    for (std::size_t i = 0; i < normal.size() && i < fresh.size(); ++i) {
        if (normal[i].state != fresh[i].state) ++wrong;
        if (i != 0u && normal[i].version == normal[i - 1u].version) ++result.kept;
    }
    result.draws = static_cast<unsigned>(normal.size());
    if (wrong != 0u) std::printf("seed %u: %u draws made with stale state\n", seed, wrong);
    check(wrong == 0u, "every draw is made with the state the GE holds");
    return result;
}

} // namespace

int main() {
    // By change (test 93's default), and with every state command (as up to
    // test 92, the renderer test's comparison): both must be right.
    for (const bool by_change : {true, false}) {
        unsigned draws = 0u, kept = 0u;
        for (unsigned seed = 1; seed <= 20u; ++seed) {
            const Result r = one_seed(seed, by_change);
            draws += r.draws;
            kept += r.kept;
        }
        std::printf("state versions %s: %u draws, %u (%.1f%%) keep the version of the draw before\n",
                    by_change ? "by change" : "with every state command", draws, kept,
                    100.0 * kept / (draws != 0u ? draws : 1u));
    }
    if (g_failures != 0) {
        std::printf("%d failures\n", g_failures);
        return 1;
    }
    std::puts("ge version tests passed");
    return 0;
}
