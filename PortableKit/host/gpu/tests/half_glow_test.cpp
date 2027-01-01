// The renderer itself over a small software GXM: frames of made-up draws with "Half-size glow" off and on, compared.
// Checks the layer's order, depth, blending and where it is laid down; not the hardware. See half_glow_test.sh.
//   half_glow_test FRAMES SEED SAMPLES (2 or 4: with 2x or 4x multisampling)
#include "gpu/gxm_renderer.hpp"
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "psprecomp/guest_memory.hpp"

#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/shacccg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <array>
#include <map>
#include <random>
#include <string>
#include <vector>

// ---- What the renderer needs of the rest of the program ----
namespace portablekit {
namespace screen_text { void compose(void *, unsigned, unsigned, unsigned) {} }
std::uint32_t overlay_generation() { return 1u; }
const char *env(const char *) { return nullptr; }
namespace perf { bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; } std::uint64_t split_ticks() noexcept { return 0u; } void add_split(Split, std::uint64_t) noexcept {} }
namespace vita {
bool dialog_is_open() { return false; }
bool dialog_covers_game() { return false; }
void show_game_picture(bool) {}
bool game_picture_shown() { return false; }
void set_status(const std::string &) {}
}
}

// ---- The software GXM ----
namespace {
std::uint64_t g_clock = 1000u, g_scene_cost = 0u, g_shaded = 0u, g_errors = 0u, g_scenes = 0u;
bool g_mixed = false, g_late = false, g_replay = false;
void fault(const char *what) { if (++g_errors < 20u) std::printf("GXM misuse: %s\n", what); }

struct Program { bool vertex{}; std::map<std::string, int> defines; bool shadow{}, revenge{}, sepia{}, deep{}; std::string source; };  // kShadowSource, kExRevengeSource, kSepiaSource, kLayerDepthSource
// A vertex program: the renderer's plain one (its vertices are V) or one of its GPU vertex programs, of which this knows the
// skinning, the transform, the texture's place and the colour (no lights, no fog).
struct VertexProgram { const Program *program{}; std::vector<SceGxmVertexAttribute> attributes; unsigned stride{}; bool plain{}; };
struct Named { const char *name; unsigned at, floats; };  // uniforms: their place in the buffer
constexpr Named kVertexUniforms[] = {{"uClip", 0, 16}, {"uScale", 16, 4}, {"uUv", 20, 4}, {"uColor", 24, 4}, {"uBones", 28, 96}, {"uWorld", 124, 12},
                                     {"uMaterial", 136, 20}, {"uLight", 156, 112}, {"uFog", 268, 8}, {"uEnv", 276, 8}};
constexpr unsigned kVertexFloats = 284u;
constexpr const char *kAttributes[] = {"aPosition", "aNormal", "aTexcoord", "aColor", "aWeights0", "aWeights1", "aExtra"};
struct Surface { int w{}, h{}, stride{}; std::uint8_t *data{}; bool down{}; };
struct DepthInfo { bool tiled{}; int stride{}; std::uint32_t *data{}; };
struct TextureInfo { const std::uint8_t *data{}; int w{}, h{}, stride{}; bool opaque{}, tiled{}, paletted{}; const std::uint8_t *palette{}; bool half{}; };  // half: U1U5U5U5_ABGR
struct Target { int w{}, h{}; int mode{}; };
struct Fragment { const Program *program{}; SceGxmBlendInfo blend{}; bool blended{}; int mode{}; };
std::vector<Surface> g_surfaces(1);
std::vector<DepthInfo> g_depths(1);
std::vector<TextureInfo> g_textures(1);

struct Uniforms { float alpha{}, fog[4]{}, blend[4]{}, cell[20]{}; };
struct Context {
    bool open{};
    const Target *target{};
    Surface color;
    DepthInfo depth;
    bool has_depth{}, load{}, store{};
    int sx{1}, sy{1}, sw{}, sh{};  // samples a pixel, across and down (2x: two, one above the other)
    std::vector<std::uint8_t> samples;
    std::vector<float> z;
    std::vector<std::uint8_t> stencil;  // as z
    const Fragment *fragment{};
    Uniforms *uniforms{};
    SceGxmTexture texture{}, second{};
    const VertexProgram *vertex{};
    const float *vertex_uniforms{};
    int func{}, write{}, cull{};
    unsigned clip[4]{};
    float vp[6]{};
    const std::uint8_t *stream{};
} g;
struct Stencil { SceGxmStencilFunc func{SCE_GXM_STENCIL_FUNC_ALWAYS}; SceGxmStencilOp fail{}, depth_fail{}, pass{}; unsigned ref{}, compare{}, write{}; };
Stencil g_stencil;
// The GPU reads a draw's vertices and indices after the scene is handed over, so a draw is carried out at the scene's end.
struct Queued {
    const Fragment *fragment; Uniforms *uniforms; SceGxmTexture texture, second;
    const VertexProgram *vertex; const float *vertex_uniforms; bool strip;
    int func, write, cull;
    unsigned clip[4];
    const std::uint8_t *stream; const std::uint16_t *index; unsigned count;
    Stencil stencil;
};
std::vector<Queued> g_queue;
std::uint32_t *depth_word(const DepthInfo &d, int x, int y) {
    if (!d.tiled) return d.data + static_cast<std::size_t>(y) * d.stride + x;
    constexpr int t = 32;
    const int across = d.stride / t;
    return d.data + (static_cast<std::size_t>(y / t) * across + x / t) * t * t + (y % t) * t + x % t;
}
bool passes(int func, float a, float b) {
    switch (func) {
    case SCE_GXM_DEPTH_FUNC_NEVER: return false;
    case SCE_GXM_DEPTH_FUNC_LESS: return a < b;
    case SCE_GXM_DEPTH_FUNC_EQUAL: return a == b;
    case SCE_GXM_DEPTH_FUNC_LESS_EQUAL: return a <= b;
    case SCE_GXM_DEPTH_FUNC_GREATER: return a > b;
    case SCE_GXM_DEPTH_FUNC_NOT_EQUAL: return a != b;
    case SCE_GXM_DEPTH_FUNC_GREATER_EQUAL: return a >= b;
    default: return true;
    }
}
bool stencil_passes(const Stencil &t, unsigned held) {
    const unsigned a = t.ref & t.compare, b = held & t.compare;
    switch (t.func) {
    case SCE_GXM_STENCIL_FUNC_NEVER: return false;
    case SCE_GXM_STENCIL_FUNC_LESS: return a < b;
    case SCE_GXM_STENCIL_FUNC_EQUAL: return a == b;
    case SCE_GXM_STENCIL_FUNC_LESS_EQUAL: return a <= b;
    case SCE_GXM_STENCIL_FUNC_GREATER: return a > b;
    case SCE_GXM_STENCIL_FUNC_NOT_EQUAL: return a != b;
    case SCE_GXM_STENCIL_FUNC_GREATER_EQUAL: return a >= b;
    default: return true;
    }
}
void stencil_do(const Stencil &t, SceGxmStencilOp op, std::uint8_t &held) {
    unsigned v = held;
    switch (op) {
    case SCE_GXM_STENCIL_OP_KEEP: return;
    case SCE_GXM_STENCIL_OP_ZERO: v = 0u; break;
    case SCE_GXM_STENCIL_OP_REPLACE: v = t.ref; break;
    case SCE_GXM_STENCIL_OP_INVERT: v = ~v; break;
    default: fault("a stencil operation the test does not know");
    }
    held = static_cast<std::uint8_t>((held & ~t.write) | (v & t.write));
}
struct Rgba { float c[4]; };
Rgba fetch(const SceGxmTexture &t, float u, float v) {
    std::uint32_t words[4];
    std::memcpy(words, &t, 16u);
    const TextureInfo &i = g_textures.at(words[0]);
    const auto at = [&](int x, int y) {
        x = words[2] == SCE_GXM_TEXTURE_ADDR_REPEAT + 1u ? ((x % i.w) + i.w) % i.w : std::clamp(x, 0, i.w - 1);
        y = words[3] == SCE_GXM_TEXTURE_ADDR_REPEAT + 1u ? ((y % i.h) + i.h) % i.h : std::clamp(y, 0, i.h - 1);
        if (i.paletted) {
            const std::uint8_t *p = i.palette + i.data[static_cast<std::size_t>(y) * i.stride + x] * 4u;
            return Rgba{{p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f}};
        }
        if (i.half) {
            std::uint16_t v;
            std::memcpy(&v, i.data + static_cast<std::size_t>(y) * i.stride + x * 2, 2u);
            return Rgba{{(v & 31u) / 31.f, (v >> 5u & 31u) / 31.f, (v >> 10u & 31u) / 31.f, (v >> 15u) != 0u ? 1.f : 0.f}};
        }
        const std::size_t tiled = (static_cast<std::size_t>(y / 32) * ((i.w + 31) / 32) + x / 32) * 1024u + (y % 32) * 32 + x % 32;
        const std::uint8_t *p = i.tiled ? i.data + tiled * 4u : i.data + static_cast<std::size_t>(y) * i.stride + x * 4;
        return Rgba{{p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, i.opaque ? 1.f : p[3] / 255.f}};
    };
    const float x = u * i.w, y = v * i.h;
    if (words[1] != SCE_GXM_TEXTURE_FILTER_LINEAR) return at(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
    const float fx = x - 0.5f, fy = y - 0.5f;
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    const float ax = fx - ix, ay = fy - iy;
    const Rgba a = at(ix, iy), b = at(ix + 1, iy), c = at(ix, iy + 1), d = at(ix + 1, iy + 1);
    Rgba r;
    for (int k = 0; k < 4; ++k) r.c[k] = (a.c[k] * (1 - ax) + b.c[k] * ax) * (1 - ay) + (c.c[k] * (1 - ax) + d.c[k] * ax) * ay;
    return r;
}
float factor(int f, const float *s, const float *d, int k) {
    switch (f) {
    case SCE_GXM_BLEND_FACTOR_ZERO: return 0;
    case SCE_GXM_BLEND_FACTOR_ONE: return 1;
    case SCE_GXM_BLEND_FACTOR_SRC_COLOR: return s[k];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return 1 - s[k];
    case SCE_GXM_BLEND_FACTOR_SRC_ALPHA: return s[3];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case SCE_GXM_BLEND_FACTOR_DST_COLOR: return d[k];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return 1 - d[k];
    case SCE_GXM_BLEND_FACTOR_DST_ALPHA: return d[3];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    default: return 1;
    }
}
struct V { float x, y, z, w, u, v; std::uint32_t color, extra; };
void triangle(const V &a, const V &b, const V &c) {
    const Program &p = *g.fragment->program;
    const auto define = [&](const char *n) { const auto f = p.defines.find(n); return f == p.defines.end() ? 0 : f->second; };
    const int is_alpha_const = define("ALPHA_CONST"), is_alpha_function = define("ALPHA_FUNCTION"), is_double_alpha = define("DOUBLE_ALPHA"), is_fog = define("FOG"), is_function = define("FUNCTION"), is_rgb_only = define("RGB_ONLY"), is_specular = define("SPECULAR"), is_src_premul = define("SRC_PREMUL"), is_textured = define("TEXTURED");
    const int sx = g.sx, sy = g.sy;
    double X[3], Y[3], Z[3];  // (a triangle cut behind the eye has corners far out)
    const V *v[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i) {
        if (!(v[i]->w > 0)) return;
        const double w = v[i]->w;
        X[i] = (g.vp[0] + g.vp[1] * v[i]->x / w) * sx;
        Y[i] = (g.vp[2] + g.vp[3] * v[i]->y / w) * sy;
        Z[i] = g.vp[4] + g.vp[5] * v[i]->z / w;
    }
    const double area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area == 0) return;
    if (g.cull != SCE_GXM_CULL_NONE && (area > 0) == (g.cull == SCE_GXM_CULL_CW)) return;
    const auto whole = [](double v) { return static_cast<int>(std::clamp(v, -1e6, 1e6)); };
    const int x0 = std::max(static_cast<int>(g.clip[0]), whole(std::floor(std::min({X[0], X[1], X[2]}) / sx)));
    const int x1 = std::min({static_cast<int>(g.clip[2]), g.target->w - 1, whole(std::max({X[0], X[1], X[2]}) / sx)});
    const int y0 = std::max(static_cast<int>(g.clip[1]), whole(std::floor(std::min({Y[0], Y[1], Y[2]}) / sy)));
    const int y1 = std::min({static_cast<int>(g.clip[3]), g.target->h - 1, whole(std::max({Y[0], Y[1], Y[2]}) / sy)});
    const auto edge = [&](int i, int j, double x, double y) { return ((X[j] - X[i]) * (y - Y[i]) - (Y[j] - Y[i]) * (x - X[i])) / area; };
    const auto top_left = [&](int i, int j) {  // so that a shared edge is drawn once
        const double dx = (X[j] - X[i]) * (area > 0 ? 1 : -1), dy = (Y[j] - Y[i]) * (area > 0 ? 1 : -1);
        return dy < 0 || (dy == 0 && dx > 0);
    };
    const bool tl[3] = {top_left(1, 2), top_left(2, 0), top_left(0, 1)};
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            bool shaded = false;
            float src[4]{}, own_z = -1.f;
            for (int s = 0; s < sx * sy; ++s) {
                const int px = x * sx + s % sx, py = y * sy + s / sx;
                const float fx = px + 0.5f, fy = py + 0.5f;
                const double e[3] = {edge(1, 2, fx, fy), edge(2, 0, fx, fy), edge(0, 1, fx, fy)};
                if (e[0] < 0 || e[1] < 0 || e[2] < 0) continue;
                if ((e[0] == 0 && !tl[0]) || (e[1] == 0 && !tl[1]) || (e[2] == 0 && !tl[2])) continue;
                float z = static_cast<float>(std::clamp(e[0] * Z[0] + e[1] * Z[1] + e[2] * Z[2], 0.0, 1.0));
                const std::size_t at = static_cast<std::size_t>(py) * g.sw + px;
                if (!stencil_passes(g_stencil, g.stencil[at])) {
                    stencil_do(g_stencil, g_stencil.fail, g.stencil[at]);
                    continue;
                }
                if (!passes(g.func, std::round(z * 16777215.f), std::round(g.z[at] * 16777215.f))) {
                    stencil_do(g_stencil, g_stencil.depth_fail, g.stencil[at]);
                    continue;
                }
                stencil_do(g_stencil, g_stencil.pass, g.stencil[at]);
                if (!shaded) {
                    shaded = true;
                    ++g_shaded;
                    const float cx = (x + 0.5f) * sx, cy = (y + 0.5f) * sy;
                    const double q[3] = {edge(1, 2, cx, cy), edge(2, 0, cx, cy), edge(0, 1, cx, cy)};
                    const auto mix = [&](auto get) { return q[0] * get(a) + q[1] * get(b) + q[2] * get(c); };
                    const float u = mix([](const V &t) { return t.u; }), w = mix([](const V &t) { return t.v; });
                    for (int k = 0; k < 4; ++k)
                        src[k] = static_cast<float>(std::clamp<double>(mix([k](const V &t) { return ((t.color >> (8 * k)) & 255u) / 255.f; }), 0.0, 1.0));
                    if (is_textured) {
                        Rgba t = fetch(g.texture, u, w);
                        if (is_rgb_only) t.c[3] = 1;
                        if (is_function == 0) for (int k = 0; k < 4; ++k) src[k] *= t.c[k];
                        else if (is_function == 3) {
                            for (int k = 0; k < 3; ++k) src[k] = t.c[k];
                            if (!is_rgb_only) src[3] = t.c[3];
                        } else fault("a texture function the test does not draw");
                    }
                    if (p.deep) {
                        if (g.func != SCE_GXM_DEPTH_FUNC_ALWAYS || !g.write) fault("a program with a depth of its own, tested or not written");
                        float d[4];
                        for (int i = 0; i < 4; ++i) {
                            const Rgba bytes = fetch(g.texture, u + (i % 2 * 2 - 1) * 0.000260417f, w + (i / 2 * 2 - 1) * 0.000459559f);
                            d[i] = bytes.c[0] * 0.0000151991844f + bytes.c[1] * 0.00389099121f + bytes.c[2] * 0.99609381f;
                        }
                        std::sort(d, d + 4);
                        own_z = d[2];
                        src[0] = src[1] = src[2] = 0;
                        src[3] = 1;
                    }
                    if (p.revenge) {  // kExRevengeSource
                        const Rgba c = fetch(g.texture, u, w);
                        src[0] = src[1] = src[2] = std::clamp((1.f - std::min(c.c[0] + c.c[1] + c.c[2], 1.f)) * 1.506f, 0.f, 1.f);
                        src[3] = 1;
                    }
                    if (p.sepia) {  // kSepiaSource
                        const Rgba c = fetch(g.texture, u, w);
                        const float *k = g.uniforms->cell;
                        const float grey = std::clamp(c.c[0] * k[0] + c.c[1] * k[1] + c.c[2] * k[2] - k[3], 0.f, 1.f);
                        for (int i = 0; i < 3; ++i) src[i] = c.c[i] + (std::clamp(grey + k[4 + i], 0.f, 1.f) - c.c[i]) * k[7];
                        src[3] = 1;
                    }
                    if (p.shadow) {  // kShadowSource
                        const float *k = g.uniforms->cell;
                        const Rgba bytes = fetch(g.texture, u, w);
                        const float q4[4] = {u, w, bytes.c[0] * 0.0000151991844f + bytes.c[1] * 0.00389099121f + bytes.c[2] * 0.99609381f, 1.f};
                        const auto dot = [&](int r) { return k[r * 4] * q4[0] + k[r * 4 + 1] * q4[1] + k[r * 4 + 2] * q4[2] + k[r * 4 + 3] * q4[3]; };
                        const float whole = 1.f / dot(3), ax = dot(0) * whole, ay = dot(1) * whole, high = dot(2) * whole;
                        const bool inside = std::max(std::fabs(ax - 0.5f), std::fabs(ay - 0.5f)) <= 0.49f && high <= 1.f;
                        const float grey = inside ? fetch(g.second, ax * k[16] + k[18], ay * k[17] + k[19]).c[0] * std::clamp(high * 5.f, 0.f, 1.f) : 0.f;
                        src[0] = src[1] = src[2] = grey;
                        src[3] = 1;
                    }
                    if ((is_fog || is_specular || is_alpha_function) && !g_replay) fault("a program the test does not draw");
                    if (is_alpha_function >= 2) {
                        const float a = src[3], r = g.uniforms->alpha;
                        const bool kept = is_alpha_function == 2 ? std::fabs(a - r) < 0.002f : is_alpha_function == 3 ? std::fabs(a - r) >= 0.002f
                                        : is_alpha_function == 4 ? a < r : is_alpha_function == 5 ? a <= r : is_alpha_function == 6 ? a > r : a >= r;
                        if (!kept) break;
                    }
                    if (is_double_alpha) src[3] = std::min(src[3] * 2, 1.f);
                    const float *k = g.uniforms != nullptr ? g.uniforms->blend : nullptr;
                    const int pre = is_src_premul;
                    if ((pre == 1 || is_alpha_const) && k == nullptr) fault("no uniforms");
                    for (int i = 0; i < 3; ++i)
                        src[i] *= pre == 1 ? k[i] : pre == 2 ? src[3] : pre == 3 ? 1 - src[3] : pre == 4 ? 0 : 1;
                    if (is_alpha_const) src[3] = k[3];
                }
                std::uint8_t *out = &g.samples[at * 4];
                const SceGxmBlendInfo &bl = g.fragment->blend;
                float dst[4], made[4];
                for (int k = 0; k < 4; ++k) dst[k] = out[k] / 255.f;
                for (int k = 0; k < 4; ++k) {
                    const int func = k < 3 ? bl.colorFunc : bl.alphaFunc;
                    const float s1 = src[k] * factor(k < 3 ? bl.colorSrc : bl.alphaSrc, src, dst, k);
                    const float d1 = dst[k] * factor(k < 3 ? bl.colorDst : bl.alphaDst, src, dst, k);
                    made[k] = func == SCE_GXM_BLEND_FUNC_MAX ? std::max(src[k], dst[k]) : func == SCE_GXM_BLEND_FUNC_NONE ? src[k] : func == SCE_GXM_BLEND_FUNC_ADD ? s1 + d1
                            : func == SCE_GXM_BLEND_FUNC_SUBTRACT ? s1 - d1 : func == SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT ? d1 - s1 : 0;
                    const int bit = k == 0 ? SCE_GXM_COLOR_MASK_R : k == 1 ? SCE_GXM_COLOR_MASK_G : k == 2 ? SCE_GXM_COLOR_MASK_B : SCE_GXM_COLOR_MASK_A;
                    if (bl.colorMask & bit) out[k] = static_cast<std::uint8_t>(std::lround(std::clamp(made[k], 0.f, 1.f) * 255.f));
                }
                if (g.write) g.z[at] = own_z >= 0.f ? own_z : z;
            }
        }
    }
}
// A GPU vertex program on one vertex.
V run_vertex(const VertexProgram &p, const float *u, const std::uint8_t *at) {
    float in[7][4]{};
    bool has[7]{};
    for (const SceGxmVertexAttribute &a : p.attributes) {
        has[a.regIndex] = true;
        for (unsigned i = 0; i < a.componentCount; ++i) {
            const std::uint8_t *const from = at + a.offset;
            float &to = in[a.regIndex][i];
            std::int16_t half;
            std::uint16_t word;
            switch (a.format) {
            case SCE_GXM_ATTRIBUTE_FORMAT_S8: to = static_cast<std::int8_t>(from[i]); break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U8: to = from[i]; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U8N: to = from[i] / 255.f; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_S16: std::memcpy(&half, from + 2u * i, 2u), to = half; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U16: std::memcpy(&word, from + 2u * i, 2u), to = word; break;
            default: std::memcpy(&to, from + 4u * i, 4u); break;
            }
        }
    }
    float x[4] = {in[0][0] * u[16], in[0][1] * u[16], in[0][2] * u[16], 1.f};
    if (has[4]) {
        unsigned bones = 0;
        for (const SceGxmVertexAttribute &a : p.attributes) bones += a.regIndex == 4 || a.regIndex == 5 ? a.componentCount : 0u;
        float q[3]{};
        for (unsigned b = 0; b < bones; ++b)
            for (int r = 0; r < 3; ++r) {
                const float *const m = u + 28 + b * 12 + r * 4;
                q[r] += in[4 + b / 4][b % 4] * u[19] * (m[0] * x[0] + m[1] * x[1] + m[2] * x[2] + m[3]);
            }
        std::copy(q, q + 3, x);
    }
    V v{};
    float *const out[4] = {&v.x, &v.y, &v.z, &v.w};
    for (int r = 0; r < 4; ++r) *out[r] = u[r * 4] * x[0] + u[r * 4 + 1] * x[1] + u[r * 4 + 2] * x[2] + u[r * 4 + 3];
    v.u = in[2][0] * u[18] * u[20] + u[22];
    v.v = in[2][1] * u[18] * u[21] + u[23];
    v.color = 0u;
    bool eight = false;
    for (const SceGxmVertexAttribute &a : p.attributes) eight |= a.regIndex == 3 && a.componentCount == 4u;
    for (int k = 0; k < 4; ++k)
        v.color |= static_cast<std::uint32_t>(std::lround(std::clamp(eight ? in[3][k] : has[3] ? 1.f : u[24 + k], 0.f, 1.f) * 255.f)) << (8 * k);
    v.extra = 0xFF000000u;
    return v;
}
// Triangles that reach behind the eye are cut there.
void whole_triangle(const V &a, const V &b, const V &c) {
    const V *in[3] = {&a, &b, &c};
    constexpr float kNear = 1e-3f;
    if (a.w > kNear && b.w > kNear && c.w > kNear) return triangle(a, b, c);
    V out[4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const V &p = *in[i], &q = *in[(i + 1) % 3];
        if (p.w > kNear) out[n++] = p;
        if ((p.w > kNear) != (q.w > kNear)) {
            const float t = (kNear - p.w) / (q.w - p.w);
            V &m = out[n++];
            m = p;
            m.x += t * (q.x - p.x), m.y += t * (q.y - p.y), m.z += t * (q.z - p.z), m.w = kNear * 1.0001f, m.u += t * (q.u - p.u), m.v += t * (q.v - p.v);
        }
    }
    for (int i = 2; i < n; ++i) triangle(out[0], out[i - 1], out[i]);
}
template <class T> T *object() { static std::vector<T *> all; all.push_back(new T); return all.back(); }
} // namespace

