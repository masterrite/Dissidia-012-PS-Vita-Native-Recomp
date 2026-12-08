// The CPU opponent's costume (test 230): the replace hook at the entry of
// 0x088FB934 (character, costume, assist -> object row), vita/perf/hooks.txt.
// The work is in port-src/port/host/d012_costume.cpp; it only changes the
// costume argument and returns 0, so the game's own lookup runs after it.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <cstdint>

extern "C" [[gnu::weak]] int d012_costume_choice;
extern "C" [[gnu::weak]] int d012_costume_resolve(psprecomp::AllegrexContext *ctx, std::uint8_t *ram);

namespace d012 {
[[gnu::always_inline]] inline bool costume_armed() noexcept {
    return &d012_costume_choice != nullptr && d012_costume_choice != 0;
}
[[gnu::always_inline]] inline int costume_hook(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &aot_mem) noexcept {
    return d012_costume_resolve != nullptr ? d012_costume_resolve(&ctx, aot_mem.ram_base()) : 0;
}
} // namespace d012
