// PS Vita platform layer. See vita_platform.hpp.
//
// The program's main() is here: it lays the PSP's files out for PortableKit
// (the disc image under ux0:pspemu/ISO, the memory stick at ux0:pspemu, the
// program's own data in ux0:data/D012), copies everything the program prints
// to ux0:data/D012/log.txt and to the last lines of the status screen, and
// runs PortableKit's main (host/main.cpp, compiled as portablekit_host_main).
//
// The screen shows the game's picture (gpu/gxm_renderer.cpp) or, until the
// first one is drawn and whenever the left half of the touch screen is
// tapped, the status screen: frames, the game's frame rate, how long the
// recompiled code takes per frame, interpreter fallbacks, the renderer's
// counts and the newest log lines. Taps on the right edge: top records the CPU
// profile (30 s), middle logs three frames' draws, bottom records the GPU profile;
// the lower left corner takes a memory snapshot.

#if defined(__vita__)

#include "kernel/stall_watchdog.hpp"
#include "platform/vita_platform.hpp"
#include "platform/vita_font.hpp"
#include "platform/vita_settings.hpp"
#include "portablekit/benchmark_switches.hpp"
#include "platform/vita_build.hpp"

#include "fonts/game_font.hpp"
#include "bench/timed_tests.hpp"
#include "gpu/draw_prep.hpp"
#include "gpu/gxm_renderer.hpp"
#include "install/installer.hpp"
#include "overlay_module.hpp"
#include "psprecomp/runtime.hpp"
#include "perf/frame_stats.hpp"
#include "psprecomp/interpreter.hpp"

#include <psp2/appmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/cpu.h>
#include <psp2/display.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/touch.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <new>
#include <chrono>
#include <cerrno>
#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <iostream>
#include <condition_variable>
#include <fstream>
#include <list>
#include <iterator>
#include <unordered_map>
#include <mutex>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

// Newlib's heap and the main thread's stack. Chained recompiled calls nest
// native frames, so the thread that runs the game gets a large stack.
extern "C" {
int _newlib_heap_size_user = 200 * 1024 * 1024;

// vita-elf-create writes the import tables into the gap between the code and
// the data, which is whatever the page alignment leaves: when a build's gap
// is too small ("Cannot allocate ... for SCE data"), this padding moves the
// end of the code on to the next page. Set with -DD012_VITA_LINK_PAD=<bytes>.
#ifndef D012_VITA_LINK_PAD
#define D012_VITA_LINK_PAD 3072
#endif
#if D012_VITA_LINK_PAD > 0
extern const char d012_vita_link_pad[D012_VITA_LINK_PAD];
__attribute__((used)) const char d012_vita_link_pad[D012_VITA_LINK_PAD] = {1};
#endif
unsigned int sceUserMainThreadStackSize = 8 * 1024 * 1024;
}

int portablekit_host_main(int argc, char **argv);

// Restarting the program (after setup, after importing a save) replaces the
// process on a PC; the Vita has no exec. Those paths report failure.
extern "C" int execv(const char *, char *const[]) {
    errno = ENOSYS;
    return -1;
}
extern "C" int execlp(const char *, const char *, ...) {
    errno = ENOSYS;
    return -1;
}

