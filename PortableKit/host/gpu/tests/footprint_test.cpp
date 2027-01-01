// Host test of footprint_opaque (gxm_renderer.cpp); see footprint_test.sh.
#include "gpu/ge_state.hpp"
#include "gpu/draw_prep.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace portablekit::gpu;

namespace {
// Guest memory as one block at 0x08000000.
struct Memory {
    std::vector<std::uint8_t> ram = std::vector<std::uint8_t>(64u << 20);
    const std::uint8_t *raw_pointer(std::uint32_t address, std::size_t length) const noexcept {
        const std::uint32_t at = address - 0x08000000u;
        if (address < 0x08000000u || at + length > ram.size()) return nullptr;
        return ram.data() + at;
    }
};
#include "extracted.inc"

int failures = 0;
void expect(bool got, bool want, const char *what) {
    if (got != want) {
        ++failures;
        std::printf("FAIL %s: %d, wanted %d\n", what, got, want);
    }
}

// A 2D quad over texel rectangle [u0,u1] x [v0,v1] (texel units).
PreparedDraw quad(const TextureState &t, float u0, float u1, float v0, float v1) {
    PreparedDraw d;
    d.vertices.resize(4);
    const float us[4] = {u0, u1, u0, u1}, vs[4] = {v0, v0, v1, v1};
    for (int i = 0; i < 4; ++i) {
        d.vertices[i].u = us[i] / t.width;
        d.vertices[i].v = vs[i] / t.height;
    }
    return d;
}

// The byte offset of texel (x, y) as the GE lays it out.
std::uint32_t offset(const TextureState &t, unsigned bits, unsigned x, unsigned y) {
    const unsigned row = std::max<unsigned>(t.buffer_width, t.width) * bits / 8u, bx = x * bits / 8u;
    return t.swizzled ? ((y / 8u) * (row / 16u) + bx / 16u) * 128u + (y % 8u) * 16u + bx % 16u : y * row + bx;
}
}  // namespace