extern "C" {
static SceGxmDisplayQueueCallback *g_callback;
int sceGxmInitialize(const SceGxmInitializeParams *p) { g_callback = p->displayQueueCallback; return 0; }
int sceGxmCreateContext(const SceGxmContextParams *, SceGxmContext **c) { *c = reinterpret_cast<SceGxmContext *>(&g); return 0; }
int sceGxmMapMemory(void *, SceSize, SceGxmMemoryAttribFlags) { return 0; }
int sceGxmUnmapMemory(void *) { return 0; }
int sceGxmMapVertexUsseMemory(void *, SceSize, unsigned int *o) { *o = 0; return 0; }
int sceGxmMapFragmentUsseMemory(void *, SceSize, unsigned int *o) { *o = 0; return 0; }
int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *p, SceGxmRenderTarget **t) {
    Target *made = object<Target>();
    *made = {p->width, p->height, static_cast<int>(p->multisampleMode)};
    *t = reinterpret_cast<SceGxmRenderTarget *>(made);
    return 0;
}
int sceGxmDestroyRenderTarget(SceGxmRenderTarget *) { return 0; }
int sceGxmSyncObjectCreate(SceGxmSyncObject **s) { *s = reinterpret_cast<SceGxmSyncObject *>(object<int>()); return 0; }
int sceGxmColorSurfaceInit(SceGxmColorSurface *s, SceGxmColorFormat, SceGxmColorSurfaceType, SceGxmColorSurfaceScaleMode scale,
                           SceGxmOutputRegisterSize, unsigned w, unsigned h, unsigned stride, void *data) {
    g_surfaces.push_back({static_cast<int>(w), static_cast<int>(h), static_cast<int>(stride), static_cast<std::uint8_t *>(data),
                          scale == SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE});
    s->pbeSidebandWord = static_cast<unsigned>(g_surfaces.size() - 1u);
    return 0;
}
int sceGxmDepthStencilSurfaceInit(SceGxmDepthStencilSurface *s, SceGxmDepthStencilFormat, SceGxmDepthStencilSurfaceType type,
                                  unsigned stride, void *data, void *) {
    g_depths.push_back({type == SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, static_cast<int>(stride), static_cast<std::uint32_t *>(data)});
    s->zlsControl = static_cast<unsigned>(g_depths.size() - 1u);
    s->backgroundControl = 0u;
    s->backgroundDepth = 1.0f;
    return 0;
}
void sceGxmDepthStencilSurfaceSetBackgroundStencil(SceGxmDepthStencilSurface *, unsigned char) {}
void sceGxmDepthStencilSurfaceSetForceLoadMode(SceGxmDepthStencilSurface *s, SceGxmDepthStencilForceLoadMode m) {
    s->backgroundControl = (s->backgroundControl & ~1u) | (m == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED ? 1u : 0u);
}
void sceGxmDepthStencilSurfaceSetForceStoreMode(SceGxmDepthStencilSurface *s, SceGxmDepthStencilForceStoreMode m) {
    s->backgroundControl = (s->backgroundControl & ~2u) | (m == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED ? 2u : 0u);
}
int sceGxmBeginScene(SceGxmContext *, unsigned, const SceGxmRenderTarget *t, const SceGxmValidRegion *, SceGxmSyncObject *,
                     SceGxmSyncObject *, const SceGxmColorSurface *color, const SceGxmDepthStencilSurface *depth) {
    if (g.open) fault("a scene begun inside another");
    g.open = true;
    ++g_scenes;
    g.target = reinterpret_cast<const Target *>(t);
    g.color = g_surfaces.at(color->pbeSidebandWord);
    if (g.color.w != g.target->w || g.color.h != g.target->h) {
        // an off-screen buffer's scene on a smaller target draws its corner
        if (g.target->w > g.color.w || g.target->h > g.color.h) fault("a target larger than its surface");
    }
    if (g.color.down != (g.target->mode != SCE_GXM_MULTISAMPLE_NONE)) fault("the surface's scaling is not the target's multisampling");
    g.sx = g.target->mode == SCE_GXM_MULTISAMPLE_4X ? 2 : 1;
    g.sy = g.target->mode == SCE_GXM_MULTISAMPLE_NONE ? 1 : 2;
    g.sw = g.target->w * g.sx;
    g.sh = g.target->h * g.sy;
    g.samples.assign(static_cast<std::size_t>(g.sw) * g.sh * 4u, 0u);
    g.z.assign(static_cast<std::size_t>(g.sw) * g.sh, 1.0f);
    g.stencil.assign(g.z.size(), 0u);
    for (int y = 0; y < g.sh; ++y)
        for (int x = 0; x < g.sw; ++x)
            std::memcpy(&g.samples[(static_cast<std::size_t>(y) * g.sw + x) * 4u],
                        g.color.data + (static_cast<std::size_t>(y / g.sy) * g.color.stride + x / g.sx) * 4u, 4u);
    g.has_depth = depth != nullptr;
    if (g.has_depth) {
        g.depth = g_depths.at(depth->zlsControl);
        g.load = (depth->backgroundControl & 1u) != 0u;
        g.store = (depth->backgroundControl & 2u) != 0u;
        if (g.depth.stride < g.sw) fault("a depth surface narrower than its scene");
        if (g.load)
            for (int y = 0; y < g.sh; ++y)
                for (int x = 0; x < g.sw; ++x) {
                    g.z[static_cast<std::size_t>(y) * g.sw + x] = (*depth_word(g.depth, x, y) & 0xFFFFFFu) / 16777215.f;
                    g.stencil[static_cast<std::size_t>(y) * g.sw + x] = static_cast<std::uint8_t>(*depth_word(g.depth, x, y) >> 24u);
                }
    }
    g.fragment = nullptr;
    g.uniforms = nullptr;
    return 0;
}
int sceGxmEndScene(SceGxmContext *, const SceGxmNotification *, const SceGxmNotification *) {
    if (!g.open) fault("a scene ended that was not open");
    g.open = false;
    for (const Queued &q : g_queue) {
        g.fragment = q.fragment; g.uniforms = q.uniforms; g.texture = q.texture;
        g.func = q.func; g.write = q.write; g.cull = q.cull;
        g_stencil = q.stencil; g.second = q.second;
        std::copy(q.clip, q.clip + 4, g.clip);
        const auto vertex = [&](unsigned i) {
            return q.vertex->plain ? reinterpret_cast<const V *>(q.stream)[i] : run_vertex(*q.vertex, q.vertex_uniforms, q.stream + std::size_t{i} * q.vertex->stride);
        };
        for (unsigned i = 0; i + 2u < q.count; i += q.strip ? 1u : 3u) {
            const unsigned x = q.index[i], y = q.index[i + 1u], z = q.index[i + 2u];
            if (x == y || y == z || x == z) continue;
            if (q.strip && (i & 1u) != 0u) whole_triangle(vertex(y), vertex(x), vertex(z));
            else whole_triangle(vertex(x), vertex(y), vertex(z));
        }
    }
    g_queue.clear();
    for (int y = 0; y < g.target->h; ++y)
        for (int x = 0; x < g.target->w; ++x)
            for (int k = 0; k < 4; ++k) {
                int sum = 0;
                for (int s = 0; s < g.sx * g.sy; ++s)
                    sum += g.samples[(static_cast<std::size_t>(y * g.sy + s / g.sx) * g.sw + x * g.sx + s % g.sx) * 4u + k];
                g.color.data[(static_cast<std::size_t>(y) * g.color.stride + x) * 4u + k] =
                    static_cast<std::uint8_t>((sum + g.sx * g.sy / 2) / (g.sx * g.sy));
            }
    // A depth buffer neither loaded nor stored holds nothing of use: say so with noise. One only loaded stays as it was.
    if (g.has_depth && (g.store || !g.load))
        for (int y = 0; y < g.sh; ++y)
            for (int x = 0; x < g.sw; ++x)
                *depth_word(g.depth, x, y) =
                    g.store ? static_cast<std::uint32_t>(std::lround(g.z[static_cast<std::size_t>(y) * g.sw + x] * 16777215.0)) |
                                  static_cast<std::uint32_t>(g.stencil[static_cast<std::size_t>(y) * g.sw + x]) << 24u
                            : static_cast<std::uint32_t>(x * 7919 + y * 104729) & 0xFFFFFFu;
    return 0;
}
void sceGxmFinish(SceGxmContext *) { if (g.open) fault("finish inside a scene"); }
volatile unsigned int *sceGxmGetNotificationRegion() { static unsigned region[4096]; return region; }
int sceGxmNotificationWait(const SceGxmNotification *) { return 0; }
int sceGxmPadHeartbeat(const SceGxmColorSurface *, SceGxmSyncObject *) { return 0; }
void sceGxmSetBackDepthFunc(SceGxmContext *, SceGxmDepthFunc) {}
void sceGxmSetFrontDepthFunc(SceGxmContext *, SceGxmDepthFunc f) { g.func = f; }
void sceGxmSetBackDepthWriteEnable(SceGxmContext *, SceGxmDepthWriteMode) {}
void sceGxmSetFrontDepthWriteEnable(SceGxmContext *, SceGxmDepthWriteMode m) { g.write = m == SCE_GXM_DEPTH_WRITE_ENABLED; }
void sceGxmSetBackPolygonMode(SceGxmContext *, SceGxmPolygonMode) {}
void sceGxmSetFrontPolygonMode(SceGxmContext *, SceGxmPolygonMode) {}
void sceGxmSetFrontStencilFunc(SceGxmContext *, SceGxmStencilFunc f, SceGxmStencilOp fail, SceGxmStencilOp depth_fail, SceGxmStencilOp pass,
                               unsigned char compare, unsigned char write) {
    g_stencil = {f, fail, depth_fail, pass, g_stencil.ref, compare, write};
}
void sceGxmSetFrontStencilRef(SceGxmContext *, unsigned int ref) { g_stencil.ref = ref; }
void sceGxmSetTwoSidedEnable(SceGxmContext *, SceGxmTwoSidedMode) {}
void sceGxmSetViewportEnable(SceGxmContext *, SceGxmViewportMode) {}
void sceGxmSetCullMode(SceGxmContext *, SceGxmCullMode m) { g.cull = m; }
void sceGxmSetViewport(SceGxmContext *, float a, float b, float c, float d, float e, float f) {
    const float v[6] = {a, b, c, d, e, f};
    std::copy(v, v + 6, g.vp);
}
void sceGxmSetRegionClip(SceGxmContext *, SceGxmRegionClipMode, unsigned a, unsigned b, unsigned c, unsigned d) {
    g.clip[0] = a, g.clip[1] = b, g.clip[2] = c, g.clip[3] = d;
}
void sceGxmSetVertexProgram(SceGxmContext *, const SceGxmVertexProgram *p) { g.vertex = reinterpret_cast<const VertexProgram *>(p); }
int sceGxmSetVertexStream(SceGxmContext *, unsigned, const void *p) { g.stream = static_cast<const std::uint8_t *>(p); return 0; }
void sceGxmSetFragmentProgram(SceGxmContext *, const SceGxmFragmentProgram *f) { g.fragment = reinterpret_cast<const Fragment *>(f); }
int sceGxmSetFragmentTexture(SceGxmContext *, unsigned i, const SceGxmTexture *t) { (i == 0u ? g.texture : g.second) = *t; return 0; }
int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *, void **b) { *b = g.uniforms = object<Uniforms>(); return 0; }
int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *, void **b) { static float all[4096]; *b = all; return 0; }
int sceGxmSetVertexDefaultUniformBuffer(SceGxmContext *, const void *b) { g.vertex_uniforms = static_cast<const float *>(b); return 0; }
int sceGxmSetFragmentDefaultUniformBuffer(SceGxmContext *, const void *b) {
    g.uniforms = static_cast<Uniforms *>(const_cast<void *>(b));
    return 0;
}
unsigned int sceGxmProgramGetDefaultUniformBufferSize(const SceGxmProgram *) { return std::max(sizeof(Uniforms), kVertexFloats * sizeof(float)); }
int sceGxmSetUniformDataF(void *b, const SceGxmProgramParameter *p, unsigned at, unsigned n, const float *d) {
    auto *u = static_cast<Uniforms *>(b);
    const auto which = reinterpret_cast<std::uintptr_t>(p);
    if (which >= 200u) {
        if (at + n > kVertexUniforms[which - 200u].floats) fault("more values than a uniform holds");
        std::copy(d, d + n, static_cast<float *>(b) + kVertexUniforms[which - 200u].at + at);
        return 0;
    }
    float *to = which == 1u ? &u->alpha : which == 2u ? u->fog : which == 4u ? u->cell : u->blend;
    std::copy(d, d + n, to + at);
    return 0;
}
int sceGxmDraw(SceGxmContext *, SceGxmPrimitiveType type, SceGxmIndexFormat, const void *index, unsigned count) {
    if (!g.open) { fault("a draw outside a scene"); return 0; }
    if (g.fragment == nullptr) { fault("a draw without a program"); return 0; }
    if (g.fragment->mode != g.target->mode) fault("a program made for other multisampling than the scene's");
    if (g.vertex == nullptr || (!g.vertex->plain && g.vertex_uniforms == nullptr)) { fault("a draw without a vertex program or its values"); return 0; }
    Queued q{g.fragment, g.uniforms, g.texture, g.second, g.vertex, g.vertex_uniforms, type == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, g.func, g.write, g.cull, {}, g.stream, static_cast<const std::uint16_t *>(index), count, g_stencil};
    std::copy(g.clip, g.clip + 4, q.clip);
    g_queue.push_back(q);
    return 0;
}
int sceGxmProgramCheck(const SceGxmProgram *) { return 0; }
const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *program, const char *name) {
    const Program *p;
    std::memcpy(&p, program, sizeof p);
    const auto on = [&](const char *n) { const auto f = p->defines.find(n); return f != p->defines.end() && f->second != 0; };
    const std::string n = name;
    std::uintptr_t r = 0;
    if (p->vertex) {
        const auto read = [&](const std::string &w) {
            const std::size_t at = p->source.find(w);
            return at != std::string::npos && !std::isalnum(static_cast<unsigned char>(p->source[at + w.size()]));
        };
        for (unsigned i = 0; i < std::size(kAttributes); ++i) if (n == kAttributes[i] && read(n)) r = 100u + i;
        for (unsigned i = 0; i < std::size(kVertexUniforms); ++i) if (n == kVertexUniforms[i].name && read(n)) r = 200u + i;
    }
    else if (n == "uAlphaRef" && on("ALPHA_FUNCTION")) r = 1u;
    else if (n == "uFogColor" && on("FOG")) r = 2u;
    else if (n == "uBlend" && (on("SRC_PREMUL") || on("ALPHA_CONST"))) r = 3u;
    else if (n == "uCell" && p->shadow) r = 4u;
    else if ((n == "uTexel" && p->revenge) || (n == "uLook" && p->sepia)) r = 4u;
    return reinterpret_cast<const SceGxmProgramParameter *>(r);
}
unsigned sceGxmProgramParameterGetArraySize(const SceGxmProgramParameter *p) {
    const auto which = reinterpret_cast<std::uintptr_t>(p);
    return which >= 200u ? kVertexUniforms[which - 200u].floats / 4u : 1u;
}
unsigned sceGxmProgramParameterGetComponentCount(const SceGxmProgramParameter *) { return 4; }
unsigned sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *p) {
    const auto which = reinterpret_cast<std::uintptr_t>(p);
    return which >= 200u ? kVertexUniforms[which - 200u].at : which >= 100u ? static_cast<unsigned>(which - 100u) : 0u;
}
int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *, SceGxmShaderPatcher **p) { *p = reinterpret_cast<SceGxmShaderPatcher *>(object<int>()); return 0; }
int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *, const SceGxmProgram *program, SceGxmShaderPatcherId *id) {
    std::memcpy(id, program, sizeof *id);
    return 0;
}
int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *a, unsigned count,
                                           const SceGxmVertexStream *stream, unsigned, SceGxmVertexProgram **p) {
    auto *made = object<VertexProgram>();
    made->program = reinterpret_cast<const Program *>(id);
    made->attributes.assign(a, a + count);
    made->stride = stream->stride;
    made->plain = made->program->source.find("uClip") == std::string::npos;
    if (made->plain && made->stride != sizeof(V)) fault("the plain vertex program with other vertices");
    *p = reinterpret_cast<SceGxmVertexProgram *>(made);
    return 0;
}
int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *, SceGxmShaderPatcherId id, SceGxmOutputRegisterFormat,
                                             SceGxmMultisampleMode mode, const SceGxmBlendInfo *blend, const SceGxmProgram *,
                                             SceGxmFragmentProgram **p) {
    Fragment *made = object<Fragment>();
    made->program = reinterpret_cast<const Program *>(id);
    made->blend = *blend;
    made->mode = static_cast<int>(mode);
    *p = reinterpret_cast<SceGxmFragmentProgram *>(made);
    return 0;
}
static int texture_init(SceGxmTexture *t, const void *data, SceGxmTextureFormat format, unsigned w, unsigned h, unsigned stride) {
    g_textures.push_back({static_cast<const std::uint8_t *>(data), static_cast<int>(w), static_cast<int>(h), static_cast<int>(stride),
                          format == SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR});
    const std::uint32_t words[4] = {static_cast<std::uint32_t>(g_textures.size() - 1u), 0u, 0u, 0u};
    std::memcpy(t, words, 16u);
    return 0;
}
int sceGxmTextureInitLinear(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned w, unsigned h, unsigned) {
    if (f == SCE_GXM_TEXTURE_FORMAT_P8_ABGR) {
        texture_init(t, d, f, w, h, (w + 7u) & ~7u);
        g_textures.back().paletted = true;
        return 0;
    }
    if (f == SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR) {
        texture_init(t, d, f, w, h, ((w + 7u) & ~7u) * 2u);
        g_textures.back().half = true;
        return 0;
    }
    return texture_init(t, d, f, w, h, ((w + 7u) & ~7u) * 4u);
}
int sceGxmTextureInitTiled(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned w, unsigned h, unsigned) {
    texture_init(t, d, f, w, h, ((w + 31u) & ~31u) * 4u);
    g_textures.back().tiled = true;
    return 0;
}
int sceGxmTextureInitLinearStrided(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned w, unsigned h, unsigned stride) {
    return texture_init(t, d, f, w, h, stride);
}
int sceGxmTextureSetMagFilter(SceGxmTexture *t, SceGxmTextureFilter f) { reinterpret_cast<std::uint32_t *>(t)[1] = f; return 0; }
int sceGxmTextureSetMinFilter(SceGxmTexture *, SceGxmTextureFilter) { return 0; }
int sceGxmTextureSetPalette(SceGxmTexture *t, const void *p) { g_textures.at(reinterpret_cast<std::uint32_t *>(t)[0]).palette = static_cast<const std::uint8_t *>(p); return 0; }
int sceGxmTextureSetUAddrMode(SceGxmTexture *t, SceGxmTextureAddrMode m) { reinterpret_cast<std::uint32_t *>(t)[2] = m + 1u; return 0; }
int sceGxmTextureSetVAddrMode(SceGxmTexture *t, SceGxmTextureAddrMode m) { reinterpret_cast<std::uint32_t *>(t)[3] = m + 1u; return 0; }