#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace portablekit::vita {
void end_dialog_hold_when_due();
namespace {

constexpr const char *kDataDir = "ux0:data/D012";
constexpr const char *kMemoryStick = "ux0:pspemu";
constexpr const char *kIsoDir = "ux0:pspemu/ISO";
constexpr const char *kDiscId = "ULUS10566";

// ---- The log: a file, and the last lines for the screen --------------------

std::mutex g_log_lock;
std::deque<std::string> g_log_lines;
std::FILE *g_log_file = nullptr;

// Lines wait here for the writer thread: a write to the card from the game's
// or the renderer's thread held it up for tens of milliseconds.
std::string g_log_pending;
std::condition_variable g_log_wake;

void log_line(const std::string &line) {
    // The file's lines carry the seconds since the program started (the
    // screen's do not): where the time goes at start-up and in loads.
    char stamp[24];
    std::snprintf(stamp, sizeof stamp, "[%7.2f] ", static_cast<double>(sceKernelGetProcessTimeWide()) / 1e6);
    std::lock_guard guard(g_log_lock);
    g_log_pending.append(stamp);
    g_log_pending.append(line);
    g_log_pending.push_back('\n');
    g_log_lines.push_back(line);
    while (g_log_lines.size() > 64u) g_log_lines.pop_front();
}

// Writes what is pending; the thread that calls it waits for the card.
void flush_log() {
    std::string out;
    {
        std::lock_guard guard(g_log_lock);
        out.swap(g_log_pending);
    }
    if (out.empty() || g_log_file == nullptr) return;
    std::fwrite(out.data(), 1u, out.size(), g_log_file);
    std::fflush(g_log_file);
}

void log_writer_thread() {
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    for (;;) {
        {
            std::unique_lock lock(g_log_lock);
            g_log_wake.wait_for(lock, std::chrono::milliseconds(500));
        }
        flush_log();
    }
}

class LogBuffer final : public std::streambuf {
protected:
    int overflow(int ch) override {
        if (ch == EOF) return 0;
        // A line in the making per thread: the renderer's thread logs too.
        thread_local std::string pending_;
        if (ch == '\n') {
            log_line(pending_);
            pending_.clear();
        } else if (pending_.size() < 4096u) {   // (400 until test 282: it cut [hot] lines off mid-list)
            pending_.push_back(static_cast<char>(ch));
        }
        return ch;
    }
    std::streamsize xsputn(const char *s, std::streamsize n) override {
        for (std::streamsize i = 0; i < n; ++i) overflow(static_cast<unsigned char>(s[i]));
        return n;
    }
};

LogBuffer g_out_buffer, g_err_buffer;

// ---- Numbers the screen shows ----------------------------------------------

std::atomic<std::uint64_t> g_flips{0};
std::mutex g_status_lock;
std::string g_status = "Starting";
std::atomic<bool> g_stopped{false};
std::atomic<bool> g_show_game{false};  // the game's picture has the screen, not the status screen

std::uint64_t now_us() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

// ---- The screen -------------------------------------------------------------

constexpr int kScreenW = 960, kScreenH = 544, kPitch = 960;
constexpr std::uint32_t kBackground = 0xFF201810u;  // A8B8G8R8

struct Screen {
    std::uint32_t *buffers[2]{};
    int back = 0;
};

bool open_screen(Screen &screen) {
    const unsigned size = (kPitch * kScreenH * 4u + 0x3FFFFu) & ~0x3FFFFu;
    for (int i = 0; i < 2; ++i) {
        const SceUID block = sceKernelAllocMemBlock("d012_status_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, nullptr);
        if (block < 0) return false;
        void *base = nullptr;
        if (sceKernelGetMemBlockBase(block, &base) < 0) return false;
        screen.buffers[i] = static_cast<std::uint32_t *>(base);
    }
    return true;
}

// Graphics test 170: a dialog redrawn where it changed. Each drawing into
// the dialog's canvas marks its rectangle (a span of columns a row); a
// redraw first puts the background back over the last redraw's marks only
// (everything else is still clean background), and the screen buffer it is
// shown in, which holds the picture of two redraws before, takes only the
// rows' spans marked then and now. The save lists copied 2 MB twice a redraw
// (the background 9.4-10 ms, the screen 8.0-8.3 ms of 24-28 ms; a faster
// copy did not help, test 169). (Status thread only.)
struct Damage {
    std::array<std::int16_t, kScreenH> x0{}, x1{};
    Damage() { clear(); }
    void clear() {
        x0.fill(static_cast<std::int16_t>(kScreenW));
        x1.fill(-1);
    }
    void add(int x, int y, int w, int h) {
        const int left = std::max(x, 0), right = std::min(x + w, kScreenW) - 1;
        if (left > right) return;
        for (int row = std::max(y, 0); row < std::min(y + h, kScreenH); ++row) {
            x0[static_cast<std::size_t>(row)] = static_cast<std::int16_t>(std::min<int>(x0[static_cast<std::size_t>(row)], left));
            x1[static_cast<std::size_t>(row)] = static_cast<std::int16_t>(std::max<int>(x1[static_cast<std::size_t>(row)], right));
        }
    }
    void add(const Damage &other) {
        for (std::size_t row = 0; row < x0.size(); ++row) {
            x0[row] = std::min(x0[row], other.x0[row]);
            x1[row] = std::max(x1[row], other.x1[row]);
        }
    }
};
Damage g_damage_now, g_damage_previous, g_damage_before;
const std::uint32_t *g_damage_canvas = nullptr;  // the dialog's canvas once a dialog has drawn
int g_dialog_frames_valid = 0;  // the screen buffers holding dialog pictures the marks account for (2: both)
void mark(const std::uint32_t *fb, int x, int y, int w, int h) {
    if (fb != nullptr && fb == g_damage_canvas) g_damage_now.add(x, y, w, h);
}

void fill(std::uint32_t *fb, int x, int y, int w, int h, std::uint32_t colour) {
    mark(fb, x, y, w, h);
    const int x0 = std::max(x, 0), y0 = std::max(y, 0), x1 = std::min(x + w, kScreenW), y1 = std::min(y + h, kScreenH);
    for (int py = y0; py < y1; ++py)
        for (int px = x0; px < x1; ++px) fb[py * kPitch + px] = colour;
}

// Text in one colour, blended over what is there.
void text(std::uint32_t *fb, int x, int y, const std::string &s, std::uint32_t colour) {
    using namespace vita_font;
    const std::uint32_t r = colour & 0xFFu, g = (colour >> 8) & 0xFFu, b = (colour >> 16) & 0xFFu;
    for (const char ch : s) {
        if (x + kWidth > kScreenW) break;
        const int c = static_cast<unsigned char>(ch);
        if (c > kFirst && c <= kLast) {
            const std::uint8_t *glyph = kGlyphs + (c - kFirst) * kWidth * kHeight;
            for (int gy = 0; gy < kHeight; ++gy) {
                if (y + gy < 0 || y + gy >= kScreenH) continue;
                std::uint32_t *row = fb + (y + gy) * kPitch + x;
                for (int gx = 0; gx < kWidth; ++gx) {
                    const std::uint32_t a = glyph[gy * kWidth + gx];
                    if (a == 0u) continue;
                    const std::uint32_t d = row[gx];
                    const std::uint32_t dr = d & 0xFFu, dg = (d >> 8) & 0xFFu, db = (d >> 16) & 0xFFu;
                    row[gx] = 0xFF000000u | (((db * (255u - a) + b * a) / 255u) << 16) |
                              (((dg * (255u - a) + g * a) / 255u) << 8) | ((dr * (255u - a) + r * a) / 255u);
                }
            }
        }
        x += kWidth;
    }
}

// ---- The game's message dialogs ----------------------------------------------

struct Dialog {
    bool open{};
    std::string text;
    bool question{}, allow_back{};
    int answer{-1};  // 0 yes or OK, 1 no, 2 back; for a list the row, or -2 for back
    // A list to choose from (the save-data screens): `text` is its title.
    bool list{};
    std::vector<ListRow> rows;
    int cursor{};
    // The keyboard (name entry): `text` is its title, `entered` what is typed.
    bool keyboard{};
    std::string entered;
    std::size_t max_length{};
    int key_x{}, key_y{};
};

// A list answered is still shown until the game has shut the save-data
// utility down (close_dialog) and a moment after, as a PSP's dialog fades
// over the game: closing it at once showed the game's own screen behind it
// (the title screen, which it keeps drawing until it moves on) for a few
// frames between the choice and the load. Ends by itself if the game never
// shuts the utility down.
std::atomic<bool> g_dialog_holding{false};
std::atomic<std::int64_t> g_dialog_hold_until_us{0};
constexpr std::int64_t kHoldAfterShutdownUs = 400000, kHoldAtMostUs = 2500000;
std::int64_t steady_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// The keyboard's keys, a row a string.
const char *const kKeyRows[] = {"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "abcdefghijklm", "nopqrstuvwxyz",
                                "0123456789-.!", " ?&'+/:_,()*#"};
constexpr int kKeyRowCount = 6, kKeyColumns = 13;

// Text in the PSP's own font (the console's, as the game's text is), `scale`
// times its size, with (x, y) the left end of the baseline. Falls back to
// the status screen's font when the console's cannot be used.
int psp_text_width(const std::string &s, float scale) {
    namespace fonts = portablekit::fonts;
    if (!fonts::ready()) return static_cast<int>(s.size()) * vita_font::kWidth;
    float width = 0.0f;
    for (std::size_t i = 0; i < s.size();) {
        std::uint32_t code = static_cast<unsigned char>(s[i++]);
        if (code >= 0xF0u && i + 2u < s.size()) {
            code = (code & 7u) << 18u | (s[i] & 0x3Fu) << 12u | (s[i + 1u] & 0x3Fu) << 6u | (s[i + 2u] & 0x3Fu);
            i += 3u;
        } else if (code >= 0xE0u && i + 1u < s.size()) {
            code = (code & 0xFu) << 12u | (s[i] & 0x3Fu) << 6u | (s[i + 1u] & 0x3Fu);
            i += 2u;
        } else if (code >= 0xC0u && i < s.size()) {
            code = (code & 0x1Fu) << 6u | (s[i] & 0x3Fu);
            i += 1u;
        }
        width += fonts::metrics(code).advance * scale;
    }
    return static_cast<int>(width + 0.5f);
}

void psp_text_slow(std::uint32_t *fb, int x, int y, const std::string &s, std::uint32_t colour, float scale) {
    namespace fonts = portablekit::fonts;
    if (!fonts::ready()) {
        text(fb, x, y - vita_font::kHeight + 6, s, colour);
        return;
    }
    const std::uint32_t r = colour & 0xFFu, g = (colour >> 8) & 0xFFu, b = (colour >> 16) & 0xFFu;
    float pen = static_cast<float>(x);
    for (std::size_t i = 0; i < s.size();) {
        std::uint32_t code = static_cast<unsigned char>(s[i++]);
        if (code >= 0xF0u && i + 2u < s.size()) {
            code = (code & 7u) << 18u | (s[i] & 0x3Fu) << 12u | (s[i + 1u] & 0x3Fu) << 6u | (s[i + 2u] & 0x3Fu);
            i += 3u;
        } else if (code >= 0xE0u && i + 1u < s.size()) {
            code = (code & 0xFu) << 12u | (s[i] & 0x3Fu) << 6u | (s[i + 1u] & 0x3Fu);
            i += 2u;
        } else if (code >= 0xC0u && i < s.size()) {
            code = (code & 0x1Fu) << 6u | (s[i] & 0x3Fu);
            i += 1u;
        }
        const fonts::GlyphMetrics m = fonts::metrics(code);
        if (m.width > 0 && m.height > 0) {
            const fonts::GlyphBitmap glyph = fonts::render(code, 0.0f, 0.0f);
            const int left = static_cast<int>(pen + static_cast<float>(m.left) * scale);
            const int top = y - static_cast<int>(static_cast<float>(m.top) * scale);
            const int w = static_cast<int>(static_cast<float>(glyph.width) * scale),
                      h = static_cast<int>(static_cast<float>(glyph.height) * scale);
            const auto at = [&glyph](int gx, int gy) -> float {
                if (gx < 0 || gy < 0 || gx >= glyph.width || gy >= glyph.height) return 0.0f;
                return static_cast<float>(glyph.pixels[static_cast<std::size_t>(gy) * glyph.width + gx]);
            };
            for (int dy = 0; dy < h; ++dy) {
                const int py = top + dy;
                if (py < 0 || py >= kScreenH) continue;
                const float sy = (static_cast<float>(dy) + 0.5f) / scale - 0.5f;
                const int y0 = static_cast<int>(std::floor(sy));
                const float fy = sy - static_cast<float>(y0);
                for (int dx = 0; dx < w; ++dx) {
                    const int px = left + dx;
                    if (px < 0 || px >= kScreenW) continue;
                    const float sx = (static_cast<float>(dx) + 0.5f) / scale - 0.5f;
                    const int x0 = static_cast<int>(std::floor(sx));
                    const float fx = sx - static_cast<float>(x0);
                    const float cover = (at(x0, y0) * (1.0f - fx) + at(x0 + 1, y0) * fx) * (1.0f - fy) +
                                        (at(x0, y0 + 1) * (1.0f - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
                    const std::uint32_t a = static_cast<std::uint32_t>(std::min(cover, 255.0f));
                    if (a == 0u) continue;
                    std::uint32_t &d = fb[py * kPitch + px];
                    const std::uint32_t dr = d & 0xFFu, dg = (d >> 8) & 0xFFu, db = (d >> 16) & 0xFFu;
                    d = 0xFF000000u | (((db * (255u - a) + b * a) / 255u) << 16) |
                        (((dg * (255u - a) + g * a) / 255u) << 8) | ((dr * (255u - a) + r * a) / 255u);
                }
            }
        }
        pen += m.advance * scale;
    }
}

// A line's coverage, drawn once and kept: scaling the glyphs for every line of
// every frame held the dialogs to some 10 frames a second. Kept by recency
// within a memory budget, each cropped to the rows its letters cover: the
// kept lines used to be thrown away all at once past 300, and a list of many
// saves with several lines each (quests, replays) went past that as it
// scrolled, so every frame drew its text the slow way again.
struct TextCover {
    int top{};  // first row kept, in the kCoverRows-tall line
    int w{}, h{};
    std::vector<std::uint8_t> alpha;
};
constexpr int kCoverRows = 72, kCoverBase = 48;
constexpr std::size_t kCoverBudget = 12u << 20u;  // bytes of kept coverage

struct KeptCover {
    TextCover cover;
    std::list<std::string>::iterator use;
};
std::unordered_map<std::string, KeptCover> g_kept_covers;
std::string cover_key(const std::string &s, float scale) {
    std::string key = s;
    key.push_back('\x01');
    key += std::to_string(static_cast<int>(scale * 100.0f));
    return key;
}
// Whether a line is drawn already (the status thread's only).
bool text_cover_kept(const std::string &s, float scale) { return g_kept_covers.contains(cover_key(s, scale)); }

const TextCover &text_cover(const std::string &s, float scale) {
    auto &kept = g_kept_covers;
    static std::list<std::string> recency;  // most recent first
    static std::size_t bytes = 0u;
    std::string key = cover_key(s, scale);
    if (const auto found = kept.find(key); found != kept.end()) {
        recency.splice(recency.begin(), recency, found->second.use);
        return found->second.cover;
    }
    static std::vector<std::uint32_t> scratch(static_cast<std::size_t>(kPitch) * kCoverRows);
    std::fill(scratch.begin(), scratch.end(), 0xFF000000u);
    psp_text_slow(scratch.data(), 2, kCoverBase, s, 0xFFFFFFFFu, scale);
    const int w = std::min(psp_text_width(s, scale) + 8, kScreenW);
    int first = kCoverRows, last = -1;
    for (int y = 0; y < kCoverRows; ++y)
        for (int x = 0; x < w; ++x)
            if ((scratch[y * kPitch + x] & 0xFFu) != 0u) {
                first = std::min(first, y);
                last = y;
                break;
            }
    TextCover cover;
    cover.w = w;
    if (last >= first) {
        cover.top = first;
        cover.h = last - first + 1;
        cover.alpha.resize(static_cast<std::size_t>(cover.w) * cover.h);
        for (int y = 0; y < cover.h; ++y)
            for (int x = 0; x < cover.w; ++x)
                cover.alpha[static_cast<std::size_t>(y) * cover.w + x] =
                    static_cast<std::uint8_t>(scratch[(first + y) * kPitch + x] & 0xFFu);
    }
    while (bytes + cover.alpha.size() > kCoverBudget && !recency.empty()) {
        const auto oldest = kept.find(recency.back());
        bytes -= oldest->second.cover.alpha.size();
        kept.erase(oldest);
        recency.pop_back();
    }
    bytes += cover.alpha.size();
    recency.push_front(key);
    return kept.emplace(std::move(key), KeptCover{std::move(cover), recency.begin()}).first->second.cover;
}

void psp_text_plain(std::uint32_t *fb, int x, int y, const std::string &s, std::uint32_t colour, float scale) {
    const TextCover &cover = text_cover(s, scale);
    mark(fb, x - 2, y - kCoverBase + cover.top, cover.w, cover.h);  // (test 170)
    const std::uint32_t r = colour & 0xFFu, g = (colour >> 8) & 0xFFu, b = (colour >> 16) & 0xFFu;
    for (int cy = 0; cy < cover.h; ++cy) {
        const int py = y - kCoverBase + cover.top + cy;
        if (py < 0 || py >= kScreenH) continue;
        const std::uint8_t *row = cover.alpha.data() + static_cast<std::size_t>(cy) * cover.w;
        for (int cx = 0; cx < cover.w; ++cx) {
            const std::uint32_t a = row[cx];
            if (a == 0u) continue;
            const int px = x - 2 + cx;
            if (px < 0 || px >= kScreenW) continue;
            std::uint32_t &d = fb[py * kPitch + px];
            const std::uint32_t dr = d & 0xFFu, dg = (d >> 8) & 0xFFu, db = (d >> 16) & 0xFFu;
            d = 0xFF000000u | (((db * (255u - a) + b * a) / 255u) << 16) | (((dg * (255u - a) + g * a) / 255u) << 8) |
                ((dr * (255u - a) + r * a) / 255u);
        }
    }
}

void show(Screen &screen) {
    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame;
    frame.base = screen.buffers[screen.back];
    frame.pitch = kPitch;
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kScreenW;
    frame.height = kScreenH;
    sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    screen.back ^= 1;
}
std::mutex g_dialog_lock;
Dialog g_dialog;
std::atomic<bool> g_dialog_open{false};
std::atomic<unsigned> g_dialog_draws{0u};
// Bumped by everything that changes what a dialog shows (opening one, a
// button acting on it): the dialog is drawn again only then, not every
// frame. (Each redraw blends every letter over the picture; done every
// frame it held the menus to 10 to 20 frames a second.)
std::atomic<unsigned> g_dialog_serial{0u};
// Where a dialog is composed, in cached memory, before it is copied to the
// screen in one go: blending letters over uncached video memory read every
// pixel back from it.
std::vector<std::uint32_t> g_dialog_canvas(static_cast<std::size_t>(960) * 544);

// Graphics test 166: where a dialog's redraw time goes (the save list is slow
// to move through: 30-34 ms a redraw in test 165's log), summed for the
// "[dialog]" line: the dimmed background copied in, the canvas copied to the
// screen, and the saves' pictures read and decoded (during a redraw or
// between presses). (Status thread only.)
double g_dialog_background_ms = 0.0, g_dialog_present_ms = 0.0, g_dialog_decode_ms = 0.0;
double since_ms(std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

// The dialogs' two big copies (graphics test 169): the dimmed background
// into the canvas and the canvas to the screen, 2 MB each, took 9.4 and 8.0
// ms of a save list's 24 ms redraw (test 166's log), about 220 MB/s through
// the C library's memcpy; the system's own (sceClibMemcpy) instead.
void copy_bytes(void *destination, const void *source, std::size_t length) {
    sceClibMemcpy(destination, source, static_cast<unsigned int>(length));
}

void present(Screen &screen, const std::uint32_t *canvas) {
    const auto copy_started = std::chrono::steady_clock::now();
    copy_bytes(screen.buffers[screen.back], canvas, static_cast<std::size_t>(kPitch) * kScreenH * 4u);
    show(screen);
    g_dialog_present_ms += since_ms(copy_started);  // (test 166)
    g_dialog_frames_valid = 0;  // (test 170: not a dialog's picture the marks account for)
}

// A dialog's redraw to the screen (test 170): the whole canvas until both
// screen buffers hold dialog pictures, then only the spans marked in this
// redraw and in the one two before, the picture the buffer still holds.
void present_dialog(Screen &screen, const std::uint32_t *canvas) {
    const auto copy_started = std::chrono::steady_clock::now();
    std::uint32_t *to = screen.buffers[screen.back];
    if (g_dialog_frames_valid < 2) {
        copy_bytes(to, canvas, static_cast<std::size_t>(kPitch) * kScreenH * 4u);
        ++g_dialog_frames_valid;
    } else {
        Damage both = g_damage_now;
        both.add(g_damage_before);
        for (int row = 0; row < kScreenH; ++row) {
            const int x0 = both.x0[static_cast<std::size_t>(row)], x1 = both.x1[static_cast<std::size_t>(row)];
            if (x0 > x1) continue;
            const std::size_t at = static_cast<std::size_t>(row) * kPitch + static_cast<std::size_t>(x0);
            copy_bytes(to + at, canvas + at, static_cast<std::size_t>(x1 - x0 + 1) * 4u);
        }
    }
    show(screen);
    g_damage_before = g_damage_previous;
    g_damage_previous = g_damage_now;
    g_dialog_present_ms += since_ms(copy_started);
}
std::atomic<bool> g_cross_confirms{false};  // else circle does, and cross cancels
std::atomic<bool> g_cross_confirms_next{false};  // the Settings page's, taken at the next start

// What the menus are drawn over: the game's last picture, dimmed, as the
// PSP's own dialogs dim the game behind them. Taken when a dialog, list or
// keyboard opens (a new page included).
std::vector<std::uint32_t> g_dialog_background;
std::atomic<bool> g_dialog_background_stale{true};

void take_dialog_background() {
    g_dialog_background.assign(static_cast<std::size_t>(kScreenW) * kScreenH, 0xFF201814u);
    const std::uint32_t *picture = nullptr;
    unsigned stride = 0u;
    if (!portablekit::gpu::gxm::last_picture(picture, stride)) return;
    for (int y = 0; y < kScreenH; ++y) {
        const std::uint32_t *from = picture + static_cast<std::size_t>(y) * stride;
        std::uint32_t *to = g_dialog_background.data() + static_cast<std::size_t>(y) * kScreenW;
        for (int x = 0; x < kScreenW; ++x) {
            // To about a third of its brightness, each channel.
            const std::uint32_t p = from[x];
            const std::uint32_t r = (p & 0xFFu) * 85u >> 8u, g = ((p >> 8u) & 0xFFu) * 85u >> 8u,
                                b = ((p >> 16u) & 0xFFu) * 85u >> 8u;
            to[x] = 0xFF000000u | b << 16u | g << 8u | r;
        }
    }
}

// The dimmed picture over a part of the screen.
void dialog_background(std::uint32_t *fb, int x, int y, int w, int h) {
    mark(fb, x, y, w, h);  // (test 170)
    for (int row = std::max(y, 0); row < std::min(y + h, kScreenH); ++row)
        copy_bytes(fb + static_cast<std::size_t>(row) * kPitch + x,
                    g_dialog_background.data() + static_cast<std::size_t>(row) * kScreenW + x,
                    static_cast<std::size_t>(w) * 4u);
}

// Draws the open dialog; true while it is still moving (the save list's
// slide), so it is drawn again next frame.
// A save's picture at the list's two sizes, dimmed for the small ones.
std::vector<std::uint32_t> scale_icon(const std::uint32_t *src, int w, int h, int sw, int sh, int light) {
    std::vector<std::uint32_t> out(static_cast<std::size_t>(sw) * sh);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x) {
            const std::uint32_t c = src[static_cast<std::size_t>(y * h / sh) * w + x * w / sw];
            const std::uint32_t r = ((c & 0xFFu) * light) >> 8u, g = (((c >> 8u) & 0xFFu) * light) >> 8u,
                                b = (((c >> 16u) & 0xFFu) * light) >> 8u;
            out[static_cast<std::size_t>(y) * sw + x] = 0xFF000000u | (b << 16u) | (g << 8u) | r;
        }
    return out;
}

// Pictures of the saves a list shows, read from the card and decoded on the
// status thread when their rows are first shown (ListRow::icon_path), the
// last 40 kept. (Status thread only.)
struct DecodedIcon {
    std::vector<std::uint32_t> big, small;  // empty: no picture
};
std::unordered_map<std::string, DecodedIcon> g_icons;
std::list<std::string> g_icon_order;  // most recent first

const DecodedIcon *icon_ready(const std::string &path) {
    const auto found = g_icons.find(path);
    return found == g_icons.end() ? nullptr : &found->second;
}

const DecodedIcon &decode_icon(const std::string &path) {
    if (const auto found = g_icons.find(path); found != g_icons.end()) return found->second;
    const auto decode_started = std::chrono::steady_clock::now();
    struct Timed {
        std::chrono::steady_clock::time_point at;
        ~Timed() { g_dialog_decode_ms += since_ms(at); }
    } timed{decode_started};
    DecodedIcon icon;
    if (std::FILE *file = std::fopen(path.c_str(), "rb")) {
        std::vector<std::uint8_t> png;
        std::uint8_t chunk[16384];
        for (std::size_t n; (n = std::fread(chunk, 1, sizeof chunk, file)) != 0u;) png.insert(png.end(), chunk, chunk + n);
        std::fclose(file);
        int w = 0, h = 0, n = 0;
        if (stbi_uc *pixels = png.empty() ? nullptr
                                          : stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &w, &h, &n, 4)) {
            if (w > 0 && h > 0 && w <= 512 && h <= 512) {
                const auto *src = reinterpret_cast<const std::uint32_t *>(pixels);
                icon.big = scale_icon(src, w, h, 288, 160, 256);
                icon.small = scale_icon(src, w, h, 144, 80, 120);
            }
            stbi_image_free(pixels);
        }
    }
    while (g_icons.size() >= 40u && !g_icon_order.empty()) {
        g_icons.erase(g_icon_order.back());
        g_icon_order.pop_back();
    }
    g_icon_order.push_front(path);
    return g_icons.emplace(path, std::move(icon)).first->second;
}

bool draw_dialog(Screen &screen) {
    bool moving = false;
    Dialog dialog;
    {
        std::lock_guard guard(g_dialog_lock);
        dialog = g_dialog;
    }
    // As the PSP shows its dialogs over this game's white screen: a pale
    // pink-grey, white letters with a shadow.
    // White letters with a black shadow over the dimmed game, as the PSP
    // draws them; the row under the cursor on a blue-grey bar.
    constexpr std::uint32_t kInk = 0xFFFFFFFFu, kDim = 0xFFA8A8A8u, kAccent = 0xFFFFFFFFu, kBar = 0xFF7A5E46u,
                            kShade = 0xFF000000u, kDetail = 0xFFE6E6E6u;
    std::uint32_t *fb = g_dialog_canvas.data();
    const char *enter = g_cross_confirms ? "\xC3\x97" : "\xE2\x97\x8B", *back = g_cross_confirms ? "\xE2\x97\x8B" : "\xC3\x97";
    const auto background_started = std::chrono::steady_clock::now();
    g_damage_canvas = fb;
    // (Test 170: the background back over the last redraw's marks only, or
    // over everything for a new background (a new dialog or page) and until
    // both screen buffers hold dialog pictures.)
    const bool fresh = g_dialog_background_stale.exchange(false);
    if (fresh) {
        take_dialog_background();
        g_dialog_frames_valid = 0;
    }
    const auto restore = [fb](int row, int x0, int x1) {
        copy_bytes(fb + static_cast<std::size_t>(row) * kPitch + x0,
                   g_dialog_background.data() + static_cast<std::size_t>(row) * kScreenW + x0,
                   static_cast<std::size_t>(x1 - x0 + 1) * 4u);
    };
    if (g_dialog_frames_valid < 2) {
        for (int row = 0; row < kScreenH; ++row) restore(row, 0, kScreenW - 1);
    } else {
        for (int row = 0; row < kScreenH; ++row) {
            const int x0 = g_damage_previous.x0[static_cast<std::size_t>(row)];
            const int x1 = g_damage_previous.x1[static_cast<std::size_t>(row)];
            if (x0 <= x1) restore(row, x0, x1);
        }
    }
    g_damage_now.clear();
    g_dialog_background_ms += since_ms(background_started);  // (test 166)
    // Every line is drawn twice: its shadow, then the line.
    const auto psp_text = [](std::uint32_t *to, int x, int y, const std::string &s, std::uint32_t colour, float scale) {
        psp_text_plain(to, x + 2, y + 2, s, kShade, scale);
        psp_text_plain(to, x, y, s, colour, scale);
    };
    const auto psp_text_centred = [&psp_text](std::uint32_t *to, int y, const std::string &s, std::uint32_t colour,
                                              float scale) {
        psp_text(to, (kScreenW - psp_text_width(s, scale)) / 2, y, s, colour, scale);
    };
    if (dialog.keyboard) {
        psp_text(fb, 48, 50, dialog.text, kAccent, 1.3f);
        fill(fb, 48, 64, kScreenW - 96, 2, kAccent);
        fill(fb, 180, 84, kScreenW - 360, 56, kBar);
        psp_text_centred(fb, 122, dialog.entered + "_", kInk, 1.6f);
        const int cell = 56, left = (kScreenW - kKeyColumns * cell) / 2, top = 164;
        for (int row = 0; row < kKeyRowCount; ++row) {
            for (int column = 0; column < kKeyColumns; ++column) {
                const int x = left + column * cell, y = top + row * 52;
                if (row == dialog.key_y && column == dialog.key_x) fill(fb, x + 2, y, cell - 4, 48, kBar);
                const char key = kKeyRows[row][column];
                const std::string label = key == ' ' ? "space" : std::string(1, key);
                const float scale = key == ' ' ? 0.9f : 1.4f;
                psp_text(fb, x + (cell - psp_text_width(label, scale)) / 2, y + 34, label, kInk, scale);
            }
        }
        psp_text_centred(fb, kScreenH - 22,
                         std::string(enter) + " Type     \xE2\x96\xA1 Delete     START Confirm     " + back + " Cancel", kAccent, 1.1f);
        present_dialog(screen, fb);
        return moving;
    }
    const bool save_screen = dialog.list && std::any_of(dialog.rows.begin(), dialog.rows.end(), [](const ListRow &r) {
        return r.icon_w > 0 || !r.icon_path.empty() || !r.lines.empty();
    });
    if (save_screen) {
        // As the PSP's own save screen: the saves' pictures in a column on
        // the left, the chosen one large, and what it holds on the right.
        const int count = static_cast<int>(dialog.rows.size());
        const auto picture = [&](const ListRow &row, int x, int y, bool big) {
            const int w = big ? 288 : 144, h = big ? 160 : 80;
            const std::vector<std::uint32_t> *pixels = big ? &row.icon_big : &row.icon_small;
            if (pixels->empty() && !row.icon_path.empty()) {
                // The chosen save's picture now; the others as they are
                // ready (prepare_dialog_text decodes them between presses).
                const DecodedIcon *icon = big ? &decode_icon(row.icon_path) : icon_ready(row.icon_path);
                if (icon == nullptr) {
                    fill(fb, x, y, w, h, kShade);
                    return;
                }
                pixels = big ? &icon->big : &icon->small;
            }
            const std::vector<std::uint32_t> &px = *pixels;
            if (px.empty()) {
                fill(fb, x, y, w, h, big ? kBar : kShade);
                const std::string none = "No data";
                psp_text_plain(fb, x + (w - psp_text_width(none, 1.0f)) / 2, y + h / 2 + 8, none, kDim, 1.0f);
                return;
            }
            mark(fb, x, y, w, h);  // (test 170)
            for (int py = std::max(0, -y); py < h && y + py < kScreenH; ++py)
                std::memcpy(fb + (y + py) * kPitch + x, px.data() + static_cast<std::size_t>(py) * w, static_cast<std::size_t>(w) * 4u);
        };
        psp_text(fb, 48, 50, dialog.text, kAccent, 1.3f);
        const std::string place = std::to_string(dialog.cursor + 1) + " / " + std::to_string(count);
        psp_text(fb, kScreenW - 48 - psp_text_width(place, 1.1f), 50, place, kAccent, 1.1f);
        fill(fb, 48, 64, kScreenW - 96, 2, kAccent);
        const int big_w = 288, big_h = 160, small_w = 144, small_h = 80, left = 56;
        const int big_y = (kScreenH - big_h) / 2 + 6;
        // The column slides to the chosen save: `at` follows the cursor.
        static float at = 0.0f;
        const float target = static_cast<float>(dialog.cursor);
        if (std::fabs(target - at) > 3.0f || std::fabs(target - at) < 0.02f) at = target;
        else at += (target - at) * 0.3f;
        moving = at != target;
        const int mid = big_y + big_h / 2;
        for (int i = std::max(dialog.cursor - 4, 0); i < std::min(dialog.cursor + 5, count); ++i) {
            if (i == dialog.cursor) continue;
            const float d = static_cast<float>(i) - at;
            const float away = std::fabs(d) < 1.0f ? std::fabs(d) * (big_h / 2 + small_h / 2 + 12)
                                                   : (big_h / 2 + small_h / 2 + 12) + (std::fabs(d) - 1.0f) * (small_h + 10);
            const int y = mid + static_cast<int>(d < 0.0f ? -away : away) - small_h / 2;
            if (y < 70 || y + small_h > kScreenH - 44) continue;
            picture(dialog.rows[static_cast<std::size_t>(i)], left + (big_w - small_w) / 2, y, false);
        }
        {
            const int y = mid + static_cast<int>((static_cast<float>(dialog.cursor) - at) * (big_h / 2 + small_h / 2 + 12)) - big_h / 2;
            if (dialog.cursor < count) {
                fill(fb, left - 4, y - 4, big_w + 8, big_h + 8, kAccent);
                picture(dialog.rows[static_cast<std::size_t>(dialog.cursor)], left, y, true);
            }
        }
        if (dialog.cursor < count) {
            const ListRow &row = dialog.rows[static_cast<std::size_t>(dialog.cursor)];
            const int text_x = left + big_w + 40;
            psp_text(fb, text_x, big_y + 28, row.title, row.selectable ? kInk : kDim, 1.45f);
            fill(fb, text_x, big_y + 42, kScreenW - text_x - 48, 2, kAccent);
            int y = big_y + 76;
            for (const std::string &line : row.lines) {
                if (y > kScreenH - 60) break;
                psp_text(fb, text_x, y, line, row.selectable ? kDetail : kDim, 1.1f);
                y += 30;
            }
        }
        // Bars over what scrolled past the top and bottom edges.
        dialog_background(fb, 0, 66, left + big_w + 8, 6);
        dialog_background(fb, 0, kScreenH - 44, kScreenW, 44);
        psp_text_centred(fb, kScreenH - 22, std::string(enter) + " Enter     " + back + " Back", kAccent, 1.1f);
        present_dialog(screen, fb);
        return moving;
    }
    if (dialog.list) {
        psp_text(fb, 48, 50, dialog.text, kAccent, 1.3f);
        fill(fb, 48, 64, kScreenW - 96, 2, kAccent);
        // Two lines a row; the rows around the cursor, as many as fit.
        const int row_height = 66, fit = (kScreenH - 80 - 56) / row_height;
        const int count = static_cast<int>(dialog.rows.size());
        const int first = std::clamp(dialog.cursor - fit / 2, 0, std::max(count - fit, 0));
        for (int i = first; i < std::min(count, first + fit); ++i) {
            const ListRow &row = dialog.rows[static_cast<std::size_t>(i)];
            const int y = 78 + (i - first) * row_height;
            if (i == dialog.cursor) fill(fb, 40, y - 2, kScreenW - 80, row_height - 6, kBar);
            psp_text(fb, 60, y + 24, row.title, row.selectable ? kInk : kDim, 1.25f);
            psp_text(fb, 60, y + 50, row.detail, row.selectable ? kDetail : kDim, 1.0f);
        }
        psp_text_centred(fb, kScreenH - 22, std::string(enter) + " Enter     " + back + " Back", kAccent, 1.1f);
        present_dialog(screen, fb);
        return moving;
    }
    // A message: its lines centred, as the PSP shows them.
    std::vector<std::string> lines;
    for (std::size_t at = 0; at <= dialog.text.size();) {
        std::size_t end = dialog.text.find('\n', at);
        if (end == std::string::npos) end = dialog.text.size();
        lines.push_back(dialog.text.substr(at, end - at));
        at = end + 1u;
    }
    const int line_height = 32, block = static_cast<int>(lines.size()) * line_height;
    const int top = std::max((kScreenH - 60 - block) / 2, 40);
    fill(fb, 0, top - 30, kScreenW, 2, kAccent);
    for (std::size_t i = 0; i < lines.size(); ++i)
        psp_text_centred(fb, top + 22 + static_cast<int>(i) * line_height, lines[i], kInk, 1.35f);
    fill(fb, 0, top + block + 20, kScreenW, 2, kAccent);
    const std::string prompt = dialog.question ? std::string(enter) + " Yes        " + back + " No"
                               : dialog.allow_back ? std::string(enter) + " OK        " + back + " Back" : std::string(enter) + " OK";
    psp_text_centred(fb, std::min(top + block + 58, kScreenH - 20), prompt, kAccent, 1.2f);
    present_dialog(screen, fb);
    return moving;
}

// The pad while a dialog is open. A button acts when it goes down; the
// D-pad repeats while it is held.
void poll_dialog(bool &armed) {
    if (g_dialog_holding.load()) return;  // answered: shown, not used
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    static std::uint32_t before = 0u;
    static int held = 0;
    constexpr std::uint32_t kDirections = SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT;
    constexpr std::uint32_t kUsed = kDirections | SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE | SCE_CTRL_START;
    const std::uint32_t now = pad.buttons & kUsed;
    if (now == 0u) armed = true;  // nothing held over from before the dialog opened
    std::uint32_t pressed = armed ? now & ~before : 0u;
    held = (now & kDirections) != 0u && (now & kDirections) == (before & kDirections) ? held + 1 : 0;
    if (armed && held > 8 && held % 3 == 0) pressed |= now & kDirections;
    before = now;
    if (pressed == 0u) return;
    g_dialog_serial.fetch_add(1u);
    // Named for what they do when cross enters; swapped when circle does.
    bool cross = (pressed & SCE_CTRL_CROSS) != 0u, circle = (pressed & SCE_CTRL_CIRCLE) != 0u;
    if (!g_cross_confirms) std::swap(cross, circle);
    const bool up = (pressed & SCE_CTRL_UP) != 0u, down = (pressed & SCE_CTRL_DOWN) != 0u;
    std::lock_guard guard(g_dialog_lock);
    if (!g_dialog.open || g_dialog.answer != -1) return;
    if (g_dialog.keyboard) {
        if (up) g_dialog.key_y = (g_dialog.key_y + kKeyRowCount - 1) % kKeyRowCount;
        if (down) g_dialog.key_y = (g_dialog.key_y + 1) % kKeyRowCount;
        if (pressed & SCE_CTRL_LEFT) g_dialog.key_x = (g_dialog.key_x + kKeyColumns - 1) % kKeyColumns;
        if (pressed & SCE_CTRL_RIGHT) g_dialog.key_x = (g_dialog.key_x + 1) % kKeyColumns;
        if (cross && g_dialog.entered.size() < g_dialog.max_length)
            g_dialog.entered.push_back(kKeyRows[g_dialog.key_y][g_dialog.key_x]);
        if ((pressed & SCE_CTRL_SQUARE) && !g_dialog.entered.empty()) g_dialog.entered.pop_back();
        if (pressed & SCE_CTRL_START) g_dialog.answer = 0;
        else if (circle) g_dialog.answer = -2;
        return;
    }
    if (g_dialog.list) {
        const int count = static_cast<int>(g_dialog.rows.size());
        if (up && g_dialog.cursor > 0) --g_dialog.cursor;
        if (down && g_dialog.cursor + 1 < count) ++g_dialog.cursor;
        if (circle) g_dialog.answer = -2;
        else if (cross && g_dialog.cursor < count && g_dialog.rows[static_cast<std::size_t>(g_dialog.cursor)].selectable)
            g_dialog.answer = g_dialog.cursor;
        return;
    }
    if (cross) g_dialog.answer = 0;
    else if (circle && g_dialog.question) g_dialog.answer = 1;
    else if (circle && g_dialog.allow_back) g_dialog.answer = 2;
}

std::string fmt(const char *format, double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, format, value);
    return buffer;
}

void draw(Screen &screen, std::uint64_t started_us, double flips_per_second) {
    std::uint32_t *fb = screen.buffers[screen.back];
    fill(fb, 0, 0, kScreenW, kScreenH, kBackground);
    constexpr std::uint32_t kWhite = 0xFFFFFFFFu, kGrey = 0xFFB0B0B0u, kGold = 0xFF40C8F0u, kRed = 0xFF5050FFu,
                            kGreen = 0xFF60E070u;
    int y = 12;
    text(fb, 16, y, "Dissidia 012 - native PS Vita build (graphics test " +
                        std::to_string(portablekit::vita_build::kGraphicsTest) + ") - tap the left half for the game", kGold);
    y += 34;
    const perf::Summary &s = perf::last_second();
    const double elapsed = static_cast<double>(now_us() - started_us) / 1e6;
    text(fb, 16, y, "Running " + fmt("%.0f s", elapsed) + "   guest frames " + std::to_string(g_flips.load()) +
                        "   frames/s " + fmt("%.1f", flips_per_second), kWhite);
    y += 28;
    if (s.valid) {
        const double budget = 1000.0 / 60.0;
        const std::uint32_t colour = s.guest_ms <= budget ? kGreen : kRed;
        text(fb, 16, y, "Game code per frame " + fmt("%.2f ms", s.guest_ms) + "  (budget 16.67 ms at 60 fps)",
             colour);
        y += 28;
        text(fb, 16, y, "Game fps " + fmt("%.1f", s.game_fps) + "   speed " + fmt("%.0f%%", s.speed * 100.0) +
                            "   waiting " + fmt("%.2f ms", s.wait_ms), kWhite);
    } else {
        text(fb, 16, y, "Waiting for the first second of frames...", kGrey);
    }
    y += 28;
    const auto stats = psprecomp::interpreter_stats();
    text(fb, 16, y, "Interpreter fallbacks: " + std::to_string(stats.entries) + " entries, " +
                        std::to_string(stats.instructions) + " instructions", stats.entries == 0u ? kGreen : kGold);
    y += 28;
    {
        // The C heap is a fixed block (_newlib_heap_size_user): how full it is.
        const struct mallinfo heap = mallinfo();
        // arena: the most the heap has ever reached into its block (it does
        // not shrink), so the high-water mark.
        const double used = heap.uordblks / 1048576.0, peak = heap.arena / 1048576.0,
                     limit = _newlib_heap_size_user / 1048576.0;
        text(fb, 16, y, "Heap " + fmt("%.0f", used) + " in use, peak " + fmt("%.0f", peak) + " of " +
                            fmt("%.0f MiB", limit), peak > limit * 0.9 ? kRed : kWhite);
        y += 28;
    }
    // The timed tests (the SELECT menu's): the one running, its step and phase
    // and about how long it has left; then the last result, blue when a test
    // finished, red when it discarded a phase. (In place of the renderer's two
    // lines: the log has them.) Their clock is the renderer's.
    {
        const std::uint64_t clock_now = sceKernelGetProcessTimeWide();
        const auto test = portablekit::bench::test_status(clock_now);
        std::string line1 = test.line1;
        bool running = test.running;
        const std::uint64_t profile_until = portablekit::gpu::gxm::gpu_profile_until_us();
        if (!running && profile_until > clock_now) {  // the GPU profile recording
            line1 = "Test: GPU profile, about " + std::to_string((profile_until - clock_now) / 1000000u + 1u) + " s left";
            running = true;
        }
        text(fb, 16, y, line1.substr(0, 78), running ? kWhite : kGrey);
        y += 28;
        constexpr std::uint32_t kResultBlue = 0xFFFF9050u;
        using Kind = portablekit::bench::TestStatus::Kind;
        text(fb, 16, y, (test.line2.empty() ? std::string("No test result yet") : test.line2).substr(0, 78),
             test.kind == Kind::Done ? kResultBlue : test.kind == Kind::Discarded ? kRed : kGrey);
        y += 28;
    }
    {
        std::lock_guard guard(g_status_lock);
        text(fb, 16, y, g_status, g_stopped ? kRed : kGrey);
        // On the status line's right, clear of the title line above.
        if (g_stopped) text(fb, kScreenW - 16 - 12 * 19, y, "Press START to exit", kWhite);
    }
    y += 36;
    fill(fb, 16, y - 6, kScreenW - 32, 2, 0xFF505050u);
    // The newest log lines, as many as fit.
    std::vector<std::string> lines;
    {
        std::lock_guard guard(g_log_lock);
        const int fit = (kScreenH - y - 8) / vita_font::kHeight;
        const int start = std::max(0, static_cast<int>(g_log_lines.size()) - fit);
        for (int i = start; i < static_cast<int>(g_log_lines.size()); ++i) lines.push_back(g_log_lines[i]);
    }
    // A timed test's end and its results in blue, so that it shows when one has
    // finished; a phase it discarded in red.
    constexpr std::uint32_t kBlue = 0xFFFF9050u;
    for (const std::string &line : lines) {
        const bool finished = line.find("] complete") != std::string::npos ||
                              line.find(" against ") != std::string::npos ||
                              line.find("every block's samples saved") != std::string::npos;
        const bool discarded = line.find("DISCARDED") != std::string::npos;
        text(fb, 16, y, line.substr(0, 78), discarded ? kRed : finished ? kBlue : kGrey);
        y += vita_font::kHeight;
    }

    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame;
    frame.base = fb;
    frame.pitch = kPitch;
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kScreenW;
    frame.height = kScreenH;
    sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    screen.back ^= 1;
}

// The list's redraw time, said every few seconds while a dialog is open; from
// graphics test 166 with how much of it the thread ran (the rest it waited
// for its core: the renderer's drawing thread shares it) and where it went.
void note_dialog_redraw(double ms, double ran_ms, unsigned preempted) {
    static double total = 0.0, longest = 0.0, ran = 0.0;
    static unsigned count = 0u, preempts = 0u;
    static auto since = std::chrono::steady_clock::now();
    total += ms;
    ran += ran_ms;
    preempts += preempted;
    longest = std::max(longest, ms);
    ++count;
    const auto now = std::chrono::steady_clock::now();
    if (now - since < std::chrono::seconds(3)) return;
    char line[400];
    const double rest = (total - g_dialog_background_ms - g_dialog_present_ms) / count;
    // (Test 169: which dialog: its title's start and how many rows, as the
    // main save list, the replays' and the custom quests' are timed apart.)
    std::string which;
    std::size_t rows = 0u;
    {
        std::lock_guard guard(g_dialog_lock);
        which = g_dialog.text.substr(0, 40);
        rows = g_dialog.rows.size();
    }
    for (char &ch : which)
        if (ch == '\n' || ch == '\r') ch = ' ';
    std::snprintf(line, sizeof line,
                  "[dialog] \"%s\" (%u rows): %u redraws, %.1f ms each, the longest %.1f ms; the thread ran %.1f ms of "
                  "each (pushed off its core %u times); the background %.1f ms, the copy to the screen %.1f ms, the "
                  "rest %.1f ms each; pictures decoded %.1f ms in all",
                  which.c_str(), static_cast<unsigned>(rows), count, total / count, longest, ran / count, preempts,
                  g_dialog_background_ms / count, g_dialog_present_ms / count, rest, g_dialog_decode_ms);
    std::cout << line << std::endl;
    total = longest = ran = 0.0;
    count = preempts = 0u;
    g_dialog_background_ms = g_dialog_present_ms = g_dialog_decode_ms = 0.0;
    since = now;
}

// This thread's run time (microseconds) and preemptions so far (test 166).
void thread_clocks(std::uint64_t &run_us, unsigned &preempted) {
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) {
        run_us = 0u;
        preempted = 0u;
        return;
    }
    run_us = static_cast<std::uint64_t>(info.runClocks);  // (SceKernelSysClock: a 64-bit count of microseconds)
    preempted = info.threadPreemptCount;
}

// Between presses, what the rows near the cursor will need: their pictures
// (one a frame, the shown ones first) and their text (two lines a frame).
// True when a shown row's picture became ready (the list is drawn again).
bool prepare_dialog_text() {
    std::vector<std::pair<std::string, float>> wanted;
    std::vector<std::pair<std::string, bool>> pictures;  // file, shown now
    {
        std::lock_guard guard(g_dialog_lock);
        if (!g_dialog.list) return false;
        const int count = static_cast<int>(g_dialog.rows.size());
        for (int d : {0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5}) {
            const int i = g_dialog.cursor + d;
            if (i < 0 || i >= count) continue;
            const ListRow &row = g_dialog.rows[static_cast<std::size_t>(i)];
            if (!row.icon_path.empty()) pictures.emplace_back(row.icon_path, std::abs(d) <= 4);
            if (d == 0) continue;
            wanted.emplace_back(row.title, 1.45f);
            for (const std::string &line : row.lines) wanted.emplace_back(line, 1.1f);
        }
    }
    for (const auto &[path, shown] : pictures) {
        if (icon_ready(path) != nullptr) continue;
        (void)decode_icon(path);
        return shown;
    }
    int drawn = 0;
    for (const auto &[text, scale] : wanted) {
        if (text_cover_kept(text, scale)) continue;
        (void)text_cover(text, scale);
        if (++drawn == 2) break;
    }
    return false;
}

// The clocks: CPU 444 MHz, bus 222, GPU 222, GPU crossbar 166. Set at start and
// again after each resume, when the "Full speed clocks" setting is on; left as
// they are when it is off.
std::atomic<bool> g_set_clocks{true};
void apply_clocks() {
    if (!g_set_clocks.load()) return;
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
}

void status_screen_thread() {
    // The third core, free until there is sound: on the fourth, which the
    // system shares, the save list drew at 20 frames a second.
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM);
    Screen screen;
    if (!open_screen(screen)) return;
    const std::uint64_t started = now_us();
    std::uint64_t last_count_us = started, last_flips = 0;
    double flips_per_second = 0.0;
    bool was_touched = false, dialog_armed = false;
    unsigned tick = 0u;
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    for (;;) {
        const std::uint64_t now = now_us();
        if (now - last_count_us >= 1000000u) {
            const std::uint64_t flips = g_flips.load();
            flips_per_second = static_cast<double>(flips - last_flips) * 1e6 / static_cast<double>(now - last_count_us);
            last_flips = flips;
            last_count_us = now;
        }
        // Front touch, in panel units (1920 x 1088, twice the screen's pixels).
        // A tap in the lower left corner (the screen's bottom left 160 x 136 pixels)
        // takes a memory snapshot (it writes 24 MB, which holds up the game's own
        // reads of the card: test 238's tap in battle froze the game 1.3 s); one
        // elsewhere on the left half swaps the status screen and the game's picture;
        // a tap in the upper right corner (the screen's top right 160 x 136 pixels)
        // records the CPU profile (5 s settling, then 30 s of the game's call chains;
        // [cpu-profile] lines); one on the right edge between the corners logs the
        // next three frames' draws and writes their pictures; one in the lower right
        // corner records the GPU profile. The game never sees the touch panel.
        SceTouchData touch{};
        const bool touched = sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) > 0 && touch.reportNum > 0;
        if (touched && !was_touched) {
            const int x = touch.report[0].x, y = touch.report[0].y;
            const bool corner = x >= 1600 && y < 272, lower_corner = x >= 1600 && y >= 816;
            const bool edge = x >= 1600 && !corner && !lower_corner;
            const bool snapshot_corner = x < 320 && y >= 816;
            std::cout << "[touch] " << x << ", " << y << " (screen " << x / 2 << ", " << y / 2 << ")"
                      << (corner ? ": CPU profile" : edge ? ": draw log and pictures" : lower_corner ? ": GPU profile"
                          : snapshot_corner ? ": snapshot" : x < 960 ? ": status screen / game" : "")
                      << std::endl;
            if (snapshot_corner) portablekit::stall_watchdog::request_snapshot();
            else if (x < 960 && portablekit::gpu::gxm::available()) g_show_game = !g_show_game;
            else if (corner) portablekit::bench::request_cpu_profile_here();
            else if (edge && portablekit::gpu::gxm::available()) portablekit::gpu::gxm::request_draw_log(3u);
            else if (lower_corner && portablekit::gpu::gxm::available()) portablekit::gpu::gxm::request_gpu_profile();
        }
        // A resume: the clocks set again.
        SceAppMgrSystemEvent event{};
        while (sceAppMgrReceiveSystemEvent(&event) == 0) {
            if (event.systemEvent == SCE_APPMGR_SYSTEMEVENT_ON_RESUME && g_set_clocks.load()) {
                apply_clocks();
                std::cout << "clocks set again after a resume" << std::endl;
            }
        }
        was_touched = touched;
        if (g_stopped) g_show_game = false;
        if (g_dialog_open) end_dialog_hold_when_due();
        if (g_dialog_open) {
            // A dialog has the screen until it is answered.
            poll_dialog(dialog_armed);
            static unsigned drawn = ~0u;
            static bool moving = false;
            const unsigned serial = g_dialog_serial.load();
            if (serial != drawn || moving) {
                drawn = serial;
                const auto redraw_started = std::chrono::steady_clock::now();
                std::uint64_t run_before = 0u, run_after = 0u;
                unsigned preempt_before = 0u, preempt_after = 0u;
                thread_clocks(run_before, preempt_before);
                moving = draw_dialog(screen);
                thread_clocks(run_after, preempt_after);
                note_dialog_redraw(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - redraw_started).count(),
                    static_cast<double>(run_after - run_before) / 1000.0, preempt_after - preempt_before);
            } else {
                // Idle between presses: what the saves near the cursor
                // need, ahead of time; drawn again when a shown picture is.
                if (prepare_dialog_text()) moving = true;
            }
            g_dialog_draws.fetch_add(1u);
            sceDisplayWaitVblankStart();
            continue;
        }
        dialog_armed = false;
        // Touch is looked at every 20 ms (a quick tap lasts about 50 ms); the
        // status screen is drawn every 200 ms, as before.
        if (!g_show_game && ++tick % 10u == 0u) {
            draw(screen, started, flips_per_second);
            sceDisplayWaitVblankStart();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (g_stopped) {
            SceCtrlData pad{};
            sceCtrlPeekBufferPositive(0, &pad, 1);
            if (pad.buttons & SCE_CTRL_START) {
                flush_log();
                sceKernelExitProcess(0);
            }
        }
    }
}

