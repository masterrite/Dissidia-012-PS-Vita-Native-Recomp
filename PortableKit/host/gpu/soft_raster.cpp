// A reference drawing of prepared draws, for checking them against the Vulkan renderer on a PC:
//
// <prefix>_SOFT_RASTER_DIR=<folder>   where the pictures go <prefix>_SOFT_RASTER_FRAMES=a,b,c   the frames to
// draw
//
// Each named frame is drawn in software, one PSP pixel per pixel, and saved as soft_<frame>.bmp when the game
// shows it.

#include "psprecomp/log_printf.hpp"
#include "gpu/soft_raster.hpp"

#include "profile.hpp"
#include "gpu/draw_prep.hpp"
#include "gpu/texture_decode.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace portablekit::gpu::soft {
namespace {

constexpr int kWidth = 480, kHeight = 272;

struct Target {
    std::vector<std::uint32_t> color = std::vector<std::uint32_t>(kWidth * kHeight, 0xFF000000u);
    std::vector<float> depth = std::vector<float>(kWidth * kHeight, 0.0f);
};

struct State {
    bool enabled{};
    std::string folder;
    std::set<std::uint64_t> frames;
    std::uint64_t frame{};  // flips so far: the frame being drawn
    std::map<std::uint32_t, Target> targets;
    std::map<std::uint32_t, std::array<std::uint32_t, 3>> stats;  // per target: draws, draws reading video memory, vertices
    struct CachedTexture {
        std::vector<std::uint32_t> pixels;
        int width{}, height{};
    };
    std::map<std::array<std::uint32_t, 6>, CachedTexture> textures;  // of the frame being drawn
};

State &state() {
    static State s = [] {
        State made;
        const char *folder = portablekit::env("SOFT_RASTER_DIR");
        const char *frames = portablekit::env("SOFT_RASTER_FRAMES");
        if (folder == nullptr || frames == nullptr) return made;
        made.enabled = true;
        made.folder = folder;
        for (const char *at = frames; *at != '\0';) {
            char *end = nullptr;
            made.frames.insert(std::strtoull(at, &end, 10));
            at = *end == ',' ? end + 1 : end;
            if (end == at && *at != '\0') break;
        }
        return made;
    }();
    return s;
}

bool drawing() { return state().enabled && state().frames.contains(state().frame + 1u); }

struct Clip {
    float x, y, z, w, u, v;
    float r, g, b, a, sr, sg, sb, fog;
};

Clip to_clip(const PreparedVertex &in) {
    return {in.x, in.y, in.z, in.w, in.u, in.v,
            static_cast<float>(in.color & 0xFFu) / 255.0f, static_cast<float>((in.color >> 8u) & 0xFFu) / 255.0f,
            static_cast<float>((in.color >> 16u) & 0xFFu) / 255.0f, static_cast<float>(in.color >> 24u) / 255.0f,
            static_cast<float>(in.extra & 0xFFu) / 255.0f, static_cast<float>((in.extra >> 8u) & 0xFFu) / 255.0f,
            static_cast<float>((in.extra >> 16u) & 0xFFu) / 255.0f, static_cast<float>(in.extra >> 24u) / 255.0f};
}

Clip mix(const Clip &a, const Clip &b, float t) {
    Clip out;
    const float *pa = &a.x, *pb = &b.x;
    float *po = &out.x;
    for (int i = 0; i < 14; ++i) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    return out;
}

// Clips a polygon against one plane, given each vertex's signed distance.
template <typename Distance> void clip_plane(std::vector<Clip> &polygon, Distance distance) {
    std::vector<Clip> out;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Clip &a = polygon[i], &b = polygon[(i + 1u) % polygon.size()];
        const float da = distance(a), db = distance(b);
        if (da >= 0.0f) out.push_back(a);
        if ((da >= 0.0f) != (db >= 0.0f)) out.push_back(mix(a, b, da / (da - db)));
    }
    polygon = std::move(out);
}

