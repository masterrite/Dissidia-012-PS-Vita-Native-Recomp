// The story scenes' voices play with the game's Voice option off.
//
// The sound manager (*0x089D6C88) keeps a volume and an on/off byte for music, effects and voices (16 bytes each from +124: the volume
// now, its goal, its step, on), and sets the bytes from options 12, 13 and 14 every frame (0x088A19B0). 0x088A14D0 sets a playing stream's
// volume: its own times its group's, 0 when the group is off. Fighters' lines and scenes' lines are all in the voices' group, so
// the option silenced both. A scene's line is told by who started it: 0x088EAF9C, the talk events' voice player.
//
// Streams: two at 0x09B4D3B0, 52 bytes each: +4 its sound, +40 what to call when it ends (0x088EB0A4 for a scene's), +48 started. The
// volume is set once before +40 and +48 are, so the start is noted here too.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <cstdint>
#include <cstring>

namespace d012 {
namespace scene_voice {
[[gnu::always_inline]] inline std::uint32_t word(const std::uint8_t *ram, std::uint32_t at) noexcept {
    std::uint32_t v;
    std::memcpy(&v, ram + (at & PSPRECOMP_AOT_RAM_MASK), sizeof v);
    return v;
}
constexpr std::uint32_t kStreams = 0x09B4D3B0u, kStream = 52u, kEnd = 0x088EB0A4u;
inline std::uint32_t g_starting = 0u;  // the stream a scene's line is about to start in
}  // namespace scene_voice

// Hook at 0x088EAFF0: a talk event is about to start a line, in the stream at *$s1.
inline int scene_voice_start_hook(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &aot_mem) noexcept {
    using namespace scene_voice;
    g_starting = word(aot_mem.ram_base(), ctx.gpr[17]);
    return 0;
}

// Hook at 0x088A1500: the group's volume just read is in $f0, the group in $a0, the sound in $s1.
inline int scene_voice_volume_hook(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &aot_mem) noexcept {
    using namespace scene_voice;
    const std::uint8_t *const ram = aot_mem.ram_base();
    std::uint32_t stream = kStreams;
    if (word(ram, stream + 4u) != ctx.gpr[17]) stream += kStream;
    if (word(ram, stream + 4u) != ctx.gpr[17]) return 0;
    const bool started = (word(ram, stream + 48u) & 0xFFu) != 0u;
    const bool scene = started ? word(ram, stream + 40u) == kEnd : stream == g_starting;
    if (stream == g_starting) g_starting = 0u;
    const std::uint32_t group = ctx.gpr[4];
    if (scene && group == word(ram, 0x089D6C88u) + 124u + 2u * 16u && (word(ram, group + 12u) & 0xFFu) != 1u) {
        const std::uint32_t volume = word(ram, group);
        std::memcpy(&ctx.fpr[0], &volume, sizeof volume);
    }
    return 0;
}
}  // namespace d012