// ---- Files --------------------------------------------------------------------

std::string find_disc_image() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path own = fs::path(kDataDir) / "disc.iso";
    if (fs::is_regular_file(own, ec)) return own.string();
    for (const auto &entry : fs::directory_iterator(kIsoDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (ext != ".iso") continue;
        if (const auto id = install::disc_id_of(entry.path()); id && *id == kDiscId) return entry.path().string();
    }
    return {};
}

} // namespace

Pad read_pad() {
    SceCtrlData data{};
    sceCtrlPeekBufferPositive(0, &data, 1);
    // The bits the PSP has: select, start, the D-pad, L, R and the four face buttons.
    constexpr std::uint32_t kPspButtons = 0x0001u | 0x0008u | 0x00F0u | 0x0100u | 0x0200u | 0xF000u;
    Pad pad;
    pad.buttons = data.buttons & kPspButtons;
    pad.lx = data.lx;
    pad.ly = data.ly;
    // The right stick is the D-pad (the PSP has no second stick; in battle
    // the D-pad is this game's camera). The game is then told it is centred.
    constexpr int kLow = 0x80 - 56, kHigh = 0x80 + 56;
    if (data.ry < kLow) pad.buttons |= 0x0010u;   // up
    if (data.rx > kHigh) pad.buttons |= 0x0020u;  // right
    if (data.ry > kHigh) pad.buttons |= 0x0040u;  // down
    if (data.rx < kLow) pad.buttons |= 0x0080u;   // left
    return pad;
}