bool compare(std::uint8_t function, float value, float stored) {
    switch (function) {
    case 0u: return false;
    case 1u: return true;
    case 2u: return value == stored;
    case 3u: return value != stored;
    case 4u: return value < stored;
    case 5u: return value <= stored;
    case 6u: return value > stored;
    default: return value >= stored;
    }
}

float factor(Factor f, int channel, const float *source, const float *destination, const float *constant) {
    switch (f) {
    case Factor::Zero: return 0.0f;
    case Factor::One: return 1.0f;
    case Factor::SourceColor: return source[channel];
    case Factor::InverseSourceColor: return 1.0f - source[channel];
    case Factor::DestinationColor: return destination[channel];
    case Factor::InverseDestinationColor: return 1.0f - destination[channel];
    case Factor::SourceAlpha: return source[3];
    case Factor::InverseSourceAlpha: return 1.0f - source[3];
    case Factor::DestinationAlpha: return destination[3];
    case Factor::InverseDestinationAlpha: return 1.0f - destination[3];
    case Factor::Constant: return constant[channel];
    default: return 1.0f - constant[channel];
    }
}

void draw_triangle(Target &target, const PreparedDraw &draw, const State::CachedTexture *texture, const Clip &c0,
                   const Clip &c1, const Clip &c2) {
    struct Screen {
        float x, y, z, inv_w;
    };
    const auto project = [](const Clip &c) {
        const float inv = 1.0f / c.w;
        return Screen{(c.x * inv + 1.0f) * 240.0f, (1.0f - c.y * inv) * 136.0f, (c.z * inv + 1.0f) * 0.5f, inv};
    };
    const Screen s0 = project(c0), s1 = project(c1), s2 = project(c2);
    const float area = (s1.x - s0.x) * (s2.y - s0.y) - (s2.x - s0.x) * (s1.y - s0.y);
    if (area == 0.0f) return;
    // Screen y runs down: a positive area is clockwise as seen.
    if (draw.cull && (area > 0.0f) != draw.front_clockwise) return;
    const int x_low = std::max<int>({0, static_cast<int>(draw.scissor_x1),
                                     static_cast<int>(std::floor(std::min({s0.x, s1.x, s2.x})))});
    const int x_high = std::min<int>({kWidth - 1, static_cast<int>(draw.scissor_x2),
                                      static_cast<int>(std::ceil(std::max({s0.x, s1.x, s2.x})))});
    const int y_low = std::max<int>({0, static_cast<int>(draw.scissor_y1),
                                     static_cast<int>(std::floor(std::min({s0.y, s1.y, s2.y})))});
    const int y_high = std::min<int>({kHeight - 1, static_cast<int>(draw.scissor_y2),
                                      static_cast<int>(std::ceil(std::max({s0.y, s1.y, s2.y})))});
    const float constant[3] = {static_cast<float>(draw.blend_constant & 0xFFu) / 255.0f,
                               static_cast<float>((draw.blend_constant >> 8u) & 0xFFu) / 255.0f,
                               static_cast<float>((draw.blend_constant >> 16u) & 0xFFu) / 255.0f};
    for (int y = y_low; y <= y_high; ++y) {
        for (int x = x_low; x <= x_high; ++x) {
            const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
            float w0 = ((s1.x - px) * (s2.y - py) - (s2.x - px) * (s1.y - py)) / area;
            float w1 = ((s2.x - px) * (s0.y - py) - (s0.x - px) * (s2.y - py)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            const float depth = std::clamp(w0 * s0.z + w1 * s1.z + w2 * s2.z, 0.0f, 1.0f);
            const std::size_t at = static_cast<std::size_t>(y) * kWidth + x;
            if (draw.depth_test && !compare(draw.depth_function, depth, target.depth[at])) continue;
            // Perspective-correct weights.
            const float q0 = w0 * s0.inv_w, q1 = w1 * s1.inv_w, q2 = w2 * s2.inv_w;
            const float q = 1.0f / (q0 + q1 + q2);
            const auto lerp = [&](float a, float b, float c) { return (a * q0 + b * q1 + c * q2) * q; };
            float color[4] = {lerp(c0.r, c1.r, c2.r), lerp(c0.g, c1.g, c2.g), lerp(c0.b, c1.b, c2.b),
                              lerp(c0.a, c1.a, c2.a)};
            if (draw.textured && texture != nullptr && texture->width > 0) {
                float u = lerp(c0.u, c1.u, c2.u), v = lerp(c0.v, c1.v, c2.v);
                const auto wrap = [](float t, bool clamp, int size) {
                    if (!std::isfinite(t)) return 0;
                    if (clamp) return std::clamp(static_cast<int>(std::floor(t * size)), 0, size - 1);
                    t -= std::floor(t);
                    return std::min(static_cast<int>(t * size), size - 1);
                };
                const std::uint32_t texel =
                    texture->pixels[static_cast<std::size_t>(wrap(v, draw.clamp_v, texture->height)) * texture->width +
                                    wrap(u, draw.clamp_u, texture->width)];
                float t[4] = {static_cast<float>(texel & 0xFFu) / 255.0f,
                              static_cast<float>((texel >> 8u) & 0xFFu) / 255.0f,
                              static_cast<float>((texel >> 16u) & 0xFFu) / 255.0f,
                              static_cast<float>(texel >> 24u) / 255.0f};
                if (draw.texture_rgb_only) t[3] = 1.0f;
                switch (draw.texture_function) {
                case 0u:
                    for (int i = 0; i < 4; ++i) color[i] *= t[i];
                    break;
                case 1u:
                    for (int i = 0; i < 3; ++i) color[i] += (t[i] - color[i]) * t[3];
                    break;
                case 2u:
                    for (int i = 0; i < 3; ++i) color[i] += (t[i] - color[i]) * t[i];
                    color[3] *= t[3];
                    break;
                default:
                    for (int i = 0; i < 3; ++i) color[i] = t[i];
                    if (!draw.texture_rgb_only) color[3] = t[3];
                    break;
                }
                if (draw.color_double)
                    for (int i = 0; i < 3; ++i) color[i] = std::min(color[i] * 2.0f, 1.0f);
            }
            const float specular[3] = {lerp(c0.sr, c1.sr, c2.sr), lerp(c0.sg, c1.sg, c2.sg), lerp(c0.sb, c1.sb, c2.sb)};
            for (int i = 0; i < 3; ++i) color[i] = std::min(color[i] + specular[i], 1.0f);
            if (draw.fog) {
                const float fog = std::clamp(lerp(c0.fog, c1.fog, c2.fog), 0.0f, 1.0f);
                for (int i = 0; i < 3; ++i) {
                    const float fog_channel = static_cast<float>((draw.fog_color >> (8 * i)) & 0xFFu) / 255.0f;
                    color[i] = fog_channel + (color[i] - fog_channel) * fog;
                }
            }
            if (draw.alpha_function != 0u) {
                const float reference = static_cast<float>(draw.alpha_reference) / 255.0f;
                const float alpha = color[3];
                bool pass = true;
                switch (draw.alpha_function) {
                case 1u: pass = false; break;
                case 2u: pass = std::fabs(alpha - reference) < 0.002f; break;
                case 3u: pass = std::fabs(alpha - reference) >= 0.002f; break;
                case 4u: pass = alpha < reference; break;
                case 5u: pass = alpha <= reference; break;
                case 6u: pass = alpha > reference; break;
                default: pass = alpha >= reference; break;
                }
                if (!pass) continue;
            }
            if (draw.double_alpha) color[3] = std::min(color[3] * 2.0f, 1.0f);
            const std::uint32_t stored = target.color[at];
            const float destination[4] = {static_cast<float>(stored & 0xFFu) / 255.0f,
                                          static_cast<float>((stored >> 8u) & 0xFFu) / 255.0f,
                                          static_cast<float>((stored >> 16u) & 0xFFu) / 255.0f,
                                          static_cast<float>(stored >> 24u) / 255.0f};
            float result[4];
            for (int i = 0; i < 4; ++i) {
                if (!draw.blend) {
                    result[i] = color[i];
                    continue;
                }
                const float s = color[i] * factor(draw.source_factor, i, color, destination, constant);
                const float d = destination[i] * factor(draw.destination_factor, i, color, destination, constant);
                switch (draw.blend_equation) {
                case 0u: result[i] = s + d; break;
                case 1u: result[i] = s - d; break;
                case 2u: result[i] = d - s; break;
                case 3u: result[i] = std::min(color[i], destination[i]); break;
                case 4u: result[i] = std::max(color[i], destination[i]); break;
                default: result[i] = std::fabs(color[i] - destination[i]); break;
                }
            }
            std::uint32_t packed = 0u;
            for (int i = 0; i < 4; ++i) {
                const std::uint32_t value = (draw.color_mask >> i) & 1u
                    ? static_cast<std::uint32_t>(std::lround(std::clamp(result[i], 0.0f, 1.0f) * 255.0f))
                    : (stored >> (8 * i)) & 0xFFu;
                packed |= value << (8 * i);
            }
            target.color[at] = packed;
            if (draw.depth_test && draw.depth_write) target.depth[at] = depth;
        }
    }
}

} // namespace

