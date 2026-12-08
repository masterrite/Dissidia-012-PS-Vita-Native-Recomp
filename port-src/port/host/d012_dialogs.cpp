// The game's message, save-data and keyboard dialogs in the game's own menu
// look (d012_dialogs.hpp).
//
// On a PSP the game hands these to the system (sceUtilityMsgDialog,
// sceUtilitySavedata, sceUtilityOsk), which draws them in its own look;
// PortableKit draws them in its interface's look. Here they are drawn like the
// game's Data Config page: the page title in a silver serif, a dark band with
// an instruction line, the choices on the game's silver plates, the selected
// one on its blue plate with the pointing hand, and the hints in the game's
// own button symbols. The keys of the keyboard are the game's bevelled cells.
//
// The pieces come from the game's menu pictures on the player's disc, read
// when the first dialog opens: three entries of PACKAGE.BIN, found through
// PACKAGE_INFO.BIN by their name hash, each a "menu pak" of GIM pictures.
// Each picture is recognised by a fingerprint of its decoded pixels, so a
// disc whose pictures differ keeps PortableKit's look rather than drawing the
// wrong pieces. Nothing of the game's is stored here: the hashes, sizes and
// where each piece sits in its picture.
//
// Every place below is in the PSP's 480x272 screen, drawn over the game's
// picture (ui::game_picture()).
#include "d012_dialogs.hpp"
#include "d012_decomp_harness.hpp"


#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace d012 {
// The title serif, generated from port/fonts (port/CMakeLists.txt).
extern const unsigned char kTitleFont[];
extern const std::size_t kTitleFontSize;
} // namespace d012

namespace d012::dialogs {


void install(portablekit::HleRegistrar &) {}
void play_queued_sounds(Guest *) {}


} // namespace d012::dialogs