int sceDisplaySetFrameBuf(const SceDisplayFrameBuf *, SceDisplaySetBufSync) { return 0; }
int sceDisplayWaitVblankStart(void) { return 0; }
int sceIoClose(SceUID) { return 0; }
int sceIoDclose(SceUID) { return 0; }
SceUID sceIoDopen(const char *) { return -1; }
int sceIoDread(SceUID, SceIoDirent *) { return 0; }
SceOff sceIoLseek(SceUID, SceOff, int) { return 0; }
int sceIoMkdir(const char *, SceMode) { return 0; }
SceUID sceIoOpen(const char *, int, SceMode) { return -1; }
SceSSize sceIoRead(SceUID, void *, SceSize) { return 0; }
SceSSize sceIoWrite(SceUID, const void *, SceSize) { return 0; }
static std::map<int, void *> g_blocks;
SceUID sceKernelAllocMemBlock(const char *, SceKernelMemBlockType, SceSize size, SceKernelAllocMemBlockOpt *) {
    const int id = static_cast<int>(g_blocks.size()) + 1;
    g_blocks[id] = std::calloc(1u, size);
    return id;
}
int sceKernelGetMemBlockBase(SceUID id, void **base) { *base = g_blocks.at(id); return 0; }
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo *i) { i->size_cdram = 0; return 0; }
SceUID sceKernelFindMemBlockByAddr(const void *, SceSize) { return 1; }
int sceKernelFreeMemBlock(SceUID) { return 0; }
int sceKernelChangeThreadCpuAffinityMask(SceUID, int) { return 0; }
int sceKernelChangeThreadPriority(SceUID, int) { return 0; }
int sceKernelDelayThread(SceUInt) { return 0; }
int sceKernelGetThreadId(void) { return 1; }
SceUInt64 sceKernelGetProcessTimeWide(void) { return ++g_clock; }
SceUID sceKernelLoadStartModule(const char *, SceSize, void *, int, SceKernelLMOption *, int *) { return 1; }