void note_flip() { g_flips.fetch_add(1u, std::memory_order_relaxed); }

bool game_picture_shown() {
    return g_show_game.load(std::memory_order_relaxed) && !g_dialog_open.load(std::memory_order_relaxed);
}

bool dialog_covers_game() {
    // (Not before its snapshot is taken: the first frames still draw.)
    return g_dialog_open.load(std::memory_order_relaxed) && !g_dialog_background_stale.load(std::memory_order_relaxed);
}

void open_dialog(const std::string &text, bool question, bool allow_back) {
    g_dialog_background_stale = true;
    std::lock_guard guard(g_dialog_lock);
    g_dialog_holding = false;
    g_dialog = Dialog{};
    g_dialog.open = true;
    g_dialog.text = text;
    g_dialog.question = question;
    g_dialog.allow_back = allow_back;
    g_dialog_open = true;
    g_dialog_serial.fetch_add(1u);  // (last: a redraw for it sees all of it)
}

void open_list(const std::string &title, std::vector<ListRow> rows, int cursor) {
    g_dialog_background_stale = true;
    // Pictures handed over as PNG bytes, decoded before the dialog is locked
    // (the status thread draws from it); pictures given as files are read
    // when their rows are shown.
    for (ListRow &row : rows) {
        if (row.icon_png.empty()) continue;
        int w = 0, h = 0, n = 0;
        if (stbi_uc *pixels = stbi_load_from_memory(row.icon_png.data(), static_cast<int>(row.icon_png.size()), &w, &h, &n, 4)) {
            if (w > 0 && h > 0 && w <= 512 && h <= 512) {
                row.icon_w = w;
                row.icon_h = h;
                const auto *src = reinterpret_cast<const std::uint32_t *>(pixels);
                row.icon_big = scale_icon(src, w, h, 288, 160, 256);
                row.icon_small = scale_icon(src, w, h, 144, 80, 120);
            }
            stbi_image_free(pixels);
        }
        row.icon_png.clear();
    }
    std::lock_guard guard(g_dialog_lock);
    g_dialog_holding = false;
    g_dialog = Dialog{};
    g_dialog.open = true;
    g_dialog.list = true;
    g_dialog.text = title;
    g_dialog.cursor = std::clamp(cursor, 0, std::max(static_cast<int>(rows.size()) - 1, 0));
    g_dialog.rows = std::move(rows);
    g_dialog_open = true;
    g_dialog_serial.fetch_add(1u);  // (last: a redraw for it sees all of it)
}

