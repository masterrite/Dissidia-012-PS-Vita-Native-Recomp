#pragma once

// Lines of text and small button badges drawn over the game's picture on the
// Vita, for a port's own labels. A line is rasterised once, when it is set;
// the renderer blends the set lines into each picture once the GPU has drawn
// it (gpu/gxm_renderer.cpp, display_callback). Nothing is drawn while no line
// is set.

#include <cstdint>
#include <string>

namespace portablekit::screen_text {

inline constexpr int kSlots = 8;

enum class Face {
    game,        // the game's own font (fonts/game_font.hpp)
    serif_bold,  // the console's bold serif Latin face (fonts/vita_pgf_font.hpp)
};

enum class Badge {
    none,
    square,      // a button badge: a dark disc with a light square outline
};

struct Style {
    float cap_height = 15.0f;            // capital letters' height in pixels (a badge's diameter)
    std::uint32_t ink = 0xFFFFFFFFu;     // 0xAABBGGRR
    std::uint32_t shade = 0xFF000000u;   // the shadow (text) or the disc (badge)
    unsigned shade_strength = 192u;      // 0 (none) .. 255
    int shadow_dx = 1, shadow_dy = 1;    // text: the drop shadow's offset in pixels
    int shadow_blur = 1;                 // text: its softness, 0 (hard) .. 2
    Face face = Face::game;
    bool align_right = false;            // x is the right end of the line, not the left
    Badge badge = Badge::none;           // a badge instead of text: (x, y) is its centre
};

// Sets line `slot`: `text` (UTF-8) with an end of its baseline at (x, y) in
// screen pixels, or a badge centred there. Setting the same line again costs
// nothing. False: it has no pixels (the font is not ready yet).
bool set(int slot, const std::string &text, int x, int y, const Style &style);
// The game's font, white over a dark shadow, left-aligned.
bool set(int slot, const std::string &text, int x, int y, float cap_height, std::uint32_t abgr);
// Removes line `slot`.
void clear(int slot);

// The renderer's part: blends the set lines into a picture of 32-bit
// A8B8G8R8 pixels, `stride` pixels a row (video memory, which the CPU writes
// uncached, as the renderer's texture uploads do). Never waits: a picture
// drawn while a line is being set goes without the lines.
void compose(void *pixels, unsigned stride, unsigned width, unsigned height);

} // namespace portablekit::screen_text
