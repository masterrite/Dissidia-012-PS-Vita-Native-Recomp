#pragma once

// The PSP's own vector maths (psprecomp/psp_maths.hpp) for the replays a PSP recorded, and the port's, which is faster,
// for all else. See d012_replay_maths.cpp. MIT licence; see port-src/LICENSE.

#include <string>

namespace portablekit::save_state {
class Archive;
}

namespace d012::replay_maths {

// Told of each overlay as it comes in.
void overlay_installed(const std::string &name);
// In a save state, at the end of a part: only written while a PSP's replay plays, so other states stay as they were.
void state(portablekit::save_state::Archive &archive);

} // namespace d012::replay_maths