int sceShaccCgSetDefaultAllocator(void *(*)(unsigned int), void (*)(void *)) { return 0; }
int sceShaccCgInitializeCompileOptions(SceShaccCgCompileOptions *) { return 0; }
void sceShaccCgInitializeCallbackList(SceShaccCgCallbackList *, SceShaccCgCallbackDefaults) {}
void sceShaccCgDestroyCompileOutput(SceShaccCgCompileOutput const *) {}
SceShaccCgCompileOutput const *sceShaccCgCompileProgram(const SceShaccCgCompileOptions *o, const SceShaccCgCallbackList *c, int) {
    const SceShaccCgSourceFile *file = c->openFile(nullptr, nullptr, nullptr, nullptr);
    const std::string source(file->text, file->size);
    Program *p = object<Program>();
    p->vertex = o->targetProfile == SCE_SHACCCG_PROFILE_VP;
    p->source = source;
    p->shadow = source.find("uCell") != std::string::npos;
    p->revenge = source.find("1.506") != std::string::npos;
    p->sepia = source.find("uLook") != std::string::npos;
    p->deep = source.find(": DEPTH") != std::string::npos;
    for (std::size_t at = 0; (at = source.find("#define ", at)) != std::string::npos; ++at) {
        char name[64];
        int value = 0;
        if (std::sscanf(source.c_str() + at, "#define %63s %d", name, &value) == 2) p->defines[name] = value;
    }
    auto *blob = new Program *[4]{p, nullptr, nullptr, nullptr};
    auto *out = new SceShaccCgCompileOutput{};
    out->programData = reinterpret_cast<const std::uint8_t *>(blob);
    out->programSize = 4u * sizeof(Program *);
    return out;
}
}

// ---- Frames ----
namespace gxm = portablekit::gpu::gxm;
using namespace portablekit::gpu;
std::vector<std::vector<std::uint8_t>> g_pictures;
extern "C" int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *, SceGxmSyncObject *, const void *data) {
    void *address;  // DisplayData begins with the picture
    std::memcpy(&address, data, sizeof address);
    const auto *p = static_cast<const std::uint8_t *>(address);
    std::vector<std::uint8_t> picture(960u * 544u * 3u);
    for (unsigned y = 0; y < 544u; ++y)
        for (unsigned x = 0; x < 960u; ++x)
            for (unsigned k = 0; k < 3u; ++k) picture[(y * 960u + x) * 3u + k] = p[(y * 1024u + x) * 4u + k];
    g_pictures.push_back(std::move(picture));
    g_clock += 45'000u;  // every frame is a slow one
    g_callback(data);
    return 0;
}

namespace {
constexpr std::uint32_t kScreens[2] = {0x04000000u, 0x04088000u}, kOther = 0x04110000u, kThird = 0x04154000u, kSmall = 0x04198000u;
std::vector<float> identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

struct Frame {
    std::mt19937 random;
    std::uint32_t screen;
    psprecomp::GuestMemory &memory;
    std::uint64_t version;
    bool bends{};  // reads what the last frame kept of the screen
    float unit() { return std::uniform_real_distribution<float>(0.f, 1.f)(random); }
    int below(int n) { return std::uniform_int_distribution<int>(0, n - 1)(random); }

    DrawCall blank(std::uint32_t target) {
        DrawCall c;
        c.target.color_address = target;
        c.target.color_stride = 512u;
        c.target.color_format = 3u;
        c.has_vertex_color = true;
        const auto one = identity();
        std::copy(one.begin(), one.end(), c.world.begin());
        std::copy(one.begin(), one.end(), c.view.begin());
        std::copy(one.begin(), one.end(), c.projection.begin());
        c.viewport.x_scale = 240.f; c.viewport.y_scale = -136.f; c.viewport.z_scale = 32767.5f;
        c.viewport.x_offset = 240.f; c.viewport.y_offset = 136.f; c.viewport.z_offset = 32767.5f;
        c.depth.function = 7u;
        c.state_version = c.program_version = ++version;
        return c;
    }
    // A rectangle in 3D, its corners' depths sloped, its colours smooth.
    DrawCall solid(std::uint32_t target, float x, float y, float w, float h, float z, std::uint32_t alpha, float bright) {
        DrawCall c = blank(target);
        c.primitive = PrimitiveType::TriangleStrip;
        for (int i = 0; i < 4; ++i) {
            Vertex v;
            v.position = {x + (i & 1) * w, y + (i >> 1) * h, std::clamp(z + 0.1f * (unit() - 0.5f), -0.95f, 0.95f), 1.f};
            v.texcoord = {static_cast<float>(i & 1), static_cast<float>(i >> 1)};
            const auto part = [&] { return static_cast<std::uint32_t>(255.f * bright * (0.5f + 0.5f * unit())); };
            v.color = part() | part() << 8u | part() << 16u | alpha << 24u;
            c.vertices.push_back(v);
        }
        c.depth.test_enabled = true;
        c.depth.write_enabled = true;
        return c;
    }
    DrawCall flat(std::uint32_t target, float x0, float y0, float x1, float y1, std::uint32_t color) {
        DrawCall c = blank(target);
        c.primitive = PrimitiveType::Sprites;
        c.through = true;
        for (const auto [x, y] : {std::pair{x0, y0}, std::pair{x1, y1}}) {
            Vertex v;
            v.position = {x, y, 0.f, 1.f};
            v.color = color;
            c.vertices.push_back(v);
        }
        return c;
    }
    void send(const DrawCall &c) { gxm::submit(c, memory); }

