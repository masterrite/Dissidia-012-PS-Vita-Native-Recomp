// Graphics test 155: draw_prep's alpha test (the GE's 0 never, 1 always, 2-7
// compared): kept as 0 for no test (off, "always", clear mode), 1 for
// "never" (the renderer leaves such a draw out), 2-7 as the GE's.
#include "gpu/draw_prep.hpp"
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include <cstdio>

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

int main() {
    int failures = 0;
    const auto kept = [](bool enabled, std::uint32_t function, bool clear) {
        DrawCall call{};
        call.alpha_test.enabled = enabled;
        call.alpha_test.function = function;
        call.alpha_test.reference = 4u;
        call.clear_mode = clear;
        PreparedDraw draw;
        prepare_draw_state(call, draw, false, false);
        return static_cast<unsigned>(draw.alpha_function);
    };
    for (std::uint32_t f = 0; f < 8u; ++f) {
        const unsigned want = f == 0u ? 1u : f == 1u ? 0u : f;
        if (kept(true, f, false) != want) {
            std::printf("FAIL: function %u on: kept as %u, wanted %u\n", f, kept(true, f, false), want);
            ++failures;
        }
        if (kept(false, f, false) != 0u || kept(true, f, true) != 0u) {
            std::printf("FAIL: function %u off or in clear mode: a test kept\n", f);
            ++failures;
        }
    }
    std::printf(failures == 0 ? "draw prep alpha tests passed\n" : "draw prep alpha tests FAILED\n");
    return failures == 0 ? 0 : 1;
}
