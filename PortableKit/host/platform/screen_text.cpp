// Lines of text and badges over the game's picture: see screen_text.hpp.

#include "platform/screen_text.hpp"

#include "fonts/game_font.hpp"
#if defined(__vita__)
#include "fonts/vita_pgf_font.hpp"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace portablekit::screen_text {
namespace {

// One rasterised line: coverage of the ink and of the shade, a byte a pixel.
struct Line {
    bool shown{};
    std::string text;
    int x{}, y{};
    Style style{};
    int left{}, top{}, width{}, height{};
    std::vector<std::uint8_t> cover, shadow;
};

bool same_style(const Style &a, const Style &b) {
    return a.cap_height == b.cap_height && a.ink == b.ink && a.shade == b.shade &&
           a.shade_strength == b.shade_strength && a.face == b.face && a.align_right == b.align_right &&
           a.badge == b.badge && a.shadow_dx == b.shadow_dx && a.shadow_dy == b.shadow_dy &&
           a.shadow_blur == b.shadow_blur;
}

std::mutex g_mutex;
std::array<Line, kSlots> g_lines;
bool g_any = false;

std::vector<std::uint32_t> code_points(const std::string &s) {
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        std::uint32_t code = static_cast<unsigned char>(s[i++]);
        if (code >= 0xF0u && i + 2u <= s.size()) {
            code = (code & 7u) << 18u | (s[i] & 0x3Fu) << 12u | (s[i + 1u] & 0x3Fu) << 6u | (s[i + 2u] & 0x3Fu);
            i += 3u;
        } else if (code >= 0xE0u && i + 1u <= s.size()) {
            code = (code & 0xFu) << 12u | (s[i] & 0x3Fu) << 6u | (s[i + 1u] & 0x3Fu);
            i += 2u;
        } else if (code >= 0xC0u && i < s.size()) {
            code = (code & 0x1Fu) << 6u | (s[i] & 0x3Fu);
            i += 1u;
        }
        out.push_back(code);
    }
    return out;
}

// A face's glyphs, whichever it is.
fonts::GlyphMetrics glyph_metrics(Face face, std::uint32_t code) {
#if defined(__vita__)
    if (face == Face::serif_bold) return fonts::pgf::serif_metrics(code);
#endif
    (void)face;
    return fonts::metrics(code);
}
fonts::GlyphBitmap glyph_bitmap(Face face, std::uint32_t code) {
#if defined(__vita__)
    if (face == Face::serif_bold) return fonts::pgf::serif_render(code);
#endif
    (void)face;
    return fonts::render(code, 0.0f, 0.0f);
}

// The drop shadow: the coverage moved by the style's offset, softened by a
// box of (2 * blur + 1) pixels.
void shade_from_cover(Line &line) {
    const int dx = line.style.shadow_dx, dy = line.style.shadow_dy;
    const int blur = std::clamp(line.style.shadow_blur, 0, 2);
    line.shadow.assign(line.cover.size(), 0u);
    const int n = (2 * blur + 1) * (2 * blur + 1);
    for (int y = 0; y < line.height; ++y)
        for (int x = 0; x < line.width; ++x) {
            int sum = 0;
            for (int by = -blur; by <= blur; ++by)
                for (int bx = -blur; bx <= blur; ++bx) {
                    const int sx = x - dx + bx, sy = y - dy + by;
                    if (sx < 0 || sy < 0 || sx >= line.width || sy >= line.height) continue;
                    sum += line.cover[static_cast<std::size_t>(sy) * line.width + sx];
                }
            // A soft shadow keeps its full strength inside the glyph's own shape.
            const int value = blur == 0 ? sum : std::min(255, sum * 2 / n);
            line.shadow[static_cast<std::size_t>(y) * line.width + x] = static_cast<std::uint8_t>(value);
        }
}