int main(int argc, char **argv) {
    Memory m;
    std::mt19937 rng(324);
    // Planted textures: every format, linear and swizzled; one texel made clear in or just outside the rectangle.
    struct Format { TextureFormat f; unsigned bits; };
    const Format formats[] = {{TextureFormat::Rgba5551, 16}, {TextureFormat::Rgba4444, 16}, {TextureFormat::Rgba8888, 32},
                              {TextureFormat::Clut4, 4}, {TextureFormat::Clut8, 8}, {TextureFormat::Clut16, 16},
                              {TextureFormat::Clut32, 32}};
    const std::uint32_t tex = 0x08100000u, clut = 0x08200000u;
    unsigned cases = 0;
    for (const Format &fm : formats) {
        for (int swz = 0; swz < 2; ++swz) {
            for (int round = 0; round < 300; ++round) {
                TextureState t;
                t.enabled = true;
                t.address = tex;
                t.width = 64; t.height = 64; t.buffer_width = (round & 1) ? 64 : 128;
                t.format = fm.f;
                t.swizzled = swz != 0;
                t.clut_address = clut; t.clut_format = 3; t.clut_shift = 0; t.clut_mask = 0xFF; t.clut_offset = 0;
                t.clut_load_bytes = 1024;
                // Palette: entry 1 opaque, entry 0 clear.
                std::memset(m.ram.data() + (clut - 0x08000000u), 0, 1024);
                const std::uint32_t opaque_entry = 0xFF336699u;
                std::memcpy(m.ram.data() + (clut - 0x08000000u) + 4, &opaque_entry, 4);
                // Every texel opaque.
                const unsigned row = std::max<unsigned>(t.buffer_width, t.width) * fm.bits / 8u;
                std::uint8_t *base = m.ram.data() + (tex - 0x08000000u);
                std::memset(base, 0, row * 64u);
                const auto put = [&](unsigned x, unsigned y, bool on) {
                    const std::uint32_t at = offset(t, fm.bits, x, y);
                    switch (fm.f) {
                    case TextureFormat::Rgba5551: { std::uint16_t v = on ? 0x8000u | 0x1234u : 0x1234u; std::memcpy(base + at, &v, 2); break; }
                    case TextureFormat::Rgba4444: { std::uint16_t v = on ? 0xF123u : 0xE123u; std::memcpy(base + at, &v, 2); break; }
                    case TextureFormat::Rgba8888: { std::uint32_t v = on ? 0xFF102030u : 0xFE102030u; std::memcpy(base + at, &v, 4); break; }
                    case TextureFormat::Clut4: base[at] = static_cast<std::uint8_t>((x & 1u) ? (base[at] & 0x0Fu) | ((on ? 1u : 0u) << 4u)
                                                                                           : (base[at] & 0xF0u) | (on ? 1u : 0u)); break;
                    case TextureFormat::Clut8: base[at] = on ? 1u : 0u; break;
                    case TextureFormat::Clut16: { std::uint16_t v = on ? 1u : 0u; std::memcpy(base + at, &v, 2); break; }
                    default: { std::uint32_t v = on ? 1u : 0u; std::memcpy(base + at, &v, 4); break; }
                    }
                };
                for (unsigned y = 0; y < 64; ++y)
                    for (unsigned x = 0; x < 64; ++x) put(x, y, true);
                const float u0 = 2.0f + std::uniform_real_distribution<float>(0.0f, 40.0f)(rng);
                const float v0 = 2.0f + std::uniform_real_distribution<float>(0.0f, 40.0f)(rng);
                const float u1 = u0 + std::uniform_real_distribution<float>(0.0f, 15.0f)(rng);
                const float v1 = v0 + std::uniform_real_distribution<float>(0.0f, 15.0f)(rng);
                DrawCall call;
                call.through = true;
                call.texture = t;
                PreparedDraw d = quad(t, u0, u1, v0, v1);
                expect(footprint_opaque(call, d, m), true, "all opaque");
                // The reach: floor(u - 0.5) .. floor(u1 - 0.5) + 1.
                const int x0 = static_cast<int>(std::floor(u0 - 0.5f)), x1 = static_cast<int>(std::floor(u1 - 0.5f)) + 1;
                const int y0 = static_cast<int>(std::floor(v0 - 0.5f)), y1 = static_cast<int>(std::floor(v1 - 0.5f)) + 1;
                const int cx = std::uniform_int_distribution<int>(x0 - 1, x1 + 1)(rng);
                const int cy = std::uniform_int_distribution<int>(y0 - 1, y1 + 1)(rng);
                put(cx, cy, false);
                const bool inside = cx >= x0 && cx <= x1 && cy >= y0 && cy <= y1;
                char what[96];
                std::snprintf(what, sizeof what, "format %d swizzled %d clear texel %s", static_cast<int>(fm.f), swz,
                              inside ? "inside" : "outside");
                expect(footprint_opaque(call, d, m), !inside, what);
                ++cases;
            }
        }
    }
    // Declines: not 2D, coordinates past the edge, DXT, unreadable memory.
    {
        TextureState t;
        t.enabled = true; t.address = tex; t.width = 64; t.height = 64; t.buffer_width = 64; t.format = TextureFormat::Rgba8888;
        std::memset(m.ram.data() + (tex - 0x08000000u), 0xFF, 64u * 64u * 4u);
        DrawCall call;
        call.through = true;
        call.texture = t;
        expect(footprint_opaque(call, quad(t, 10, 20, 10, 20), m), true, "8888 opaque");
        call.through = false;
        expect(footprint_opaque(call, quad(t, 10, 20, 10, 20), m), false, "3D declined");
        call.through = true;
        expect(footprint_opaque(call, quad(t, 0, 20, 10, 20), m), false, "edge declined");
        expect(footprint_opaque(call, quad(t, 10, 70, 10, 20), m), false, "past 1.0 declined");
        // Reaching the right edge (u1 = 1.0: the reach ends on the column after the last): declined even when the
        // row's padding past the texture is opaque, since wrapping would sample column 0 (made clear here).
        call.texture.buffer_width = 128;
        std::memset(m.ram.data() + (tex - 0x08000000u), 0xFF, 128u * 64u * 4u);
        for (unsigned y = 0; y < 64; ++y) std::memset(m.ram.data() + (tex - 0x08000000u) + y * 512u, 0, 4);
        expect(footprint_opaque(call, quad(t, 32, 64, 10, 20), m), false, "right edge declined");
        call.texture.buffer_width = 64;
        std::memset(m.ram.data() + (tex - 0x08000000u), 0xFF, 64u * 64u * 4u);
        call.texture.format = TextureFormat::Dxt1;
        expect(footprint_opaque(call, quad(t, 10, 20, 10, 20), m), false, "DXT declined");
        call.texture.format = TextureFormat::Rgba8888;
        call.texture.address = 0x0BFFFF00u;
        expect(footprint_opaque(call, quad(t, 10, 20, 10, 20), m), false, "unreadable declined");
    }
    // Replay 17's gauge masks, from a captured state (texture 0x08C73A70, CLUT8 128x128, palette 0x08C77AC0).
    if (argc > 1) {
        std::FILE *f = std::fopen(argv[1], "rb");
        if (f == nullptr) { std::printf("cannot open %s\n", argv[1]); return 2; }
        std::fseek(f, 0, SEEK_END);
        const long size = std::ftell(f);
        std::fseek(f, size - (64l << 20), SEEK_SET);
        if (std::fread(m.ram.data(), 1, 64u << 20, f) != (64u << 20)) { std::printf("short read\n"); return 2; }
        std::fclose(f);
        TextureState t;
        t.enabled = true; t.address = 0x08C73A70u; t.width = 128; t.height = 128; t.buffer_width = 128;
        t.format = TextureFormat::Clut8; t.clut_address = 0x08C77AC0u; t.clut_format = 3; t.clut_shift = 0;
        t.clut_mask = 0xFF; t.clut_offset = 0; t.clut_load_bytes = 1024;
        DrawCall call;
        call.through = true;
        call.texture = t;
        expect(footprint_opaque(call, quad(t, 110, 111, 32, 33), m), true, "gauge mask 110-111 x 32-33");
        expect(footprint_opaque(call, quad(t, 110, 111, 33, 34), m), true, "gauge mask 110-111 x 33-34");
        expect(footprint_opaque(call, quad(t, 107, 111, 28, 32), m), false, "gauge edge 107-111 x 28-32 (a slope)");
        std::printf("Replay 17's gauge masks checked\n");
    }
    std::printf("%u planted cases; %d failures\n", cases, failures);
    return failures == 0 ? 0 : 1;
}