    void effect() {
        const int kind = below(60) == 0 ? 0 : 1 + below(9);
        if (kind == 0) {  // a flash
            DrawCall c = flat(screen, 0, 0, 480, 272, 0x00303030u | static_cast<std::uint32_t>(10 + below(40)) << 24u);
            c.blend = {true, 2u, static_cast<std::uint32_t>(below(2) ? 3u : 10u), 0u, 0u, 0xFFFFFFu};
            send(c);
            return;
        }
        const float w = 0.5f + 1.1f * unit(), h = 0.5f + 1.1f * unit();
        DrawCall c = solid(screen, -1.2f + unit() * 2.f, -1.2f + unit() * 2.f, w, h, 1.8f * unit() - 0.9f,
                           static_cast<std::uint32_t>(8 + below(40)), 0.35f);
        c.depth.write_enabled = below(150) == 0;
        c.blend.enabled = true;
        c.blend.source_factor = 2u;
        c.blend.destination_factor = 3u;
        if (kind < 6) c.blend.destination_factor = 10u, c.blend.fixed_destination = 0xFFFFFFu;
        if (kind == 6) c.blend.source_factor = 6u;
        if (kind == 7) {  // fixed factors
            c.blend.source_factor = 10u, c.blend.fixed_source = 0x202020u;
            c.blend.destination_factor = 10u, c.blend.fixed_destination = 0xE0E0E0u;
        }
        if (kind == 8) {  // the picture of the other buffer
            for (Vertex &v : c.vertices) v.color = 0x60808080u;
            c.texture.enabled = true;
            c.texture.address = kOther;
            c.texture.width = c.texture.height = 128u;
            c.texture.buffer_width = 512u;
            c.texture.format = TextureFormat::Rgba8888;
            c.texture.mag_filter = c.texture.min_filter = 1u;
            c.texture.scale_u = c.texture.scale_v = 1.f;
        }
        send(c);
    }
    void other_pass() {
        for (int i = 0; i < 3; ++i) {
            DrawCall c = flat(kOther, 0, 0, 128, 128, 0xFF000000u | static_cast<std::uint32_t>(below(0xFFFFFF)));
            if (i != 0) c.blend = {true, 10u, 10u, 0u, 0x404040u, 0xA0A0A0u};
            send(c);
        }
    }
    void screen_read() {  // the screen into the other buffer, as a blur's first step
        DrawCall c = flat(kOther, 0, 0, 128, 128, 0xFFFFFFFFu);
        c.vertices[0].texcoord = {0.f, 0.f};
        c.vertices[1].texcoord = {256.f, 256.f};
        c.texture.enabled = true;
        c.texture.address = screen;
        c.texture.width = c.texture.height = 256u;
        c.texture.buffer_width = 512u;
        c.texture.format = TextureFormat::Rgba8888;
        c.texture.function = 3u;
        c.texture.mag_filter = c.texture.min_filter = 1u;
        send(c);
    }
    // A buffer into itself, as a blur's steps: part of it, elsewhere in it.
    void blur(std::uint32_t buffer) {
        const float x = static_cast<float>(below(60)), y = static_cast<float>(below(60)), at = static_cast<float>(below(60));
        DrawCall c = flat(buffer, x, y, x + 64.f, y + 64.f, 0xFFFFFFFFu);
        c.vertices[0].texcoord = {at, at};
        c.vertices[1].texcoord = {at + 60.f, at + 60.f};
        c.texture.enabled = true;
        c.texture.address = buffer;
        c.texture.width = c.texture.height = 128u;
        c.texture.buffer_width = 512u;
        c.texture.format = TextureFormat::Rgba8888;
        c.texture.function = 3u;
        c.texture.mag_filter = c.texture.min_filter = 1u;
        send(c);
    }
    // A buffer over a part of the screen (`target`: or into the other one).
    void lay(std::uint32_t buffer, std::uint32_t target) {
        const float x = static_cast<float>(below(300)), y = static_cast<float>(below(100));
        DrawCall c = target == screen ? flat(target, x, y, x + 150.f, y + 150.f, 0xFFFFFFFFu) : flat(target, 0, 0, 100, 90, 0xFFFFFFFFu);
        c.vertices[1].texcoord = {128.f, 128.f};
        c.texture.enabled = true;
        c.texture.address = buffer;
        c.texture.width = c.texture.height = 128u;
        c.texture.buffer_width = 512u;
        c.texture.format = TextureFormat::Rgba8888;
        c.texture.function = 3u;
        c.blend = {true, 10u, 10u, below(2) ? 2u : 0u, 0x808080u, 0xFFFFFFu};
        send(c);
    }
    DrawCall picture(std::uint32_t target, std::uint32_t buffer, float x0, float y0, float x1, float y1, float u0, float v0,
                     float u1, float v1) {
        DrawCall c = flat(target, x0, y0, x1, y1, 0xFFFFFFFFu);
        c.vertices[0].texcoord = {u0, v0};
        c.vertices[1].texcoord = {u1, v1};
        c.texture.enabled = true;
        c.texture.address = buffer;
        c.texture.width = c.texture.height = 512u;
        c.texture.buffer_width = 512u;
        c.texture.format = TextureFormat::Rgba8888;
        c.texture.function = 3u;
        c.texture.mag_filter = c.texture.min_filter = 1u;
        return c;
    }
    // The game's object for its sepia effect.
    void sepia_object(float strength, float bright, float blue, float red, bool inverted) {
        constexpr std::uint32_t kObject = 0x08A7F000u;
        memory.store32(0x089D6040u, kObject);
        const float numbers[4] = {strength, bright, blue, red};
        for (std::uint32_t i = 0; i < 4u; ++i) memory.store32(kObject + 4u + 4u * i, std::bit_cast<std::uint32_t>(numbers[i]));
        memory.store32(kObject + 20u, inverted ? 1u : 0u);
    }
    // As a fight does with its outlines: a buffer shrunk into its own corner in four strips, and that taken off the screen.
    void shrink(std::uint32_t buffer) {
        for (float k = 0; k < 4; ++k) send(picture(buffer, buffer, 60 * k, 0, 60 * k + 60, 136, 120 * k, 0, 120 * k + 120, 272));
        const int more = below(4);
        if (more == 1) send(flat(buffer, 30, 20, 90, 60, 0xFF00FF00u));  // inside what is there
        if (more == 2) send(flat(buffer, 200, 100, 330, 200, 0xFF0000FFu));  // over its edge
        if (more == 3) {  // blended over its edge
            DrawCall c = flat(buffer, 200, 100, 330, 200, 0x80FF00FFu);
            c.blend = {true, 2u, 3u, 0u, 0u, 0u};
            send(c);
        }
        for (float k = 0; k < 4; ++k) {
            DrawCall c = picture(screen, buffer, 120 * k, 0, 120 * k + 120, 272, 60 * k, 0, 60 * k + 60, 136);
            c.blend = {true, 10u, 10u, 2u, 0x3F3F3Fu, 0xFFFFFFu};
            send(c);
        }
        if (below(2)) {  // the screen, tiny, in its corner, and back
            send(flat(buffer, 0, 0, 30, 17, 0xFF000000u));
            send(picture(buffer, screen, 0, 0, 30, 17, 0, 0, 480, 272));
            DrawCall c = picture(screen, buffer, -9, -5, 490, 277, 0, 0, 30, 17);
            c.blend = {true, 10u, 10u, 0u, 0x202020u, 0xFFFFFFu};
            send(c);
        }
    }
    void whole(std::uint32_t buffer) {  // all of a buffer on the screen, faintly
        DrawCall c = picture(screen, buffer, 0, 0, 480, 272, 0, 0, 480, 272);
        c.blend = {true, 10u, 10u, 0u, 0x202020u, 0xF0F0F0u};
        send(c);
    }
    // The screen's depth cleared, all of it or a part, once or twice, with something that looks at it or nothing.
    void depth_clear() {
        const bool part = below(3) == 0;
        for (int i = 1 + below(2); i > 0; --i) {
            DrawCall c = part ? flat(screen, 100, 60, 300, 200, 0u) : flat(screen, 0, 0, 480, 272, 0u);
            for (Vertex &v : c.vertices) v.position[2] = below(4) == 0 ? 20000.f : 0.f;
            c.clear_mode = true;
            c.clear_flags = 4u;
            send(c);
            if (below(2)) effect(), effect();
        }
    }
    // The screen in a small buffer, once a frame before the HUD, as a fight keeps it for the effects that bend it: read by
    // some of the next frame's.
    void keep_picture() { send(small(picture(kSmall, screen, 0, 0, 240, 128, 0, 0, 480, 256))); }
    void bend() {
        DrawCall c = picture(screen, kSmall, 60, 40, 300, 200, 20, 20, 220, 110);
        c.texture.width = 256u;
        c.texture.height = 128u;
        c.texture.buffer_width = 256u;
        send(c);
    }
    static DrawCall small(DrawCall c) {
        c.target.color_stride = 256u;
        return c;
    }
    void outlines() {  // characters' shapes with a depth of their own, as a fight draws them between two parts of the screen
        send(flat(kThird, 0, 0, 480, 272, 0xFF000000u));
        for (int i = 0; i < 10; ++i)
            send(solid(kThird, -1.f + unit(), -1.f + unit(), 0.2f + unit(), 0.2f + unit(), unit() - 0.5f, 255u, unit()));
    }
    // Buffers and the screen in any order.
    void between() {
        static const bool one_buffer = std::getenv("ONE") != nullptr;  // only the third reads itself, as in a fight
        for (int n = below(5); n > 0; --n) {
            const std::uint32_t one = below(2) && !one_buffer ? kOther : kThird;
            switch (below(11)) {
            case 7: shrink(kThird); break;
            case 10: depth_clear(); break;
            case 9: {  // the screen into itself, moved; often a buffer's shrinking right after
                const float x = static_cast<float>(below(300)), y = static_cast<float>(below(120));
                send(picture(screen, screen, x, y, x + 120, y + 120, x + 10, y + 5, x + 110, y + 110));
                if (below(2)) shrink(kThird);
                break;
            }
            case 8: if (below(3) == 0) whole(one); else shrink(one); break;
            case 0: outlines(); break;
            case 1: other_pass(); break;
            case 2: blur(one); break;
            case 3: lay(one, screen); break;
            case 4: lay(one, one == kOther ? kThird : kOther); break;
            case 5: screen_read(); break;
            default: for (int i = 0; i < 4; ++i) effect(); break;
            }
        }
    }
    void misfit() {  // the picture darkened by a subtraction
        DrawCall c = flat(screen, 0, 0, 480, 272, 0xFF080808u);
        c.blend = {true, 10u, 10u, 2u, 0xFFFFFFu, 0xFFFFFFu};
        send(c);
    }
    void dark() {  // one of an effect's own sprites, subtracted
        DrawCall c = solid(screen, -1.2f + unit() * 2.f, -1.2f + unit() * 2.f, 0.5f + 1.1f * unit(), 0.5f + 1.1f * unit(),
                           1.8f * unit() - 0.9f, static_cast<std::uint32_t>(60 + below(100)), 0.5f);
        c.depth.write_enabled = false;
        c.blend = {true, 2u, 10u, 2u, 0u, 0xFFFFFFu};
        send(c);
    }
    // ---- "shadow": a fight's floor, platforms, fighters and their shadows, as the game sends them, and the picture it should
    // come to, worked out here pixel by pixel from the places themselves.
    struct Floor { float x0, z0, x1, z1, y; std::uint32_t color; };
    struct Box { float x0, y0, z0, x1, y1, z1; int bone; };
    struct Body { float x, y, z, turn; std::uint32_t color; std::vector<Box> boxes; std::uint32_t address; };  // boxes from its feet
    struct Eye { float at[3], right[3], up[3], ahead[3]; };
    static constexpr float kTanY = 0.5f, kTanX = kTanY * 480.f / 272.f, kBoneShift[3] = {0.f, 0.3f, -0.2f};  // each box' bone moves it so far
    void look(DrawCall &c, const Eye &e) const {
        c.view.fill(0.f);
        for (int k = 0; k < 3; ++k) c.view[k * 4] = e.right[k], c.view[k * 4 + 1] = e.up[k], c.view[k * 4 + 2] = -e.ahead[k];
        const auto off = [&](const float (&v)[3]) { return -(v[0] * e.at[0] + v[1] * e.at[1] + v[2] * e.at[2]); };
        c.view[12] = off(e.right), c.view[13] = off(e.up), c.view[14] = -off(e.ahead), c.view[15] = 1.f;
        constexpr float near = 0.5f, far = 200.f, b = 2.f / (1.f / near - 1.f / far), a = 1.f - b / near;  // nearer is larger
        c.projection.fill(0.f);
        c.projection[0] = 1.f / kTanX, c.projection[5] = 1.f / kTanY, c.projection[10] = -a, c.projection[14] = b, c.projection[11] = -1.f;
        c.depth.test_enabled = c.depth.write_enabled = true;
    }
    struct Shaded { std::vector<std::uint8_t> picture, sure, dark; };  // sure: not at an edge; dark: in a shadow
    // `revenge`: EX Revenge, whose own pass makes the stage a grey negative, without shadows.
    // `turn` gives the fighters' shape, which stays the same for as long as it does.
    Shaded shadows(bool others, unsigned turn, bool revenge) {
        constexpr int W = 960, H = 544;
        constexpr float kAbove = 0.4f, kBelow = 5.f;
        struct Patch { float x, z, wide, deep, y, high, level; };  // a piece as it should show
        std::vector<Patch> patches;
        std::mt19937 shape{turn};
        const auto part = [&] { return std::uniform_real_distribution<float>(0.f, 1.f)(shape); };
        const auto color = [&] {
            const auto part = [&] { return static_cast<std::uint32_t>(revenge ? below(0x30) + 0x08 : below(0x90) + 0x60); };
            return 0xFF000000u | part() | part() << 8u | part() << 16u;
        };
        // (The game's screens are 5551.)
        const auto send = [&](DrawCall c) {
            if (c.target.color_address == screen) c.target.color_format = 1u;
            if (c.texture.enabled && c.texture.address == screen && c.texture.format == TextureFormat::Rgba8888) c.texture.format = TextureFormat::Rgba5551;
            gxm::submit(c, memory);
        };
        std::vector<Floor> floors{{-60.f, -60.f, 60.f, 60.f, 0.f, color()}};
        for (int i = 0; i < 5; ++i) {
            const float x = 16.f * unit() - 10.f, z = 16.f * unit() - 10.f, y = std::array{0.9f, 2.2f, 3.6f, 4.4f, 6.5f}[i];
            floors.push_back({x, z, x + 1.f + 4.f * unit(), z + 1.f + 4.f * unit(), y, color()});
        }
        // Up to four fighters: some on the floor, some in the air. The same boxes each time, wherever they are.
        std::vector<Body> bodies;
        for (int i = 1 + static_cast<int>(part() * 3.99f); i > 0; --i) {
            Body b{0, 0, 0, 6.28f * part(), color(), {}, 0x08900000u + (turn & 63u) * 0x20000u + static_cast<std::uint32_t>(i) * 0x4000u};
            const float wide = 0.5f + 0.25f * part(), arm = 1.2f + 0.6f * part(), high = 1.2f + 0.5f * part();
            b.boxes = {{-wide, 0.05f, -0.5f, wide, 1.9f, 0.5f, 0}, {wide, high, -0.45f, arm, high + 0.25f, 0.45f, 1}, {-0.4f, 0.8f, -1.6f, 0.4f, 1.f, -0.5f, 2}};
            const float height = below(2) == 0 ? 0.f : 5.f * unit();
            do b.x = 10.f * unit() - 5.f, b.z = 10.f * unit() - 5.f, b.y = height;
            while (std::any_of(bodies.begin(), bodies.end(), [&](const Body &o) { return std::hypot(o.x - b.x, o.z - b.z) < 3.f; }));
            bodies.push_back(b);
        }
        // A thing without bones, as on the map: rings only.
        float ring_x, ring_z;
        do ring_x = 14.f * unit() - 7.f, ring_z = 14.f * unit() - 7.f;
        while (std::any_of(bodies.begin(), bodies.end(), [&](const Body &o) { return std::hypot(o.x - ring_x, o.z - ring_z) < 3.5f; }));
        const bool ring = below(3) != 0;
        Eye e;
        const auto near_one = [&](const Body &b) { return std::hypot(b.x - e.at[0], b.z - e.at[2]) < 2.6f; };
        do {
            const float around = 6.28f * unit(), down = 0.35f + 0.9f * unit(), away = 5.f + 5.f * unit();
            const float ca = std::cos(around), sa = std::sin(around), cd = std::cos(down), sd = std::sin(down);
            const float ahead[3] = {ca * cd, -sd, sa * cd}, right[3] = {-sa, 0.f, ca}, up[3] = {ca * sd, cd, sa * sd};
            for (int k = 0; k < 3; ++k) e.ahead[k] = ahead[k], e.right[k] = right[k], e.up[k] = up[k], e.at[k] = (k == 1 ? 1.f : 0.f) - away * ahead[k];
        } while (std::any_of(bodies.begin(), bodies.end(), near_one));
        std::erase_if(floors, [&](const Floor &f) { return std::fabs(f.y - e.at[1]) < 0.7f; });

        DrawCall clear = flat(screen, 0, 0, 480, 272, 0xFF201008u);
        clear.clear_mode = true;
        clear.clear_flags = 7u;
        send(clear);
        for (const Floor &f : floors) {
            DrawCall c = blank(screen);
            look(c, e);
            c.primitive = PrimitiveType::TriangleStrip;
            for (int i = 0; i < 4; ++i) {
                Vertex v;
                v.position = {(i & 1) != 0 ? f.x1 : f.x0, f.y, (i >> 1) != 0 ? f.z1 : f.z0, 1.f};
                v.color = f.color;
                c.vertices.push_back(v);
            }
            send(c);
        }
        // The shadows' buffer.
        DrawCall empty = flat(kThird, 0, 0, 480, 272, 0u);
        empty.clear_mode = true;
        empty.clear_flags = 3u;
        empty.target.color_format = 1u;
        send(empty);
        const auto piece = [&](float x, float y, float z, float wide, float deep, std::uint32_t grey, std::uint32_t alpha, std::uint32_t address) {
            for (int half = 0; half < 2; ++half)
                for (int side = 0; side < 2; ++side) {  // its far side marks, its near side is grey
                    DrawCall c = blank(kThird);
                    look(c, e);
                    c.primitive = PrimitiveType::TriangleFan;
                    c.target.color_format = 1u;
                    c.has_vertex_color = false;
                    c.depth.write_enabled = false;
                    c.vertex_address = address + static_cast<std::uint32_t>(half * 0x6C);
                    c.world.fill(0.f);
                    c.world[0] = wide, c.world[5] = 10.f, c.world[10] = deep, c.world[12] = x, c.world[13] = y, c.world[14] = z, c.world[15] = 1.f;
                    c.material_color = side == 0 ? 0u : alpha << 24u | grey * 0x010101u;
                    for (int i = 0; i < 26; ++i) {
                        Vertex v;
                        const float turned = 6.2831853f * static_cast<float>(i - 1) / 24.f;
                        v.position = {i == 0 ? 0.f : 0.5f * std::cos(turned), half == 0 ? 0.125f : -0.5f, i == 0 ? 0.f : 0.5f * std::sin(turned), 1.f};
                        v.color = c.material_color;
                        c.vertices.push_back(v);
                    }
                    c.pixel_mask_color = side == 0 ? 0x7FFFu : 0u;
                    c.blend = {true, 2u, 3u, 0u, 0u, 0u};
                    c.stencil = side == 0 ? StencilState{true, 1u, 128u, 0x80u, 1u, 2u, 1u} : StencilState{true, 3u, 0u, 0x80u, 0u, 0u, 1u};
                    send(c);
                }
        };
        for (const Body &b : bodies)
            for (int i = 0; i < 5; ++i) {
                const float x = b.x + unit() - 0.5f, z = b.z + unit() - 0.5f, wide = 0.9f + unit(), deep = 0.9f + unit();
                const std::uint32_t grey = i < 2 ? 0x99u : i < 4 ? 0x8Cu : 0x80u;
                piece(x, b.y, z, wide, deep, grey, 255u, 0x089D6188u);
                // (Not to be seen: the body's own parts are.)
            }
        float level = 0.f;
        if (ring)
            for (const float wide : {2.f, 1.4f, 0.8f}) {
                piece(ring_x, 0.05f, ring_z, wide, wide, 0xFFu, 0x80u, 0x089D6260u);
                level += (1.f - level) * 128.f / 255.f;
                patches.push_back({ring_x, ring_z, wide, wide, 0.05f, 1.25f, level});
            }
        const float kTaken = ring ? 63.f : 126.f;  // (twice as dark without rings: a fight)
        if (revenge) sepia_object(1.f, 1.f, 0.f, 0.f, true);
        if (revenge) {  // the screen by its red, inverted, into the shadows' buffer, over them; more of the same; then over the screen
            for (int step = 0; step < 3; ++step) {
                DrawCall c = picture(step == 2 ? screen : kThird, step == 0 ? screen : kThird, 0, 0, 480, 272, 0, 0, 480, 272);
                c.target.color_format = 1u;
                c.texture.format = step == 2 ? TextureFormat::Rgba5551 : TextureFormat::Clut16;
                c.blend = {true, 2u, 3u, 0u, 0u, 0u};
                c.stencil = {true, 1u, 128u, 0x80u, 0u, 0u, 2u};
                send(c);
            }
        }
        for (const Body &b : bodies) {
            const float turned[2] = {std::cos(b.turn), std::sin(b.turn)};
            static float bones[8][3][24];
            auto &bone = bones[(b.address >> 14u) & 7u];
            for (int box = 0; box < 3; ++box) {
                std::fill(std::begin(bone[box]), std::end(bone[box]), 0.f);
                for (int k = 0; k < 2; ++k) bone[box][k * 12] = bone[box][k * 12 + 4] = bone[box][k * 12 + 8] = 1.f;
                bone[box][box == 0 ? 9 : 21] = kBoneShift[box];  // its first or second bone; the other stays
            }
            auto *const to = reinterpret_cast<float *>(memory.raw_pointer(b.address, 0x4000u));
            unsigned count = 0u;
            for (const Box &box : b.boxes)
                for (int side = 0; side < 6; ++side)
                    for (const int corner : {0, 1, 2, 2, 1, 3}) {
                        const int axis = side / 2, c = (side & 1) << axis | (corner & 1) << (axis + 1) % 3 | (corner >> 1) << (axis + 2) % 3;
                        const float v[5] = {box.bone == 0 ? 1.f : 0.f, box.bone == 0 ? 0.f : 1.f, ((c & 1) != 0 ? box.x1 : box.x0) - kBoneShift[box.bone],
                                            (c & 2) != 0 ? box.y1 : box.y0, (c & 4) != 0 ? box.z1 : box.z0};
                        std::copy_n(v, 5, to + 5u * count++);
                    }
            for (unsigned first = 0; first < count; first += 36u) {
                DrawCall c = blank(screen);
                look(c, e);
                c.primitive = PrimitiveType::Triangles;
                c.has_vertex_color = false;
                c.material_color = b.color;
                c.vertex_type = 0x4780u;
                c.vertex_address = b.address + first * 20u;
                c.raw_vertices = reinterpret_cast<const std::uint8_t *>(to + 5u * first);
                c.raw_count = 36u;
                c.raw_stride = 20u;
                c.bone_matrices = bone[first / 36u];
                c.world.fill(0.f);
                c.world[0] = turned[0], c.world[2] = -turned[1], c.world[5] = 1.f, c.world[8] = turned[1], c.world[10] = turned[0];
                c.world[12] = b.x, c.world[13] = b.y, c.world[14] = b.z, c.world[15] = 1.f;
                c.stencil = {true, 1u, 128u, 0x80u, 0u, 0u, 2u};
                send(c);
            }
        }
        const auto to = [&](DrawCall c) {
            if (c.target.color_address == kThird) c.target.color_format = 1u;
            send(c);
        };
        for (float k = 0; k < 4; ++k) to(picture(kThird, kThird, 60 * k, 0, 60 * k + 60, 136, 120 * k, 0, 120 * k + 120, 272));
        for (float k = 0; k < 4; ++k) {
            DrawCall c = picture(screen, kThird, 120 * k, 0, 120 * k + 120, 272, 60 * k, 0, 60 * k + 60, 136);
            c.blend = {true, 10u, 10u, 2u, 0x3F3F3Fu, 0xFFFFFFu};
            c.stencil = {true, 3u, 128u, 0x80u, 0u, 0u, 2u};
            send(c);
        }
        if (others || below(2) == 0) {  // the screen, tiny, in the same buffer: what the game does next
            const auto tiny = [&](DrawCall c) { c.target.color_stride = 64u; c.target.color_format = 3u; send(c); };
            tiny(flat(kThird, 0, 0, 30, 17, 0xFF000000u));
            tiny(picture(kThird, screen, 0, 0, 30, 17, 0, 0, 480, 272));
            DrawCall c = picture(screen, kThird, -9, -5, 490, 277, 0, 0, 30, 17);  // (adds nothing here)
            c.blend = {true, 10u, 10u, 0u, 0u, 0xFFFFFFu};
            c.texture.buffer_width = 64u;
            send(c);
        }
        if (others) {  // a buffer cleared the same way, for something else
            DrawCall c = flat(kOther, 0, 0, 480, 272, 0u);
            c.clear_mode = true;
            c.clear_flags = 3u;
            c.target.color_format = 1u;
            const auto into = [&](DrawCall d) { d.target.color_format = 1u; send(d); };
            into(flat(kOther, 0, 0, 480, 272, 0xFF3060C0u));  // what must not show
            send(c);
            into(flat(kOther, 40, 30, 90, 70, 0xFF50F0A0u));
            DrawCall shown = picture(screen, kOther, 100, 100, 200, 180, 20, 20, 120, 100);
            shown.texture.format = TextureFormat::Rgba5551;
            shown.texture.mag_filter = shown.texture.min_filter = 0u;
            send(shown);
        }

        // What each pixel sees, and how dark the shadows there are: with the bodies a little smaller and a little larger, which
        // must come to the same for the pixel to count.
        struct Seen { std::uint32_t color; int thing; float dark, dark_large; };
        std::vector<Seen> seen(static_cast<std::size_t>(W * H));
        for (int py = 0; py < H; ++py)
            for (int px = 0; px < W; ++px) {
                const float nx = ((px + 0.5f) / 480.f - 1.f) * kTanX, ny = (1.f - (py + 0.5f) / 272.f) * kTanY;
                float d[3], near = 200.f;
                for (int k = 0; k < 3; ++k) d[k] = e.ahead[k] + nx * e.right[k] + ny * e.up[k];
                Seen p{0xFF201008u, 0, 0.f, 0.f};
                int thing = 0;
                for (const Floor &f : floors) {
                    ++thing;
                    const float t = (f.y - e.at[1]) / d[1], x = e.at[0] + t * d[0], z = e.at[2] + t * d[2];
                    if (t > 0.5f && t < near && x > f.x0 && x < f.x1 && z > f.z0 && z < f.z1) near = t, p.color = f.color, p.thing = thing;
                }
                const auto local = [](const Body &b, float x, float z) {
                    const float c = std::cos(b.turn), s = std::sin(b.turn);
                    return std::pair{c * x - s * z, s * x + c * z};
                };
                for (const Body &b : bodies) {
                    ++thing;
                    const auto [ox, oz] = local(b, e.at[0] - b.x, e.at[2] - b.z);
                    const auto [dx, dz] = local(b, d[0], d[2]);
                    for (const Box &q : b.boxes) {
                        const float o[3] = {ox, e.at[1] - b.y, oz}, v[3] = {dx, d[1], dz}, lo[3] = {q.x0, q.y0, q.z0}, hi[3] = {q.x1, q.y1, q.z1};
                        float t0 = 0.5f, t1 = near;
                        for (int k = 0; k < 3; ++k) {
                            const float a = (lo[k] - o[k]) / v[k], z = (hi[k] - o[k]) / v[k];
                            t0 = std::max(t0, std::min(a, z)), t1 = std::min(t1, std::max(a, z));
                        }
                        if (t0 < t1) near = t0, p.color = b.color, p.thing = thing;
                    }
                }
                if (revenge && p.thing <= static_cast<int>(floors.size())) {
                    float sum = 0.f;
                    for (unsigned k = 0; k < 24u; k += 8u) sum += static_cast<float>((p.color >> k) & 0xFFu) / 255.f;
                    p.color = 0xFF000000u | 0x010101u * static_cast<std::uint32_t>(std::lround(std::clamp((1.f - std::min(sum, 1.f)) * 1.506f, 0.f, 1.f) * 255.f));
                }
                if (p.thing != 0 && p.thing <= static_cast<int>(floors.size())) {
                    const float x = e.at[0] + near * d[0], y = floors[static_cast<std::size_t>(p.thing) - 1u].y, z = e.at[2] + near * d[2];
                    for (const float grow : {-0.2f, 0.29f}) {  // (their edges are soft)
                        if (revenge) break;
                        float most = 0.f;
                        for (const Patch &q : patches) {
                            if (y > q.y + q.high + grow || y < q.y - kBelow) continue;
                            const float ax = x - q.x, az = z - q.z, from = std::hypot(ax, az), rim = 0.5f / std::max(std::hypot(ax / q.wide, az / q.deep), 1e-4f) * from;
                            if (from < rim + grow) most = std::max(most, q.level * std::clamp((y - q.y + kBelow) / (q.high + kBelow) * 5.f, 0.f, 1.f));
                        }
                        for (const Body &b : bodies) {
                            if (y > b.y + kAbove + grow || y < b.y - kBelow) continue;
                            const auto [lx, lz] = local(b, x - b.x, z - b.z);
                            for (const Box &q : b.boxes)
                                if (lx > q.x0 - grow && lx < q.x1 + grow && lz > q.z0 - grow && lz < q.z1 + grow)
                                    most = std::max(most, 0.6f * std::clamp((y - b.y + kBelow) / (kAbove + kBelow) * 5.f, 0.f, 1.f));
                        }
                        (grow < 0.f ? p.dark : p.dark_large) = most;
                    }
                }
                seen[static_cast<std::size_t>(py) * W + px] = p;
            }
        Shaded out;
        out.picture.resize(static_cast<std::size_t>(W * H * 3)), out.sure.resize(static_cast<std::size_t>(W * H)), out.dark.resize(static_cast<std::size_t>(W * H));
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * W + x;
                const Seen &p = seen[i];
                bool sure = std::fabs(p.dark - p.dark_large) < 0.004f && x >= 8 && y >= 8 && x < W - 8 && y < H - 8;
                for (int k = 0; sure && k < 25; ++k) {
                    const Seen &n = seen[static_cast<std::size_t>(y + (k / 5 - 2) * 4) * W + x + (k % 5 - 2) * 4];
                    sure = n.thing == p.thing && std::fabs(n.dark - p.dark) < 0.004f && std::fabs(n.dark_large - p.dark) < 0.004f;
                }
                std::uint32_t shown = p.color;
                float dark = p.dark;
                if (others && x >= 200 && x < 400 && y >= 200 && y < 360) {
                    const bool filled = x >= 240 && x < 340 && y >= 220 && y < 300;
                    shown = filled ? 0xFF50F0A0u : 0u, dark = 0.f;
                    sure = std::min({std::abs(x - 200), std::abs(x - 399), std::abs(x - 240), std::abs(x - 339), std::abs(y - 200), std::abs(y - 359),
                                     std::abs(y - 220), std::abs(y - 299)}) > 2;
                }
                out.sure[i] = sure, out.dark[i] = dark > 0.f;
                for (unsigned k = 0; k < 3u; ++k)
                    out.picture[i * 3u + k] = static_cast<std::uint8_t>(std::lround(std::max(static_cast<float>((shown >> 8u * k) & 0xFFu) - dark * kTaken, 0.f)));
            }
        return out;
    }
    void draw() {
        DrawCall clear = flat(screen, 0, 0, 480, 272, 0xFF201008u);
        clear.clear_mode = true;
        clear.clear_flags = 7u;
        send(clear);
        if (g_mixed) {  // nothing of earlier frames, which were not the same
            send(flat(kOther, 0, 0, 480, 272, 0xFF000000u));
            send(flat(kThird, 0, 0, 480, 272, 0xFF000000u));
        }
        for (int i = 0; i < 12; ++i)
            send(solid(screen, -1.f + 1.6f * unit(), -1.f + 1.6f * unit(), 0.2f + unit(), 0.2f + unit(), 1.6f * unit() - 0.8f, 255u, 0.6f));
        other_pass();
        // A character: see-through by its blend, but writing depth, in a scene of its own. What follows is behind or in
        // front of it.
        static const int less = std::getenv("LESS") != nullptr ? 6 : 1;  // fewer draws: more frames in the same time
        for (int i = 0; i < 90 / less; ++i) {
            DrawCall c = solid(screen, -0.9f + 0.7f * unit(), -0.9f + 0.7f * unit(), 0.5f + 0.6f * unit(), 0.5f + 0.6f * unit(),
                               0.5f + 0.3f * unit(), 240u, 0.8f);
            c.blend = {true, 2u, 3u, 0u, 0u, 0u};
            send(c);
        }
        other_pass();
        if (g_mixed) {
            outlines();
            shrink(kThird);
            blur(kThird);
            lay(kThird, screen);
        }
        if (g_late && bends) bend();
        const int parts = 1 + below(3);
        for (int p = 0; p < parts; ++p) {
            const int first = below(4) == 0 ? 3 : 0;
            for (int i = 0; i < first; ++i) misfit();
            const int count = below(4) == 0 ? 10 + below(20) : (80 + below(p == 1 ? 120 : 60)) / less;
            const int darks[2] = {below(3) == 0 ? below(count) : -1, below(3) == 0 ? below(count) : -1};
            for (int i = 0; i < count; ++i) {
                if (g_mixed && below(less == 1 ? 12 : 3) == 0) between();
                if (i == darks[0] || i == darks[1]) dark();
                effect();
                if (below(300) == 0) misfit();
                if (below(400) == 0) screen_read();
            }
            if (below(2) == 0) other_pass();
            else screen_read();
        }
        {  // the other buffer's picture as it is, so that what was read of the screen shows
            DrawCall c = flat(screen, 180, 80, 308, 208, 0xFFFFFFFFu);
            c.vertices[1].texcoord = {128.f, 128.f};
            c.texture.enabled = true;
            c.texture.address = kOther;
            c.texture.width = c.texture.height = 128u;
            c.texture.buffer_width = 512u;
            c.texture.format = TextureFormat::Rgba8888;
            c.texture.function = 3u;
            send(c);
        }
        if (g_mixed) whole(kThird), whole(kOther);
        if (g_late) keep_picture();
        if (g_mixed) depth_clear(), depth_clear();
        for (int i = 0; i < 20; ++i) {  // the HUD
            const float x = 20.f * i + 5.f, y = i % 2 ? 10.f : 240.f;
            DrawCall c = flat(screen, x, y, x + 14.f, y + 8.f, 0xC0FFFFFFu);
            c.blend = {true, 2u, 3u, 0u, 0u, 0u};
            send(c);
        }
    }
};
} // namespace

