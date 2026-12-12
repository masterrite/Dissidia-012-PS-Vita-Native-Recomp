// See vita_pgf_font.hpp.

#if defined(__vita__)

#include "fonts/vita_pgf_font.hpp"

#include <psp2/pgf.h>
#include <psp2/sysmodule.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace portablekit::fonts::pgf {
namespace {

struct State {
    bool tried{}, usable{};
    SceFontLibHandle library{};
    SceFontHandle font{};
    std::unordered_map<std::uint32_t, GlyphMetrics> metrics;
    std::unordered_map<std::uint64_t, GlyphBitmap> bitmaps;
    std::string identity;  // the font's name and file: the kept cache's key (test 220)
    bool dirty{};           // added to since the cache was last written
};

State &state() {
    static State s;
    return s;
}


// The glyph cache kept on the memory card (test 220): the console's font library takes about 0.5 ms a
// glyph, and a menu's first drawing asks for hundreds at once inside one of the game's calls (after
// loading a save: 752 in 365 ms, the music stalled). The same text lands at the same sub-pixel
// positions every session, so the cache read back at start-up answers those. Written by a thread of
// its own, every 10 s when something was added, from a copy; at most 4 MB; a file of another layout,
// version or font is ignored.
constexpr const char *kCachePath = "ux0:data/D012/glyph_cache.bin";
constexpr char kCacheMagic[8] = {'D', '0', '1', '2', 'G', 'L', 'Y', '1'};
constexpr std::size_t kCacheLimit = 4u << 20u;

void put(std::vector<std::uint8_t> &out, const void *data, std::size_t size) {
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    out.insert(out.end(), bytes, bytes + size);
}
template <typename T> void put(std::vector<std::uint8_t> &out, const T &value) { put(out, &value, sizeof value); }
template <typename T> bool get(const std::vector<std::uint8_t> &in, std::size_t &at, T &value) {
    if (at + sizeof value > in.size()) return false;
    std::memcpy(&value, in.data() + at, sizeof value);
    at += sizeof value;
    return true;
}

std::vector<std::uint8_t> serialize(const State &s) {
    std::vector<std::uint8_t> out;
    put(out, kCacheMagic, sizeof kCacheMagic);
    put(out, static_cast<std::uint32_t>(kCell));
    put(out, static_cast<std::uint32_t>(kAscender));
    put(out, static_cast<std::uint32_t>(s.identity.size()));
    put(out, s.identity.data(), s.identity.size());
    put(out, static_cast<std::uint32_t>(s.metrics.size()));
    for (const auto &[code, m] : s.metrics) {
        put(out, code), put(out, m.width), put(out, m.height), put(out, m.left), put(out, m.top);
        put(out, m.advance), put(out, static_cast<std::uint8_t>(m.found));
    }
    const std::size_t count_at = out.size();
    std::uint32_t count = 0u;
    put(out, count);
    for (const auto &[key, b] : s.bitmaps) {
        if (out.size() + b.pixels.size() + 32u > kCacheLimit) break;
        put(out, key), put(out, b.width), put(out, b.height), put(out, b.x), put(out, b.y);
        put(out, static_cast<std::uint32_t>(b.pixels.size()));
        put(out, b.pixels.data(), b.pixels.size());
        ++count;
    }
    std::memcpy(out.data() + count_at, &count, sizeof count);
    return out;
}

void load_kept(State &s) {
    std::FILE *file = std::fopen(kCachePath, "rb");
    if (file == nullptr) {
        std::cout << "[font] glyph cache: none on the memory card yet (" << kCachePath << ")\n";
        return;
    }
    std::vector<std::uint8_t> in;
    std::uint8_t chunk[16384];
    for (std::size_t n; (n = std::fread(chunk, 1, sizeof chunk, file)) > 0;) in.insert(in.end(), chunk, chunk + n);
    std::fclose(file);
    std::size_t at = 0;
    char magic[8];
    std::uint32_t cell = 0, ascender = 0, id_size = 0, metrics_count = 0, bitmap_count = 0;
    if (in.size() < sizeof magic) return;
    std::memcpy(magic, in.data(), sizeof magic);
    at = sizeof magic;
    if (std::memcmp(magic, kCacheMagic, sizeof magic) != 0 || !get(in, at, cell) || !get(in, at, ascender) ||
        cell != static_cast<std::uint32_t>(kCell) || ascender != static_cast<std::uint32_t>(kAscender) ||
        !get(in, at, id_size) || at + id_size > in.size()) {
        std::cout << "[font] glyph cache ignored: another format (" << in.size() << " bytes)\n";
        return;
    }
    if (std::string(reinterpret_cast<const char *>(in.data() + at), id_size) != s.identity) {
        std::cout << "[font] glyph cache ignored: made for another font\n";
        return;
    }
    at += id_size;
    if (!get(in, at, metrics_count)) return;
    for (std::uint32_t i = 0; i < metrics_count; ++i) {
        std::uint32_t code;
        GlyphMetrics m;
        std::uint8_t found;
        if (!get(in, at, code) || !get(in, at, m.width) || !get(in, at, m.height) || !get(in, at, m.left) ||
            !get(in, at, m.top) || !get(in, at, m.advance) || !get(in, at, found))
            return;
        m.found = found != 0;
        s.metrics.emplace(code, m);
    }
    if (!get(in, at, bitmap_count)) return;
    for (std::uint32_t i = 0; i < bitmap_count; ++i) {
        std::uint64_t key;
        GlyphBitmap b;
        std::uint32_t size;
        if (!get(in, at, key) || !get(in, at, b.width) || !get(in, at, b.height) || !get(in, at, b.x) ||
            !get(in, at, b.y) || !get(in, at, size) || at + size > in.size())
            return;
        b.pixels.assign(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + size));
        at += size;
        s.bitmaps.emplace(key, std::move(b));
    }
    std::cout << "[font] glyph cache read back: " << s.metrics.size() << " characters, " << s.bitmaps.size()
              << " glyph images (" << (in.size() >> 10u) << " KiB)\n";
}

