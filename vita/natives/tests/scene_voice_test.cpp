// The scene voices' hooks (d012_scene_voice.hpp) on made-up sound manager and stream states: only a scene's line with the voices' group off
// may change, and only $f0. Exit 0 when right; any argument plants a fault (the start not noted), which has to be caught.
//   g++ -std=gnu++20 -O2 -DPSPRECOMP_AOT_RAM_MASK=0x03FFFFFFu -I.. -I../../../PortableKit/include scene_voice_test.cpp && ./a.out
#include "d012_scene_voice.hpp"

#include <cstdio>
#include <random>
#include <vector>

int main(int argc, char **) {
    std::vector<std::uint8_t> memory(64u << 20u);
    std::uint8_t *const ram = memory.data();
    psprecomp::AotFastView view(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
    const auto put = [&](std::uint32_t at, std::uint32_t v) { std::memcpy(ram + (at & 0x03FFFFFFu), &v, 4u); };
    std::mt19937 random{1};
    constexpr std::uint32_t kManager = 0x08BFF518u, kPlayer = 0x08C00000u, kStreams = 0x09B4D3B0u, kSceneEnd = 0x088EB0A4u;
    put(0x089D6C88u, kManager);
    unsigned wrong = 0u, changed = 0u;
    for (unsigned i = 0; i < 200000u; ++i) {
        const auto below = [&](unsigned n) { return static_cast<std::uint32_t>(random() % n); };
        const std::uint32_t group = below(3), on = below(2), which = below(2), stream = kStreams + 52u * which, sound = 7u + which;
        for (std::uint32_t g = 0; g < 3u; ++g) {
            put(kManager + 124u + 16u * g, std::bit_cast<std::uint32_t>(static_cast<float>(g * 10u + 50u)));
            put(kManager + 136u + 16u * g, (g == group ? on : below(2)) | (below(2) != 0u ? 0x40404000u : 0u));
        }
        // 0: a fighter's line, 1: a scene's; each just starting (the volume is set before the stream says who it is) or going on.
        const bool scene = below(2) != 0u, starting = below(2) != 0u, other = below(8) == 0u;
        for (std::uint32_t s = 0; s < 2u; ++s) {
            put(kStreams + 52u * s + 4u, 7u + s);
            put(kStreams + 52u * s + 40u, below(2) != 0u ? kSceneEnd : 0u);  // (left there by the line before)
            put(kStreams + 52u * s + 48u, below(2));
        }
        put(stream + 48u, starting ? 0u : 1u);
        if (!starting) put(stream + 40u, scene ? kSceneEnd : below(2) != 0u ? 0x088A33C0u : 0u);
        if (starting && scene && argc < 2) {
            put(kPlayer, stream);
            psprecomp::AllegrexContext c{};
            c.gpr[17] = kPlayer;
            d012::scene_voice_start_hook(c, view);
        }
        psprecomp::AllegrexContext c{};
        for (unsigned r = 1; r < 32u; ++r) c.gpr[r] = static_cast<std::uint32_t>(random());
        const std::uint32_t at = kManager + 124u + 16u * group;
        c.gpr[4] = at;
        c.gpr[17] = other ? 99u : sound;  // (not one of the two streams: music, an effect)
        const float level = static_cast<float>(group * 10u + 50u);
        c.fpr[0] = on != 0u ? level : 0.0f;
        const auto before = c;
        const int result = d012::scene_voice_volume_hook(c, view);
        const float wanted = on != 0u || (group == 2u && scene && !other) ? level : 0.0f;
        bool same = result == 0 && c.fpr[0] == wanted;
        for (unsigned r = 0; r < 32u; ++r) same = same && c.gpr[r] == before.gpr[r] && (r == 0u || c.fpr[r] == before.fpr[r]);
        if (other) d012::scene_voice::g_starting = 0u;  // (a line that never sounded)
        wrong += same ? 0u : 1u;
        changed += c.fpr[0] != before.fpr[0] ? 1u : 0u;
    }
    std::printf("scene_voice_test: 200000 volumes, %u of them a scene's with the option off; %u wrong\n", changed, wrong);
    return wrong == 0u && changed != 0u ? 0 : 1;
}
