#pragma once

#include "system.hpp"

#include "psprecomp/runtime.hpp"

namespace portablekit {

// Loads the overlay libraries and installs the dispatch-miss hook that
// recognises the overlay currently in a slot and registers its recompiled
// corpus. The libraries are read from PORTABLEKIT_OVERLAY_DIR, or from overlays/
// next to the executable. With <prefix>_DUMP_OVERLAYS set, an unknown overlay is
// written out instead so it can be recompiled.
void install_overlay_support(psprecomp::Runtime &runtime);

// Drops the corpus of any slot whose contents no longer match it. The guest
// flushes the instruction cache right after loading an overlay, which is when
// this is called; the next jump into the slot then installs the right corpus.
void revalidate_overlays(psprecomp::Runtime &runtime);

// The guest loaded code: a slot whose image matched no corpus is searched
// again at the next call into it.
void forget_unmatched_overlays();
// How many overlay installs there have been. The renderer drops its resident vertices when this changes (a
// new fight or stage means new models).
[[nodiscard]] std::uint32_t overlay_generation() noexcept;

// True when [address, address + size) overlaps an overlay's header or code
// that a recompiled corpus runs or will run: the header and code of the image
// in a slot, unless that image matched no corpus (it runs interpreted, so a
// write there changes what runs), and of a corpus at a fixed address outside
// the slots. Writing there would change neither what runs nor, before the
// image is installed, let it be recognised (cheats, cheats.cpp).
[[nodiscard]] bool overlay_code_overlaps(const psprecomp::GuestMemory &memory, std::uint32_t address,
                                         std::uint32_t size);

// Asked first when dispatch finds no function at an address, before the
// overlay corpora. A program that loads the game's main corpus while the game
// already runs (the desktop app, which starts under the interpreter and
// switches to compiled code when it is ready) registers it from here and
// returns true to have the dispatch retried.
using CodeMissHook = bool (*)(psprecomp::Runtime &, psprecomp::AllegrexContext &, std::uint32_t pc);
void set_code_miss_hook(CodeMissHook hook);

// Told each time an overlay corpus is installed (its name, as in "[overlay] installed <name>", and its slot), on
// the thread that installed it. The port uses it to say which overlay the renderer holds HUD draws in, and to put
// right what the game leaves behind when it changes overlay.
using OverlayInstalledHook = void (*)(psprecomp::Runtime &runtime, const std::string &name, std::uint32_t slot);
void set_overlay_installed_hook(OverlayInstalledHook hook);

} // namespace portablekit