// The game's thread and the screen thread (the dialogs' text) both ask.
std::mutex g_lock;

void keep_writing() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(10));
        std::vector<std::uint8_t> data;
        {
            std::lock_guard guard(g_lock);
            State &s = state();
            if (!s.dirty) continue;
            s.dirty = false;
            data = serialize(s);
        }
        // Straight to the file (test 221: test 220 wrote a .new file and renamed it, and its second
        // session found nothing). A file cut short is read up to the cut.
        std::FILE *file = std::fopen(kCachePath, "wb");
        if (file == nullptr) {
            std::cout << "[font] glyph cache could not be written: " << std::strerror(errno) << "\n";
            continue;
        }
        const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
        const bool closed = std::fclose(file) == 0;
        if (written && closed)
            std::cout << "[font] glyph cache written: " << (data.size() >> 10u) << " KiB\n" << std::flush;
        else
            std::cout << "[font] glyph cache: writing it failed (" << std::strerror(errno) << ")\n";
    }
}

void *font_alloc(void *, unsigned int size) { return std::malloc(size); }
void font_free(void *, void *memory) { std::free(memory); }

std::string hex(unsigned value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", value);
    return text;
}

void open(State &s) {
    s.tried = true;
    if (const int error = sceSysmoduleLoadModule(SCE_SYSMODULE_PGF); error < 0) {
        std::cout << "[font] the console's font library did not load (" << hex(static_cast<unsigned>(error)) << ")\n";
        return;
    }
    SceFontNewLibParams params{};
    params.numFonts = 4u;
    params.allocFunc = font_alloc;
    params.freeFunc = font_free;
    unsigned int error = 0u;
    s.library = sceFontNewLib(&params, &error);
    if (s.library == nullptr || error != 0u) {
        std::cout << "[font] sceFontNewLib failed (" << hex(error) << ")\n";
        return;
    }
    // Font 0, as the game opens on a PSP: the Japanese face, which has the
    // Latin letters too.
    s.font = sceFontOpen(s.library, 0, 0, &error);
    if (s.font == nullptr || error != 0u) {
        std::cout << "[font] the console's font 0 did not open (" << hex(error) << ")\n";
        return;
    }
    SceFontInfo info{};
    if (sceFontGetFontInfo(s.font, &info) >= 0) {
        info.fontStyle.fontName[63] = '\0';
        info.fontStyle.fontFileName[63] = '\0';
        std::cout << "Fonts: game text from the console's " << info.fontStyle.fontName << " ("
                  << info.fontStyle.fontFileName << "), largest glyph " << info.maxGlyphWidth << "x"
                  << info.maxGlyphHeight << "\n";
        s.identity = std::string(info.fontStyle.fontName) + "/" + info.fontStyle.fontFileName;
    }
    s.usable = true;
    if (!s.identity.empty()) {
        load_kept(s);
        std::thread(keep_writing).detach();
    }
}

} // namespace

