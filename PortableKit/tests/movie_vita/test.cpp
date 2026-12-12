#include "movie/avc_decoder.hpp"
#include "movie/avc_sps.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>
namespace portablekit { const char *env(const char *name) { return std::getenv(name); } }
extern int g_term_calls, g_max_live;
using namespace portablekit::movie;
std::vector<std::vector<uint8_t>> access_units(const std::vector<uint8_t> &d) {
  std::vector<std::vector<uint8_t>> out; std::vector<uint8_t> cur;
  for_each_nal(d, [&](uint8_t t, std::span<const uint8_t> nal) {
    cur.insert(cur.end(), {0, 0, 1}); cur.insert(cur.end(), nal.begin(), nal.end());
    if (t == 1 || t == 5) { out.push_back(cur); cur.clear(); } });
  return out; }
int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
void check_picture(const Picture &p, unsigned w, unsigned h, unsigned left, unsigned top, unsigned f) {
  CHECK(p.width == w && p.height == h);
  CHECK(p.y.size() == w * h && p.cb.size() == ((w + 1) / 2) * ((h + 1) / 2) && p.cr.size() == p.cb.size());
  bool ok = true;
  for (unsigned r = 0; r < h && ok; ++r) for (unsigned x = 0; x < w; ++x) ok &= p.y[r * w + x] == (uint8_t)(x + left + 3 * (r + top) + f);
  const unsigned cw = (w + 1) / 2;
  for (unsigned r = 0; r < (h + 1) / 2 && ok; ++r) for (unsigned x = 0; x < cw; ++x) {
    ok &= p.cb[r * cw + x] == (uint8_t)(5 * (x + left / 2) + r + top / 2 + f);
    ok &= p.cr[r * cw + x] == (uint8_t)(x + left / 2 + 7 * (r + top / 2) + f); }
  CHECK(ok);
}
unsigned play(AvcDecoder &d, const std::vector<std::vector<uint8_t>> &aus, unsigned w, unsigned h, unsigned left, unsigned top, unsigned first) {
  unsigned n = 0; Picture p;
  for (auto &au : aus) if (d.decode(au, p)) check_picture(p, w, h, left, top, first + n++);
  while (d.drain(p)) check_picture(p, w, h, left, top, first + n++);
  return n; }
std::vector<uint8_t> load(const char *f) { std::ifstream in(f, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }
int main() {
  struct Case { const char *file; unsigned w, h, left, top; } cases[] = {
    {"main480x272.264", 480, 272, 0, 0}, {"high478x270.264", 478, 270, 0, 0},
    {"inter480x272.264", 480, 272, 0, 0}, {"base720x480.264", 720, 480, 0, 0}};
  for (auto &c : cases) {
    auto aus = access_units(load(c.file)); AvcDecoder d; CHECK(d.open());
    unsigned n = play(d, aus, c.w, c.h, c.left, c.top, 0);
    std::printf("%-18s %zu units -> %u pictures\n", c.file, aus.size(), n); CHECK(n == aus.size()); d.close();
  }
  // Seek: reset mid-stream, the next unit carries no SPS.
  { auto aus = access_units(load("main480x272.264")); AvcDecoder d; d.open(); Picture p; unsigned n = 0;
    for (size_t i = 0; i < aus.size(); ++i) { if (i == 5) d.reset(); if (d.decode(aus[i], p)) ++n; }
    CHECK(n > 0); std::printf("after reset: %u pictures before drain\n", n); }
  // Size change in one decoder: 480x272 then 720x480 (the library is set up again).
  { AvcDecoder d; d.open(); int t0 = g_term_calls;
    unsigned a = play(d, access_units(load("main480x272.264")), 480, 272, 0, 0, 0);
    d.reset();  // after a drain, as at the end of a movie
    unsigned b = play(d, access_units(load("base720x480.264")), 720, 480, 0, 0, 0);
    std::printf("size change: %u then %u pictures, library set up again: %s\n", a, b, g_term_calls > t0 ? "yes" : "no"); }
  // Two decoders at once: the second gets nothing, nothing crashes.
  { auto aus = access_units(load("main480x272.264")); AvcDecoder d1, d2; d1.open(); d2.open(); Picture p;
    for (int i = 0; i < 4; ++i) d1.decode(aus[i], p);
    bool any = false; for (int i = 0; i < 4; ++i) any |= d2.decode(aus[i], p);
    CHECK(!any); CHECK(g_max_live == 1); std::printf("second decoder while one is live: %s\n", any ? "pictures" : "none (as designed)"); }
  // RGBA straight from the decoder: same pictures, cropped the same way.
  for (auto &c : cases) {
    auto aus = access_units(load(c.file)); AvcDecoder d; d.open(); d.set_output_rgba(true); Picture p; unsigned n = 0;
    bool ok = true;
    const auto check = [&](unsigned f) {
      ok &= p.width == c.w && p.height == c.h && p.rgba.size() == c.w * c.h && p.y.empty();
      for (unsigned r = 0; r < p.height && ok; ++r) for (unsigned x = 0; x < p.width; ++x)
        ok &= p.rgba[r * p.width + x] == (uint32_t)((x + c.left + 3 * (r + c.top) + f) * 2654435761u);
    };
    for (auto &au : aus) if (d.decode(au, p)) check(n++);
    unsigned drains = 0; while (d.drain(p)) { check(n++); if (++drains > 100) break; }
    CHECK(ok); CHECK(n == aus.size()); CHECK(drains < 100);
    std::printf("RGBA %-18s %u pictures, %u from the drain\n", c.file, n, drains);
  }
  std::printf(fails ? "%d FAILED\n" : "all checks passed\n", fails); return fails != 0;
}