bool dialog_is_open() { return g_dialog_open; }
unsigned dialog_draws() { return g_dialog_draws.load(); }

void open_keyboard(const std::string &title, const std::string &initial, std::size_t max_length) {
    g_dialog_background_stale = true;
    std::lock_guard guard(g_dialog_lock);
    g_dialog_holding = false;
    g_dialog = Dialog{};
    g_dialog.open = true;
    g_dialog.keyboard = true;
    g_dialog.text = title;
    g_dialog.entered = initial.substr(0, max_length);
    g_dialog.max_length = max_length;
    g_dialog_open = true;
    g_dialog_serial.fetch_add(1u);  // (last: a redraw for it sees all of it)
}

int take_keyboard_answer(std::string &entered) {
    std::lock_guard guard(g_dialog_lock);
    if (!g_dialog.open || !g_dialog.keyboard || g_dialog.answer == -1) return -1;
    const int answer = g_dialog.answer == 0 ? 0 : 1;
    entered = g_dialog.entered;
    g_dialog = Dialog{};
    g_dialog_open = false;
    return answer;
}

int take_dialog_answer() {
    std::lock_guard guard(g_dialog_lock);
    if (!g_dialog.open || g_dialog.keyboard || g_dialog.answer == -1) return -1;
    const int answer = g_dialog.answer;
    if (g_dialog.list) {
        // Kept on screen (see g_dialog_holding), answered once.
        g_dialog.answer = -1;
        g_dialog_hold_until_us = steady_us() + kHoldAtMostUs;
        g_dialog_holding = true;
        return answer;
    }
    g_dialog = Dialog{};
    g_dialog_open = false;
    return answer;
}