bool ready() {
    std::lock_guard guard(g_lock);
    State &s = state();
    if (!s.tried) open(s);
    return s.usable;
}

namespace {
GlyphMetrics metrics_locked(std::uint32_t code) {
    State &s = state();
    if (const auto found = s.metrics.find(code); found != s.metrics.end()) return found->second;
    GlyphMetrics metrics;
    SceFontCharInfo info{};
    if (s.usable && sceFontGetCharInfo(s.font, code, &info) >= 0) {
        metrics.width = static_cast<int>(info.bitmapWidth);
        metrics.height = static_cast<int>(info.bitmapHeight);
        metrics.left = static_cast<int>(info.bitmapLeft);
        metrics.top = static_cast<int>(info.bitmapTop);
        metrics.advance = static_cast<float>(info.sfp26AdvanceH) / 64.0f;
        metrics.found = metrics.width > 0 || metrics.advance > 0.0f;
        // The game puts the bitmap's top on row 1 + kAscender - top of its
        // 20-row cell and a full-width bitmap at column `left`: reported so
        // that all of the glyph lands inside the cell.
        if (metrics.height > 0) {
            const int highest = kAscender + 1;                          // top on row 0
            const int lowest = kAscender + 1 - (kCell - metrics.height); // bottom on the last row
            metrics.top = std::clamp(metrics.top, std::min(lowest, highest), highest);
        }
        if (metrics.width > 0) metrics.left = std::clamp(metrics.left, 0, std::max(kCell - metrics.width, 0));
    }
    s.dirty = true;
    return s.metrics.emplace(code, metrics).first->second;
}

} // namespace

GlyphMetrics metrics(std::uint32_t code) {
    std::lock_guard guard(g_lock);
    return metrics_locked(code);
}

GlyphBitmap render(std::uint32_t code, float shift_x, float shift_y) {
    std::lock_guard guard(g_lock);
    State &s = state();
    const int sx = std::clamp(static_cast<int>(shift_x * 64.0f), 0, 63);
    const int sy = std::clamp(static_cast<int>(shift_y * 64.0f), 0, 63);
    const std::uint64_t key = (static_cast<std::uint64_t>(code) << 12u) | (static_cast<std::uint64_t>(sx) << 6u) |
                              static_cast<std::uint64_t>(sy);
    if (const auto found = s.bitmaps.find(key); found != s.bitmaps.end()) return found->second;
    GlyphBitmap bitmap;
    const GlyphMetrics glyph = metrics_locked(code);
    if (s.usable && glyph.width > 0 && glyph.height > 0) {
        // A pixel more each way for the part of a pixel the glyph is shifted by.
        bitmap.width = glyph.width + 1;
        bitmap.height = glyph.height + 1;
        bitmap.pixels.assign(static_cast<std::size_t>(bitmap.width) * static_cast<std::size_t>(bitmap.height), 0u);
        SceFontGlyphImage image{};
        image.pixelFormat = SCE_FONT_PIXELFORMAT_8;
        image.xPos64 = sx;
        image.yPos64 = sy;
        image.bufWidth = static_cast<unsigned short>(bitmap.width);
        image.bufHeight = static_cast<unsigned short>(bitmap.height);
        image.bytesPerLine = static_cast<unsigned short>(bitmap.width);
        image.bufferPtr = reinterpret_cast<unsigned int>(bitmap.pixels.data());
        if (sceFontGetCharGlyphImage(s.font, code, &image) < 0) bitmap = GlyphBitmap{};
    }
    s.dirty = true;
    return s.bitmaps.emplace(key, std::move(bitmap)).first->second;
}

