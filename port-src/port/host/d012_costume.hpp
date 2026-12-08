#pragma once

// The CPU opponent's costume (test 230): Square in the menus picks the costume
// the next CPU fighter is loaded in, the game's own costume tables deciding
// what exists. See d012_costume.cpp. MIT licence; see port-src/LICENSE.

namespace portablekit {
class HleRegistrar;
}

namespace d012::costume {

// The pad-read wrapper that counts Square in the menus. After input::install.
void install(portablekit::HleRegistrar &hle);

} // namespace d012::costume
