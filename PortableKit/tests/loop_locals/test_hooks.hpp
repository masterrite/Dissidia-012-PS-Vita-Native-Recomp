#pragma once
#include "psprecomp/corpus_abi.hpp"

namespace loop_locals_test {
inline bool observing = true;
inline bool installed = false;
inline std::uint64_t observed = 0;
inline std::uint64_t replaced = 0;
inline bool toggling = true;
inline std::uint64_t toggles = 0;

// toggle_hooks.txt: the loop setting changed, as the host changes it, inside
// a call (here f_toggle, called from f_toggled's loop).
inline void toggle(psprecomp::CorpusRuntime &rt) {
    rt.fast_loops_ = !rt.fast_loops_;
    ++toggles;
}

// The h_site..h_join block of f_hooked, natively: reads ctx (stored by the
// hook), writes ctx (reloaded at h_join).
inline int site(psprecomp::AllegrexContext &c, psprecomp::AotFastView &mem) {
    const std::uint32_t type = mem.aot_load8(c.gpr[5]);
    c.gpr[10] = type;
    c.gpr[3] ^= type;
    if (type == c.gpr[6]) c.gpr[2] += 7u;
    ++replaced;
    return 1;
}
} // namespace loop_locals_test