// Draws the text's coverage, the glyphs scaled from the font's size by
// bilinear filtering (as the Vita's dialogs draw the same font).
void rasterise_text(Line &line) {
    if (!fonts::ready()) return;
    const Face face = line.style.face;
    const fonts::GlyphMetrics capital = glyph_metrics(face, 'L');
    if (!capital.found || capital.height <= 0) return;
    const float scale = line.style.cap_height / static_cast<float>(capital.height);
    const std::vector<std::uint32_t> codes = code_points(line.text);
    float advance = 0.0f;
    int ascent = capital.top, descent = 0;
    for (const std::uint32_t code : codes) {
        const fonts::GlyphMetrics m = glyph_metrics(face, code);
        advance += m.advance * scale;
        ascent = std::max(ascent, m.top);
        descent = std::max(descent, m.height - m.top);
    }
    const int margin = 2 + std::max({line.style.shadow_dx, line.style.shadow_dy, 0}) + line.style.shadow_blur;
    const int above = static_cast<int>(std::ceil(static_cast<float>(ascent) * scale)) + margin;
    const int below = static_cast<int>(std::ceil(static_cast<float>(descent) * scale)) + margin;
    line.width = static_cast<int>(std::ceil(advance)) + 2 * margin + 2;
    line.height = above + below;
    line.left = (line.style.align_right ? line.x - static_cast<int>(std::ceil(advance)) : line.x) - margin;
    line.top = line.y - above;
    line.cover.assign(static_cast<std::size_t>(line.width) * static_cast<std::size_t>(line.height), 0u);
    float pen = static_cast<float>(margin);
    for (const std::uint32_t code : codes) {
        const fonts::GlyphMetrics m = glyph_metrics(face, code);
        if (m.found && m.width > 0 && m.height > 0) {
            const fonts::GlyphBitmap glyph = glyph_bitmap(face, code);
            const float gx0 = pen + static_cast<float>(m.left + glyph.x) * scale;
            const float gy0 = static_cast<float>(above) - static_cast<float>(m.top - glyph.y) * scale;
            const int w = static_cast<int>(std::ceil(static_cast<float>(glyph.width) * scale)) + 1;
            const int h = static_cast<int>(std::ceil(static_cast<float>(glyph.height) * scale)) + 1;
            const auto at = [&glyph](int x, int y) -> float {
                if (x < 0 || y < 0 || x >= glyph.width || y >= glyph.height) return 0.0f;
                return static_cast<float>(glyph.pixels[static_cast<std::size_t>(y) * glyph.width + x]);
            };
            const int left = static_cast<int>(std::floor(gx0)), top = static_cast<int>(std::floor(gy0));
            for (int dy = 0; dy < h; ++dy) {
                const int py = top + dy;
                if (py < 0 || py >= line.height) continue;
                const float sy = (static_cast<float>(py) + 0.5f - gy0) / scale - 0.5f;
                const int y0 = static_cast<int>(std::floor(sy));
                const float fy = sy - static_cast<float>(y0);
                for (int dx = 0; dx < w; ++dx) {
                    const int px = left + dx;
                    if (px < 0 || px >= line.width) continue;
                    const float sx = (static_cast<float>(px) + 0.5f - gx0) / scale - 0.5f;
                    const int x0 = static_cast<int>(std::floor(sx));
                    const float fx = sx - static_cast<float>(x0);
                    const float c = (at(x0, y0) * (1.0f - fx) + at(x0 + 1, y0) * fx) * (1.0f - fy) +
                                    (at(x0, y0 + 1) * (1.0f - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
                    std::uint8_t &d = line.cover[static_cast<std::size_t>(py) * line.width + px];
                    d = static_cast<std::uint8_t>(std::min(255.0f, static_cast<float>(d) + c));
                }
            }
        }
        pen += m.advance * scale;
    }
    shade_from_cover(line);
}

// A badge: a disc (the shade) with a square outline with rounded corners (the
// ink), 4 x 4 samples a pixel.
void rasterise_badge(Line &line) {
    const float d = std::max(6.0f, line.style.cap_height);
    const int size = static_cast<int>(std::ceil(d)) + 2;
    line.width = line.height = size;
    line.left = line.x - size / 2;
    line.top = line.y - size / 2;
    line.cover.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0u);
    line.shadow.assign(line.cover.size(), 0u);
    const float c = static_cast<float>(size) / 2.0f, r = d / 2.0f;
    const float half = d * 0.25f, thick = std::max(1.2f, d * 0.12f), round = d * 0.06f;
    // Signed distance from the outline of a rounded square of half side `h`.
    const auto box = [round](float x, float y, float h) {
        const float qx = std::fabs(x) - (h - round), qy = std::fabs(y) - (h - round);
        const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
        return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - round;
    };
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px) {
            int disc = 0, mark = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    const float x = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / 4.0f - c;
                    const float y = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / 4.0f - c;
                    if (x * x + y * y <= r * r) ++disc;
                    if (std::fabs(box(x, y, half)) <= thick / 2.0f) ++mark;
                }
            const std::size_t i = static_cast<std::size_t>(py) * size + px;
            line.shadow[i] = static_cast<std::uint8_t>(disc * 255 / 16);
            line.cover[i] = static_cast<std::uint8_t>(mark * 255 / 16);
        }
}

