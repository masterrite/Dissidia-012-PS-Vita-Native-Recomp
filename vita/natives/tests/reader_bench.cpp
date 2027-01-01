// Reads a captured frame's display list through GeState, as the Vita's reader does, with a sink that hands each
// draw over the way ge_pipe_draw does (state pieces against a mirror, geometry swapped). For callgrind.
#include "gpu/ge_state.hpp"
#include "gpu/draw_geometry_loan.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include <psprecomp/guest_memory.hpp>
#include <cstdio>
#include <cstring>
#include <vector>
#include <fstream>
#include <new>

namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; }
void add_split(Split, std::uint64_t) noexcept {}
}
}
using namespace portablekit::gpu;

int main(int argc, char **argv) {
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    const std::size_t hdr = 20 + 4 * 212;
    std::uint32_t base, size;
    std::memcpy(&base, d.data() + hdr, 4);
    std::memcpy(&size, d.data() + hdr + 4, 4);
    static psprecomp::GuestMemory mem(size);
    std::uint8_t *ram = const_cast<std::uint8_t *>(mem.raw_pointer(base, size));
    std::memcpy(ram, d.data() + hdr + 8, size);
    // VRAM isn't in the capture: the material sub-lists the game keeps there come back at once (a RET each).
    {
        auto *vram = const_cast<std::uint8_t *>(mem.raw_pointer(0x04000000u, 0x200000u));
        const std::uint32_t ret = 0x0B000000u;
        for (std::uint32_t k = 0; k < 0x200000u; k += 4u) std::memcpy(vram + k, &ret, 4u);
    }
    const auto u32 = [&](std::uint32_t a) { return mem.load32((a & 0x03FFFFFFu) | 0x08000000u); };
    const std::uint32_t L = u32(0x09AF6830u), start = u32(L + 4u) & 0x0FFFFFFFu, end = u32(L + 8u) & 0x0FFFFFFFu;
    const int rounds = argc > 2 ? atoi(argv[2]) : 20;
    set_merge_draws(true);
    std::uint64_t draws = 0, raw = 0, decoded = 0, digest = 1469598103934665603ull;
    DrawCall slot;
    DeltaMirror mirror;
    for (int r = 0; r < rounds; ++r) {
        // (on zeroed memory, so struct padding is the same in every run and both builds)
        alignas(GeState) static unsigned char storage[sizeof(GeState)];
        std::memset(storage, 0, sizeof storage);
        GeState &ge = *new (storage) GeState;
        ge.set_raw_vertices(true);
        ge.set_version_by_change(true);
        mirror.valid = false;
        std::uint64_t sent = 0; bool sent_valid = false;
        ge.set_draw_sink([&](DrawCall &call) {
            ++draws;
            if (r == 0) {   // a digest of everything the draw carries (FNV-1a)
                const auto mix = [&](const void *p, std::size_t n) {
                    const auto *b = static_cast<const unsigned char *>(p);
                    for (std::size_t i = 0; i < n; ++i) digest = (digest ^ b[i]) * 1099511628211ull;
                };
                const std::size_t at0 = StateDelta::offset();
                const auto *bytes = reinterpret_cast<const unsigned char *>(&call);
                std::vector<unsigned char> state(bytes + at0, bytes + sizeof(DrawCall));
                // (pointers into host memory and the per-call bone pointer: compared by what they point at)
                const auto zero = [&](const auto &field) {
                    std::memset(state.data() + (reinterpret_cast<const unsigned char *>(&field) - bytes) - at0, 0, sizeof field);
                };
                zero(call.raw_vertices);
                zero(call.bone_matrices);
                mix(state.data(), state.size());
                mix(&call.state_version, sizeof call.state_version);
                mix(&call.program_version, sizeof call.program_version);
                mix(call.vertices.data(), call.vertices.size() * sizeof(Vertex));
                mix(call.indices.data(), call.indices.size() * 2u);
                if (call.raw_vertices) mix(call.raw_vertices, std::size_t(call.raw_count) * call.raw_stride);
                if (call.bone_matrices) mix(call.bone_matrices, 96u * 4u);
            }
            raw += call.raw_vertices != nullptr;
            decoded += call.vertices.size();
            if (sent_valid && call.state_version == sent) {
                copy_draw_fields(slot, call);
            } else {
                (void)send_state(call, slot, mirror);
                sent = call.state_version; sent_valid = true;
            }
            slot.vertices.swap(call.vertices);
            slot.indices.swap(call.indices);
        });
        bool finished = false;
        struct End { GeState &g; ~End() { g.~GeState(); } } end_ge{ge};
        const std::uint32_t at = ge.execute(mem, start, end, finished);
        if (r == 0) std::printf("stopped at %08X (end %08X) finished %d, draw_count %llu\n", at, end, finished, (unsigned long long)ge.draw_count());
    }
    std::printf("digest %016llx\n", (unsigned long long)digest);
    std::printf("list %u words, %d rounds: %llu draws (%llu raw), %llu decoded vertices\n", (end - start) / 4u, rounds,
                (unsigned long long)draws, (unsigned long long)raw, (unsigned long long)decoded);
}