bool active() { return state().enabled; }

void submit(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    if (!drawing()) return;
    static PreparedDraw draw;
    if (!prepare_draw(call, draw)) return;
    State &s = state();
    // <prefix>_SOFT_DRAWS=1: every draw of the frames kept, by where its vertices and texture are in the
    // game's memory; and once a frame, where the models are.
    if (portablekit::env("SOFT_DRAWS") != nullptr) {
        static std::uint64_t scanned = ~0ull;
        if (scanned != s.frame) {
            scanned = s.frame;
            constexpr std::uint32_t kBase = 0x08800000u, kSize = 0x01800000u;
            if (const std::uint8_t *ram = memory.raw_pointer(kBase, kSize)) {
                for (std::uint32_t at = 0; at + 32u < kSize; at += 4u) {
                    if (std::memcmp(ram + at, "OMG.00.1PSP", 11) != 0) continue;
                    std::uint32_t size = 0;
                    std::memcpy(&size, ram + at + 20u, 4u);
                    std::cerr << "[soft-draws] frame " << s.frame << " model at " << std::hex << kBase + at << " size "
                              << size + 16u << std::dec << "\n";
                }
            }
        }
        // Each 256 x 256 texture's bytes, once a frame, to compare between frames.
        {
            static std::set<std::pair<std::uint64_t, std::uint32_t>> dumped;
            if (call.texture.width == 256u && call.texture.height == 256u &&
                dumped.insert({s.frame, call.texture.address}).second) {
                if (const std::uint8_t *bytes = memory.raw_pointer(call.texture.address, 65536u)) {
                    char name[96];
                    std::snprintf(name, sizeof name, "/tmp/sd/tex_%llu_%08x.bin", static_cast<unsigned long long>(s.frame),
                                  static_cast<unsigned>(call.texture.address));
                    if (std::FILE *file = std::fopen(name, "wb")) {
                        std::fwrite(bytes, 1, 65536u, file);
                        std::fclose(file);
                    }
                }
            }
        }
        std::cerr << "[soft-draws] frame " << s.frame << std::hex << " vaddr " << call.vertex_address << " iaddr "
                  << call.index_address << std::dec << " n " << call.vertices.size() << " prim "
                  << static_cast<int>(call.primitive) << std::hex << " vtype " << call.vertex_type << " tex "
                  << call.texture.address << std::dec << " " << call.texture.width << "x" << call.texture.height
                  << " fmt " << static_cast<int>(call.texture.format) << std::hex << " clut " << call.texture.clut_address
                  << std::dec << " uvscale " << call.texture.scale_u << "," << call.texture.scale_v << " uvoff "
                  << call.texture.offset_u << "," << call.texture.offset_v << " through " << call.through << std::hex
                  << " texels " << [&] {
                         const TextureState &t = call.texture;
                         unsigned bits = 32u;
                         switch (t.format) {
                         case TextureFormat::Rgba5650: case TextureFormat::Rgba5551: case TextureFormat::Rgba4444:
                         case TextureFormat::Clut16: bits = 16u; break;
                         case TextureFormat::Clut4: case TextureFormat::Dxt1: bits = 4u; break;
                         case TextureFormat::Clut8: case TextureFormat::Dxt3: case TextureFormat::Dxt5: bits = 8u; break;
                         default: break;
                         }
                         const std::uint32_t size = std::max<std::uint32_t>(t.buffer_width, t.width) * t.height * bits / 8u;
                         std::uint32_t h = 2166136261u;
                         if (const std::uint8_t *b = t.enabled && size ? memory.raw_pointer(t.address, size) : nullptr)
                             for (std::uint32_t i = 0; i < size; ++i) h = (h ^ b[i]) * 16777619u;
                         return h;
                     }() << " palette " << [&] {
                         std::uint32_t h = 2166136261u;
                         if (const std::uint8_t *b = call.texture.clut_address ? memory.raw_pointer(call.texture.clut_address, 1024u) : nullptr)
                             for (std::uint32_t i = 0; i < 1024u; ++i) h = (h ^ b[i]) * 16777619u;
                         return h;
                     }() << std::dec << " cull " << call.culling_enabled << "/" << call.cull_clockwise << " depth "
                  << call.depth.test_enabled << "/" << call.depth.function << "/" << call.depth.write_enabled << " target "
                  << std::hex << call.target.color_address << std::dec << "\n";
    }
    // <prefix>_SOFT_TRACE=x1,y1,x2,y2: the state of every draw whose first vertex lies in that rectangle, in
    // the frames kept.
    if (static const char *trace = portablekit::env("SOFT_TRACE"); trace != nullptr && !draw.vertices.empty()) {
        static int rect[4] = {0, 0, 480, 272};
        static const bool parsed = std::sscanf(trace, "%d,%d,%d,%d", &rect[0], &rect[1], &rect[2], &rect[3]) == 4;
        (void)parsed;
        const PreparedVertex &v = draw.vertices[0];
        const float w = v.w != 0.0f ? v.w : 1.0f;
        const float x = (v.x / w + 1.0f) * 240.0f, y = (1.0f - v.y / w) * 136.0f;
        if (x >= rect[0] && x <= rect[2] && y >= rect[1] && y <= rect[3])
            std::cerr << "[soft-trace] frame " << s.frame << " at " << x << "," << y << " verts " << draw.vertices.size()
                      << " prim " << static_cast<int>(call.primitive) << " through " << call.through << std::hex
                      << " color " << v.color << " tex " << draw.textured << " fmt " << static_cast<int>(call.texture.format)
                      << " tfx " << static_cast<int>(draw.texture_function) << " rgbonly " << draw.texture_rgb_only
                      << " x2 " << draw.color_double << " blend " << draw.blend << " eq " << static_cast<int>(draw.blend_equation)
                      << " src " << static_cast<int>(draw.source_factor) << "(" << call.blend.source_factor << ") dst "
                      << static_cast<int>(draw.destination_factor) << "(" << call.blend.destination_factor << ") fixed "
                      << call.blend.fixed_source << "/" << call.blend.fixed_destination << " atest "
                      << static_cast<int>(draw.alpha_function) << " ref " << static_cast<int>(draw.alpha_reference)
                      << " mask " << static_cast<int>(draw.color_mask) << " dbl-a " << draw.double_alpha << " linear "
                      << draw.linear << " clut " << call.texture.clut_address << std::dec << " " << call.texture.width
                      << "x" << call.texture.height << "\n";
    }
    // What the frame draws where, for a renderer that has to do the same.
    {
        auto &count = s.stats[call.target.color_address & 0x3FFFFFFFu];
        ++count[0];
        if (draw.textured && (call.texture.address & 0x1F000000u) == 0x04000000u) ++count[1];
        count[2] += static_cast<std::uint32_t>(draw.vertices.size());
    }
    Target &target = s.targets[call.target.color_address & 0x3FFFFFFFu];
    const State::CachedTexture *texture = nullptr;
    if (draw.textured) {
        const TextureState &t = call.texture;
        const std::array<std::uint32_t, 6> key{t.address, t.clut_address, static_cast<std::uint32_t>(t.format),
                                               static_cast<std::uint32_t>(t.width) << 16u | t.height,
                                               t.clut_format << 16u ^ t.clut_shift << 8u ^ t.clut_mask,
                                               t.clut_offset << 1u | (t.swizzled ? 1u : 0u)};
        auto found = s.textures.find(key);
        if (found == s.textures.end()) {
            State::CachedTexture made;
            // A texture that is a frame buffer drawn here: its picture.
            if (const auto rendered = s.targets.find(t.address & 0x3FFFFFFFu);
                rendered != s.targets.end() && &rendered->second != &target) {
                made.width = t.width;
                made.height = t.height;
                made.pixels.assign(static_cast<std::size_t>(t.width) * t.height, 0u);
                for (int y = 0; y < std::min<int>(t.height, kHeight); ++y)
                    for (int x = 0; x < std::min<int>(t.width, kWidth); ++x)
                        made.pixels[static_cast<std::size_t>(y) * t.width + x] = rendered->second.color[y * kWidth + x];
            } else if (decode_texture(memory, t, made.pixels)) {
                made.width = t.width;
                made.height = t.height;
            }
            found = s.textures.emplace(key, std::move(made)).first;
        }
        texture = &found->second;
    }
    for (std::size_t i = 0; i + 2u < draw.indices.size(); i += 3u) {
        std::vector<Clip> polygon{to_clip(draw.vertices[draw.indices[i]]), to_clip(draw.vertices[draw.indices[i + 1u]]),
                                  to_clip(draw.vertices[draw.indices[i + 2u]])};
        clip_plane(polygon, [](const Clip &c) { return c.w - 1e-5f; });
        clip_plane(polygon, [](const Clip &c) { return c.w + c.z; });
        clip_plane(polygon, [](const Clip &c) { return c.w - c.z; });
        for (std::size_t k = 1; k + 1u < polygon.size(); ++k)
            draw_triangle(target, draw, texture, polygon[0], polygon[k], polygon[k + 1u]);
    }
}