void close_dialog() {
    std::lock_guard guard(g_dialog_lock);
    if (g_dialog_holding.load() && g_dialog_open.load()) {
        // The game shut the utility down: the list goes in a moment.
        g_dialog_hold_until_us = std::min<std::int64_t>(g_dialog_hold_until_us.load(), steady_us() + kHoldAfterShutdownUs);
        return;
    }
    g_dialog_holding = false;
    g_dialog = Dialog{};
    g_dialog_open = false;
}

// The status thread, every pass while a dialog is open: a held list whose
// time is up goes.
void end_dialog_hold_when_due() {
    if (!g_dialog_holding.load() || steady_us() < g_dialog_hold_until_us.load()) return;
    std::lock_guard guard(g_dialog_lock);
    g_dialog_holding = false;
    g_dialog = Dialog{};
    g_dialog_open = false;
}

void show_game_picture(bool shown) { g_show_game = shown && !g_stopped; }

void set_status(const std::string &text) {
    std::lock_guard guard(g_status_lock);
    g_status = text;
}

std::atomic<SceUID> g_game_thread{-1};  // set by main

bool game_thread_times(ThreadTimes &out) {
    const SceUID thread = g_game_thread.load();
    if (thread < 0) return false;
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    if (sceKernelGetThreadInfo(thread, &info) < 0) return false;
    // (runClocks is a 64-bit count of microseconds, a struct of two words in
    // older SDKs.)
    static_assert(sizeof info.runClocks == sizeof(std::uint64_t));
    std::memcpy(&out.run_us, &info.runClocks, sizeof out.run_us);
    out.interrupt_preempts = static_cast<std::uint32_t>(info.intrPreemptCount);
    out.thread_preempts = static_cast<std::uint32_t>(info.threadPreemptCount);
    return true;
}

} // namespace portablekit::vita

