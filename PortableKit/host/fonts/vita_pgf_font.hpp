// The game's text on the PS Vita: glyphs from the console's own PSP fonts
// (the PGF files in its firmware, there for its PSP emulator) drawn by the
// console's own font library, ScePgf, which has the PSP's sceFont interface.
// The game opens font 0, as it does on a PSP, so the text is the PSP's.
#pragma once

#if defined(__vita__)

#include "fonts/game_font.hpp"

namespace portablekit::fonts::pgf {

// Opens the library and the font on first use. False when the console's
// fonts cannot be used (game_font.cpp then looks for a TrueType font).
bool ready();
[[nodiscard]] GlyphMetrics metrics(std::uint32_t code);
[[nodiscard]] GlyphBitmap render(std::uint32_t code, float shift_x, float shift_y);

// Another of the console's PSP fonts, for a port's own lines of text
// (platform/screen_text.hpp): the bold serif Latin face, found by style. Its
// metrics and bitmaps are as the library gives them (not fitted into the
// game's 20-pixel cell). Not found: nothing (metrics with found false).
[[nodiscard]] GlyphMetrics serif_metrics(std::uint32_t code);
[[nodiscard]] GlyphBitmap serif_render(std::uint32_t code);

} // namespace portablekit::fonts::pgf

#endif