namespace {
// The bold serif face: opened on first use, with its own caches.
struct Serif {
    bool tried{};
    SceFontHandle font{};
    std::unordered_map<std::uint32_t, GlyphMetrics> metrics;
    std::unordered_map<std::uint32_t, GlyphBitmap> bitmaps;
};
Serif &serif() {
    static Serif s;
    return s;
}

SceFontHandle serif_font_locked() {
    Serif &f = serif();
    if (f.tried) return f.font;
    f.tried = true;
    State &s = state();
    if (!s.tried) open(s);
    if (!s.usable) return nullptr;
    SceFontStyle style{};
    style.fontFamily = SCE_FONT_FAMILY_SERIF;
    style.fontStyle = SCE_FONT_STYLE_BOLD;
    style.fontLanguage = SCE_FONT_LANGUAGE_LATIN;
    unsigned int error = 0u;
    const int index = sceFontFindOptimumFont(s.library, &style, &error);
    if (index < 0 || error != 0u) {
        std::cout << "[font] no bold serif face (" << hex(error) << ")\n";
        return nullptr;
    }
    f.font = sceFontOpen(s.library, index, 0, &error);
    if (f.font == nullptr || error != 0u) {
        std::cout << "[font] the bold serif face did not open (" << hex(error) << ")\n";
        f.font = nullptr;
        return nullptr;
    }
    SceFontInfo info{};
    if (sceFontGetFontInfo(f.font, &info) >= 0) {
        info.fontStyle.fontName[63] = '\0';
        std::cout << "[font] port text: the console's " << info.fontStyle.fontName << " (font " << index << ")\n";
    }
    return f.font;
}

GlyphMetrics serif_metrics_locked(std::uint32_t code) {
    Serif &f = serif();
    if (const auto found = f.metrics.find(code); found != f.metrics.end()) return found->second;
    GlyphMetrics metrics;
    SceFontCharInfo info{};
    if (const SceFontHandle font = serif_font_locked(); font != nullptr && sceFontGetCharInfo(font, code, &info) >= 0) {
        metrics.width = static_cast<int>(info.bitmapWidth);
        metrics.height = static_cast<int>(info.bitmapHeight);
        metrics.left = static_cast<int>(info.bitmapLeft);
        metrics.top = static_cast<int>(info.bitmapTop);
        metrics.advance = static_cast<float>(info.sfp26AdvanceH) / 64.0f;
        metrics.found = metrics.width > 0 || metrics.advance > 0.0f;
    }
    return f.metrics.emplace(code, metrics).first->second;
}
} // namespace

GlyphMetrics serif_metrics(std::uint32_t code) {
    std::lock_guard guard(g_lock);
    return serif_metrics_locked(code);
}

GlyphBitmap serif_render(std::uint32_t code) {
    std::lock_guard guard(g_lock);
    Serif &f = serif();
    if (const auto found = f.bitmaps.find(code); found != f.bitmaps.end()) return found->second;
    GlyphBitmap bitmap;
    const GlyphMetrics glyph = serif_metrics_locked(code);
    if (f.font != nullptr && glyph.width > 0 && glyph.height > 0) {
        bitmap.width = glyph.width + 1;
        bitmap.height = glyph.height + 1;
        bitmap.pixels.assign(static_cast<std::size_t>(bitmap.width) * static_cast<std::size_t>(bitmap.height), 0u);
        SceFontGlyphImage image{};
        image.pixelFormat = SCE_FONT_PIXELFORMAT_8;
        image.bufWidth = static_cast<unsigned short>(bitmap.width);
        image.bufHeight = static_cast<unsigned short>(bitmap.height);
        image.bytesPerLine = static_cast<unsigned short>(bitmap.width);
        image.bufferPtr = reinterpret_cast<unsigned int>(bitmap.pixels.data());
        if (sceFontGetCharGlyphImage(f.font, code, &image) < 0) bitmap = GlyphBitmap{};
    }
    return f.bitmaps.emplace(code, std::move(bitmap)).first->second;
}

} // namespace portablekit::fonts::pgf

#endif