namespace portablekit {

// Overlay modules (overlay_module.hpp), each a few MB, stay loaded once loaded:
// switching back to one, from the menus to a battle and back, only puts its
// code back. Loading one took over a second on the game's thread the first
// time it was wanted (every guest thread held: the music stopped); they are
// loaded in the background from the start (preload_overlay_modules), and a
// switch that comes first waits for its module, or loads it, as before.
namespace {
using OverlayRegister = void (*)(psprecomp::CorpusRuntime &);
struct LoadedOverlay {
    std::string file;
    SceUID id{};
    OverlayRegister install{};
};
struct OverlayModules {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<LoadedOverlay> loaded;
    std::vector<std::string> loading;  // being loaded by some thread now
};
OverlayModules &overlay_modules() {
    static OverlayModules modules;
    return modules;
}

// The module's install function, loading it first if no one has; nullptr if
// it cannot be loaded.
OverlayRegister overlay_module(const std::string &file, const char *who) {
    OverlayModules &m = overlay_modules();
    std::unique_lock guard(m.lock);
    for (;;) {
        for (const LoadedOverlay &l : m.loaded)
            if (l.file == file) return l.install;
        if (std::find(m.loading.begin(), m.loading.end(), file) == m.loading.end()) break;
        m.changed.wait(guard);  // the other thread's load, then look again
    }
    m.loading.push_back(file);
    guard.unlock();
    const auto started = std::chrono::steady_clock::now();
    OverlayRegister install = nullptr;
    OverlayRegister *slot = &install;
    int status = 0;
    const std::string path = std::string("app0:overlays/") + file;
    const SceUID id = sceKernelLoadStartModule(path.c_str(), sizeof slot, &slot, 0, nullptr, &status);
    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    guard.lock();
    m.loading.erase(std::find(m.loading.begin(), m.loading.end(), file));
    if (id < 0 || install == nullptr) {
        char code[16];
        std::snprintf(code, sizeof code, "0x%08X", static_cast<unsigned>(id));
        std::cout << "[overlay] cannot load " << path << " (" << code << ")" << std::endl;
        install = nullptr;
    } else {
        m.loaded.push_back(LoadedOverlay{file, id, install});
        std::cout << "[overlay] loaded " << file << " in " << took << " ms (" << who << "; kept loaded from now on)"
                  << std::endl;
    }
    m.changed.notify_all();
    return install;
}
} // namespace

// The overlay modules every session needs, loaded on a thread of its own at
// the lowest priority while the game starts. Stops at the first failure (out
// of memory, say): the rest are loaded when the game wants them.
void preload_overlay_modules() {
    static const bool off = std::getenv("D012_NO_OVERLAY_PRELOAD") != nullptr;  // (env.txt: NO_OVERLAY_PRELOAD=1)
    if (off) return;
    std::vector<std::string> files;
    const SceUID dir = sceIoDopen("app0:overlays");
    if (dir < 0) return;
    SceIoDirent entry{};
    while (sceIoDread(dir, &entry) > 0) {
        const std::string name = entry.d_name;
        // The menus' and the battles' (every session loads both within its
        // first minute); others, which a session may never need, as before.
        const bool wanted = name.find("_menu") != std::string::npos || name.find("_battle") != std::string::npos;
        if (wanted && name.size() > 6u && name.compare(name.size() - 6u, 6u, ".suprx") == 0) files.push_back(name);
        entry = SceIoDirent{};
    }
    sceIoDclose(dir);
    // The menus first (the game wants them first), the big ones before the rest.
    std::sort(files.begin(), files.end(), [](const std::string &a, const std::string &b) {
        const auto rank = [](const std::string &n) {
            return n.find("_menu") != std::string::npos ? 0 : n.find("_battle") != std::string::npos ? 1 : 2;
        };
        return rank(a) != rank(b) ? rank(a) < rank(b) : a < b;
    });
    if (files.empty()) return;
    std::thread([files] {
        // Below the game's threads: what it costs comes out of idle time.
        sceKernelChangeThreadPriority(0, 191);  // the lowest a user thread has
        for (const std::string &file : files)
            if (overlay_module(file, "in the background") == nullptr) break;
    }).detach();
}

// The runtime calls this from its dispatcher or a system call, where no
// recompiled code is on the native stack. The code of the module that was in
// the window has been parked or dropped already (overlays.cpp).
void install_overlay_module(const char *module_file, std::uint32_t base, std::uint32_t size,
                            psprecomp::CorpusRuntime &runtime) {
    (void)base;
    (void)size;
    if (const OverlayRegister install = overlay_module(module_file, "wanted by the game")) install(runtime);
}

} // namespace portablekit


// ---- The port's heap, watched ---------------------------------------------
// Every C++ allocation goes through here: an allocation of 4 MiB or more is
// remembered with its size and the code address that asked for it, and a
// failed one too, so the log can say what filled the 200 MiB heap.
namespace {
struct BigAllocation {
    std::atomic<std::uint32_t> bytes{0};
    std::atomic<std::uintptr_t> caller{0};
};
BigAllocation g_big[8];
std::atomic<std::uint32_t> g_big_next{0};
BigAllocation g_failed;
std::atomic<std::uint32_t> g_failed_count{0};

void *watched_new(std::size_t bytes, void *caller) {
    void *p = std::malloc(bytes == 0u ? 1u : bytes);
    if (bytes >= (4u << 20u)) {
        BigAllocation &slot = g_big[g_big_next.fetch_add(1u) % 8u];
        slot.bytes.store(static_cast<std::uint32_t>(bytes));
        slot.caller.store(reinterpret_cast<std::uintptr_t>(caller));
    }
    if (p == nullptr) {
        g_failed.bytes.store(static_cast<std::uint32_t>(bytes));
        g_failed.caller.store(reinterpret_cast<std::uintptr_t>(caller));
        g_failed_count.fetch_add(1u);
        throw std::bad_alloc();
    }
    return p;
}
} // namespace

