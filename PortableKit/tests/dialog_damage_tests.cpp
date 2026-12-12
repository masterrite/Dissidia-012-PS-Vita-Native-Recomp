// Graphics test 170: a model of the Vita dialogs' redraw where they changed
// (platform/vita_platform.cpp: Damage, present_dialog, draw_dialog's
// restore), which builds for the Vita only. Random drawing over 20,000
// redraws, a new background now and then and other screens presented in
// between, two screen buffers shown in turn: after each, the canvas and the
// buffer shown must be the background plus that redraw's drawing. Sending
// only this redraw's spans, or not putting the background back, fails
// nearly every redraw. Build: g++ -O2 -std=c++20 dialog_damage_tests.cpp
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
constexpr int kScreenW = 96, kScreenH = 54, kPitch = 96;
struct Damage {
    std::array<std::int16_t, kScreenH> x0{}, x1{};
    Damage() { clear(); }
    void clear() { x0.fill(kScreenW); x1.fill(-1); }
    void add(int x, int y, int w, int h) {
        const int left = std::max(x, 0), right = std::min(x + w, kScreenW) - 1;
        if (left > right) return;
        for (int row = std::max(y, 0); row < std::min(y + h, kScreenH); ++row) {
            x0[row] = std::min<int>(x0[row], left); x1[row] = std::max<int>(x1[row], right);
        }
    }
    void add(const Damage &o) { for (int r = 0; r < kScreenH; ++r) { x0[r] = std::min(x0[r], o.x0[r]); x1[r] = std::max(x1[r], o.x1[r]); } }
};
Damage now_, prev_, before_;
int valid = 0;
std::vector<std::uint32_t> background(kScreenW * kScreenH), canvas(kScreenW * kScreenH), buffers[2] = {std::vector<std::uint32_t>(kScreenW * kScreenH), std::vector<std::uint32_t>(kScreenW * kScreenH)};
int back = 0;
void fill(int x, int y, int w, int h, std::uint32_t c) {
    now_.add(x, y, w, h);
    for (int py = std::max(y, 0); py < std::min(y + h, kScreenH); ++py) for (int px = std::max(x, 0); px < std::min(x + w, kScreenW); ++px) canvas[py * kPitch + px] = c;
}
void present_other() { buffers[back].assign(kScreenW * kScreenH, 0xDEAD); back ^= 1; valid = 0; }
void present_dialog() {
    auto &to = buffers[back];
    if (valid < 2) { to = canvas; ++valid; }
    else { Damage both = now_; both.add(before_);
        for (int r = 0; r < kScreenH; ++r) for (int x = both.x0[r]; x <= both.x1[r]; ++x) to[r * kPitch + x] = canvas[r * kPitch + x]; }
    back ^= 1; before_ = prev_; prev_ = now_;
}
int main() {
    std::mt19937 rng(170);
    long frames = 0, bad = 0;
    std::vector<std::uint32_t> expect;
    for (int trial = 0; trial < 20000; ++trial) {
        const bool fresh = trial == 0 || rng() % 37 == 0;
        if (fresh) { for (auto &p : background) p = rng(); valid = 0; }
        if (rng() % 53 == 0) present_other();
        // the redraw
        if (valid < 2) { canvas = background; }
        else for (int r = 0; r < kScreenH; ++r) for (int x = prev_.x0[r]; x <= prev_.x1[r]; ++x) canvas[r * kPitch + x] = background[r * kScreenW + x];
        now_.clear();
        expect = background;
        const int shapes = rng() % 6;
        for (int s = 0; s < shapes; ++s) {
            const int x = int(rng() % 110) - 7, y = int(rng() % 64) - 5, w = rng() % 40, h = rng() % 20; const std::uint32_t c = rng();
            fill(x, y, w, h, c);
            for (int py = std::max(y, 0); py < std::min(y + h, kScreenH); ++py) for (int px = std::max(x, 0); px < std::min(x + w, kScreenW); ++px) expect[py * kPitch + px] = c;
        }
        present_dialog();
        ++frames;
        const auto &shown = buffers[back ^ 1];
        if (canvas != expect || shown != expect) ++bad;
    }
    std::printf("%ld redraws: %ld where the canvas or the shown buffer was not background plus that redraw's drawing\n", frames, bad);
    return bad != 0;
}