void flip(std::uint32_t displayed_address) {
    State &s = state();
    if (!s.enabled) return;
    ++s.frame;
    if (!s.frames.contains(s.frame)) {
        if (!s.frames.contains(s.frame + 1u)) s.textures.clear();
        return;
    }
    s.textures.clear();
    for (const auto &[address, count] : s.stats)
        std::cerr << "[soft] frame " << s.frame << ": target " << std::hex << address << std::dec << " " << count[0]
                  << " draws, " << count[1] << " reading video memory, " << count[2] << " vertices"
                  << ((address & 0x1FFFFFu) == (displayed_address & 0x1FFFFFu) ? " (displayed)" : "") << "\n";
    s.stats.clear();
    const auto found = s.targets.find(displayed_address & 0x3FFFFFFFu);
    if (found == s.targets.end()) return;
    const std::string path = s.folder + "/soft_" + std::to_string(s.frame) + ".bmp";
    std::ofstream out(path, std::ios::binary);
    const std::uint32_t size = 54u + kWidth * kHeight * 3u;
    std::uint8_t header[54] = {'B', 'M'};
    const auto put32 = [&](int at, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) header[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    };
    put32(2, size); put32(10, 54u); put32(14, 40u); put32(18, kWidth); put32(22, kHeight);
    header[26] = 1; header[28] = 24;
    out.write(reinterpret_cast<const char *>(header), sizeof header);
    for (int y = kHeight - 1; y >= 0; --y)
        for (int x = 0; x < kWidth; ++x) {
            const std::uint32_t c = found->second.color[y * kWidth + x];
            const char bgr[3] = {static_cast<char>(c >> 16u), static_cast<char>(c >> 8u), static_cast<char>(c)};
            out.write(bgr, 3);
        }
    ::portablekit::log_printf("[soft] frame %llu written to %s (%u targets)\n", static_cast<unsigned long long>(s.frame),
                path.c_str(), static_cast<unsigned>(s.targets.size()));
}

} // namespace portablekit::gpu::soft
