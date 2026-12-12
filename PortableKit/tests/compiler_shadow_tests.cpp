// The display-list compiler's shadow run (tests 126-129): a called list's
// record replayed beside its decoding, compared draw by draw and at its return.
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include "psprecomp/guest_memory.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
constexpr std::uint32_t kList = 0x08A70000u, kSub = 0x08A80000u, kInner = 0x08A90000u, kVertices = 0x08A20000u;
} // namespace

int main() {
    psprecomp::GuestMemory memory;
    const float triangle[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (unsigned i = 0; i < 9u; ++i) {
        std::uint32_t bits;
        std::memcpy(&bits, &triangle[i], 4u);
        memory.store32(kVertices + i * 4u, bits);
    }
    std::uint32_t pc = 0u;
    const auto emit = [&](std::uint32_t command, std::uint32_t data) {
        memory.store32(pc, command << 24u | (data & 0xFFFFFFu));
        pc += 4u;
    };
    const std::uint32_t base = ((kList >> 24u) & 0xFu) << 16u;
    // The called list: texture on, a draw.
    pc = kSub;
    emit(0x10, base);
    emit(0x1E, 1u);
    emit(0x12, 3u << 7u);
    emit(0x01, kVertices & 0xFFFFFFu);
    emit(0x04, 3u << 16u | 3u);
    emit(0x0B, 0u);
    // A list that calls another: not compilable.
    pc = kInner;
    emit(0x10, base);
    emit(0x0A, kSub & 0xFFFFFFu);
    emit(0x0B, 0u);
    // The caller.
    pc = kList;
    emit(0x10, base);
    const std::uint32_t caller_texture = pc;
    emit(0x1E, 0u);
    emit(0x3A, 0u);
    const std::uint32_t caller_world = pc;
    emit(0x3B, 0x3F8000u);
    const std::uint32_t the_call = pc;
    emit(0x0A, kSub & 0xFFFFFFu);
    emit(0x0C, 0u);

    GeState ge;
    ge.set_raw_vertices(true);
    ge.set_draw_sink([](const DrawCall &) {});
    set_compiler_shadow(true);
    set_compiler_shadow_sample(1u);  // (every call, here)
    const auto run = [&] {
        bool done = false;
        ge.execute(memory, kList, 0u, done);
    };
    (void)compiler_shadow_take();
    run();
    run();
    ShadowCensus s = compiler_shadow_take();
    check(s.calls == 2u && s.with_record == 1u && s.replayed_exactly == 1u, "called again: replayed exactly");
    memory.store32(caller_world, 0x3Bu << 24u | 0x400000u);
    run();
    s = compiler_shadow_take();
    check(s.with_record == 1u && s.replayed_exactly == 1u, "a caller's matrix the list leaves alone: exact");
    // What tests 126-128 missed: the list sets what its first caller had set.
    memory.store32(caller_texture, 0x1Eu << 24u | 1u);
    run();
    memory.store32(caller_texture, 0x1Eu << 24u | 0u);
    run();
    s = compiler_shadow_take();
    check(s.mismatched_calls == 0u && s.replayed_exactly == 2u,
          "a value the list sets that its first caller had set too: exact (its commands' bytes recorded)");
    // A list that calls another cannot be replayed as one.
    memory.store32(the_call, 0x0Au << 24u | (kInner & 0xFFFFFFu));
    run();
    s = compiler_shadow_take();
    check(s.not_compilable == 1u, "a list calling another: not compilable");
    check(s.blocked_by[0x0A] == 1u && s.blocked_by[0x08] == 0u, "and counted as the call's");
    std::printf("shadow: the last run %llu calls, %llu not compilable\n", (unsigned long long)s.calls,
                (unsigned long long)s.not_compilable);
    // Test 131: a list that draws from the caller's vertex address, and one
    // with a palette load and a texture flush.
    {
        constexpr std::uint32_t kList2 = 0x08AA0000u, kSub2 = 0x08AB0000u;
        constexpr std::uint32_t kVertices2 = 0x08AC0000u;  // (a second triangle, elsewhere)
        for (unsigned i = 0; i < 9u; ++i) memory.store32(kVertices2 + i * 4u, memory.load32(kVertices + i * 4u));
        pc = kSub2;
        emit(0xC4, 1u);                         // palette load
        emit(0xCB, 0u);                         // texture flush
        emit(0x04, 3u << 16u | 3u);             // a draw from the caller's address
        emit(0x0B, 0u);
        pc = kList2;
        emit(0x10, base);
        emit(0x12, 3u << 7u);
        const std::uint32_t caller_vertices = pc;
        emit(0x01, kVertices & 0xFFFFFFu);
        emit(0x0A, kSub2 & 0xFFFFFFu);
        emit(0x0C, 0u);
        const auto run2 = [&] {
            bool done = false;
            ge.execute(memory, kList2, 0u, done);
        };
        (void)compiler_shadow_take();
        run2();
        memory.store32(caller_vertices, 0x01u << 24u | (kVertices2 & 0xFFFFFFu));  // another address from the caller
        run2();
        s = compiler_shadow_take();
        check(s.not_compilable == 0u, "a palette load and a texture flush: compilable");
        check(s.with_record == 1u && s.replayed_exactly == 1u, "drawing from the caller's address: exact (relative)");
        std::printf("shadow, caller's addresses: %llu calls, %llu exact, %llu mismatching\n", (unsigned long long)s.calls,
                    (unsigned long long)s.replayed_exactly, (unsigned long long)s.mismatched_calls);
    }
    set_compiler_shadow(false);
    if (failures == 0) std::printf("compiler shadow tests passed\n");
    return failures == 0 ? 0 : 1;
}