int main(int argc, char **argv) {
    const int frames = argc > 1 ? std::atoi(argv[1]) : 8;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    std::string error;
    if (!gxm::initialize(error)) return std::printf("not started: %s\n", error.c_str()), 2;
    static psprecomp::GuestMemory memory;
    const int samples = argc > 3 ? std::atoi(argv[3]) : 1;  // the third argument: 2 or 4 for multisampling (less in heavy moments)
    gxm::set_msaa_most(samples == 4 ? 2u : samples == 2 ? 1u : 0u);
    for (const std::uint32_t screen : kScreens) gxm::flip(screen);  // both are shown buffers from the start
    std::uint64_t version = 0u;
    unsigned number = 0u;
    const auto run = [&](unsigned s) {
        const std::uint32_t screen = kScreens[number++ & 1u];
        Frame f{std::mt19937{s}, screen, memory, version + (static_cast<std::uint64_t>(number) << 32u)};
        f.bends = g_late && (number / 5u) % 4u == 1u;  // five frames in twenty
        f.draw();
        gxm::flip(screen);
    };
    if (argc > 6 && std::string(argv[4]) == "replay") {  // a captured state's last frame (game RAM: kept local) as a picture, OUT.ppm
        g_replay = true;
        gxm::hold_msaa(true);
        gxm::set_half_glow(std::getenv("NOGLOW") == nullptr);
        std::FILE *const state = std::fopen(argv[5], "rb");
        if (state == nullptr) return 2;
        static psprecomp::GuestMemory ram(64u << 20);
        std::fseek(state, 876, SEEK_SET);
        (void)!std::fread(ram.raw_pointer(0x08000000u, 64u << 20), 1, 64u << 20, state);
        std::fclose(state);
        const std::uint32_t list = (ram.load32(0x09AF6A30u) & 0x1FFFFFFFu) == 0x09844B80u ? 0x0989D000u : 0x09844B80u;
        for (std::uint32_t at = 0x04000000u; at < 0x04200000u; at += 4u) ram.store32(at, 0x0B000000u);  // (lists in video memory: a RET)
        const bool without = argc > 7;
        for (const std::uint32_t screen : {0x04000000u, 0x04044000u}) gxm::flip(screen);
        for (int i = 0; i < frames; ++i) {
            GeState ge;
            ge.set_raw_vertices(true);
            ge.set_version_by_change(true);
            std::uint32_t shown = 0u;
            static std::uint64_t versions = 1u;
            ge.set_draw_sink([&](DrawCall &c) {
                const std::uint32_t target = c.target.color_address & 0x1FFFFFu;
                if (target == 0u || target == 0x44000u) shown = 0x04000000u | target;
                if (without && target == 0xCC000u && !c.through) return;
                c.state_version += versions << 32u, c.program_version += versions << 32u;
                gxm::submit(c, ram);
            });
            bool finished = false;
            ge.execute(ram, list, 0u, finished);
            ++versions;
            g_pictures.clear();
            gxm::flip(shown);
        }
        const std::vector<std::uint8_t> &made = g_pictures.at(0);
        std::FILE *const out = std::fopen(argv[6], "wb");
        std::fprintf(out, "P6 960 544 255\n");
        std::fwrite(made.data(), 1, made.size(), out);
        std::fclose(out);
        std::printf("%llu misuses of GXM\n", static_cast<unsigned long long>(g_errors));
        return 0;
    }
    // Layers in one plane, as Edge of Madness has them: lava, rock over it (a texture with soft parts, blended, writing its depth), a glow
    // over that; and rocks' bases just under the floor, drawn last, which must stay hidden. Each cut into other triangles.
    if (argc > 4 && std::string(argv[4]) == "ties") {
        gxm::hold_msaa(true);
        constexpr std::uint32_t kRock = 0x08A00000u;
        for (std::uint32_t i = 0; i < 64u; ++i) memory.store32(kRock + 4u * i, i == 0u ? 0x80404040u : 0xFF404040u);  // (one texel is soft)
        unsigned wrong = 0u, under = 0u, looked = 0u, no_glow = 0u;
        for (int i = 0; i < frames; ++i) {
            const std::uint32_t screen = kScreens[number++ & 1u];
            Frame f{std::mt19937{seed + static_cast<unsigned>(i)}, screen, memory, static_cast<std::uint64_t>(number) << 32u};
            Frame::Eye e;
            const float around = 6.28f * f.unit(), down = 0.1f + 0.6f * f.unit(), high = 1.f + 5.f * f.unit();
            const float ca = std::cos(around), sa = std::sin(around), cd = std::cos(down), sd = std::sin(down);
            const float ahead[3] = {ca * cd, -sd, sa * cd}, right[3] = {-sa, 0.f, ca}, up[3] = {ca * sd, cd, sa * sd};
            for (int k = 0; k < 3; ++k) e.ahead[k] = ahead[k], e.right[k] = right[k], e.up[k] = up[k], e.at[k] = k == 1 ? high : 20.f * f.unit() - 10.f;
            const auto plane = [&](float x0, float z0, float x1, float z1, int cuts, float y, std::uint32_t color) {
                DrawCall c = f.blank(screen);
                f.look(c, e);
                c.target.color_format = 1u;
                c.primitive = PrimitiveType::Triangles;
                std::vector<float> xs{x0}, zs{z0};
                for (int k = 1; k < cuts; ++k) xs.push_back(x0 + (x1 - x0) * (k + 0.8f * f.unit() - 0.4f) / cuts), zs.push_back(z0 + (z1 - z0) * (k + 0.8f * f.unit() - 0.4f) / cuts);
                xs.push_back(x1), zs.push_back(z1);
                for (int zi = 0; zi < cuts; ++zi)
                    for (int xi = 0; xi < cuts; ++xi)
                        for (const auto [dx, dz] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}}) {
                            Vertex v;
                            v.position = {xs[xi + dx], y, zs[zi + dz], 1.f};
                            v.texcoord = {0.5f, 0.5f};
                            v.color = color;
                            c.vertices.push_back(v);
                        }
                c.stencil.test_enabled = true, c.stencil.function = 1u, c.stencil.pass = 2u, c.stencil.reference = 0u;
                return c;
            };
            DrawCall clear = f.flat(screen, 0, 0, 480, 272, 0xFF000000u);
            clear.clear_mode = true, clear.clear_flags = 7u;
            f.send(clear);
            f.send(plane(-40, -40, 40, 40, 1 + f.below(3), 0.f, 0xFF0000FFu));  // red lava
            const int parts = 1 + f.below(6);
            for (int k = 0; k < parts; ++k) {  // grey rock, in strips
                DrawCall c = plane(-40.f, -40.f + 80.f * k / parts, 40.f, -40.f + 80.f * (k + 1) / parts, 1 + f.below(7), 0.f, 0xFFFFFFFFu);
                c.blend = {true, 2u, 3u, 0u, 0u, 0u};
                c.texture.enabled = true;
                c.texture.address = kRock, c.texture.width = c.texture.height = 8u, c.texture.buffer_width = 8u;
                c.texture.format = TextureFormat::Rgba8888;
                c.texture.alpha_from_texture = true;
                f.send(c);
            }
            DrawCall glow = plane(-40, -40, 40, 40, 1 + f.below(5), 0.f, 0xFF004000u);
            glow.blend = {true, 2u, 10u, 0u, 0u, 0xFFFFFFu};
            glow.depth.write_enabled = false;
            f.send(glow);
            f.send(plane(-40, -40, 40, 40, 1 + f.below(5), -0.02f, 0xFFFF0000u));  // blue, 2 cm under it
            g_pictures.clear();
            gxm::flip(screen);
            const std::vector<std::uint8_t> &made = g_pictures.at(0);
            for (std::size_t at = 0; at + 2u < made.size(); at += 3u) {
                const int r = made[at], g = made[at + 1u], b = made[at + 2u];
                if (r + g + b == 0 || at < 5760u || made[at - 2880u] + made[at - 2879u] + made[at - 2878u] == 0 || made[at - 5760u] + made[at - 5759u] + made[at - 5758u] == 0) continue;  // the sky and the floor's end
                ++looked;
                wrong += r > 0x60 ? 1u : 0u;
                no_glow += r <= 0x60 && b <= 0x60 && g < 0x70 ? 1u : 0u;
                under += b > 0x60 ? 1u : 0u;
            }
        }
        const bool good = wrong * 2000u < looked && no_glow * 2000u < looked && g_errors == 0u;
        std::printf("%u points of floor: lava %u, no glow %u, what lies under it %u; %llu misuses of GXM\n%s\n", looked, wrong, no_glow, under,
                    static_cast<unsigned long long>(g_errors), good ? "ok" : "FAILED");
        return good ? 0 : 1;
    }
    // The bloom: the screen copied small, its stencil's reference going into the copy's alpha as on the PSP, and added to the screen by it.
    if (argc > 4 && std::string(argv[4]) == "bloom") {
        g_replay = true;  // (it has an alpha test)
        gxm::hold_msaa(true);
        unsigned bad = 0u;
        for (int i = 0; i < frames; ++i) {
            const std::uint32_t screen = kScreens[number++ & 1u];
            Frame f{std::mt19937{seed + static_cast<unsigned>(i)}, screen, memory, static_cast<std::uint64_t>(number) << 32u};
            std::uint32_t color = 0xFF000000u;
            for (unsigned k = 0; k < 24u; k += 8u) { const std::uint32_t v = static_cast<std::uint32_t>(f.below(24)); color |= (v << 3u | v >> 2u) << k; }
            const bool on = i % 5 != 4;
            const bool half = i % 7 == 6;
            gxm::set_bloom(on), gxm::set_bloom_half(half);
            const std::uint32_t material = i % 3 == 0 ? 0x80808080u : i % 3 == 1 ? 0x80FFFFFFu : 0x40FFFFFFu, reference = i % 4 == 3 ? 0u : 128u;
            DrawCall all = f.flat(screen, 0, 0, 480, 272, color);
            all.target.color_format = 1u;
            f.send(all);
            const auto into = [&](DrawCall c, std::uint32_t pass) {
                c.target.color_stride = 64u, c.target.color_format = 3u;
                c.stencil.test_enabled = true, c.stencil.function = 1u, c.stencil.reference = reference, c.stencil.mask = 0x80u;
                c.stencil.fail = c.stencil.depth_fail = pass == 1u ? 1u : 0u, c.stencil.pass = pass;
                f.send(c);
            };
            into(f.flat(kThird, 0, 0, 30, 17, 0xFF000000u), 1u);
            DrawCall copy = f.picture(kThird, screen, 0, 0, 30, 17, 0, 0, 480, 272);
            copy.texture.format = TextureFormat::Rgba5551;
            copy.texture.function = 0u, copy.texture.alpha_from_texture = true;
            into(copy, 2u);
            DrawCall over = f.picture(screen, kThird, -9, -5, 490, 277, 0, 0, 30, 17);
            over.target.color_format = 1u;
            over.texture.buffer_width = 64u, over.texture.width = over.texture.height = 32u;
            over.texture.function = 0u, over.texture.alpha_from_texture = true;
            for (Vertex &v : over.vertices) v.color = material;
            over.alpha_test = {true, 6u, 0u, 0xFFu};
            over.blend = {true, 2u, 10u, 0u, 0u, 0xFFFFFFu};
            f.send(over);
            g_pictures.clear();
            gxm::flip(screen);
            const std::vector<std::uint8_t> &made = g_pictures.at(0);
            for (unsigned k = 0; k < 3u; ++k) {
                const float own = static_cast<float>(color >> (8u * k) & 255u), part = static_cast<float>(material >> (8u * k) & 255u) / 255.f;
                const float want = own + own * part * (static_cast<float>(material >> 24u) / 255.f) * (on ? static_cast<float>(half ? reference / 2u : reference) / 255.f : 0.f);
                bad += std::fabs(static_cast<float>(made[(300u * 960u + 500u) * 3u + k]) - want) > 2.5f ? 1u : 0u;
            }
        }
        std::printf("%u of %d colours wrong; %llu misuses of GXM\n%s\n", bad, frames * 3, static_cast<unsigned long long>(g_errors), bad == 0u && g_errors == 0u ? "ok" : "FAILED");
        return bad == 0u && g_errors == 0u ? 0 : 1;
    }
    // The screen copied into the game's main memory and drawn from there (the EX Burst's screen break): from the picture shown, from
    // the one before it and from the one being drawn; then the memory used for something else.
    if (argc > 4 && std::string(argv[4]) == "taken") {
        gxm::hold_msaa(true);
        constexpr std::uint32_t kAt = 0x08A00000u;
        unsigned bad = 0u, points = 0u;
        const auto begin = [&] {
            const std::uint32_t screen = kScreens[number++ & 1u];
            return Frame{std::mt19937{seed + number}, screen, memory, static_cast<std::uint64_t>(number) << 32u};
        };
        const auto send = [](Frame &f, DrawCall c) {
            c.target.color_format = 0u;
            f.send(c);
        };
        const auto check = [&](int x, int y, std::uint32_t want) {  // PSP pixels
            ++points;
            for (unsigned k = 0; k < 3u; ++k)
                if (std::abs(g_pictures.at(0)[(static_cast<unsigned>(2 * y) * 960u + static_cast<unsigned>(2 * x)) * 3u + k] - static_cast<int>(want >> (8u * k) & 255u)) > 2) {
                    ++bad;
                    return;
                }
        };
        for (int i = 0; i < frames; ++i) {
            std::uint32_t colors[4];
            const auto quarters = [&](Frame &f, std::uint32_t screen) {
                for (int q = 0; q < 4; ++q) {
                    colors[q] = 0xFF000000u | (static_cast<std::uint32_t>(f.below(256)) | static_cast<std::uint32_t>(f.below(256)) << 8u | static_cast<std::uint32_t>(f.below(256)) << 16u);
                    send(f, f.flat(screen, (q & 1) * 240, (q >> 1) * 136, (q & 1) * 240 + 240, (q >> 1) * 136 + 136, colors[q]));
                }
            };
            const auto transfer = [&](std::uint32_t from) {
                BlockTransfer t{};
                t.source = 0x04000000u | from, t.source_stride = 512u, t.destination = kAt, t.destination_stride = 480u;
                t.width = 480u, t.height = 272u, t.bytes_per_pixel = 2u;
                std::memset(memory.raw_pointer(kAt, 480u * 272u * 2u), 0, 480u * 272u * 2u);
                gxm::block_transfer(t, memory);
            };
            const auto pieces = [&](Frame &f, std::uint32_t screen, TextureFormat format = TextureFormat::Rgba5650) {
                send(f, f.flat(screen, 0, 0, 480, 272, 0xFF000000u));
                DrawCall c = f.picture(screen, kAt, 60, 34, 300, 170, 0, 0, 480, 272);
                c.texture.format = format;
                c.texture.buffer_width = 480u;
                send(f, c);
            };
            const auto seen = [&] {
                g_pictures.clear();
                gxm::flip(kScreens[(number - 1u) & 1u]);
                for (int q = 0; q < 4; ++q) check(120 + 120 * (q & 1), 68 + 68 * (q >> 1), colors[q]);
                check(20, 20, 0u), check(400, 200, 0u);
            };
            {
                Frame f = begin();
                quarters(f, kScreens[(number - 1u) & 1u]);
                if (i % 3 != 2) gxm::flip(kScreens[(number - 1u) & 1u]);
                else {  // the picture being drawn
                    transfer(kScreens[(number - 1u) & 1u]);
                    pieces(f, kScreens[(number - 1u) & 1u]);
                    seen();
                }
            }
            if (i % 3 != 2) {
                Frame f = begin();
                const std::uint32_t screen = kScreens[(number - 1u) & 1u], shown = kScreens[number & 1u];
                transfer(i % 3 == 0 ? shown : screen);
                pieces(f, screen);
                seen();
            }
            for (int more = 0; more < 2; ++more) {
                Frame f = begin();
                pieces(f, kScreens[(number - 1u) & 1u]);
                seen();
            }
            Frame f = begin();  // the memory given back and used for another picture
            auto *const pixels = reinterpret_cast<std::uint16_t *>(memory.raw_pointer(kAt, 512u * 512u * 2u));
            const auto other = static_cast<std::uint16_t>(0x8000 | i * 2 % 32 << 10 | 5);
            for (std::uint32_t k = 0; k < 512u * 512u; ++k) pixels[k] = other;
            for (std::uint32_t &color : colors) color = 0xFF000000u | (static_cast<std::uint32_t>(other >> 10 & 31) * 255u / 31u) << 16u | (5u * 255u / 31u);
            pieces(f, kScreens[(number - 1u) & 1u], TextureFormat::Rgba5551);
            seen();
        }
        std::printf("%u of %u points wrong; %llu misuses of GXM\n%s\n", bad, points, static_cast<unsigned long long>(g_errors), bad == 0u && g_errors == 0u ? "ok" : "FAILED");
        return bad == 0u && g_errors == 0u ? 0 : 1;
    }
    // The sepia of the story's scenes, as 0x08875B40 draws it, against what the PSP makes of the same colours in its 5-bit steps.
    if (argc > 4 && std::string(argv[4]) == "sepia") {
        gxm::hold_msaa(true);
        unsigned bad = 0u;
        std::mt19937 random{seed};
        const auto unit = [&] { return static_cast<float>(random() % 1000u) / 999.f; };
        for (int i = 0; i < frames * 4; ++i) {
            const std::uint32_t screen = kScreens[number++ & 1u];
            Frame f{std::mt19937{seed + static_cast<unsigned>(i)}, screen, memory, static_cast<std::uint64_t>(number) << 32u};
            const bool none = i % 8 == 7;  // a frame without, after one with
            const float strength = i % 3 == 0 ? 1.f : unit(), bright = unit() * 1.5f - 0.3f, blue = unit() * 0.4f - 0.2f, red = unit() * 0.4f - 0.2f;
            std::uint32_t colours[12][8];
            for (int y = 0; y < 12; ++y)
                for (int x = 0; x < 8; ++x) {
                    std::uint32_t c = 0xFF000000u;
                    for (unsigned k = 0; k < 24u; k += 8u) { const std::uint32_t v = random() % 32u; c |= (v << 3u | v >> 2u) << k; }
                    DrawCall one = f.flat(screen, x * 60.f, y * 24.f, x * 60.f + 60.f, y * 24.f + 24.f, colours[y][x] = c);
                    one.target.color_format = 1u;
                    f.send(one);
                }
            f.sepia_object(strength, bright, blue, red, false);
            const float parts[3] = {0.299f, 0.587f, 0.114f};
            int weight[3];
            for (int k = 0; k < 3; ++k) weight[k] = static_cast<int>(std::min(parts[k] * (1.f + bright) * 255.f, 255.f));
            const float tint[3] = {1.402f * red, -0.344136f * red - 0.714136f * blue, 1.772f * blue};
            if (!none) {
                for (unsigned k = 0; k < 3u; ++k) {
                    DrawCall c = f.picture(kThird, screen, 0, 0, 480, 272, 0, 0, 480, 272);
                    c.target.color_format = 1u;
                    c.texture.format = TextureFormat::Clut16;
                    c.texture.function = 0u;
                    c.texture.clut_address = 0x089D6050u, c.texture.clut_format = 1u, c.texture.clut_mask = 0x1Fu;
                    c.texture.clut_shift = 5u * k;
                    for (Vertex &v : c.vertices) v.color = 0xFF000000u | static_cast<std::uint32_t>(weight[k]);
                    c.blend = {true, 2u, k == 0u ? 3u : 10u, 0u, 0u, 0xFFFFFFu};
                    f.send(c);
                }
                DrawCall grey = f.picture(kThird, kThird, 0, 0, 480, 272, 0, 0, 480, 272);
                grey.target.color_format = 1u;
                grey.texture.format = TextureFormat::Clut16;
                grey.texture.clut_address = 0x089D6090u, grey.texture.clut_format = 1u, grey.texture.clut_mask = 0x1Fu;
                f.send(grey);
                for (const std::uint32_t equation : {0u, 2u}) {
                    DrawCall c = f.flat(kThird, 0, 0, 480, 272, 0xFF102030u);
                    c.target.color_format = 1u;
                    c.blend = {true, 2u, 10u, equation, 0u, 0xFFFFFFu};
                    f.send(c);
                }
                DrawCall over = f.picture(screen, kThird, 0, 0, 480, 272, 0, 0, 480, 272);
                over.target.color_format = 1u;
                over.texture.format = TextureFormat::Rgba5551;
                over.texture.function = 0u;
                for (Vertex &v : over.vertices) v.color = 0xFFFFFFu | static_cast<std::uint32_t>(strength * 255.f) << 24u;
                over.blend = {true, 2u, 3u, 0u, 0u, 0u};
                f.send(over);
                // The same buffer for something else after it: a small picture that has to come out as it is.
                DrawCall small = f.flat(kThird, 0, 0, 30, 17, 0xFF2040C0u);
                small.target.color_stride = 64u, small.target.color_format = 3u;
                f.send(small);
                DrawCall shown = f.picture(screen, kThird, 440, 250, 470, 267, 0, 0, 30, 17);
                shown.texture.buffer_width = 64u;
                shown.target.color_format = 1u;
                f.send(shown);
            }
            g_pictures.clear();
            gxm::flip(screen);
            const std::vector<std::uint8_t> &made = g_pictures.at(0);
            const auto at = [&](unsigned x, unsigned y, unsigned k) { return static_cast<int>(made[(y * 960u + x) * 3u + k]); };
            const auto five = [](int v) { v = std::clamp(v, 0, 255) >> 3; return v << 3 | v >> 2; };
            double sum = 0.0;
            int most = 0;
            for (int y = 0; y < 10; ++y)  // (the small picture lies over the row below)
                for (int x = 0; x < 8; ++x) {
                    int level = 0;
                    for (unsigned k = 0; k < 3u; ++k) level = five(level + static_cast<int>(colours[y][x] >> (8u * k) & 255u) * weight[k] / 255);
                    for (unsigned k = 0; k < 3u; ++k) {
                        const int own = static_cast<int>(colours[y][x] >> (8u * k) & 255u), t = static_cast<int>(std::clamp(tint[k], -1.f, 1.f) * 255.f);
                        const int a = none ? 0 : static_cast<int>(strength * 255.f), d = at(x * 120u + 60u, y * 48u + 24u, k) - (five(level + t) * a + own * (255 - a)) / 255;
                        sum += d;
                        most = std::max(most, std::abs(d));
                    }
                }
            const bool small = none || (at(910u, 516u, 0u) == 0xC0 && at(910u, 516u, 1u) == 0x40 && at(910u, 516u, 2u) == 0x20);
            const bool good = std::fabs(sum / 240.0) <= (none ? 0.5 : 5.0) && most <= (none ? 1 : 30) && small;
            bad += good ? 0u : 1u;
            std::printf("frame %d: strength %.2f brightness %.2f: %.1f of 255 apart on average, at most %d%s%s\n", i, none ? 0.f : strength, bright, sum / 240.0, most,
                        small ? "" : ", the picture after it wrong", good ? "" : " WRONG");
        }
        std::printf("%u of %d frames wrong; %llu misuses of GXM\n%s\n", bad, frames * 4, static_cast<unsigned long long>(g_errors), bad == 0u && g_errors == 0u ? "ok" : "FAILED");
        return bad == 0u && g_errors == 0u ? 0 : 1;
    }
    if (argc > 4 && std::string(argv[4]) == "shadow") {
        gxm::hold_msaa(true);
        unsigned bad = 0u;
        std::uint64_t compared = 0u, dark = 0u;
        for (int i = 0; i < frames * 8 + 40; ++i) {
            const std::uint32_t screen = kScreens[number++ & 1u];
            Frame f{std::mt19937{seed * 1000u + static_cast<unsigned>(i)}, screen, memory, static_cast<std::uint64_t>(number) << 32u};
            const Frame::Shaded wanted = f.shadows(i % 16 == 15, seed * 1000u + static_cast<unsigned>(i / 8), i / 8 % 5 == 4);
            g_pictures.clear();
            gxm::flip(screen);
            if (i < 40 || i % 8 != 7) continue;  // (buffers nothing reads yet)
            const std::vector<std::uint8_t> &made = g_pictures.at(0);
            unsigned off = 0u, most = 0u;
            for (std::size_t k = 0; k < wanted.sure.size(); ++k) {
                if (!wanted.sure[k]) continue;
                ++compared, dark += wanted.dark[k];
                int d = 0;
                for (unsigned part = 0; part < 3u; ++part) d = std::max(d, std::abs(made[k * 3u + part] - wanted.picture[k * 3u + part]));
                most = std::max(most, static_cast<unsigned>(d));
                off += d > 3 ? 1u : 0u;
            }
            if (off > 60u) ++bad;
            std::printf("frame %d: %u pixels off, at most %u\n", i, off, most);
            if (const char *const to = std::getenv("DUMP"); to != nullptr)
                for (int which = 0; which < 2; ++which) {
                    std::FILE *const file = std::fopen((std::string(to) + "/s" + std::to_string(i) + (which ? "_wanted.ppm" : "_made.ppm")).c_str(), "wb");
                    std::fprintf(file, "P6 960 544 255\n");
                    std::fwrite((which ? wanted.picture : made).data(), 1u, made.size(), file);
                    std::fclose(file);
                }
        }
        const bool good = bad == 0u && g_errors == 0u && (frames < 8 || dark > 100u * static_cast<unsigned>(frames));
        std::printf("%u of %d frames wrong; %.1f million pixels compared, %.0f thousand of them in a shadow; %llu misuses of GXM\n%s\n", bad, frames,
                    compared / 1e6, dark / 1e3, static_cast<unsigned long long>(g_errors), good ? "ok" : "FAILED");
        return good ? 0 : 1;
    }
    // "late": the picture kept of the screen drawn every frame, and only when something reads it. The pictures may differ
    // only by the HUD in it, in a frame that is the first to read it.
    g_late = argc > 4 && std::string(argv[4]) == "late";
    // The fourth argument, "join": "Fewer, smaller passes" off and on instead, with buffers in between everywhere. The
    // pictures must be the same.
    g_mixed = argc > 4 && std::string(argv[4]) == "join";
    gxm::hold_msaa(argc <= 5);
    if (g_mixed) gxm::set_copies_over(seed % 3u == 0u ? 60u : 0u);
    gxm::set_joined_screen(false);
    std::vector<std::vector<std::uint8_t>> sets[2];
    std::uint64_t shaded[2]{}, scenes[2]{};
    for (int on = 0; on < 2; ++on) {
        if (g_mixed) gxm::set_joined_screen(on != 0), gxm::set_half_glow(argc > 5);
        else if (g_late) gxm::set_read_lately(on != 0 ? 3u : 60u), gxm::set_half_glow(false);
        else gxm::set_half_glow(on != 0);
        for (unsigned i = 0; i < (g_late ? 20u : std::getenv("LESS") != nullptr ? 3u : 8u); ++i) run(seed * 1000u + 900u + i);  // (more than a trial, for "late")
        g_pictures.clear();
        if (g_late) number = 100u;
        g_shaded = g_scenes = 0u;
        for (int i = 0; i < frames; ++i)
            for (int twice = 0; twice < 2; ++twice) run(seed * 1000u + static_cast<unsigned>(i));  // the layer goes by the frame before
        sets[on] = g_pictures;
        shaded[on] = g_shaded;
        scenes[on] = g_scenes;
    }
    double worst_mean = 0.0, worst_share = 0.0;
    for (int i = 0; i < 2 * frames; ++i) {
        const auto &a = sets[0].at(i), &b = sets[1].at(i);
        double sum = 0.0;
        unsigned off = 0u, blocks = 0u;
        for (unsigned y = 0; y < 544u; y += 8u)
            for (unsigned x = 0; x < 960u; x += 8u, ++blocks) {
                int d[3]{};
                for (unsigned v = 0; v < 8u; ++v)
                    for (unsigned u = 0; u < 8u; ++u)
                        for (unsigned k = 0; k < 3u; ++k) {
                            const std::size_t at = ((y + v) * 960u + x + u) * 3u + k;
                            d[k] += b[at] - a[at];
                        }
                const double most = std::max({std::abs(d[0]), std::abs(d[1]), std::abs(d[2])}) / 64.0;
                sum += most;
                off += most > 8.0 ? 1u : 0u;
            }
        std::printf("frame %d: mean difference %.2f of 255, %.2f%% of 8x8 blocks over 8\n", i, sum / blocks, 100.0 * off / blocks);
        worst_mean = std::max(worst_mean, sum / blocks);
        worst_share = std::max(worst_share, 100.0 * off / blocks);
        if (std::getenv("DUMP") != nullptr)
            for (int on = 0; on < 2; ++on) {
                const std::string name = std::string(std::getenv("DUMP")) + "/f" + std::to_string(i) + (on ? "_on" : "_off") + ".ppm";
                std::FILE *file = std::fopen(name.c_str(), "wb");
                std::fprintf(file, "P6 960 544 255\n");
                std::fwrite(sets[on][i].data(), 1u, sets[on][i].size(), file);
                std::fclose(file);
            }
    }
    std::printf("pixels shaded: %.1f million off, %.1f on; %llu misuses of GXM\n", shaded[0] / 1e6, shaded[1] / 1e6,
                static_cast<unsigned long long>(g_errors));
    if (g_mixed) {
        unsigned differ = 0u;
        // With multisampling a scene that ends averages each pixel's samples: with more scenes an edge comes out a little
        // different. Up to 12 of 255 there; without it the same bit for bit.
        const int allowed = samples > 1 ? 12 : 0;
        for (int i = 0; i < 2 * frames; ++i) {
            int most = 0;
            for (std::size_t k = 0; k < sets[0].at(i).size(); ++k) most = std::max(most, std::abs(sets[0][i][k] - sets[1].at(i)[k]));
            std::printf("frame %d: at most %d\n", i, most);
            differ += most > allowed ? 1u : 0u;
        }
        std::printf("%u of %d pictures differ; scenes %llu off, %llu on\n", differ, 2 * frames,
                    static_cast<unsigned long long>(scenes[0]), static_cast<unsigned long long>(scenes[1]));
        if (differ != 0u && argc <= 5) ++g_errors;  // (with "Half-size glow" on as well, what the layer takes may differ)
    }
    const bool good = g_errors == 0u && worst_mean < 2.0 && worst_share < 2.0;
    std::puts(good ? "ok" : "FAILED");
    std::fflush(stdout);
    std::_Exit(good ? 0 : 1);
}