void *operator new(std::size_t bytes) { return watched_new(bytes, __builtin_return_address(0)); }
void *operator new[](std::size_t bytes) { return watched_new(bytes, __builtin_return_address(0)); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

int main(int, char **);
// A code address as an offset from main(): the same build's ELF turns it into
// a function name (arm-vita-eabi-addr2line), wherever the system loaded it.
long caller_offset(std::uintptr_t caller) {
    return static_cast<long>(caller - reinterpret_cast<std::uintptr_t>(&main));
}

// "heap 61/88 MiB": in use / taken from the system so far (it never shrinks).
std::string portablekit_heap_line() {
    const struct mallinfo m = mallinfo();
    std::string out = "heap " + std::to_string(m.uordblks >> 20) + "/" + std::to_string(m.arena >> 20) + " MiB";
    char text[64];
    for (BigAllocation &b : g_big) {
        const std::uint32_t bytes = b.bytes.exchange(0u);
        if (bytes == 0u) continue;
        std::snprintf(text, sizeof text, "; %u KiB from main%+ld", bytes >> 10, caller_offset(b.caller.load()));
        out += text;
    }
    if (g_failed_count.load() != 0u) {
        std::snprintf(text, sizeof text, "; FAILED %u KiB from main%+ld", g_failed.bytes.load() >> 10,
                      caller_offset(g_failed.caller.load()));
        out += text;
    }
    return out;
}

int main(int, char **) {
    using namespace portablekit::vita;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(kDataDir, ec);
    g_log_file = std::fopen((std::string(kDataDir) + "/log.txt").c_str(), "w");
    try {
        std::thread(log_writer_thread).detach();
    } catch (const std::exception &) {
    }
    std::cout.rdbuf(&g_out_buffer);
    std::cerr.rdbuf(&g_err_buffer);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    // The game's code runs on this thread, on the first core; the renderer
    // has the second (hle_media.cpp) and the status screen the third.
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
    g_game_thread.store(sceKernelGetThreadId());  // (the timed tests read its run time: game_thread_times)
    {
        // What is left for threads and the system once the program, its heap
        // and its stack are in: the first thing to check when it cannot start.
        SceKernelFreeMemorySizeInfo free_memory{};
        free_memory.size = sizeof free_memory;
        if (sceKernelGetFreeMemorySize(&free_memory) >= 0)
            log_line("Free memory: user " + std::to_string(free_memory.size_user >> 20) + " MiB, CDRAM " +
                     std::to_string(free_memory.size_cdram >> 20) + " MiB, phycont " +
                     std::to_string(free_memory.size_phycont >> 20) + " MiB");
    }
#if defined(D012_GENERATED_OPT_LEVEL)
    // (As text: the level may be s, for -Os.)
#define D012_OPT_TEXT2(level) #level
#define D012_OPT_TEXT(level) D012_OPT_TEXT2(level)
    log_line(std::string("Game code compiled at -O") + D012_OPT_TEXT(D012_GENERATED_OPT_LEVEL) + " (build.sh: GENERATED_OPT)");
#undef D012_OPT_TEXT
#undef D012_OPT_TEXT2
#endif
    try {
        std::thread(status_screen_thread).detach();
    } catch (const std::exception &e) {
        log_line(std::string("Cannot start the status screen thread: ") + e.what());
    }

    // The renderer. Without it the status screen is all there is.
    if (std::string error; !portablekit::gpu::gxm::initialize(error))
        std::cout << "No picture: the renderer did not start: " << error << std::endl;

    // The Settings page's engine switches (hold SELECT in the game), kept in
    // ux0:data/D012/vita_settings.ini.
    {
        namespace gxm = portablekit::gpu::gxm;
        namespace settings = portablekit::vita::settings;
        settings::add({"render.msaa", "4x anti-aliasing", "Smoother edges.",
                       [] { return gxm::msaa(); }, [](bool on) { gxm::set_msaa(on); }});
        // (The renderer's other switches are settled: their ways always on:
        // tests 96-120 (opaque drawing too, test 120); model vertices kept in
        // GPU memory (132-134), model list draws merged (135), EX Revenge in
        // one pass (144-149), 16-bit textures as they are (150-152), taken off
        // in graphics test 156. Off: the batch census, 4x in split frames,
        // the compiler's shadow check (its replays exact in every report,
        // tests 129-135; its host test keeps it). Taken off the page in test
        // 275, their ways kept: "2D shapes in the game's colour" (on since
        // 244), "Jump tables called directly" (on since 202), the "Mark map /
        // gateway / battle" log marks (test 66's comparison).)
        settings::add({"engine.depth_ties", "Depth ties",
                       "On: later layers win depth ties, as on the PSP. Off: no draw moved, to compare the ground "
                       "at the foot of the scenery. Back on at every start.",
                       [] { return gxm::depth_ties(); }, [](bool on) { gxm::set_depth_ties(on); }, false});
        settings::add({"engine.depth_ties_overlays", "Overlays only",
                       "On: only draws that do not write depth are moved. Off: every draw, as before test 278.",
                       [] { return gxm::depth_ties_overlays(); }, [](bool on) { gxm::set_depth_ties_overlays(on); },
                       false, "engine.depth_ties"});
        settings::add({"system.clocks", "Full speed clocks",
                       "On: CPU 444 MHz, GPU 222 MHz. Off: as the system or PSVshell sets them.",
                       [] { return g_set_clocks.load(); },
                       [](bool on) {
                           g_set_clocks.store(on);
                           apply_clocks();
                       }});
        settings::add({"system.cross_confirms", "Cross confirms",
                       "Off: circle confirms, as on a Japanese PSP. Applies at the next start.",
                       [] { return g_cross_confirms_next.load(); }, [](bool on) { g_cross_confirms_next.store(on); }});
        settings::load(std::string(kDataDir) + "/vita_settings.ini");
        if (!fs::exists(std::string(kDataDir) + "/vita_settings.ini", ec)) settings::save();
        // settings.ini is the desktop builds' file (key bindings, the window);
        // earlier Vita builds wrote one with those defaults when a built-in
        // cheat was switched. The cheats it names move over, and it goes.
        const std::string desktop = std::string(kDataDir) + "/settings.ini";
        if (fs::exists(desktop, ec)) {
            std::ifstream in(desktop);
            for (std::string line; std::getline(in, line);) {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                if (line.rfind("cheats.builtin=", 0) == 0 && line.size() > 15u && settings::text("cheats.builtin").empty())
                    settings::set_text("cheats.builtin", line.substr(15));
            }
            in.close();
            std::cout << "[settings] " << desktop << (std::remove(desktop.c_str()) == 0 ? " removed" : " could not be removed")
                      << " (the desktop builds' file; this build does not use it)" << std::endl;
        }
    }
    apply_clocks();
    std::cout << "CPU " << scePowerGetArmClockFrequency() << " MHz, bus " << scePowerGetBusClockFrequency()
              << " MHz, GPU " << scePowerGetGpuClockFrequency() << " MHz"
              << (g_set_clocks.load() ? " (set by the game)" : " (left as they were: \"Full speed clocks\" off)") << std::endl;

    const std::string disc = find_disc_image();
    const std::string eboot = std::string(kDataDir) + "/EBOOT.ELF";
    if (!fs::is_regular_file(eboot, ec) || disc.empty()) {
        if (!fs::is_regular_file(eboot, ec))
            std::cout << "Missing " << eboot << ": copy the EBOOT.ELF you decrypted with pspdecrypt there." << std::endl;
        if (disc.empty())
            std::cout << "No " << kDiscId << " disc image in " << kIsoDir << "/ (or " << kDataDir << "/disc.iso)." << std::endl;
        set_status("Missing files - see below");
        g_stopped = true;
    flush_log();
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    std::cout << "Disc image: " << disc << std::endl;

    // PortableKit reads its locations from the environment (D012_*).
    setenv("D012_GAME_DIR", kDataDir, 1);
    setenv("D012_DISC_IMAGE", disc.c_str(), 1);
    setenv("D012_DATA_DIR", kDataDir, 1);
    setenv("D012_MEMORY_STICK_DIR", kMemoryStick, 1);
    setenv("D012_PERF", "1", 1);
    // The safety net for jumps the analysis missed (they are logged).
    {
        // The checked cheat file packed with the program replaces the one on
        // the card once (the old one kept as .bak); toggles save to the card's.
        // Copied by hand: std::filesystem::copy_file left an empty file here.
        const fs::path dir = fs::path(kDataDir) / "cheats", mine = dir / "ULUS10566.ini", mark = dir / ".checked-2";
        std::ifstream packed("app0:cheats/ULUS10566.ini", std::ios::binary);
        if (packed && !fs::exists(mark, ec)) {
            const std::string text((std::istreambuf_iterator<char>(packed)), std::istreambuf_iterator<char>());
            fs::create_directories(dir, ec);
            if (fs::exists(mine, ec) && fs::file_size(mine, ec) > 0u && !fs::exists(dir / "ULUS10566.ini.bak", ec))
                fs::rename(mine, dir / "ULUS10566.ini.bak", ec);
            std::ofstream out(mine.string(), std::ios::binary | std::ios::trunc);
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
            out.close();
            if (out && !text.empty()) std::ofstream(mark.string()) << "2\n";
            std::cout << "[cheats] installed the packed cheat file (" << text.size() << " bytes)" << std::endl;
        }
    }
    setenv("D012_CHEATS_DIR", (std::string(kDataDir) + "/cheats").c_str(), 1);
    setenv("D012_INTERPRETER", "1", 1);
    // Where the cheats' pointers lead, logged when it changes (for the stages
    // where cheats do nothing).
    setenv("D012_EXPLAIN_CHEATS", "1", 1);
    // Diagnostic switches from ux0:data/D012/env.txt, one NAME=VALUE a line
    // (# starts a comment): TRACE_MPEG=1, THREAD_TRACE=1 and the like, with
    // or without the D012_ prefix (added unless the name has it or starts
    // with PSPRECOMP_). Read before the game starts: the switches are read
    // once.
    {
        std::ifstream env_file(std::string(kDataDir) + "/env.txt");
        for (std::string line; std::getline(env_file, line);) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const std::size_t equals = line.find('=');
            if (line.empty() || line[0] == '#' || equals == std::string::npos || equals == 0u) continue;
            std::string name = line.substr(0u, equals);
            if (name.rfind("D012_", 0u) != 0u && name.rfind("PSPRECOMP_", 0u) != 0u) name = "D012_" + name;
            setenv(name.c_str(), line.substr(equals + 1u).c_str(), 1);
            std::cout << "[env] " << name << "=" << line.substr(equals + 1u) << " (env.txt)" << std::endl;
        }
    }
    // The benchmark switches, from the environment env.txt just set.
    portablekit::bench::load_from_env();
    // The overlay modules every session needs, loaded in the background from
    // now on (after env.txt, which can turn it off).
    portablekit::preload_overlay_modules();
    // The port's start-up code (d012_portable.cpp) runs before main() and,
    // not seeing D012_INTERPRETER yet, had already turned the interpreter off.
    unsetenv("PSPRECOMP_NO_INTERPRETER");
    // Circle enters and cross cancels, as on a Japanese or Asian PSP, unless
    // the Settings page's "Cross confirms" is on (read at start: the game
    // takes its confirm button once).
    g_cross_confirms = g_cross_confirms_next.load();
    setenv("D012_CONFIRM_BUTTON", g_cross_confirms ? "1" : "0", 1);
    // Fast loading runs the game's clock ahead while it reads in silence; with
    // no sound out, all play is silence, so animations sped up as the game
    // read (the charge into a battle gate ended before the battle loaded).
    setenv("D012_FAST_LOADING", "0", 1);
    setenv("D012_HITCH_TRACE", "1", 1);
    setenv("D012_HOT_TRACE", "1", 1);
    setenv("PSPRECOMP_HLE_TIMES", "1", 1);
    // The game code masks addresses into RAM with no check (PSPRECOMP_UNCHECKED_MEMORY).
    setenv("PSPRECOMP_VRAM_IN_RAM", "1", 1);
    setenv("PSPRECOMP_INTERPRETER_VERBOSE", "1", 1);

    set_status("Running the game");
    char program[] = "D012Native";
    char *args[] = {program, nullptr};
    int code = 1;
    try {
        code = portablekit_host_main(1, args);
    } catch (const std::exception &e) {
        log_line(std::string("Stopped by an error: ") + e.what());
    }
    log_line("Heap in use at the end: " + std::to_string(mallinfo().uordblks >> 20) + " MiB, peak " +
             std::to_string(mallinfo().arena >> 20) + " MiB of " +
             std::to_string(_newlib_heap_size_user >> 20) + " (" + portablekit_heap_line() + ")");
    set_status("The game stopped (code " + std::to_string(code) + ") - the log below says why");
    g_stopped = true;
    flush_log();
    for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
}

#endif // __vita__