void blend(std::uint32_t &d, std::uint32_t colour, unsigned a) {
    if (a == 0u) return;
    const unsigned r = colour & 0xFFu, g = (colour >> 8) & 0xFFu, b = (colour >> 16) & 0xFFu;
    const unsigned dr = d & 0xFFu, dg = (d >> 8) & 0xFFu, db = (d >> 16) & 0xFFu;
    d = (d & 0xFF000000u) | (((db * (255u - a) + b * a) / 255u) << 16) | (((dg * (255u - a) + g * a) / 255u) << 8) |
        ((dr * (255u - a) + r * a) / 255u);
}

} // namespace

bool set(int slot, const std::string &text, int x, int y, const Style &style) {
    if (slot < 0 || slot >= kSlots) return false;
    {
        std::lock_guard guard(g_mutex);
        const Line &now = g_lines[static_cast<std::size_t>(slot)];
        if (now.shown && now.text == text && now.x == x && now.y == y && same_style(now.style, style) &&
            !now.cover.empty())
            return true;
    }
    Line line;
    line.shown = true;
    line.text = text;
    line.x = x;
    line.y = y;
    line.style = style;
    // (Outside the lock: the renderer never waits for it.)
    if (style.badge != Badge::none) rasterise_badge(line);
    else rasterise_text(line);
    const bool drawn = std::any_of(line.cover.begin(), line.cover.end(), [](std::uint8_t c) { return c != 0u; });
    std::lock_guard guard(g_mutex);
    g_lines[static_cast<std::size_t>(slot)] = std::move(line);
    g_any = true;
    return drawn;
}

bool set(int slot, const std::string &text, int x, int y, float cap_height, std::uint32_t abgr) {
    Style style;
    style.cap_height = cap_height;
    style.ink = abgr;
    return set(slot, text, x, y, style);
}

void clear(int slot) {
    if (slot < 0 || slot >= kSlots) return;
    std::lock_guard guard(g_mutex);
    g_lines[static_cast<std::size_t>(slot)].shown = false;
    g_any = std::any_of(g_lines.begin(), g_lines.end(), [](const Line &l) { return l.shown; });
}

void compose(void *pixels, unsigned stride, unsigned width, unsigned height) {
    std::unique_lock lock(g_mutex, std::try_to_lock);
    if (!lock.owns_lock() || !g_any || pixels == nullptr) return;
    auto *picture = static_cast<std::uint32_t *>(pixels);
    for (const Line &line : g_lines) {
        if (!line.shown || line.cover.empty()) continue;
        const int y0 = std::max(0, line.top), y1 = std::min(static_cast<int>(height), line.top + line.height);
        const int x0 = std::max(0, line.left), x1 = std::min(static_cast<int>(width), line.left + line.width);
        if (y0 >= y1 || x0 >= x1) continue;
        const unsigned strength = std::min(line.style.shade_strength, 255u);
        for (int y = y0; y < y1; ++y) {
            std::uint32_t *row = picture + static_cast<std::size_t>(y) * stride;
            const std::size_t at = static_cast<std::size_t>(y - line.top) * line.width;
            for (int x = x0; x < x1; ++x) {
                const std::size_t i = at + static_cast<std::size_t>(x - line.left);
                const unsigned shade = line.shadow[i], ink = line.cover[i];
                if ((shade | ink) == 0u) continue;
                std::uint32_t d = row[x];
                blend(d, line.style.shade, shade * strength / 255u);
                blend(d, line.style.ink, ink);
                row[x] = d;
            }
        }
    }
}

} // namespace portablekit::screen_text
