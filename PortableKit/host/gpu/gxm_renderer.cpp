// The PS Vita renderer: the GE's draws drawn with GXM at 960 x 544.
//   - The vertex program is fixed; GPU-vertex draws transform their own vertices, others come transformed
//     from draw_prep.cpp.
//   - Fragment programs are variants of kFragmentSource chosen by #defines, compiled on first use by the
//     system's shader compiler and cached in ux0:data/D012/shaders.
//   - Textures are decoded on the CPU into one block of video memory, keyed by their contents.
// Not handled: the stencil but for the fighters' shadows (Shadows), points, the blend constant, mipmaps.

#if defined(__vita__)

#include "gpu/gxm_renderer.hpp"
#include "overlays.hpp"

#include "gpu/draw_prep.hpp"
#include "gpu/gxm_geometry.hpp"
#include "gpu/held_depth.hpp"
#include "gpu/texture_decode.hpp"
#include "platform/vita_platform.hpp"
#include "platform/screen_text.hpp"

#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/shacccg.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <cmath>
#include <bit>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "platform/vita_build.hpp"

namespace portablekit::gpu::gxm {
void submit_draw(const DrawCall &call, const psprecomp::GuestMemory &memory);
namespace {

constexpr unsigned kWidth = 960u, kHeight = 544u, kStride = 1024u;
// Rows of every surface's memory: a PSP buffer of up to 512 x 512 at twice the size.
constexpr unsigned kSurfaceRows = 1024u;
constexpr unsigned kDisplayBuffers = 3u;
constexpr unsigned kFrameBuffers = 3u;  // vertex and index buffers in rotation
constexpr unsigned kSplitFrames = 60u;  // see State::split
constexpr std::size_t kVertexBytes = 6u << 20u, kIndexBytes = 2u << 20u;
constexpr const char *kShaderDir = "ux0:data/D012/shaders";
// Changes whenever a shader source below changes what an existing variant does: older files are then ignored.
constexpr unsigned kShaderVersion = 1u;

const char kVertexSource[] = R"(
void main(
    float4 aPosition, float2 aTexcoord, float4 aColor, float4 aExtra,
    out float4 vPosition : POSITION, out float2 vTexcoord : TEXCOORD0,
    out float4 vColor : COLOR0, out float4 vExtra : TEXCOORD1)
{
    vPosition = aPosition;
    vTexcoord = aTexcoord;
    vColor = aColor;
    vExtra = aExtra;
}
)";

// The GE's fragment pipeline, as gpu/shaders/ge.frag and soft_raster.cpp have it.
const char kFragmentSource[] = R"(
#if PALETTE_READ
// Test 138: the texture is a drawn buffer read as a 16-bit palette texture.
// The drawn pixel (8 bits a channel) is turned back into the value the GE
// keeps (each channel's top bits; BUFFER_FORMAT 0 5650, 1 5551, 2 4444),
// shifted, masked and started as the palette format says (uClut: x 1 / 2^shift,
// y mask + 1, a power of two, z the start, sharing no bit with the mask) and
// looked up in the palette's 512 entries (uPalette, a row). In float: each
// step a power-of-two division of a whole number below 2^24, exact.
float4 palette_read(sampler2D source, sampler2D palette, float2 at, float4 clut)
{
    float4 c = floor(tex2D(source, at) * 255.0 + 0.5);
#if BUFFER_FORMAT == 0
    float value = floor(c.r / 8.0) + floor(c.g / 4.0) * 32.0 + floor(c.b / 8.0) * 2048.0;
#elif BUFFER_FORMAT == 1
    float value = floor(c.r / 8.0) + floor(c.g / 8.0) * 32.0 + floor(c.b / 8.0) * 1024.0 + floor(c.a / 128.0) * 32768.0;
#else
    float value = floor(c.r / 16.0) + floor(c.g / 16.0) * 16.0 + floor(c.b / 16.0) * 256.0 + floor(c.a / 16.0) * 4096.0;
#endif
    float index = floor(value * clut.x);
    index = index - floor(index / clut.y) * clut.y;
    index = index + clut.z;
    index = index - floor(index / 512.0) * 512.0;
    return tex2D(palette, float2((index + 0.5) / 512.0, 0.5));
}
#endif
float4 main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture : TEXUNIT0, uniform float uAlphaRef, uniform float3 uFogColor, uniform float4 uBlend
#if PALETTE_READ
    , uniform sampler2D uPalette : TEXUNIT1, uniform float4 uClut
#endif
    ) : COLOR
{
    float4 color = vColor;
#if TEXTURED
#if PALETTE_READ
    float4 t = palette_read(uTexture, uPalette, vTexcoord, uClut);
#else
    float4 t = tex2D(uTexture, vTexcoord);
#endif
#if PREMULTIPLIED
    // The texture's colours were multiplied by their alpha (texture_for), so
    // the filter weighs each texel's colour by how visible it is: the colour
    // of a transparent texel beside a letter never bleeds into its edge.
    t.rgb = t.a > 0.0 ? t.rgb / t.a : t.rgb;
#endif
#if RGB_ONLY
    t.a = 1.0;
#endif
#if FUNCTION == 0
    color = color * t;
#elif FUNCTION == 1
    color.rgb = color.rgb + (t.rgb - color.rgb) * t.a;
#elif FUNCTION == 2
    color.rgb = color.rgb + (t.rgb - color.rgb) * t.rgb;
    color.a = color.a * t.a;
#else
    color.rgb = t.rgb;
#if !RGB_ONLY
    color.a = t.a;
#endif
#endif
#if COLOR_DOUBLE
    color.rgb = min(color.rgb * 2.0, 1.0);
#endif
#endif
#if SPECULAR
    color.rgb = min(color.rgb + vExtra.rgb, 1.0);
#endif
#if FOG
    color.rgb = uFogColor + (color.rgb - uFogColor) * saturate(vExtra.a);
#endif
#if ALPHA_FUNCTION == 1
    discard;  // ("never": such draws are left out before a program is chosen, graphics test 155)
#elif ALPHA_FUNCTION == 2
    if (abs(color.a - uAlphaRef) >= 0.002) discard;
#elif ALPHA_FUNCTION == 3
    if (abs(color.a - uAlphaRef) < 0.002) discard;
#elif ALPHA_FUNCTION == 4
    if (color.a >= uAlphaRef) discard;
#elif ALPHA_FUNCTION == 5
    if (color.a > uAlphaRef) discard;
#elif ALPHA_FUNCTION == 6
    if (color.a <= uAlphaRef) discard;
#elif ALPHA_FUNCTION == 7
    if (color.a < uAlphaRef) discard;
#endif
#if DOUBLE_ALPHA
    color.a = min(color.a * 2.0, 1.0);
#endif
#if SRC_PREMUL == 1
    color.rgb = color.rgb * uBlend.rgb;
#elif SRC_PREMUL == 2
    color.rgb = color.rgb * color.a;
#elif SRC_PREMUL == 3
    color.rgb = color.rgb * (1.0 - color.a);
#elif SRC_PREMUL == 4
    color.rgb = float3(0.0, 0.0, 0.0);
#endif
#if ALPHA_CONST
    color.a = uBlend.a;
#endif
    return color;
}
)";

// The same pipeline in half precision, still finer than the screen's 8 bits a channel (a colour differs by at most one step in
// 255), written for the instructions it becomes: the GPU's time for a full screen is their number. The vertex colour comes in
// half precision, what fails the alpha test leaves before the rest is worked out, and colour and alpha go through each step
// together, so that the alpha is not put back in after each.
const char kFragmentSourceHalf[] = R"(
half4 main(
    float2 vTexcoord : TEXCOORD0, half4 vColor : COLOR0, half4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture, uniform float uAlphaRef, uniform float3 uFogColor, uniform float4 uBlend) : COLOR
{
    half4 color = vColor;
#if TEXTURED
    half4 t = (half4)tex2D(uTexture, vTexcoord);
#if PREMULTIPLIED
    t.rgb = t.a > (half)0.0 ? t.rgb / t.a : t.rgb;
#endif
#if RGB_ONLY && FUNCTION == 0
    color.rgb = color.rgb * t.rgb;
#elif FUNCTION == 0
    color = color * t;
#elif FUNCTION == 1
#if RGB_ONLY
    color.rgb = t.rgb;
#else
    color.rgb = color.rgb + (t.rgb - color.rgb) * t.a;
#endif
#elif FUNCTION == 2
    color.rgb = color.rgb + (t.rgb - color.rgb) * t.rgb;
#if !RGB_ONLY
    color.a = color.a * t.a;
#endif
#elif RGB_ONLY
    color.rgb = t.rgb;
#else
    color = t;
#endif
#endif
#if ALPHA_FUNCTION == 2
    if (abs(color.a - (half)uAlphaRef) >= (half)0.002) discard;
#elif ALPHA_FUNCTION == 3
    if (abs(color.a - (half)uAlphaRef) < (half)0.002) discard;
#elif ALPHA_FUNCTION == 4
    if (color.a >= (half)uAlphaRef) discard;
#elif ALPHA_FUNCTION == 5
    if (color.a > (half)uAlphaRef) discard;
#elif ALPHA_FUNCTION == 6
    if (color.a <= (half)uAlphaRef) discard;
#elif ALPHA_FUNCTION == 7
    if (color.a < (half)uAlphaRef) discard;
#endif
#if TEXTURED && COLOR_DOUBLE && DOUBLE_ALPHA
    color = min(color * (half)2.0, (half4)float4(1.0, 1.0, 1.0, 1.0));
#elif TEXTURED && COLOR_DOUBLE
    color = min(color * (half4)float4(2.0, 2.0, 2.0, 1.0), (half4)float4(1.0, 1.0, 1.0, 1.0));
#elif DOUBLE_ALPHA
    color = min(color * (half4)float4(1.0, 1.0, 1.0, 2.0), (half4)float4(1.0, 1.0, 1.0, 1.0));
#endif
#if SPECULAR
    color = min(color + half4(vExtra.rgb, (half)0.0), (half4)float4(1.0, 1.0, 1.0, 1.0));
#endif
#if FOG
    const half4 fog = half4((half3)uFogColor, (half)0.0);
    const half4 kept = half4((half3)saturate(vExtra.a), (half)1.0);
    color = color * kept + (fog - fog * kept);
#endif
#if SRC_PREMUL == 1
    color.rgb = color.rgb * (half3)uBlend.rgb;
#elif SRC_PREMUL == 2
    color.rgb = color.rgb * color.a;
#elif SRC_PREMUL == 3
    color.rgb = color.rgb * ((half)1.0 - color.a);
#elif SRC_PREMUL == 4
    color.rgb = (half3)0.0;
#endif
#if ALPHA_CONST
    color.a = (half)uBlend.a;
#endif
    return color;
}
)";

void log(const std::string &line) { std::cerr << "[gxm] " << line << std::endl; }
[[gnu::format(printf, 1, 2)]] void logf(const char *format, ...) {
    char line[400];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    log(line);
}


std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", static_cast<unsigned>(value));
    return text;
}

void log_once(const char *what, const std::string &line) {
    static std::set<std::string> said;
    if (said.insert(what).second) log(line);
}

// ---- Memory the GPU can see -------------------------------------------------

std::mutex g_cdram_lock;
std::unordered_map<const void *, std::pair<std::string, std::size_t>> g_cdram_blocks;
void say_cdram() {
    std::map<std::string, std::pair<unsigned, std::size_t>> by_name;
    std::size_t total = 0u;
    {
        std::lock_guard guard(g_cdram_lock);
        for (const auto &[base, block] : g_cdram_blocks) {
            auto &[count, bytes] = by_name[block.first];
            ++count;
            bytes += block.second;
            total += block.second;
        }
    }
    log("video memory, as this renderer holds it: " + std::to_string(total >> 10u) + " KiB in all");
    for (const auto &[name, entry] : by_name)
        log("  " + name + ": " + std::to_string(entry.first) + " block(s), " + std::to_string(entry.second >> 10u) + " KiB");
}

void *gpu_alloc(SceKernelMemBlockType type, std::size_t size, unsigned attributes, const char *name) {
    const std::size_t align = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 0x40000u : 0x1000u;
    size = (size + align - 1u) & ~(align - 1u);
    const SceUID block = sceKernelAllocMemBlock(name, type, size, nullptr);
    if (block < 0) {
        // Each name's first three failures are logged, then every 1,000th.
        static std::mutex lock;
        static std::unordered_map<std::string, unsigned> failures;
        unsigned count;
        {
            std::lock_guard guard(lock);
            count = ++failures[name];
        }
        if (count <= 3u || count % 1000u == 0u)
            log(std::string("no memory for ") + name + " (" + std::to_string(size >> 10u) + " KiB): 0x" +
                hex(static_cast<std::uint32_t>(block)) +
                (count > 1u ? " (" + std::to_string(count) + " times so far)" : std::string()));
        static bool accounted = false;
        if (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW && !accounted) {
            accounted = true;
            say_cdram();
        }
        return nullptr;
    }
    void *base = nullptr;
    if (sceKernelGetMemBlockBase(block, &base) < 0) {
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    if (const int error = sceGxmMapMemory(base, size, static_cast<SceGxmMemoryAttribFlags>(attributes)); error < 0) {
        log(std::string("cannot map ") + name + ": 0x" + hex(static_cast<std::uint32_t>(error)));
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    if (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW) {
        std::lock_guard guard(g_cdram_lock);
        g_cdram_blocks[base] = {name, size};
    }
    return base;
}

// Gives back memory from gpu_alloc.
void gpu_free(void *base) {
    if (base == nullptr) return;
    sceGxmUnmapMemory(base);
    const SceUID block = sceKernelFindMemBlockByAddr(base, 0u);
    if (block >= 0) sceKernelFreeMemBlock(block);
    {
        std::lock_guard guard(g_cdram_lock);
        g_cdram_blocks.erase(base);
    }
}

void *usse_alloc(std::size_t size, bool vertex, unsigned &offset, const char *name) {
    size = (size + 0xFFFu) & ~std::size_t{0xFFFu};
    const SceUID block = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, nullptr);
    if (block < 0) return nullptr;
    void *base = nullptr;
    if (sceKernelGetMemBlockBase(block, &base) < 0) return nullptr;
    const int error = vertex ? sceGxmMapVertexUsseMemory(base, size, &offset)
                             : sceGxmMapFragmentUsseMemory(base, size, &offset);
    if (error < 0) {
        log(std::string("cannot map ") + name + ": 0x" + hex(static_cast<std::uint32_t>(error)));
        return nullptr;
    }
    return base;
}

void *patcher_alloc(void *, SceSize size) { return std::malloc(size); }
void patcher_free(void *, void *memory) { std::free(memory); }

// Whether every vertex of a GPU-vertex draw has alpha 255 (8888: top byte, 4444: top nibble, 5551: top bit).
struct AlphaMemo {
    std::uint64_t frame{};
    std::uint32_t below{};  // the first vertex below 255, when not all are
    bool all{};
};
std::unordered_map<std::uint64_t, AlphaMemo> g_alpha_memo;

bool vertex_alpha_255(const DrawCall &call, unsigned color, std::uint64_t frame) {
    const VertexFormat vf = vertex_format(call.vertex_type);
    if (vf.color_offset == kNoVertexField || call.raw_vertices == nullptr || call.raw_count == 0u) return false;
    const auto full = [&](std::uint32_t i) {
        const std::uint8_t *c = call.raw_vertices + static_cast<std::size_t>(i) * call.raw_stride + vf.color_offset;
        return color == 7u ? c[3] == 0xFFu : color == 6u ? (c[1] & 0xF0u) == 0xF0u : (c[1] & 0x80u) != 0u;
    };
    const std::uint64_t key = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(call.raw_vertices)) * 1000003u ^
                              (static_cast<std::uint64_t>(call.raw_count) << 40u) ^
                              (static_cast<std::uint64_t>(call.raw_stride) << 56u) ^ color;
    if (const auto found = g_alpha_memo.find(key); found != g_alpha_memo.end() && frame - found->second.frame < 32u) {
        const AlphaMemo &m = found->second;
        const bool still = m.all ? full(0u) && full(call.raw_count / 2u) && full(call.raw_count - 1u)
                                 : m.below < call.raw_count && !full(m.below);
        if (still) {
            return m.all;
        }
    }
    AlphaMemo m;
    m.frame = frame;
    m.all = true;
    for (std::uint32_t i = 0; i < call.raw_count; ++i) {
        if (!full(i)) {
            m.all = false;
            m.below = i;
            break;
        }
    }
    if (g_alpha_memo.size() > 16384u) g_alpha_memo.clear();
    g_alpha_memo[key] = m;
    return m.all;
}
bool g_repeat_opaque_by_vertices = false;
enum TrimWhy : int {
    kTrimNoBoxes = 1, kTrimFunction, kTrimTextureAlpha, kTrimFog, kTrimBlend, kTrimDestination, kTrimDepthWrite,
    kTrimShape, kTrimCoordinates, kTrimNotRectangle, kTrimWhole, kTrimWhyCount
};

// Vertex and index buffers live in uncached main memory.
void *geometry_alloc(std::size_t size, const char *name) {
    return gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, SCE_GXM_MEMORY_ATTRIB_READ, name);
}

// One block of video memory the textures are cut from.
class Arena {
public:
    bool open(std::size_t size) {
        base_ = static_cast<std::uint8_t *>(
            gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, SCE_GXM_MEMORY_ATTRIB_READ, "d012_textures"));
        if (base_ == nullptr) return false;
        size_ = size;
        free_.clear();
        free_[0u] = size;
        return true;
    }
    void *allocate(std::size_t size) {
        size = (size + 63u) & ~std::size_t{63u};
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if (it->second < size) continue;
            const std::size_t offset = it->first, rest = it->second - size;
            free_.erase(it);
            if (rest != 0u) free_[offset + size] = rest;
            used_ += size;
            return base_ + offset;
        }
        return nullptr;
    }
    void release(void *memory, std::size_t size) {
        size = (size + 63u) & ~std::size_t{63u};
        std::size_t offset = static_cast<std::size_t>(static_cast<std::uint8_t *>(memory) - base_);
        used_ -= size;
        auto next = free_.lower_bound(offset);
        if (next != free_.begin()) {
            auto previous = std::prev(next);
            if (previous->first + previous->second == offset) {
                offset = previous->first;
                size += previous->second;
                free_.erase(previous);
            }
        }
        if (next != free_.end() && offset + size == next->first) {
            size += next->second;
            free_.erase(next);
        }
        free_[offset] = size;
    }
    [[nodiscard]] std::size_t used() const { return used_; }
    [[nodiscard]] std::size_t size() const { return size_; }

private:
    std::uint8_t *base_{};
    std::size_t size_{}, used_{};
    std::map<std::size_t, std::size_t> free_;  // offset -> bytes
};

// ---- State ----------------------------------------------------------------------

struct DisplayData {
    void *address;
    std::uint64_t flip_us;  // when the game flipped to it
};

struct Variant {
    std::vector<std::uint8_t> program;  // the compiled program: GXM keeps pointers into it
    SceGxmShaderPatcherId id{};
    const SceGxmProgramParameter *alpha_reference{};
    const SceGxmProgramParameter *fog_color{};
    const SceGxmProgramParameter *blend{};
    const SceGxmProgramParameter *clut{};
    std::size_t uniform_bytes{};  // of its uniform values, once asked for (uniform_room)
    bool usable{};
};

struct Texture {
    SceGxmTexture gxm{};
    void *memory{};
    std::size_t bytes{};
    std::uint64_t last_used{};
    bool usable{};
    bool boxes{};
    std::int16_t alpha_box[4]{0, 0, -1, -1}, lit_box[4]{0, 0, -1, -1};
    bool opaque{};
    bool soft{};  // some texels neither clear nor opaque (not known of 16-bit textures)
};

// Some texel's alpha neither 0 nor 255, of 32-bit texels in rows of `stride`.
bool some_soft(const std::uint32_t *texels, unsigned width, unsigned height, unsigned stride) {
    for (unsigned y = 0; y < height; ++y) {
        const std::uint32_t *row = texels + static_cast<std::size_t>(y) * stride;
        std::uint32_t soft = 0u;
        for (unsigned x = 0; x < width; ++x) soft |= (((row[x] >> 24u) + 1u) & 0xFFu) > 1u ? 1u : 0u;
        if (soft != 0u) return true;
    }
    return false;
}

// Every texel's alpha 255, of 32-bit texels in rows of `stride`.
bool all_opaque(const std::uint32_t *texels, unsigned width, unsigned height, unsigned stride) {
    if (texels == nullptr || width == 0u || height == 0u) return false;
    for (unsigned y = 0; y < height; ++y) {
        const std::uint32_t *row = texels + static_cast<std::size_t>(y) * stride;
        std::uint32_t all = 0xFFFFFFFFu;
        for (unsigned x = 0; x < width; ++x) all &= row[x];
        if ((all >> 24u) != 0xFFu) return false;
    }
    return true;
}

// A texture's two rectangles, from its 32-bit texels in rows of `stride` in ordinary memory.
void contributing_boxes(Texture &made, const std::uint32_t *texels, unsigned width, unsigned height, unsigned stride) {
    if (texels == nullptr || width == 0u || height == 0u || width > 1024u || height > 1024u) return;
    int ax0 = 0x7FFF, ay0 = 0x7FFF, ax1 = -1, ay1 = -1, lx0 = 0x7FFF, ly0 = 0x7FFF, lx1 = -1, ly1 = -1;
    for (unsigned y = 0; y < height; ++y) {
        const std::uint32_t *row = texels + static_cast<std::size_t>(y) * stride;
        for (unsigned x = 0; x < width; ++x) {
            const std::uint32_t c = row[x];
            if ((c >> 24u) == 0u) continue;
            const int ix = static_cast<int>(x), iy = static_cast<int>(y);
            ax0 = std::min(ax0, ix); ax1 = std::max(ax1, ix); ay0 = std::min(ay0, iy); ay1 = std::max(ay1, iy);
            if ((c & 0xFFFFFFu) == 0u) continue;
            lx0 = std::min(lx0, ix); lx1 = std::max(lx1, ix); ly0 = std::min(ly0, iy); ly1 = std::max(ly1, iy);
        }
    }
    const auto set = [](std::int16_t (&box)[4], int x0, int y0, int x1, int y1) {
        box[0] = static_cast<std::int16_t>(x1 < 0 ? 0 : x0); box[1] = static_cast<std::int16_t>(y1 < 0 ? 0 : y0);
        box[2] = static_cast<std::int16_t>(x1); box[3] = static_cast<std::int16_t>(y1);
    };
    set(made.alpha_box, ax0, ay0, ax1, ay1);
    set(made.lit_box, lx0, ly0, lx1, ly1);
    made.boxes = true;
}

// The half-size layer's scene (State::scene) and its size.
constexpr int kLayerScene = -5, kShadowScene = -6, kShapeScene = -7;
constexpr unsigned kLayerWidth = kWidth / 2u, kLayerHeight = kHeight / 2u;

struct State {
    bool ready{};
    SceGxmContext *context{};
    SceGxmRenderTarget *target{};
    SceGxmRenderTarget *targets[3]{};  // by multisampling: none, 2x, 4x
    void *depth_memory{};
    unsigned depth_width{};
    SceGxmShaderPatcher *patcher{};
    void *display_data[kDisplayBuffers]{};
    SceGxmColorSurface display_surface[kDisplayBuffers]{};
    SceGxmSyncObject *display_sync[kDisplayBuffers]{};
    SceGxmDepthStencilSurface depth_surface{};
    unsigned front{}, back{1u};

    bool compiler_tried{}, compiler_loaded{};
    SceGxmShaderPatcherId vertex_id{};
    std::vector<std::uint8_t> vertex_binary;
    SceGxmVertexProgram *vertex_program{};
    std::unordered_map<std::uint32_t, std::unique_ptr<Variant>> variants;
    std::unordered_map<std::uint64_t, SceGxmFragmentProgram *> fragment_programs;

    std::uint8_t *vertex_memory[kFrameBuffers]{};
    std::uint8_t *index_memory[kFrameBuffers]{};
    unsigned buffer{};
    std::size_t vertex_used{}, index_used{};
    // The draws' uniform values are at the end of the frame's index buffer, from here on: the indices grow towards them.
    std::size_t uniforms_at{kIndexBytes};

    Arena arena;
    std::unordered_map<std::uint64_t, Texture> textures;
    std::unordered_map<std::uint64_t, Texture *> list_textures;
    // What each texture state last turned out to be. Contents are hashed in full one frame in 32 and only
    // sampled in between.
    struct Known {
        std::uint64_t key{};
        Texture *texture{};
        std::uint32_t sample{};
        std::uint64_t palette{};
        std::uint16_t changes{};
        // Once changed while its sampled hash stayed the same (the EX Burst backdrop's 512x512 texture, which the
        // game rewrites every frame between the sampled words): hashed in full every time from then on.
        bool blind{};
    };
    std::unordered_map<std::uint64_t, Known> known;
    std::vector<std::uint32_t> decoded;

    // A rectangle in a buffer's PSP pixels.
    struct Area {
        float x0{1e9f}, y0{1e9f}, x1{-1e9f}, y1{-1e9f};
        [[nodiscard]] bool empty() const { return x1 < x0 || y1 < y0; }
        void add(const Area &o) {
            if (o.empty()) return;
            x0 = std::min(x0, o.x0); y0 = std::min(y0, o.y0);
            x1 = std::max(x1, o.x1); y1 = std::max(y1, o.y1);
        }
        [[nodiscard]] bool overlaps(const Area &o) const {
            return !empty() && !o.empty() && x0 <= o.x1 && o.x0 <= x1 && y0 <= o.y1 && o.y0 <= y1;
        }
        [[nodiscard]] bool holds(const Area &o) const {
            return !empty() && x0 <= o.x0 && y0 <= o.y0 && x1 >= o.x1 && y1 >= o.y1;
        }
    };
    // Buffers the game draws into without showing them. Each gets a square surface of `size` pixels over memory
    // of `pitch` x `pitch` pixels.
    struct Offscreen {
        std::uint32_t base{}, stride{}, format{};  // video memory offset, pixels a row, 0:5650 .. 3:8888
        unsigned size{};                            // its surface: size x size pixels (512 or 1024)
        unsigned pitch{};                           // its memory: pitch x pitch pixels, pitch a row (>= size)
        void *memory{};
        SceGxmColorSurface surface{};
        std::uint64_t used{};
        // How far its draws reached, in surface pixels.
        unsigned reach_x{}, reach_y{};
        // After swap_memory: only `valid` (whole PSP pixels) is in its memory; the rest is still in the copy's.
        bool whole{true};
        Area valid{};
    };
    std::vector<Offscreen> offscreens;
    unsigned scene_w = 0u, scene_h = 0u;  // the open scene's target
    // An off-screen scene's areas: what its draws write, and what they read of the same buffer directly.

    Area scene_written, scene_read;
    Area feedback_dirty;
    // Draws into it reach the GPU only while something reads it.
    struct Unshown {
        std::uint32_t base{}, stride{};
        std::uint64_t first{}, last{}, read{};
        bool ever_read{};
        unsigned draws_now{}, draws_before{};  // in this frame, and the one before that drew into it
        std::vector<DrawCall> left;            // this or the last frame's draws, left out
        std::uint64_t left_frame{};
    };
    std::vector<Unshown> unshown;
    // Off-screen render targets, the smallest first (kTargetSizes).
    SceGxmRenderTarget *offscreen_targets[6]{};
    SceGxmRenderTarget *feedback_target{};  // the copy scene's (begin_scene(-3))
    // Off-screen depth buffers, one per target size, in video memory if there is room: [0] made at start, [1]
    // when a 1024 surface is first needed.
    SceGxmDepthStencilSurface offscreen_depth[2]{};  // neither loaded nor stored (the layer's scenes use [0] too)
    void *offscreen_depth_memory[2]{};
    // Views of drawn buffers as textures.
    struct RenderTexture {
        const void *data{};
        unsigned width{}, height{}, pitch{};
        bool opaque{};
        std::unique_ptr<Texture> texture;
    };
    std::vector<RenderTexture> render_textures;
    // What a buffer held, for the draws that read it while drawing into it: a copy, or the buffer's own memory after
    // a swap (swap_memory).
    void *feedback_memory{};
    void *palette_slots{};
    unsigned palette_slot{};
    int feedback_which{-3};
    int feedback_clean{-1};             // the buffer whose memory it was: outside what was drawn there it is like the buffer
    std::uint64_t feedback_copied{};    // the frame of the last copy
    std::uint64_t feedback_frame{~std::uint64_t{0}};
    unsigned feedback_w{}, feedback_h{};  // the part copied, in surface pixels from the top left
    int scene{-2};               // the surface the open scene draws to: -1 the screen, 0.. an off-screen one,
                                 // kLayerScene the half-size layer, kShadowScene the shadows' picture, kShapeScene the shadows' shapes
    bool display_drawn{};
    unsigned display_scenes{};   // scenes on it this frame
    bool split{};                // frames have had depth-tested draws after the screen's first scene lately: the
                                 // half-size layer may be used
    unsigned split_left{};       // frames until that counts as over
    unsigned frame_scenes{};
    bool depth_after_split{};    // this frame has
    SceGxmColorSurface feedback_surface{};
    // Which of the game's buffers each display surface holds.
    std::uint32_t display_base[kDisplayBuffers]{~0u, ~0u, ~0u};
    std::uint32_t display_stride[kDisplayBuffers]{512u, 512u, 512u};
    std::uint32_t display_format[kDisplayBuffers]{3u, 3u, 3u};
    unsigned display_count{kDisplayBuffers};

    std::vector<std::uint32_t> shown;  // frame buffers the game has displayed
    std::vector<std::uint32_t> drawn;  // every buffer the game has drawn into (video memory offsets)
    bool in_scene{};
    std::uint64_t frame{};
    PreparedDraw draw;

    // What is set in the context, to skip setting it again.
    SceGxmFragmentProgram *bound_fragment{};
    int bound_cull{-1}, bound_depth_function{-1}, bound_depth_write{-1};
    std::uint32_t bound_scissor[4]{~0u, ~0u, ~0u, ~0u};
};

State &state() {
    static State s;
    return s;
}

SceGxmMultisampleMode g_msaa = SCE_GXM_MULTISAMPLE_NONE;  // the screen's
// Paletted textures kept paletted on the GPU.
std::atomic<bool> g_palette_textures{true};
std::uint64_t now_us() { return sceKernelGetProcessTimeWide(); }

// A quick look at a texture's contents: about two hundred words of its texels and its whole palette.
struct Written {
    std::uint32_t start{}, end{};
    std::uint64_t frame{};
};
std::vector<Written> g_written;
// The game's thread adds to g_written while the renderer's reads it.
std::mutex g_written_lock;

// Rendering on its own core.
std::atomic<bool> g_render_thread{true};
std::atomic<std::uint32_t> g_last_drawn_us{0};  // the last picture's, flip to drawn
std::uint64_t g_exr_frame = ~std::uint64_t{0};
std::uint32_t g_exr_buffer = 0u;
std::uint64_t g_sepia_frame = ~std::uint64_t{0};  // drawn by the renderer in this frame, and the game has not laid its own yet
std::uint64_t palette_hash(const psprecomp::GuestMemory &memory, const TextureState &t);

std::uint32_t texture_bytes(const TextureState &t);

bool written_lately(const TextureState &t) {
    std::lock_guard guard(g_written_lock);
    if (g_written.empty()) return false;
    const std::uint32_t start = t.address & 0x3FFFFFFFu, end = start + texture_bytes(t);
    const std::uint32_t clut = t.clut_address & 0x3FFFFFFFu, clut_end = clut + 1024u;
    for (const Written &w : g_written)
        if ((w.start < end && start < w.end) || (t.clut_address != 0u && w.start < clut_end && clut < w.end)) return true;
    return false;
}

std::uint32_t texture_bytes(const TextureState &t) {
    std::uint32_t bits = 32u;
    switch (t.format) {
    case TextureFormat::Rgba5650: case TextureFormat::Rgba5551: case TextureFormat::Rgba4444: bits = 16u; break;
    case TextureFormat::Clut4: case TextureFormat::Dxt1: bits = 4u; break;
    case TextureFormat::Clut8: case TextureFormat::Dxt3: case TextureFormat::Dxt5: bits = 8u; break;
    case TextureFormat::Clut16: bits = 16u; break;
    default: break;
    }
    const std::uint32_t width = std::max<std::uint32_t>(t.buffer_width, t.width);
    return width * t.height * bits / 8u;
}

std::uint32_t sample_texture(const psprecomp::GuestMemory &memory, const TextureState &t) {
    std::uint32_t bits = 32u;
    bool indexed = false;
    switch (t.format) {
    case TextureFormat::Rgba5650: case TextureFormat::Rgba5551: case TextureFormat::Rgba4444: bits = 16u; break;
    case TextureFormat::Clut4: bits = 4u; indexed = true; break;
    case TextureFormat::Clut8: bits = 8u; indexed = true; break;
    case TextureFormat::Clut16: bits = 16u; indexed = true; break;
    case TextureFormat::Clut32: indexed = true; break;
    case TextureFormat::Dxt1: bits = 4u; break;
    case TextureFormat::Dxt3: case TextureFormat::Dxt5: bits = 8u; break;
    default: break;
    }
    const std::uint32_t size = static_cast<std::uint32_t>(t.width) * t.height * bits / 8u;
    std::uint32_t hash = 0x811C9DC5u;
    // The words read are a cache line or more apart and seldom cached: each is a wait on main memory.
    constexpr std::uint32_t kSampleAhead = 8u, kLine = 32u;
    if (const std::uint8_t *data = size >= 8u ? memory.raw_pointer(t.address, size) : nullptr) {
        const std::uint32_t step = std::max<std::uint32_t>((size / 192u) & ~3u, 4u);
        const std::uint32_t distance = std::max<std::uint32_t>(kSampleAhead * step, kSampleAhead * kLine);
        for (std::uint32_t ahead = 0; ahead < distance && ahead + 4u <= size; ahead += std::max(step, kLine))
            __builtin_prefetch(data + ahead);
        for (std::uint32_t offset = 0; offset + 4u <= size; offset += step) {
            if ((step >= kLine || (offset & (kLine - 1u)) < step) && offset + distance + 4u <= size)
                __builtin_prefetch(data + offset + distance);
            std::uint32_t word;
            std::memcpy(&word, data + offset, 4u);
            hash = (hash ^ word) * 0x01000193u;
        }
    }
    if (indexed && t.clut_address != 0u) {
        const std::uint32_t bytes = std::clamp<std::uint32_t>(t.clut_load_bytes, 4u, 1024u);
        if (const std::uint8_t *clut = memory.raw_pointer(t.clut_address, bytes)) {
            for (std::uint32_t ahead = 0; ahead < bytes && ahead < 4u * 32u; ahead += 32u) __builtin_prefetch(clut + ahead);
            for (std::uint32_t offset = 0; offset + 4u <= bytes; offset += 4u) {
                if ((offset & 31u) == 0u && offset + 128u < bytes) __builtin_prefetch(clut + offset + 128u);
                std::uint32_t word;
                std::memcpy(&word, clut + offset, 4u);
                hash = (hash ^ word) * 0x01000193u;
            }
        }
    }
    return hash;
}

// The game's picture the GPU last finished, for the menus.
std::atomic<void *> g_last_picture{nullptr};


void display_callback(const void *data) {
    const auto *display = static_cast<const DisplayData *>(data);
    // Called once the GPU has finished drawing it.
    g_last_picture.store(display->address);
    // Called once the GPU has drawn the picture: flip to here is the GPU's time.
    if (display->flip_us != 0u) {
        const std::uint64_t drawn = now_us();
        if (drawn > display->flip_us)
            g_last_drawn_us.store(static_cast<std::uint32_t>(drawn - display->flip_us), std::memory_order_relaxed);
    }
    if (vita::game_picture_shown()) {
        // A port's own lines of text (platform/screen_text.hpp), over the drawn picture.
        portablekit::screen_text::compose(display->address, kStride, kWidth, kHeight);
        SceDisplayFrameBuf frame{};
        frame.size = sizeof frame;
        frame.base = display->address;
        frame.pitch = kStride;
        frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
        frame.width = kWidth;
        frame.height = kHeight;
        sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    }
    sceDisplayWaitVblankStart();
}

// ---- Shaders ----------------------------------------------------------------------

bool read_file(const std::string &path, std::vector<std::uint8_t> &out) {
    const SceUID file = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (file < 0) return false;
    const SceOff size = sceIoLseek(file, 0, SCE_SEEK_END);
    sceIoLseek(file, 0, SCE_SEEK_SET);
    out.resize(size > 0 ? static_cast<std::size_t>(size) : 0u);
    const int got = out.empty() ? 0 : sceIoRead(file, out.data(), static_cast<SceSize>(out.size()));
    sceIoClose(file);
    return !out.empty() && got == static_cast<int>(out.size());
}

void write_file(const std::string &path, const std::vector<std::uint8_t> &data) {
    sceIoMkdir("ux0:data/D012", 0777);
    sceIoMkdir(kShaderDir, 0777);
    const SceUID file = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (file < 0) return;
    sceIoWrite(file, data.data(), static_cast<SceSize>(data.size()));
    sceIoClose(file);
}

void *compiler_malloc(unsigned int size) { return std::malloc(size); }

const std::string *g_compile_source = nullptr;
SceShaccCgSourceFile g_compile_file{};

SceShaccCgSourceFile *compiler_open(const char *, const SceShaccCgSourceLocation *, const SceShaccCgCompileOptions *,
                                    const char **) {
    g_compile_file.fileName = "<built-in>";
    g_compile_file.text = g_compile_source->c_str();
    g_compile_file.size = static_cast<SceUInt32>(g_compile_source->size());
    return &g_compile_file;
}

bool load_compiler() {
    State &s = state();
    if (s.compiler_tried) return s.compiler_loaded;
    s.compiler_tried = true;
    for (const char *path : {"ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx"}) {
        const SceUID module = sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr);
        if (module >= 0) {
            sceShaccCgSetDefaultAllocator(compiler_malloc, std::free);
            s.compiler_loaded = true;
            log(std::string("shader compiler loaded from ") + path);
            return true;
        }
    }
    log("libshacccg.suprx is not in ur0:data: shaders not already in ux0:data/D012/shaders cannot be built");
    return false;
}

// Program files (the cache in the shader folder and those shipped with the build), read once at start so a
// program first used during play costs no file reads on the drawing thread.
std::unordered_map<std::string, std::vector<std::uint8_t>> g_program_files;
bool g_programs_preloaded = false;

void preload_programs() {
    const std::uint64_t start = now_us();
    const auto old_vertex_program = [](const std::string &file) {  // with a 16-bit vertex colour: "verth_" now
        unsigned long long key = 0u;
        return std::sscanf(file.c_str(), "vertg_%llX", &key) == 1 && ((key >> 1u) & 7u) >= 4u && ((key >> 1u) & 7u) <= 6u;
    };
    std::size_t bytes = 0u, count = 0u;
    for (const char *folder : {kShaderDir, "app0:shaders"}) {
        const SceUID dir = sceIoDopen(folder);
        if (dir < 0) continue;
        SceIoDirent entry{};
        while (sceIoDread(dir, &entry) > 0) {
            const std::string file = entry.d_name;
            if (file.size() < 4u || file.compare(file.size() - 4u, 4u, ".gxp") != 0) continue;
            const std::string path = std::string(folder) + "/" + file;
            if (file.rfind("lean", 0) == 0 || file.rfind("short", 0) == 0 || file.rfind("shadow", 0) == 0 || file.rfind("shade1", 0) == 0 || file.rfind("soft1", 0) == 0 || old_vertex_program(file)) {  // tests 371, 372, 376 to 378's and those before 384
                sceIoRemove(path.c_str());
                continue;
            }
            std::vector<std::uint8_t> data;
            if (!read_file(path, data)) continue;
            bytes += data.size();
            ++count;
            g_program_files.emplace(path, std::move(data));
        }
        sceIoDclose(dir);
    }
    g_programs_preloaded = true;
    char line[160];
    // %u: the Vita's printf has no %zu
    std::snprintf(line, sizeof line, "%u program files read at the start (%u KiB) in %.1f ms",
                  static_cast<unsigned>(count), static_cast<unsigned>(bytes >> 10u),
                  static_cast<double>(now_us() - start) / 1e3);
    log(line);
}

// A program file: from the start-up read, else from disk.
bool program_file(const std::string &path, std::vector<std::uint8_t> &out) {
    if (const auto found = g_program_files.find(path); found != g_program_files.end()) {
        out = found->second;
        return true;
    }
    if (g_programs_preloaded) return false;
    return read_file(path, out);
}

// A program first used during play that took the drawing thread over 20 ms to make ready, by name.
void log_slow_program(const char *name, std::uint64_t start) {
    const std::uint64_t took = now_us() - start;
    if (!g_programs_preloaded || took < 20'000u) return;
    char line[120];
    std::snprintf(line, sizeof line, "%s took %.0f ms to make ready during play", name, static_cast<double>(took) / 1e3);
    log(line);
}

// The compiled program for `source`: from the shader folder, else compiled and saved there.
bool build_program(const std::string &name, const std::string &source, bool fragment,
                   std::vector<std::uint8_t> &out) {
    const std::string path = std::string(kShaderDir) + "/" + name + "_v" + std::to_string(kShaderVersion) + ".gxp";
    if (program_file(path, out) && sceGxmProgramCheck(reinterpret_cast<const SceGxmProgram *>(out.data())) == 0)
        return true;
    // One that came with the program.
    const std::string shipped = "app0:shaders/" + name + "_v" + std::to_string(kShaderVersion) + ".gxp";
    if (program_file(shipped, out) && sceGxmProgramCheck(reinterpret_cast<const SceGxmProgram *>(out.data())) == 0)
        return true;
    out.clear();
    if (!load_compiler()) return false;
    const std::uint64_t compile_start = now_us();

    SceShaccCgCompileOptions options;
    sceShaccCgInitializeCompileOptions(&options);
    options.mainSourceFile = "<built-in>";
    options.targetProfile = fragment ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    options.entryFunctionName = "main";
    options.macroDefinitions = nullptr;
    options.macroDefinitionCount = 0u;
    options.useFx = 1;
    options.warningLevel = 0;
    options.optimizationLevel = 3;
    options.useFastmath = 1;
    options.useFastint = 1;
    options.useFastprecision = 0;
    SceShaccCgCallbackList callbacks;
    sceShaccCgInitializeCallbackList(&callbacks, SCE_SHACCCG_TRIVIAL);
    callbacks.openFile = compiler_open;
    g_compile_source = &source;
    const SceShaccCgCompileOutput *output = sceShaccCgCompileProgram(&options, &callbacks, 0);
    if (output == nullptr) {
        log("the shader compiler returned nothing for " + name);
        return false;
    }
    for (int i = 0; i < output->diagnosticCount; ++i) {
        const SceShaccCgDiagnosticMessage &message = output->diagnostics[i];
        if (message.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR)
            log(name + ": " + (message.message != nullptr ? message.message : "error"));
    }
    if (output->programData != nullptr && output->programSize != 0u)
        out.assign(output->programData, output->programData + output->programSize);
    sceShaccCgDestroyCompileOutput(output);
    if (out.empty()) return false;
    write_file(path, out);
    g_program_files[path] = out;
    if (g_programs_preloaded) {  // during play: the drawing thread waited for it
        char line[160];
        std::snprintf(line, sizeof line, "%s compiled during play in %.0f ms (saved in %s)", name.c_str(),
                      static_cast<double>(now_us() - compile_start) / 1e3, kShaderDir);
        log(line);
    }
    return true;
}

// Copied into vita/shaders_embedded, these ship with the next build.
std::string variant_defines(std::uint32_t key);

// A GPU vertex program's name, by its key (GpuKey::packed). "vertg_" with a 16-bit vertex colour is test 383's and before.
bool short_colour(std::uint64_t packed) { return ((packed >> 1u) & 7u) >= 4u && ((packed >> 1u) & 7u) <= 6u; }
std::string vertex_program_name(std::uint64_t packed) {
    char name[40];
    std::snprintf(name, sizeof name, "%s_%010llX", short_colour(packed) ? "verth" : "vertg", static_cast<unsigned long long>(packed));
    return name;
}

void convert_shipped_programs() {
    const SceUID dir = sceIoDopen("app0:shaders");
    if (dir < 0) return;
    std::vector<std::uint32_t> keys;
    SceIoDirent entry{};
    while (sceIoDread(dir, &entry) > 0) {
        unsigned key = 0u, version = 0u;
        if (std::sscanf(entry.d_name, "frag_%X_v%u.gxp", &key, &version) == 2 && version == kShaderVersion &&
            ((key >> 16u) & 1u) == 0u)
            keys.push_back(key | (1u << 16u));
    }
    sceIoDclose(dir);
    unsigned made = 0u, failed = 0u;
    const std::uint64_t start = now_us();
    for (const std::uint32_t key : keys) {
        char name[32];
        std::snprintf(name, sizeof name, "frag_%03X", static_cast<unsigned>(key));
        const std::string file = std::string(name) + "_v" + std::to_string(kShaderVersion) + ".gxp";
        std::vector<std::uint8_t> program;
        if (program_file(std::string(kShaderDir) + "/" + file, program) || program_file("app0:shaders/" + file, program)) continue;
        if (made == 0u && failed == 0u) {
            vita::set_status("Compiling shaders (first start only)");
            log("compiling the half-precision version of the " + std::to_string(keys.size()) +
                " fragment programs that came with the build (first start only)");
        }
        if (build_program(name, variant_defines(key) + kFragmentSourceHalf, true, program)) ++made;
        else ++failed;
    }
    if (made != 0u || failed != 0u) {
        char line[200];
        std::snprintf(line, sizeof line,
                      "%u programs compiled in %.1f s and cached in %s; %u would not build "
                      "(their draws use the older ones)",
                      made, static_cast<double>(now_us() - start) / 1e6, kShaderDir, failed);
        log(line);
    }
}

// GXM blends without a constant colour, which the GE's fixed factors need.
struct BlendPlan {
    std::uint32_t premultiply{};  // SRC_PREMUL: 0 none, 1 the constant, 2 source alpha, 3 its inverse, 4 zero
    bool alpha_constant{};        // ALPHA_CONST
    float uniform[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

BlendPlan plan_blend(const PreparedDraw &draw, const DrawCall &call) {
    BlendPlan plan;
    if (!draw.blend || draw.blend_equation >= 3u) return plan;
    const bool source_fixed = draw.source_factor == Factor::Constant || draw.source_factor == Factor::InverseConstant;
    const bool destination_fixed =
        draw.destination_factor == Factor::Constant || draw.destination_factor == Factor::InverseConstant;
    if (!source_fixed && !destination_fixed) return plan;
    const auto channel = [](std::uint32_t colour, unsigned shift) {
        return static_cast<float>((colour >> shift) & 0xFFu) / 255.0f;
    };
    if (destination_fixed) {
        // The source's factor must be something the fragment program knows: not the destination's colour or alpha.
        switch (draw.source_factor) {
        case Factor::One: plan.premultiply = 0u; break;
        case Factor::Zero: plan.premultiply = 4u; break;
        case Factor::SourceAlpha: plan.premultiply = 2u; break;
        case Factor::InverseSourceAlpha: plan.premultiply = 3u; break;
        case Factor::Constant: case Factor::InverseConstant: plan.premultiply = 1u; break;
        default:
            log_once("blend-fixed-destination",
                     "a blend of the destination's colour with a fixed factor is drawn with one or zero in its place");
            return plan;
        }
        const std::uint32_t fixed = call.blend.fixed_destination;
        const float r = channel(fixed, 0u), g = channel(fixed, 8u), b = channel(fixed, 16u);
        if (std::fabs(r - g) > 0.02f || std::fabs(g - b) > 0.02f)
            log_once("blend-fixed-tint", "a blend with a tinted fixed destination factor is drawn with its average");
        plan.alpha_constant = true;
        plan.uniform[3] = (r + g + b) / 3.0f;
    } else {
        plan.premultiply = 1u;
    }
    if (plan.premultiply == 1u) {
        const std::uint32_t fixed = call.blend.fixed_source;
        plan.uniform[0] = channel(fixed, 0u);
        plan.uniform[1] = channel(fixed, 8u);
        plan.uniform[2] = channel(fixed, 16u);
    }
    return plan;
}

// Bits of a fragment variant: the #defines of kFragmentSource.
bool alpha_test_needed(const PreparedDraw &draw) {
    if (draw.alpha_function == 7u && draw.alpha_reference == 0u) return false;
    if (draw.alpha_function == 6u && draw.alpha_reference == 0u && draw.blend && draw.blend_equation == 0u &&
        draw.source_factor == Factor::SourceAlpha &&
        (draw.destination_factor == Factor::InverseSourceAlpha || draw.destination_factor == Factor::One) &&
        !draw.depth_write)
        return false;
    return draw.alpha_function != 0u;
}

// EX Revenge's filter. The game subtracts a quarter of a half-size blur and adds an eighth-size glow of the
// rest: on an even picture about 1 - 0.247 + 0.753, so here the inverted grey times 1.506, clamped to white,
// one sample a pixel.
const char kExRevengeSource[] = R"(
float4 main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture : TEXUNIT0, uniform float4 uTexel) : COLOR
{
    float4 c = tex2D(uTexture, vTexcoord);
    float r = saturate((1.0 - min(c.r + c.g + c.b, 1.0)) * 1.506 + uTexel.z);
    return float4(r, r, r, 1.0);
}
)";

// The game's other use of that effect (SepiaLook): old memories in the story's scenes. The screen's brightness, tinted, over the screen.
// uLook: red's, green's and blue's part of the brightness, then what the PSP's 5-bit steps lose of it; the tint and how strong it is.
const char kSepiaSource[] = R"(
float4 main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture : TEXUNIT0, uniform float4 uLook[2]) : COLOR
{
    float3 c = tex2D(uTexture, vTexcoord).rgb;
    float grey = saturate(dot(c, uLook[0].xyz) - uLook[0].w);
    return float4(lerp(c, saturate(float3(grey, grey, grey) + uLook[1].xyz), uLook[1].w), 1.0);
}
)";

// The fighters' shadows (Shadows), a sixteenth of the screen's pixels: where the screen's depth says a pixel is, looked up in a
// shadow's shape seen from above (white on black, its edges soft). uCell: from the depth buffer's coordinates and depth to the place
// in the shape and how far up its column (both 0 to 1), over the fourth row; then where the shape lies among the others.
const char kShadowSource[] = R"(
float4 main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture : TEXUNIT0, uniform sampler2D uShape : TEXUNIT1, uniform float4 uCell[5]) : COLOR
{
    float3 bytes = tex2D(uTexture, vTexcoord).rgb;
    float depth = dot(bytes, float3(0.0000151991844, 0.00389099121, 0.99609381));
    float4 p = float4(vTexcoord.x, vTexcoord.y, depth, 1.0);
    float whole = 1.0 / dot(uCell[3], p);
    float2 at = float2(dot(uCell[0], p), dot(uCell[1], p)) * whole;
    float high = dot(uCell[2], p) * whole;
    float2 off = abs(at - float2(0.5, 0.5));
    float inside = step(max(off.x, off.y), 0.49) * step(high, 1.0) * saturate(high * 5.0);
    float grey = tex2D(uShape, at * uCell[4].xy + uCell[4].zw).r * inside;
    return float4(grey, grey, grey, 1.0);
}
)";

// The half-size layer's depth, and an empty layer, with a multisampled screen: of 2x2 of the screen's pixels the second nearest. (The
// farthest let smoke eat into hands and other thin things in front of it; the nearest left a rim without smoke around them.)
const char kLayerDepthSource[] = R"(
#define DEEP(X, Y) dot(tex2D(uTexture, vTexcoord + float2(X * 0.000260417, Y * 0.000459559)).rgb, float3(0.0000151991844, 0.00389099121, 0.99609381))
void main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1, uniform sampler2D uTexture : TEXUNIT0,
    out float4 oColor : COLOR, out float oDepth : DEPTH)
{
    oColor = float4(0.0, 0.0, 0.0, 1.0);
    float a = DEEP(-1.0, -1.0), b = DEEP(1.0, -1.0), c = DEEP(-1.0, 1.0), d = DEEP(1.0, 1.0);
    oDepth = max(min(max(a, b), max(c, d)), max(min(a, b), min(c, d)));
}
)";

std::uint32_t variant_key(const PreparedDraw &draw, const BlendPlan &plan, bool premultiplied) {
    std::uint32_t key = 0u;
    if (draw.textured) {
        key |= 1u;
        key |= static_cast<std::uint32_t>(std::min<unsigned>(draw.texture_function, 3u)) << 1u;
        if (draw.texture_rgb_only) key |= 1u << 3u;
        if (draw.color_double) key |= 1u << 4u;
    }
    if (draw.fog) key |= 1u << 5u;
    if (draw.separate_specular) key |= 1u << 6u;
    if (alpha_test_needed(draw))
        key |= static_cast<std::uint32_t>(draw.alpha_function & 7u) << 7u;
    if (draw.double_alpha) key |= 1u << 10u;
    key |= plan.premultiply << 11u;
    if (plan.alpha_constant) key |= 1u << 14u;
    (void)premultiplied;
    key |= 1u << 16u;
    return key;
}

Variant *variant_lookup(std::uint32_t key);

// The fragment program variant for `key`.
Variant *variant_for(std::uint32_t key) {
    static std::uint32_t last_key = 0u;
    static Variant *last = nullptr;
    if (last != nullptr && key == last_key) return last;
    Variant *found = variant_lookup(key);
    if (found != nullptr) {
        last_key = key;
        last = found;
    }
    return found;
}

// A fragment program variant's #defines, from its key.
std::string variant_defines(std::uint32_t key) {
    const auto define = [](const char *name, std::uint32_t value) {
        return std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    return define("TEXTURED", key & 1u) + define("FUNCTION", (key >> 1u) & 3u) +
                                define("RGB_ONLY", (key >> 3u) & 1u) + define("COLOR_DOUBLE", (key >> 4u) & 1u) +
                                define("FOG", (key >> 5u) & 1u) + define("SPECULAR", (key >> 6u) & 1u) +
                                define("ALPHA_FUNCTION", (key >> 7u) & 7u) + define("DOUBLE_ALPHA", (key >> 10u) & 1u) +
                                define("SRC_PREMUL", (key >> 11u) & 7u) + define("ALPHA_CONST", (key >> 14u) & 1u) +
                                define("PREMULTIPLIED", (key >> 15u) & 1u) + define("PALETTE_READ", (key >> 17u) & 1u) +
                                define("BUFFER_FORMAT", (key >> 18u) & 3u);
}

Variant *variant_lookup(std::uint32_t key) {
    State &s = state();
    if (const auto found = s.variants.find(key); found != s.variants.end()) return found->second.get();
    const std::uint64_t made_start = now_us();
    auto made = std::make_unique<Variant>();
    const std::string defines = variant_defines(key);
    char name[32];
    std::snprintf(name, sizeof name, "frag_%03X", static_cast<unsigned>(key));  // four digits for the newer bits
    // The float version is named without the half bit, so it is found among the shipped and cached programs.
    bool built = false;
    if ((key >> 16u) & 1u) {
        built = build_program(name, defines + kFragmentSourceHalf, true, made->program);
        if (!built) {
            log_once("half-fallback", std::string(name) + " would not build in half precision: in float instead");
            std::snprintf(name, sizeof name, "frag_%03X", static_cast<unsigned>(key & ~(1u << 16u)));
        }
    }
    if (!built) built = build_program(name, defines + kFragmentSource, true, made->program);
    if (built) {
        const auto *program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
        if (const int error = sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id); error < 0) {
            log(std::string(name) + " not accepted: 0x" + hex(static_cast<std::uint32_t>(error)));
        } else {
            made->alpha_reference = sceGxmProgramFindParameterByName(program, "uAlphaRef");
            made->fog_color = sceGxmProgramFindParameterByName(program, "uFogColor");
            made->blend = sceGxmProgramFindParameterByName(program, "uBlend");
            made->clut = sceGxmProgramFindParameterByName(program, "uClut");
            made->usable = true;
        }
    } else {
        log(std::string("draws that need ") + name + " are left out");
    }
    Variant *result = made.get();
    s.variants.emplace(key, std::move(made));
    log_slow_program(name, made_start);
    return result;
}

SceGxmBlendFactor blend_factor(Factor factor, bool alpha, std::uint32_t constant) {
    switch (factor) {
    case Factor::Zero: return SCE_GXM_BLEND_FACTOR_ZERO;
    case Factor::One: return SCE_GXM_BLEND_FACTOR_ONE;
    case Factor::SourceColor: return alpha ? SCE_GXM_BLEND_FACTOR_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_COLOR;
    case Factor::InverseSourceColor:
        return alpha ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case Factor::DestinationColor: return alpha ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_DST_COLOR;
    case Factor::InverseDestinationColor:
        return alpha ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case Factor::SourceAlpha: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    case Factor::InverseSourceAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case Factor::DestinationAlpha: return SCE_GXM_BLEND_FACTOR_DST_ALPHA;
    case Factor::InverseDestinationAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case Factor::Constant:
    case Factor::InverseConstant: {
        // Only for blends plan_blend cannot arrange: the nearer of one and zero.
        const unsigned sum = (constant & 0xFFu) + ((constant >> 8u) & 0xFFu) + ((constant >> 16u) & 0xFFu);
        const bool bright = sum >= 3u * 128u;
        return bright == (factor == Factor::Constant) ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO;
    }
    }
    return SCE_GXM_BLEND_FACTOR_ONE;
}

SceGxmBlendInfo blend_info(const PreparedDraw &draw, const BlendPlan &plan) {
    SceGxmBlendInfo blend{};
    blend.colorMask = static_cast<std::uint8_t>(((draw.color_mask & 1u) ? SCE_GXM_COLOR_MASK_R : 0u) |
                                                ((draw.color_mask & 2u) ? SCE_GXM_COLOR_MASK_G : 0u) |
                                                ((draw.color_mask & 4u) ? SCE_GXM_COLOR_MASK_B : 0u) |
                                                ((draw.color_mask & 8u) ? SCE_GXM_COLOR_MASK_A : 0u));
    if (draw.blend) {
        SceGxmBlendFunc function = SCE_GXM_BLEND_FUNC_ADD;
        switch (draw.blend_equation) {
        case 0u: function = SCE_GXM_BLEND_FUNC_ADD; break;
        case 1u: function = SCE_GXM_BLEND_FUNC_SUBTRACT; break;
        case 2u: function = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT; break;
        case 3u: function = SCE_GXM_BLEND_FUNC_MIN; break;
        case 4u: function = SCE_GXM_BLEND_FUNC_MAX; break;
        default:
            log_once("blend-abs", "the absolute-difference blend is drawn as a subtraction");
            function = SCE_GXM_BLEND_FUNC_SUBTRACT;
            break;
        }
        blend.colorFunc = blend.alphaFunc = static_cast<std::uint8_t>(function);
        const bool plain = draw.blend_equation >= 3u && draw.blend_equation <= 4u;  // min and max take no factors
        blend.colorSrc = plain ? SCE_GXM_BLEND_FACTOR_ONE : blend_factor(draw.source_factor, false, draw.blend_constant);
        blend.colorDst =
            plain ? SCE_GXM_BLEND_FACTOR_ONE : blend_factor(draw.destination_factor, false, draw.blend_constant);
        blend.alphaSrc = plain ? SCE_GXM_BLEND_FACTOR_ONE : blend_factor(draw.source_factor, true, draw.blend_constant);
        blend.alphaDst =
            plain ? SCE_GXM_BLEND_FACTOR_ONE : blend_factor(draw.destination_factor, true, draw.blend_constant);
        // The fragment program has applied the source factor and carries the destination's in its alpha.
        if (plan.premultiply != 0u || plan.alpha_constant) blend.colorSrc = blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
        if (plan.alpha_constant) {
            blend.colorDst = blend.alphaDst = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
            blend.colorMask &= static_cast<std::uint8_t>(~SCE_GXM_COLOR_MASK_A);
        }
    } else {
        blend.colorFunc = blend.alphaFunc = SCE_GXM_BLEND_FUNC_NONE;
        blend.colorSrc = blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
        blend.colorDst = blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    }
    return blend;
}

SceGxmFragmentProgram *fragment_program_with(Variant &variant, std::uint32_t key, const SceGxmBlendInfo &blend,
                                             SceGxmMultisampleMode samples) {
    State &s = state();
    const std::uint64_t full = static_cast<std::uint64_t>(key) << 40u | static_cast<std::uint64_t>(blend.colorMask) << 32u |
                               static_cast<std::uint64_t>(blend.colorFunc) << 24u |
                               static_cast<std::uint64_t>(blend.colorSrc) << 16u |
                               static_cast<std::uint64_t>(blend.colorDst) << 8u |
                               static_cast<std::uint64_t>(blend.alphaSrc) << 4u | blend.alphaDst;
    const std::uint64_t cached = full | static_cast<std::uint64_t>(samples) << 36u;  // (the colour mask has 4 bits)
    // Fragment programs are never released.
    static std::uint64_t last_cached = 0u;
    static SceGxmFragmentProgram *last = nullptr;
    if (last != nullptr && cached == last_cached) return last;
    if (const auto found = s.fragment_programs.find(cached); found != s.fragment_programs.end()) {
        if (found->second != nullptr) {
            last_cached = cached;
            last = found->second;
        }
        return found->second;
    }
    SceGxmFragmentProgram *program = nullptr;
    const std::uint64_t made_start = now_us();
    const int error = sceGxmShaderPatcherCreateFragmentProgram(
        s.patcher, variant.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, samples, &blend,
        reinterpret_cast<const SceGxmProgram *>(s.vertex_binary.data()), &program);
    log_slow_program(("fragment program " + hex(key) + " with blend " + hex(static_cast<std::uint32_t>(full))).c_str(),
                     made_start);
    if (error < 0) {
        log("fragment program " + hex(key) + " with blend " + hex(static_cast<std::uint32_t>(full)) + " refused: 0x" +
            hex(static_cast<std::uint32_t>(error)));
        program = nullptr;
    }
    s.fragment_programs.emplace(cached, program);
    // Its twins with less multisampling now, not when the GPU falls behind (msaa_level).
    if (samples == SCE_GXM_MULTISAMPLE_2X) fragment_program_with(variant, key, blend, SCE_GXM_MULTISAMPLE_NONE);
    if (samples == SCE_GXM_MULTISAMPLE_4X && g_msaa == samples) fragment_program_with(variant, key, blend, SCE_GXM_MULTISAMPLE_2X);
    return program;
}

SceGxmFragmentProgram *fragment_program_for(const PreparedDraw &draw, Variant &variant, std::uint32_t key,
                                            const BlendPlan &plan, SceGxmMultisampleMode samples) {
    return fragment_program_with(variant, key, blend_info(draw, plan), samples);
}

// ---- Textures -----------------------------------------------------------------

void free_texture(State &s, Texture &texture) {
    if (texture.memory != nullptr) s.arena.release(texture.memory, texture.bytes);
    texture.memory = nullptr;
}

// Frees the textures not drawn with for `idle` frames.
void evict(State &s, std::uint64_t idle) {
    // What each texture state turned out to be is kept, the blind mark with it, unless its texture goes.
    for (auto it = s.known.begin(); it != s.known.end();) {
        if (it->second.texture->last_used + idle < s.frame) {
            it = s.known.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = s.textures.begin(); it != s.textures.end();) {
        if (it->second.last_used + idle < s.frame) {
            free_texture(s, it->second);
            it = s.textures.erase(it);
        } else {
            ++it;
        }
    }
    s.list_textures.clear();
}

// Gives every fully transparent texel that touches a visible one the mean colour of its visible neighbours.
void bleed_edges(std::vector<std::uint32_t> &texels, unsigned width, unsigned height) {
    // Only transparent texels change, and only from visible ones, so texels can be read as they are written.
    static std::vector<std::uint8_t> visible;
    const unsigned pitch = width + 2u;
    visible.assign(static_cast<std::size_t>(pitch) * (height + 2u), 0u);
    bool any_visible = false, any_transparent = false;
    for (unsigned y = 0; y < height; ++y) {
        const std::uint32_t *row = texels.data() + static_cast<std::size_t>(y) * width;
        std::uint8_t *to = visible.data() + static_cast<std::size_t>(y + 1u) * pitch + 1u;
        for (unsigned x = 0; x < width; ++x) {
            const std::uint8_t v = (row[x] >> 24u) != 0u ? 1u : 0u;
            to[x] = v;
            any_visible |= v != 0u;
            any_transparent |= v == 0u;
        }
    }
    if (!any_visible || !any_transparent) return;
    for (unsigned y = 0; y < height; ++y) {
        const std::uint8_t *above = visible.data() + static_cast<std::size_t>(y) * pitch;
        const std::uint8_t *here = above + pitch, *below = here + pitch;
        for (unsigned x = 0; x < width; ++x) {
            if (here[x + 1u] != 0u) continue;
            if ((above[x] | above[x + 1u] | above[x + 2u] | here[x] | here[x + 2u] | below[x] | below[x + 1u] |
                 below[x + 2u]) == 0u)
                continue;
            unsigned r = 0u, g = 0u, b = 0u, count = 0u;
            for (int dy = -1; dy <= 1; ++dy) {
                const std::uint8_t *flags = here + static_cast<std::ptrdiff_t>(dy) * pitch;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (flags[static_cast<int>(x) + 1 + dx] == 0u) continue;
                    const std::uint32_t texel =
                        texels[static_cast<std::size_t>(static_cast<int>(y) + dy) * width + static_cast<unsigned>(static_cast<int>(x) + dx)];
                    r += texel & 0xFFu;
                    g += (texel >> 8u) & 0xFFu;
                    b += (texel >> 16u) & 0xFFu;
                    ++count;
                }
            }
            texels[static_cast<std::size_t>(y) * width + x] = (r / count) | (g / count) << 8u | (b / count) << 16u;
        }
    }
}


// The same for a paletted texture, much cheaper: every fully transparent texel takes one colour, the
// texture's edge colour, from its partly transparent texels, or from its opaque ones if there are none.
void fill_transparent(std::vector<std::uint32_t> &texels, unsigned width, unsigned height) {
    std::uint32_t *texel = texels.data();
    const std::size_t count = static_cast<std::size_t>(width) * height;
    std::uint64_t r = 0u, g = 0u, b = 0u, weight = 0u, or_ = 0u, og = 0u, ob = 0u, opaque = 0u;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t value = texel[i], a = value >> 24u;
        if (a == 0u) continue;
        if (a == 0xFFu) {
            or_ += value & 0xFFu;
            og += (value >> 8u) & 0xFFu;
            ob += (value >> 16u) & 0xFFu;
            ++opaque;
        } else {
            const std::uint32_t w = a * (255u - a);
            r += static_cast<std::uint64_t>(value & 0xFFu) * w;
            g += static_cast<std::uint64_t>((value >> 8u) & 0xFFu) * w;
            b += static_cast<std::uint64_t>((value >> 16u) & 0xFFu) * w;
            weight += w;
        }
    }
    std::uint32_t fill = 0u;
    if (weight != 0u)
        fill = static_cast<std::uint32_t>(r / weight) | static_cast<std::uint32_t>(g / weight) << 8u |
               static_cast<std::uint32_t>(b / weight) << 16u;
    else if (opaque != 0u)
        fill = static_cast<std::uint32_t>(or_ / opaque) | static_cast<std::uint32_t>(og / opaque) << 8u |
               static_cast<std::uint32_t>(ob / opaque) << 16u;
    else
        return;
    for (std::size_t i = 0; i < count; ++i)
        if ((texel[i] >> 24u) == 0u) texel[i] = fill;
}


// ---- Paletted textures, fast ----------------------------------------------------
//
// The game's text is CLUT4 strips, redrawn as a list scrolls: a score of them a frame.

std::uint32_t clut_entry(const std::uint8_t *clut, std::uint32_t clut_bytes, std::uint32_t format, std::uint32_t entry) {
    const std::uint32_t size = format == 3u ? 4u : 2u;
    if ((entry + 1u) * size > clut_bytes) return 0u;
    std::uint32_t v = 0u;
    std::memcpy(&v, clut + entry * size, size);
    switch (format) {
    case 0u: {
        const std::uint32_t r = (v & 0x1Fu) * 255u / 31u, g = ((v >> 5u) & 0x3Fu) * 255u / 63u,
                            b = ((v >> 11u) & 0x1Fu) * 255u / 31u;
        return 0xFF000000u | b << 16u | g << 8u | r;
    }
    case 1u: {
        const std::uint32_t r = (v & 0x1Fu) * 255u / 31u, g = ((v >> 5u) & 0x1Fu) * 255u / 31u,
                            b = ((v >> 10u) & 0x1Fu) * 255u / 31u, a = ((v >> 15u) & 1u) * 255u;
        return a << 24u | b << 16u | g << 8u | r;
    }
    case 2u:
        return (v & 0xFu) * 17u | ((v >> 4u) & 0xFu) * 17u << 8u | ((v >> 8u) & 0xFu) * 17u << 16u |
               ((v >> 12u) & 0xFu) * 17u << 24u;
    default: return v;
    }
}

// Whether every texel a 2D draw can sample has alpha 255, though its texture as a whole is not
// opaque: the HUD draws parts of atlases, some opaque. The texels: its texture coordinates' rectangle, widened
// by the filter's reach (floor(u - 0.5) to it + 1; nearest sampling lies within); base level only (2D draws).
// Any doubt (a format not read here, the rectangle reaching the texture's edge, wrapping, over 4,096 texels)
// answers false. In Replay 17 the gauges' masks (2D quads of up to a third of the screen, colour masked,
// writing depth) sample one opaque texel of a mostly clear atlas: 1.5-2 million pixels a frame drawn with the
// alpha test's discard.
template <class Memory>  // (psprecomp::GuestMemory; a template for its host test, gpu/tests/footprint_test.cpp)
bool footprint_opaque(const DrawCall &call, const PreparedDraw &draw, const Memory &memory) {
    const TextureState &t = call.texture;
    if (!call.through || draw.vertices.empty() || t.width == 0u || t.height == 0u) return false;
    float u0 = draw.vertices[0].u, u1 = u0, v0 = draw.vertices[0].v, v1 = v0;
    for (const PreparedVertex &v : draw.vertices) {
        u0 = std::min(u0, v.u); u1 = std::max(u1, v.u);
        v0 = std::min(v0, v.v); v1 = std::max(v1, v.v);
    }
    const float w = static_cast<float>(t.width), h = static_cast<float>(t.height);
    if (!(u0 >= 0.0f && v0 >= 0.0f && u1 <= 1.0f && v1 <= 1.0f)) return false;  // (also NaN)
    const int x0 = static_cast<int>(std::floor(u0 * w - 0.5f)), x1 = static_cast<int>(std::floor(u1 * w - 0.5f)) + 1;
    const int y0 = static_cast<int>(std::floor(v0 * h - 0.5f)), y1 = static_cast<int>(std::floor(v1 * h - 0.5f)) + 1;
    if (x0 < 0 || y0 < 0 || x1 >= static_cast<int>(t.width) || y1 >= static_cast<int>(t.height)) return false;
    if ((x1 - x0 + 1) * (y1 - y0 + 1) > 4096) return false;
    unsigned bits = 0u;
    switch (t.format) {
    case TextureFormat::Rgba5551: case TextureFormat::Rgba4444: case TextureFormat::Clut16: bits = 16u; break;
    case TextureFormat::Rgba8888: case TextureFormat::Clut32: bits = 32u; break;
    case TextureFormat::Clut8: bits = 8u; break;
    case TextureFormat::Clut4: bits = 4u; break;
    default: return false;  // (5650 is opaque as a whole; DXT not read here)
    }
    const std::uint32_t row_bytes = std::max<std::uint32_t>(t.buffer_width, t.width) * bits / 8u;
    if (row_bytes == 0u || (t.swizzled && row_bytes % 16u != 0u)) return false;
    const std::uint32_t rows = t.swizzled ? (t.height + 7u) & ~7u : t.height;
    const std::uint8_t *data = memory.raw_pointer(t.address, static_cast<std::size_t>(row_bytes) * rows);
    if (data == nullptr) return false;
    const bool paletted = t.format == TextureFormat::Clut4 || t.format == TextureFormat::Clut8 ||
                          t.format == TextureFormat::Clut16 || t.format == TextureFormat::Clut32;
    const std::uint32_t clut_bytes = std::clamp<std::uint32_t>(t.clut_load_bytes, 4u, 1024u);
    const std::uint8_t *clut = paletted && t.clut_address != 0u ? memory.raw_pointer(t.clut_address, clut_bytes) : nullptr;
    if (paletted && clut == nullptr) return false;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const std::uint32_t byte_x = static_cast<std::uint32_t>(x) * bits / 8u;
            const std::uint32_t uy = static_cast<std::uint32_t>(y);
            const std::uint32_t at = t.swizzled ? ((uy / 8u) * (row_bytes / 16u) + byte_x / 16u) * 128u + (uy % 8u) * 16u + byte_x % 16u
                                                : uy * row_bytes + byte_x;
            std::uint32_t value = 0u;
            std::memcpy(&value, data + at, bits >= 8u ? bits / 8u : 1u);
            std::uint32_t alpha;
            switch (t.format) {
            case TextureFormat::Rgba5551: alpha = (value & 0x8000u) ? 255u : 0u; break;
            case TextureFormat::Rgba4444: alpha = (value >> 12u) * 17u; break;
            case TextureFormat::Rgba8888: alpha = value >> 24u; break;
            default: {
                if (t.format == TextureFormat::Clut4) value = (x & 1) ? (value >> 4u) & 15u : value & 15u;
                const std::uint32_t entry = ((value >> t.clut_shift) & t.clut_mask) | t.clut_offset << 4u;
                alpha = clut_entry(clut, clut_bytes, t.clut_format, entry) >> 24u;
            }
            }
            if (alpha != 255u) return false;
        }
    }
    return true;
}

// Decodes a CLUT4 or CLUT8 texture into `to`.
bool decode_paletted(const psprecomp::GuestMemory &memory, const TextureState &t, bool fill_edges, std::uint32_t *to,
                     unsigned stride, std::uint8_t *indices = nullptr, std::uint32_t *palette_out = nullptr,
                     bool *opaque_out = nullptr, bool *soft_out = nullptr, Texture *boxes_into = nullptr) {
    const bool four = t.format == TextureFormat::Clut4;
    if (!four && t.format != TextureFormat::Clut8) return false;
    const std::uint32_t width = t.width, height = t.height;
    const std::uint32_t buffer_width = t.buffer_width != 0u ? t.buffer_width : width;
    const std::uint32_t row_bytes = four ? buffer_width / 2u : buffer_width;
    if (row_bytes == 0u || (four && (width & 1u) != 0u)) return false;
    const std::size_t total = static_cast<std::size_t>(row_bytes) * height;
    const std::uint8_t *source = memory.raw_pointer(t.address, total);
    if (source == nullptr) return false;
    static std::vector<std::uint8_t> linear;
    if (t.swizzled) {
        // 16-byte wide, 8-row blocks.
        if (row_bytes % 16u != 0u || height % 8u != 0u) return false;
        linear.resize(total);
        const std::uint32_t columns = row_bytes / 16u;
        std::size_t offset = 0u;
        for (std::uint32_t block_row = 0; block_row < height / 8u; ++block_row)
            for (std::uint32_t column = 0; column < columns; ++column)
                for (std::uint32_t row = 0; row < 8u; ++row, offset += 16u)
                    std::memcpy(linear.data() + static_cast<std::size_t>(block_row * 8u + row) * row_bytes + column * 16u,
                                source + offset, 16u);
        source = linear.data();
    }
    // The palette, by index.
    const std::uint32_t entries = four ? 16u : 256u;
    const std::uint32_t clut_bytes = std::clamp<std::uint32_t>(t.clut_load_bytes, 4u, 1024u);
    const std::uint8_t *clut = t.clut_address != 0u ? memory.raw_pointer(t.clut_address, clut_bytes) : nullptr;
    if (clut == nullptr) return false;
    std::uint32_t palette[256] = {};
    for (std::uint32_t i = 0; i < entries; ++i) {
        const std::uint32_t entry = ((i >> t.clut_shift) & t.clut_mask) | t.clut_offset << 4u;
        palette[i] = clut_entry(clut, clut_bytes, t.clut_format, entry);
    }
    if (opaque_out != nullptr) {
        std::uint32_t all = 0xFFFFFFFFu;
        for (std::uint32_t i = 0; i < entries; ++i) all &= palette[i];
        *opaque_out = entries != 0u && (all >> 24u) == 0xFFu;
        *soft_out = some_soft(palette, entries, 1u, entries);
    }
    if (boxes_into != nullptr) {
        paletted_boxes(source, row_bytes, width, height, four, palette, boxes_into->alpha_box, boxes_into->lit_box);
        boxes_into->boxes = true;
    }
    if (fill_edges) {
        // How often each index is used, then the edge colour from the partly transparent entries, as in
        // fill_transparent.
        std::uint32_t count[256] = {};
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *row = source + static_cast<std::size_t>(y) * row_bytes;
            if (four) {
                for (std::uint32_t x = 0; x < width / 2u; ++x) {
                    ++count[row[x] & 0xFu];
                    ++count[row[x] >> 4u];
                }
            } else {
                for (std::uint32_t x = 0; x < width; ++x) ++count[row[x]];
            }
        }
        std::uint64_t r = 0u, g = 0u, b = 0u, weight = 0u, or_ = 0u, og = 0u, ob = 0u, opaque = 0u;
        for (std::uint32_t i = 0; i < entries; ++i) {
            if (count[i] == 0u) continue;
            const std::uint32_t v = palette[i], a = v >> 24u;
            if (a == 0u) continue;
            if (a == 0xFFu) {
                or_ += static_cast<std::uint64_t>(v & 0xFFu) * count[i];
                og += static_cast<std::uint64_t>((v >> 8u) & 0xFFu) * count[i];
                ob += static_cast<std::uint64_t>((v >> 16u) & 0xFFu) * count[i];
                opaque += count[i];
            } else {
                const std::uint64_t w = static_cast<std::uint64_t>(a * (255u - a)) * count[i];
                r += (v & 0xFFu) * w;
                g += ((v >> 8u) & 0xFFu) * w;
                b += ((v >> 16u) & 0xFFu) * w;
                weight += w;
            }
        }
        std::uint32_t fill = 0u;
        bool have = true;
        if (weight != 0u)
            fill = static_cast<std::uint32_t>(r / weight) | static_cast<std::uint32_t>(g / weight) << 8u |
                   static_cast<std::uint32_t>(b / weight) << 16u;
        else if (opaque != 0u)
            fill = static_cast<std::uint32_t>(or_ / opaque) | static_cast<std::uint32_t>(og / opaque) << 8u |
                   static_cast<std::uint32_t>(ob / opaque) << 16u;
        else
            have = false;
        if (have)
            for (std::uint32_t i = 0; i < entries; ++i)
                if ((palette[i] >> 24u) == 0u) palette[i] = fill;
    }
    if (indices != nullptr) {
        std::memcpy(palette_out, palette, sizeof palette);
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *row = source + static_cast<std::size_t>(y) * row_bytes;
            std::uint8_t *line = indices + static_cast<std::size_t>(y) * stride;
            if (four) {
                for (std::uint32_t x = 0; x < width / 2u; ++x) {
                    line[x * 2u] = row[x] & 0xFu;
                    line[x * 2u + 1u] = row[x] >> 4u;
                }
            } else {
                std::memcpy(line, row, width);
            }
            for (unsigned x = width; x < stride; ++x) line[x] = line[width - 1u];
        }
        return true;
    }
    if (four) {
        // Each byte of indices: two texels, low nibble first.
        static std::uint64_t pair[256];
        for (std::uint32_t i = 0; i < 256u; ++i)
            pair[i] = static_cast<std::uint64_t>(palette[i & 0xFu]) | static_cast<std::uint64_t>(palette[i >> 4u]) << 32u;
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *row = source + static_cast<std::size_t>(y) * row_bytes;
            std::uint32_t *line = to + static_cast<std::size_t>(y) * stride;
            auto *out = reinterpret_cast<std::uint64_t *>(line);  // rows are 32-byte aligned (stride % 8 == 0)
            for (std::uint32_t x = 0; x < width / 2u; ++x) out[x] = pair[row[x]];
            const std::uint32_t last = palette[row[width / 2u - 1u] >> 4u];
            for (unsigned x = width; x < stride; ++x) line[x] = last;
        }
    } else {
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *row = source + static_cast<std::size_t>(y) * row_bytes;
            std::uint32_t *line = to + static_cast<std::size_t>(y) * stride;
            for (std::uint32_t x = 0; x < width; ++x) line[x] = palette[row[x]];
            const std::uint32_t last = palette[row[width - 1u]];
            for (unsigned x = width; x < stride; ++x) line[x] = last;
        }
    }
    return true;
}

// `bleed`: the draw shows nothing of fully transparent texels, so they may take their neighbours' colour.
Texture *texture_for(const DrawCall &call, const psprecomp::GuestMemory &memory, bool bleed) {
    State &s = state();
    const TextureState &t = call.texture;
    std::uint64_t quick = 0xCBF29CE484222325ull;
    for (const std::uint64_t value :
         {static_cast<std::uint64_t>(t.address), static_cast<std::uint64_t>(t.clut_address),
          static_cast<std::uint64_t>(t.format), static_cast<std::uint64_t>(t.width) << 16u | t.height,
          static_cast<std::uint64_t>(t.buffer_width), static_cast<std::uint64_t>(t.clut_format),
          static_cast<std::uint64_t>(t.clut_shift) << 16u | t.clut_mask,
          static_cast<std::uint64_t>(t.clut_offset) << 2u | (bleed ? 2u : 0u) | (t.swizzled ? 1u : 0u)}) {
        quick = (quick ^ value) * 0x100000001B3ull;
    }
    if (const auto found = s.list_textures.find(quick); found != s.list_textures.end()) {
        found->second->last_used = s.frame;
        return found->second;
    }
    const std::uint32_t sample = sample_texture(memory, t);
    const auto known = s.known.find(quick);
    if (known != s.known.end() && known->second.sample == sample && !known->second.blind && !written_lately(t) &&
        ((s.frame + quick) & 31u) != 0u) {
        known->second.texture->last_used = s.frame;
        s.list_textures.emplace(quick, known->second.texture);
        return known->second.texture;
    }
    const bool palette_mode = g_palette_textures.load(std::memory_order_relaxed);
    const std::uint64_t key = texture_key(memory, t) ^ (bleed ? 0x9E3779B97F4A7C15ull : 0u) ^
                              (palette_mode ? 0x5851F42D4C957F2Dull : 0u);
    const bool blind = known != s.known.end() &&
                       (known->second.blind || (known->second.sample == sample && known->second.key != key));
    if (blind && !known->second.blind) {
        static unsigned logged = 0u;
        if (logged < 16u) {
            ++logged;
            logf("texture at 0x%08X (%ux%u format %u) changed where its sample does not look: hashed in full from now on",
                 t.address, t.width, t.height, static_cast<unsigned>(t.format));
        }
    }
    if (known != s.known.end() && known->second.key != key)
        known->second.texture->last_used = std::max<std::uint64_t>(s.frame, 280u) - 280u;  // freed in some twenty frames
    auto found = s.textures.find(key);
    const std::uint64_t palette_now = palette_hash(memory, t);
    const unsigned cause = known == s.known.end() ? 0u : known->second.palette != palette_now ? 1u : 2u;
    std::uint16_t changes = known != s.known.end() ? known->second.changes : std::uint16_t{0};
    if (found == s.textures.end()) {
        if (cause == 2u && changes != 0xFFFFu) ++changes;
        const bool big = t.width > 1024u || t.height > 1024u;
        const bool box_wanted = !big && changes < 3u;
        Texture made;
        made.last_used = s.frame;
        // A linear texture's rows are a multiple of eight texels apart.
        const unsigned stride = (t.width + 7u) & ~7u;
        const std::size_t bytes = static_cast<std::size_t>(stride) * t.height * 4u;
        const auto allocate = [&s, bytes]() -> void * {
            void *vram = s.arena.allocate(bytes);
            if (vram == nullptr) {
                evict(s, 2u);
                vram = s.arena.allocate(bytes);
            }
            if (vram == nullptr) log_once("texture-memory", "out of texture memory: some textures are left out");
            return vram;
        };
        const auto finish = [&made, &t, &s](void *vram, std::size_t size) {
            made.memory = vram;
            made.bytes = size;
            const int error = sceGxmTextureInitLinear(&made.gxm, made.memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR,
                                                      t.width, t.height, 0u);
            if (error < 0) {
                log_once("texture-init", "texture " + std::to_string(t.width) + "x" + std::to_string(t.height) +
                                             " refused: 0x" + hex(static_cast<std::uint32_t>(error)));
                s.arena.release(made.memory, made.bytes);
                made.memory = nullptr;
            } else {
                made.usable = true;
            }
        };
        bool done = false;
        const bool clut48 = t.width != 0u && t.height != 0u &&
                            (t.format == TextureFormat::Clut4 || t.format == TextureFormat::Clut8);
        const bool expand = t.width <= 128u && t.height <= 128u;
        if (clut48 && palette_mode && !expand) {
            // Kept paletted: 256 colours, then a byte a texel.
            const std::size_t p8_bytes = 1024u + static_cast<std::size_t>(stride) * t.height;
            void *vram = s.arena.allocate(p8_bytes);
            if (vram == nullptr) {
                evict(s, 2u);
                vram = s.arena.allocate(p8_bytes);
            }
            if (vram != nullptr) {
                auto *bytes8 = static_cast<std::uint8_t *>(vram);
                if (decode_paletted(memory, t, bleed, nullptr, stride, bytes8 + 1024u, static_cast<std::uint32_t *>(vram),
                                    &made.opaque, &made.soft, box_wanted ? &made : nullptr)) {
                    made.memory = vram;
                    made.bytes = p8_bytes;
                    int error = sceGxmTextureInitLinear(&made.gxm, bytes8 + 1024u, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, t.width,
                                                        t.height, 0u);
                    if (error >= 0) error = sceGxmTextureSetPalette(&made.gxm, vram);
                    if (error < 0) {
                        log_once("texture-p8", "paletted texture refused: 0x" + hex(static_cast<std::uint32_t>(error)) +
                                                   "; paletted textures are decoded from now on");
                        s.arena.release(vram, p8_bytes);
                        made.memory = nullptr;
                        g_palette_textures.store(false);
                    } else {
                        made.usable = true;
                        done = true;
                    }
                } else {
                    s.arena.release(vram, p8_bytes);
                }
            }
        }
        if (!done && clut48) {
            // Straight into video memory.
            if (void *vram = allocate()) {
                if (decode_paletted(memory, t, bleed, static_cast<std::uint32_t *>(vram), stride, nullptr, nullptr,
                                    &made.opaque, &made.soft, box_wanted ? &made : nullptr)) {
                    finish(vram, bytes);
                    done = true;
                } else {
                    s.arena.release(vram, bytes);
                }
            }
        }
        // Not swizzled, and its quads are not trimmed.
        const bool sixteen = t.format == TextureFormat::Rgba5650 || t.format == TextureFormat::Rgba5551 ||
                             t.format == TextureFormat::Rgba4444;
        if (!done && sixteen && !t.swizzled &&
            (!bleed || changes >= 3u) &&
            t.width != 0u && t.height != 0u && t.width <= 1024u && t.height <= 1024u) {
            const std::uint32_t row_texels = t.buffer_width != 0u ? t.buffer_width : t.width;
            const std::size_t total = static_cast<std::size_t>(row_texels) * t.height * 2u;  // as decode_texture reads
            const auto *source = reinterpret_cast<const std::uint16_t *>(memory.raw_pointer(t.address, total));
            if (source == nullptr) {
                static unsigned said = 0u;
                if (said++ < 4u) {
                    char why[200];
                    std::snprintf(why, sizeof why,
                                  "a 16-bit texture decoded, not copied: 0x%08X %ux%u in rows of %u texels, its memory "
                                  "not one run",
                                  static_cast<unsigned>(t.address), static_cast<unsigned>(t.width),
                                  static_cast<unsigned>(t.height), static_cast<unsigned>(row_texels));
                    log(why);
                }
            }
            if (source != nullptr) {
                const std::size_t bytes16 = static_cast<std::size_t>(stride) * t.height * 2u;
                void *vram = s.arena.allocate(bytes16);
                if (vram == nullptr) {
                    evict(s, 2u);
                    vram = s.arena.allocate(bytes16);
                }
                if (vram != nullptr) {
                    const bool opaque = copy_rows16(source, row_texels, t.width, t.height,
                                                    static_cast<std::uint16_t *>(vram), stride, t.format,
                                                    box_wanted ? made.alpha_box : nullptr,
                                                    box_wanted ? made.lit_box : nullptr);
                    made.boxes = box_wanted;
                    made.opaque = opaque;
                    made.memory = vram;
                    made.bytes = bytes16;
                    const SceGxmTextureFormat format = t.format == TextureFormat::Rgba5650 ? SCE_GXM_TEXTURE_FORMAT_U5U6U5_BGR
                                                       : t.format == TextureFormat::Rgba5551
                                                           ? SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR
                                                           : SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ABGR;
                    if (sceGxmTextureInitLinear(&made.gxm, vram, format, t.width, t.height, 0u) < 0) {
                        log_once("texture16-init", "a 16-bit texture as it is refused: decoded as before");
                        s.arena.release(vram, bytes16);
                        made.memory = nullptr;
                        made.bytes = 0u;
                        made.opaque = false;
                    } else {
                        made.usable = true;
                        done = true;
                    }
                } else {
                    log_once("texture-memory", "out of texture memory: some textures are left out");
                }
            }
        }
        if (!done && t.format == TextureFormat::Rgba8888 && !t.swizzled && !bleed && t.width != 0u && t.height != 0u &&
            t.width <= 1024u && t.height <= 1024u) {
            // 32-bit texels in rows: already what the GPU reads.
            const std::uint32_t row_texels = t.buffer_width != 0u ? t.buffer_width : t.width;
            const std::size_t total = static_cast<std::size_t>(row_texels) * t.height * 4u;
            const auto *source = row_texels >= t.width
                                     ? reinterpret_cast<const std::uint32_t *>(memory.raw_pointer(t.address, total))
                                     : nullptr;
            if (source != nullptr) {
                if (void *vram = allocate()) {
                    auto *to = static_cast<std::uint32_t *>(vram);
                    for (unsigned y = 0; y < t.height; ++y) {
                        const std::uint32_t *row = source + static_cast<std::size_t>(y) * row_texels;
                        std::memcpy(to + static_cast<std::size_t>(y) * stride, row, t.width * 4u);
                        for (unsigned x = t.width; x < stride; ++x) to[static_cast<std::size_t>(y) * stride + x] = row[t.width - 1u];
                    }
                    if (box_wanted)
                        contributing_boxes(made, source, t.width, t.height, row_texels);  // from the game's memory
                    made.opaque = all_opaque(source, t.width, t.height, row_texels);
                    made.soft = !made.opaque && some_soft(source, t.width, t.height, row_texels);
                    finish(vram, bytes);
                    done = true;
                }
            }
        }
        if (!done) {
            const bool decoded = t.width != 0u && t.height != 0u && decode_texture(memory, t, s.decoded) &&
                                 s.decoded.size() >= static_cast<std::size_t>(t.width) * t.height;
            if (decoded) {
                if (bleed) {
                    const bool paletted = t.format == TextureFormat::Clut16 || t.format == TextureFormat::Clut32;
                    if (paletted) fill_transparent(s.decoded, t.width, t.height);
                    else bleed_edges(s.decoded, t.width, t.height);
                }
                if (box_wanted) contributing_boxes(made, s.decoded.data(), t.width, t.height, t.width);
                made.opaque = all_opaque(s.decoded.data(), t.width, t.height, t.width);
                made.soft = !made.opaque && some_soft(s.decoded.data(), t.width, t.height, t.width);
                if (void *vram = allocate()) {
                    auto *to = static_cast<std::uint32_t *>(vram);
                    for (unsigned y = 0; y < t.height; ++y) {
                        std::memcpy(to + static_cast<std::size_t>(y) * stride,
                                    s.decoded.data() + static_cast<std::size_t>(y) * t.width, t.width * 4u);
                        const std::uint32_t last = s.decoded[static_cast<std::size_t>(y) * t.width + t.width - 1u];
                        for (unsigned x = t.width; x < stride; ++x) to[static_cast<std::size_t>(y) * stride + x] = last;
                    }
                    finish(vram, bytes);
                }
            }
        }
        found = s.textures.emplace(key, made).first;
    }
    found->second.last_used = s.frame;
    s.list_textures.emplace(quick, &found->second);
    s.known[quick] = State::Known{key, &found->second, sample, palette_now, changes, blind};
    return &found->second;
}

// ---- Vertices on the GPU -------------------------------------------------------
//
// A transformed triangle draw arrives as the game's own vertex bytes.

struct GpuVariant {
    std::vector<std::uint8_t> program;
    SceGxmShaderPatcherId id{};
    bool usable{};
    const SceGxmProgramParameter *position{}, *normal{}, *texcoord{}, *color{}, *weights0{}, *weights1{};
    const SceGxmProgramParameter *clip{}, *scale{}, *uv{}, *material_color{}, *bones{}, *world{}, *material{},
        *lights{}, *fog{}, *env{};
    std::unordered_map<std::uint32_t, SceGxmVertexProgram *> by_type;  // by vertex type
    // The values last written: GpuUniforms::serial, and where they are.
    std::uint64_t last_serial{}, last_frame{~0ull};
    const void *last_uniforms{};
    std::size_t uniform_bytes{};
};

struct GpuKey {
    bool texcoord{}, normal{}, lit{}, separate{}, fog{}, env{};
    std::uint32_t color{};    // 0: none; else the GE's colour type (4 565, 5 5551, 6 4444, 7 8888)
    std::uint32_t weights{};  // bones a vertex is blended by, 0 for none
    std::uint32_t mask{};     // which material colours the vertex colour stands in for
    std::uint32_t light[4]{}; // 1 on | type << 1 | kind << 3
    [[nodiscard]] std::uint64_t packed() const {
        std::uint64_t key = (texcoord ? 1u : 0u) | color << 1u | (normal ? 1u : 0u) << 4u | weights << 5u |
                            (lit ? 1u : 0u) << 9u | mask << 10u | (separate ? 1u : 0u) << 13u | (fog ? 1u : 0u) << 14u |
                            (env ? 1u : 0u) << 15u;
        for (unsigned i = 0; i < 4u; ++i) key |= static_cast<std::uint64_t>(light[i]) << (16u + 5u * i);
        return key;
    }
};

std::unordered_map<std::uint64_t, std::unique_ptr<GpuVariant>> g_gpu_variants;
std::atomic<bool> g_gpu_failed{false};
const SceGxmVertexProgram *g_bound_vertex = nullptr;
// The uniform values bound: forgotten when a scene begins, a program changes, and wherever else uniforms are set.
const void *g_bound_vertex_uniforms = nullptr, *g_bound_fragment_uniforms = nullptr;
bool g_texture_bound = false;
SceGxmTexture g_texture_source{};

std::string gpu_vertex_source(const GpuKey &k) {
    const auto n = [](unsigned value) { return std::to_string(value); };
    const auto vec = [](unsigned count) { return count == 1u ? std::string("float") : "float" + std::to_string(count); };
    unsigned lights = 0u;
    bool positional = false;
    for (const std::uint32_t light : k.light) {
        if ((light & 1u) == 0u) continue;
        ++lights;
        if (((light >> 1u) & 3u) != 0u) positional = true;
    }
    std::string s = "void main(\n    float3 aPosition";
    if (k.normal) s += ", float3 aNormal";
    if (k.texcoord) s += ", float2 aTexcoord";
    if (k.color == 7u) s += ", float4 aColor";
    else if (k.color != 0u) s += k.color == 6u ? ", float2 aColor" : ", float aColor";
    if (k.weights != 0u) s += ", " + vec(std::min(k.weights, 4u)) + " aWeights0";
    if (k.weights > 4u) s += ", " + vec(k.weights - 4u) + " aWeights1";
    s += ",\n    uniform float4 uClip[4], uniform float4 uScale, uniform float4 uUv, uniform float4 uColor";
    if (k.weights != 0u) s += ", uniform float4 uBones[" + n(3u * k.weights) + "]";
    if (k.lit || k.env) s += ", uniform float4 uWorld[3]";
    if (k.lit) s += ", uniform float4 uMaterial[5]";
    if (k.lit && lights != 0u) s += ", uniform float4 uLight[" + n(7u * lights) + "]";
    if (k.fog) s += ", uniform float4 uFog[2]";
    if (k.env) s += ", uniform float4 uEnv[2]";
    s += ",\n    out float4 vPosition : POSITION, out float2 vTexcoord : TEXCOORD0, out float4 vColor : COLOR0,\n"
         "    out float4 vExtra : TEXCOORD1)\n{\n";
    s += "    float3 p = aPosition * uScale.x;\n";
    s += k.normal ? "    float3 nrm = aNormal * uScale.y;\n" : "    float3 nrm = float3(0.0, 0.0, 0.0);\n";
    if (k.weights != 0u) {
        // Skinning: blended through the bones, as decode_vertices does.
        s += "    float4 p1 = float4(p, 1.0);\n    float3 sp = float3(0.0, 0.0, 0.0);\n"
             "    float3 sn = float3(0.0, 0.0, 0.0);\n    float w;\n";
        for (unsigned i = 0; i < k.weights; ++i) {
            const unsigned in_attribute = i < 4u ? std::min(k.weights, 4u) : k.weights - 4u;
            std::string weight = i < 4u ? "aWeights0" : "aWeights1";
            if (in_attribute > 1u) weight += std::string(".") + "xyzw"[i & 3u];
            const std::string b0 = "uBones[" + n(3u * i) + "]", b1 = "uBones[" + n(3u * i + 1u) + "]",
                              b2 = "uBones[" + n(3u * i + 2u) + "]";
            s += "    w = " + weight + " * uScale.w;\n";
            s += "    sp += w * float3(dot(" + b0 + ", p1), dot(" + b1 + ", p1), dot(" + b2 + ", p1));\n";
            if (k.normal)
                s += "    sn += w * float3(dot(" + b0 + ".xyz, nrm), dot(" + b1 + ".xyz, nrm), dot(" + b2 + ".xyz, nrm));\n";
        }
        s += "    p = sp;\n    nrm = sn;\n";
    }
    s += "    float4 pos = float4(p, 1.0);\n"
         "    vPosition = float4(dot(uClip[0], pos), dot(uClip[1], pos), dot(uClip[2], pos), dot(uClip[3], pos));\n";
    s += k.texcoord ? "    float2 uv = aTexcoord * uScale.z;\n" : "    float2 uv = float2(0.0, 0.0);\n";
    switch (k.color) {
    case 7u: s += "    float4 col = aColor;\n"; break;
    // The fields of a 16-bit colour, all of them at once: a few instructions (about 30 until test 383). Every step is exact.
    case 4u:
        s += "    float3 field = floor(frac(aColor * float3(0.03125, 0.00048828125, 0.0000152587890625)) * float3(32.0, 64.0, 32.0));\n"
             "    float4 col = float4(field * float3(0.0322580645, 0.0158730159, 0.0322580645), 1.0);\n";
        break;
    case 5u:
        s += "    float4 col = floor(frac(aColor * float4(0.03125, 0.0009765625, 0.000030517578125, 0.0000152587890625)) * float4(32.0, 32.0, 32.0, 2.0))\n"
             "                 * float4(0.0322580645, 0.0322580645, 0.0322580645, 1.0);\n";
        break;
    case 6u:  // (its two bytes)
        s += "    float2 part = aColor * 0.0625;\n    float2 low = frac(part);\n    float2 high = (part - low) * 0.0666666667;\n"
             "    low = low * 1.06666667;\n    float4 col = float4(low.x, high.x, low.y, high.y);\n";
        break;
    default: s += "    float4 col = uColor;\n"; break;
    }
    if (k.lit || k.env) {
        // The world-space unit normal, when there is one.
        if (k.normal)
            s += "    float3 n = float3(dot(uWorld[0].xyz, nrm), dot(uWorld[1].xyz, nrm), dot(uWorld[2].xyz, nrm));\n"
                 "    float l2 = dot(n, n);\n"
                 "    if (l2 > 0.0) n = n * rsqrt(l2); else n = float3(0.0, 0.0, 1.0);\n";
        else
            s += "    float3 n = float3(0.0, 0.0, 1.0);\n";
    }
    if (k.env)
        s += "    uv = 0.5 * (float2(1.0, 1.0) + uEnv[0].w * float2(dot(n, uEnv[0].xyz), dot(n, uEnv[1].xyz)));\n";
    s += "    vTexcoord = uv * uUv.xy + uUv.zw;\n";
    std::string specular = "float3(0.0, 0.0, 0.0)";
    if (k.lit) {
        s += "    n = n * uMaterial[4].w;\n";
        if (positional)
            s += "    float3 wp = float3(dot(uWorld[0], pos), dot(uWorld[1], pos), dot(uWorld[2], pos));\n";
        const bool has = k.color != 0u;
        s += std::string("    float4 amb = ") + (has && (k.mask & 1u) ? "col" : "uMaterial[2]") + ";\n";
        s += std::string("    float3 difm = ") + (has && (k.mask & 2u) ? "col.rgb" : "uMaterial[3].rgb") + ";\n";
        s += std::string("    float3 specm = ") + (has && (k.mask & 4u) ? "col.rgb" : "uMaterial[4].rgb") + ";\n";
        s += "    float power = uMaterial[0].w;\n"
             "    float3 sum = uMaterial[0].rgb + uMaterial[1].rgb * amb.rgb;\n"
             "    float3 spec = float3(0.0, 0.0, 0.0);\n"
             "    float3 L; float sc; float ndl; float dif; float dist; float ang; float3 hv;\n";
        unsigned slot = 0u;
        for (const std::uint32_t light : k.light) {
            if ((light & 1u) == 0u) continue;
            const std::uint32_t type = (light >> 1u) & 3u, kind = (light >> 3u) & 3u;
            const auto u = [&](unsigned field) { return "uLight[" + n(7u * slot + field) + "]"; };
            if (type == 0u) {
                s += "    L = " + u(0) + ".xyz;\n    sc = 1.0;\n";
            } else {
                s += "    L = " + u(0) + ".xyz - wp;\n    dist = length(L);\n"
                     "    sc = saturate(1.0 / max(dot(" + u(2) + ".xyz, float3(1.0, dist, dist * dist)), 0.0000000001));\n"
                     "    if (dist > 0.0) L = L / dist; else L = float3(0.0, 0.0, 1.0);\n";
                if (type == 2u)
                    s += "    ang = dot(" + u(1) + ".xyz, -L);\n"
                         "    if (ang >= " + u(1) + ".w) sc = sc * pow(max(ang, 0.000001), " + u(2) + ".w); else sc = 0.0;\n";
            }
            s += "    ndl = dot(n, L);\n    dif = max(ndl, 0.0);\n";
            if (kind == 2u) s += "    dif = pow(max(dif, 0.000001), power);\n";
            s += "    sum += (" + u(3) + ".rgb * amb.rgb + " + u(4) + ".rgb * difm * dif) * sc;\n";
            if (kind == 1u) {
                s += type == 0u ? "    hv = " + u(6) + ".xyz;\n" : "    hv = normalize(L + float3(0.0, 0.0, 1.0));\n";
                s += "    if (ndl >= 0.0) spec += " + u(5) + ".rgb * specm * (pow(max(dot(n, hv), 0.000001), power) * sc);\n";
            }
            ++slot;
        }
        if (k.separate) specular = "saturate(spec)";
        else s += "    sum += spec;\n";
        s += "    vColor = saturate(float4(sum, uMaterial[1].a * amb.a));\n";
    } else {
        s += "    vColor = col;\n";
    }
    s += k.fog ? "    float fogv = saturate((dot(uFog[0], pos) + uFog[1].x) * uFog[1].y);\n" : "    float fogv = 1.0;\n";
    s += "    vExtra = float4(" + specular + ", fogv);\n}\n";
    return s;
}

GpuVariant *gpu_variant_for(const GpuKey &key) {
    State &s = state();
    const std::uint64_t packed = key.packed();
    static std::uint64_t last_packed = 0u;
    static GpuVariant *last = nullptr;
    if (last != nullptr && packed == last_packed) return last;
    if (const auto found = g_gpu_variants.find(packed); found != g_gpu_variants.end()) {
        last_packed = packed;
        last = found->second.get();
        return last;
    }
    const std::uint64_t made_start = now_us();
    auto made = std::make_unique<GpuVariant>();
    const std::string name = vertex_program_name(packed);
    if (build_program(name, gpu_vertex_source(key), false, made->program)) {
        const auto *program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
        if (const int error = sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id); error < 0) {
            log(name + " not accepted: 0x" + hex(static_cast<std::uint32_t>(error)));
        } else {
            const auto find = [program](const char *parameter) { return sceGxmProgramFindParameterByName(program, parameter); };
            made->position = find("aPosition");
            made->normal = find("aNormal");
            made->texcoord = find("aTexcoord");
            made->color = find("aColor");
            made->weights0 = find("aWeights0");
            made->weights1 = find("aWeights1");
            made->clip = find("uClip");
            made->scale = find("uScale");
            made->uv = find("uUv");
            made->material_color = find("uColor");
            made->bones = find("uBones");
            made->world = find("uWorld");
            made->material = find("uMaterial");
            made->lights = find("uLight");
            made->fog = find("uFog");
            made->env = find("uEnv");
            made->usable = made->position != nullptr && made->clip != nullptr;
            if (!made->usable) log(name + " lacks its position or its transform");
        }
    }
    if (!made->usable) {
        // If one cannot be built, the CPU does the vertices from the next frame on.
        log("vertex program " + name + " cannot be used: vertices go back to the CPU");
        g_gpu_failed = true;
    }
    GpuVariant *result = made.get();
    g_gpu_variants.emplace(packed, std::move(made));
    log_slow_program(name.c_str(), made_start);
    return result;
}

// The vertex program of `variant` reading vertices of `vertex_type` as the game stores them.
SceGxmVertexProgram *gpu_program_for(GpuVariant &variant, std::uint32_t vertex_type, std::uint32_t stride) {
    State &s = state();
    const std::uint32_t type = vertex_type & 0x0001FFFFu;
    // Vertex programs are never released.
    static const GpuVariant *last_variant = nullptr;
    static std::uint32_t last_type = 0u;
    static SceGxmVertexProgram *last = nullptr;
    if (last != nullptr && &variant == last_variant && type == last_type) return last;
    if (const auto found = variant.by_type.find(type); found != variant.by_type.end()) {
        if (found->second != nullptr) {
            last_variant = &variant;
            last_type = type;
            last = found->second;
        }
        return found->second;
    }
    const VertexFormat format = vertex_format(vertex_type);
    const std::uint32_t texcoord_type = type & 3u, color_type = (type >> 2u) & 7u, normal_type = (type >> 5u) & 3u,
                        position_type = (type >> 7u) & 3u, weight_type = (type >> 9u) & 3u,
                        weight_count = ((type >> 14u) & 7u) + 1u;
    const auto signed_format = [](std::uint32_t t) {
        return t == 1u ? SCE_GXM_ATTRIBUTE_FORMAT_S8 : t == 2u ? SCE_GXM_ATTRIBUTE_FORMAT_S16 : SCE_GXM_ATTRIBUTE_FORMAT_F32;
    };
    const auto unsigned_format = [](std::uint32_t t) {
        return t == 1u ? SCE_GXM_ATTRIBUTE_FORMAT_U8 : t == 2u ? SCE_GXM_ATTRIBUTE_FORMAT_U16 : SCE_GXM_ATTRIBUTE_FORMAT_F32;
    };
    const std::uint32_t size[4] = {0u, 1u, 2u, 4u};
    SceGxmVertexAttribute attributes[6]{};
    unsigned count = 0u;
    bool good = true;
    const auto add = [&](const SceGxmProgramParameter *parameter, std::uint32_t offset, SceGxmAttributeFormat form,
                         unsigned components) {
        if (parameter == nullptr) return;  // the program does not read it
        if (offset == kNoVertexField) {
            good = false;
            return;
        }
        attributes[count].streamIndex = 0u;
        attributes[count].offset = static_cast<std::uint16_t>(offset);
        attributes[count].format = static_cast<std::uint8_t>(form);
        attributes[count].componentCount = static_cast<std::uint8_t>(components);
        attributes[count].regIndex = static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(parameter));
        ++count;
    };
    add(variant.position, format.position_offset, signed_format(position_type), 3u);
    add(variant.normal, format.normal_offset, signed_format(normal_type), 3u);
    add(variant.texcoord, format.texcoord_offset, unsigned_format(texcoord_type), 2u);
    if (color_type == 7u) add(variant.color, format.color_offset, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4u);
    else if (color_type == 6u) add(variant.color, format.color_offset, SCE_GXM_ATTRIBUTE_FORMAT_U8, 2u);
    else add(variant.color, format.color_offset, SCE_GXM_ATTRIBUTE_FORMAT_U16, 1u);
    add(variant.weights0, format.weight_offset, unsigned_format(weight_type), std::min(weight_count, 4u));
    if (weight_count > 4u)
        add(variant.weights1, format.weight_offset == kNoVertexField ? kNoVertexField : format.weight_offset + 4u * size[weight_type],
            unsigned_format(weight_type), weight_count - 4u);
    SceGxmVertexProgram *program = nullptr;
    if (good) {
        SceGxmVertexStream stream{};
        stream.stride = static_cast<std::uint16_t>(stride);
        stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
        const std::uint64_t made_start = now_us();
        const int error =
            sceGxmShaderPatcherCreateVertexProgram(s.patcher, variant.id, attributes, count, &stream, 1u, &program);
        log_slow_program(("vertex program for vertex type " + hex(vertex_type)).c_str(), made_start);
        if (error < 0) {
            log("vertex program for vertex type " + hex(vertex_type) + " refused: 0x" + hex(static_cast<std::uint32_t>(error)));
            program = nullptr;
        }
    } else {
        log("vertex type " + hex(vertex_type) + " lacks a field its vertex program reads");
    }
    if (program == nullptr) g_gpu_failed = true;
    variant.by_type.emplace(type, program);
    return program;
}

void multiply4(const float *a, const float *b, float *out) {  // column-major, as the GE's matrices are kept
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
}

GpuKey gpu_key(const DrawCall &call) {
    GpuKey k;
    const std::uint32_t type = call.vertex_type;
    k.lit = call.lighting_enabled && !call.clear_mode;
    k.env = (call.texture_map & 3u) == 2u && call.texture.enabled && !call.clear_mode;
    k.fog = call.fog.enabled && !call.clear_mode;
    k.texcoord = (type & 3u) != 0u && call.texture.enabled && !call.clear_mode && !k.env;
    k.normal = ((type >> 5u) & 3u) != 0u && (k.lit || k.env);
    k.weights = ((type >> 9u) & 3u) != 0u ? std::min(((type >> 14u) & 7u) + 1u, 8u) : 0u;
    const std::uint32_t color = (type >> 2u) & 7u;
    if (k.lit) {
        k.mask = call.lighting.material_update & 7u;
        if (color >= 4u && k.mask != 0u) k.color = color;
        else k.mask = 0u;
        k.separate = call.lighting.mode == 1u;
        for (unsigned i = 0; i < 4u; ++i) {
            const LightState &light = call.lighting.lights[i];
            if (light.enabled) k.light[i] = 1u | (std::min(light.type, 2u) << 1u) | (std::min(light.kind, 2u) << 3u);
        }
    } else if (color >= 4u) {
        k.color = color;
    }
    return k;
}

bool gpu_separate_specular(const GpuKey &k) {
    if (!k.lit || !k.separate) return false;
    for (const std::uint32_t light : k.light)
        if ((light & 1u) != 0u && ((light >> 3u) & 3u) == 1u) return true;
    return false;
}

// Where each uniform's values are in the array gpu_uniforms fills.
struct GpuUniforms {
    float data[16 + 12 + 96 + 12 + 20 + 4 * 28 + 8 + 8 + 4];
    unsigned used{};
    // Changes whenever `data` does: equal serials mean equal values, so batching and uploads compare this
    // instead of the floats.
    std::uint64_t serial{1};
    unsigned clip{}, scale{}, uv{}, material_color{}, bones{}, world{}, material{}, lights{}, light_floats{}, fog{}, env{};
    bool lit{}, fogged{}, mapped{};
};

// The values the vertex program of a draw reads.
bool g_flat_transform = false;
// Off-screen buffers are drawn 512 x 512 PSP pixels onto a 1024 x 1024 surface.
constexpr float kOffscreenScaleX = 240.0f / 256.0f, kOffscreenScaleY = 136.0f / 256.0f;
bool g_offscreen_mapping = false;
std::atomic<std::uint32_t> g_flat_draws{0u};

// A copy of GpuUniforms::data as of its serial.
float g_uniform_previous[sizeof GpuUniforms::data / sizeof(float)];
unsigned g_uniform_previous_used = ~0u;


// PSP depth ties. The PSP keeps depth in 16-bit steps, so surfaces in one plane tie and the later draw wins ("greater or
// equal"). The Vita compares far more finely, so such a tie goes either way tile by tile. What lies on something is therefore
// moved towards the camera: see-through draws that write depth (Edge of Madness: rock over a sheet of lava, both writing it) by a
// quarter of a PSP step and a 64th more for each such layer before it, and draws that write none an eighth further than those. Scenery
// drawn later that is solid or cut out keeps its own depth (the labyrinth's rocks: their bases stay under the ground). The move is in the clip matrix's
// depth row, which GPU-vertex draws upload anyway.
constexpr float kNudgeStep = 2.0f / (64.0f * 65535.0f);  // a 64th of a PSP step, in clip depth
constexpr unsigned kNudgeLeast = 16u, kNudgeLayers = 16u, kNudgeOver = 8u;
unsigned g_nudge_layers = 0u;  // see-through layers that write depth, in the frame's first screen scene; at most kNudgeLayers
float g_depth_nudge = 0.0f;    // this draw's move, in clip depth

void gpu_uniforms(const DrawCall &call, const GpuKey &k, GpuUniforms &u) {
    // The same state as the last draw's: only the bones can differ.
    static std::uint64_t last_version = 0u, last_key = ~0ull;
    static float last_nudge = 0.0f;
    if (u.used != 0u && call.state_version == last_version && k.packed() == last_key && g_depth_nudge == last_nudge) {
        if (k.weights != 0u && call.bone_matrices != nullptr) {
            float fresh[96];
            float *to = fresh;
            for (unsigned bone = 0; bone < k.weights; ++bone) {
                const float *m = call.bone_matrices + bone * 12u;
                for (int r = 0; r < 3; ++r) {
                    *to++ = m[r];
                    *to++ = m[3 + r];
                    *to++ = m[6 + r];
                    *to++ = m[9 + r];
                }
            }
            const std::size_t bytes = static_cast<std::size_t>(to - fresh) * sizeof(float);
            if (std::memcmp(u.data + u.bones, fresh, bytes) != 0) {
                std::memcpy(u.data + u.bones, fresh, bytes);
                std::memcpy(g_uniform_previous + u.bones, fresh, bytes);
                ++u.serial;
            }
        }
        return;
    }
    last_version = call.state_version;
    last_key = k.packed();
    last_nudge = g_depth_nudge;
    float *data = u.data;
    unsigned used = 0u;
    const auto push = [&](std::initializer_list<float> values) {
        const unsigned at = used;
        for (const float value : values) data[used++] = value;
        return at;
    };
    const auto unit3 = [](float x, float y, float z, float *out) {
        const float squared = x * x + y * y + z * z;
        if (squared > 0.0f) {
            const float scale = 1.0f / std::sqrt(squared);
            out[0] = x * scale; out[1] = y * scale; out[2] = z * scale;
        } else {
            out[0] = 0.0f; out[1] = 0.0f; out[2] = 1.0f;
        }
    };
    const auto rgb = [](std::uint32_t c, float *out) {
        out[0] = static_cast<float>(c & 0xFFu) / 255.0f;
        out[1] = static_cast<float>((c >> 8u) & 0xFFu) / 255.0f;
        out[2] = static_cast<float>((c >> 16u) & 0xFFu) / 255.0f;
    };
    const std::uint32_t type = call.vertex_type;
    const auto type_scale = [](std::uint32_t t) { return t == 1u ? 1.0f / 128.0f : t == 2u ? 1.0f / 32768.0f : 1.0f; };

    // The transform, with the GE's viewport folded in.
    static float last_world[16], last_view[16], last_projection[16], world_view[16], transform[16];
    static bool have_last = false;
    if (!have_last || std::memcmp(last_world, call.world.data(), sizeof last_world) != 0 ||
        std::memcmp(last_view, call.view.data(), sizeof last_view) != 0 ||
        std::memcmp(last_projection, call.projection.data(), sizeof last_projection) != 0) {
        std::memcpy(last_world, call.world.data(), sizeof last_world);
        std::memcpy(last_view, call.view.data(), sizeof last_view);
        std::memcpy(last_projection, call.projection.data(), sizeof last_projection);
        multiply4(call.view.data(), call.world.data(), world_view);
        multiply4(call.projection.data(), world_view, transform);
        have_last = true;
        g_flat_transform = transform[3] == 0.0f && transform[7] == 0.0f && transform[11] == 0.0f && transform[15] == 0.0f;
    }
    float xs = 1.0f, xo = 0.0f, ys = 1.0f, yo = 0.0f, zs = 1.0f, zo = 0.0f;
    const ViewportState &vp = call.viewport;
    if (vp.x_scale != 0.0f && vp.y_scale != 0.0f) {
        xs = vp.x_scale / 240.0f;
        xo = (vp.x_offset - vp.offset_x) / 240.0f - 1.0f;
        ys = -vp.y_scale / 136.0f;
        yo = 1.0f - (vp.y_offset - vp.offset_y) / 136.0f;
        if (vp.z_scale != 0.0f) {
            zs = 2.0f * vp.z_scale / 65535.0f;
            zo = 2.0f * vp.z_offset / 65535.0f - 1.0f;
        }
    }
    zo += g_depth_nudge;
    const unsigned clip = used;
    const float row_scale[3] = {xs, ys, zs}, row_offset[3] = {xo, yo, zo};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) data[used++] = transform[c * 4 + r] * row_scale[r] + transform[c * 4 + 3] * row_offset[r];
    for (int c = 0; c < 4; ++c) data[used++] = transform[c * 4 + 3];
    if (g_offscreen_mapping) {
        // Into an off-screen buffer: 512 x 512 PSP pixels over the surface, not 480 x 272.
        for (int c = 0; c < 4; ++c) {
            const float w = data[clip + 12u + static_cast<unsigned>(c)];
            data[clip + static_cast<unsigned>(c)] = data[clip + static_cast<unsigned>(c)] * kOffscreenScaleX + (kOffscreenScaleX - 1.0f) * w;
            data[clip + 4u + static_cast<unsigned>(c)] =
                data[clip + 4u + static_cast<unsigned>(c)] * kOffscreenScaleY + (1.0f - kOffscreenScaleY) * w;
        }
    }
    const unsigned scale = push({type_scale((type >> 7u) & 3u), type_scale((type >> 5u) & 3u), type_scale(type & 3u),
                                 type_scale((type >> 9u) & 3u)});
    const unsigned uv = push({call.texture.scale_u, call.texture.scale_v, k.env ? 0.0f : call.texture.offset_u,
                              k.env ? 0.0f : call.texture.offset_v});
    const std::uint32_t mc = call.material_color;
    const unsigned material_color =
        push({static_cast<float>(mc & 0xFFu) / 255.0f, static_cast<float>((mc >> 8u) & 0xFFu) / 255.0f,
              static_cast<float>((mc >> 16u) & 0xFFu) / 255.0f, static_cast<float>(mc >> 24u) / 255.0f});
    const unsigned bones = used;
    if (k.weights != 0u && call.bone_matrices != nullptr) {
        for (unsigned bone = 0; bone < k.weights; ++bone) {
            const float *m = call.bone_matrices + bone * 12u;
            for (int r = 0; r < 3; ++r) {
                data[used++] = m[r];
                data[used++] = m[3 + r];
                data[used++] = m[6 + r];
                data[used++] = m[9 + r];
            }
        }
    }
    const unsigned world = used;
    if (k.lit || k.env)
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) data[used++] = call.world[static_cast<std::size_t>(c * 4 + r)];
    const unsigned material = used;
    const unsigned lights = material + (k.lit ? 20u : 0u);
    if (k.lit) {
        const LightingState &l = call.lighting;
        used += 20u;
        float *m = data + material;
        rgb(l.material_emissive, m);
        m[3] = l.specular_power;
        rgb(l.ambient_color, m + 4);
        m[7] = static_cast<float>(l.ambient_alpha & 0xFFu) / 255.0f;
        rgb(call.material_color, m + 8);
        m[11] = static_cast<float>(call.material_color >> 24u) / 255.0f;
        rgb(l.material_diffuse, m + 12);
        rgb(l.material_specular, m + 16);
        m[19] = l.reverse_normals ? -1.0f : 1.0f;
        for (const LightState &light : l.lights) {
            if (!light.enabled) continue;
            float *f = data + used;
            used += 28u;
            if (light.type == 0u) unit3(light.position[0], light.position[1], light.position[2], f);
            else { f[0] = light.position[0]; f[1] = light.position[1]; f[2] = light.position[2]; }
            unit3(light.direction[0], light.direction[1], light.direction[2], f + 4);
            f[7] = light.spot_cutoff;
            f[8] = light.attenuation[0]; f[9] = light.attenuation[1]; f[10] = light.attenuation[2];
            f[11] = light.spot_exponent;
            rgb(light.ambient, f + 12);
            rgb(light.diffuse, f + 16);
            rgb(light.specular, f + 20);
            float towards[3];
            unit3(light.position[0], light.position[1], light.position[2], towards);
            unit3(towards[0], towards[1], towards[2] + 1.0f, f + 24);
        }
    }
    const unsigned light_floats = used - lights;
    const unsigned fog = used;
    if (k.fog) {
        // View-space z (negative in front of the camera) times scale.
        for (int c = 0; c < 4; ++c) data[used++] = world_view[c * 4 + 2];
        push({call.fog.end, call.fog.scale, 0.0f, 0.0f});
    }
    const unsigned env = used;
    if (k.env) {
        const LightState &lu = call.lighting.lights[call.texture_env_lights & 3u];
        const LightState &lv = call.lighting.lights[(call.texture_env_lights >> 8u) & 3u];
        unit3(lu.position[0], lu.position[1], lu.position[2], data + used);
        data[used + 3u] = call.lighting.reverse_normals ? -1.0f : 1.0f;
        unit3(lv.position[0], lv.position[1], lv.position[2], data + used + 4u);
        used += 8u;
    }

    // The serial moves only if the values did.
    if (used != g_uniform_previous_used || std::memcmp(g_uniform_previous, data, used * sizeof(float)) != 0) {
        std::memcpy(g_uniform_previous, data, used * sizeof(float));
        g_uniform_previous_used = used;
        ++u.serial;
    }
    u.used = used;
    u.clip = clip; u.scale = scale; u.uv = uv; u.material_color = material_color; u.bones = bones; u.world = world;
    u.material = material; u.lights = lights; u.light_floats = light_floats; u.fog = fog; u.env = env;
    u.lit = k.lit; u.fogged = k.fog; u.mapped = k.env;
}

// Room for one draw's uniform values in the frame's memory, above `indices_to`; null when it is full. A scene's draws may be handed to GXM
// long after they arrive (ScreenList), so their values cannot be in GXM's own ring, which wants a draw at once.
void *uniform_room(State &s, std::size_t indices_to, std::size_t &bytes, const std::vector<std::uint8_t> &program,
                   std::initializer_list<const SceGxmProgramParameter *> parameters) {
    if (bytes == 0u) {
        bytes = sceGxmProgramGetDefaultUniformBufferSize(reinterpret_cast<const SceGxmProgram *>(program.data()));
        for (const SceGxmProgramParameter *p : parameters) {
            if (p == nullptr) continue;
            const std::size_t end = sceGxmProgramParameterGetResourceIndex(p) +
                                    std::size_t{sceGxmProgramParameterGetArraySize(p)} *
                                        std::max(sceGxmProgramParameterGetComponentCount(p), 4u);
            bytes = std::max(bytes, end * sizeof(float));
        }
        bytes = (bytes + 31u) & ~std::size_t{31u};
    }
    if (s.uniforms_at < indices_to + bytes) return nullptr;
    s.uniforms_at -= bytes;
    return s.index_memory[s.buffer] + s.uniforms_at;
}

// A GPU-vertex draw's values, written; null when there is no room. The same values again: where they are.
const void *vertex_uniforms(State &s, std::size_t indices_to, GpuVariant &variant, const GpuUniforms &u) {
    if (variant.last_serial == u.serial && variant.last_frame == s.frame) return variant.last_uniforms;
    void *const buffer =
        uniform_room(s, indices_to, variant.uniform_bytes, variant.program,
                     {variant.clip, variant.scale, variant.uv, variant.material_color, variant.bones, variant.world,
                      variant.material, variant.lights, variant.fog, variant.env});
    if (buffer == nullptr) return nullptr;
    const float *data = u.data;
    const auto set = [buffer, data](const SceGxmProgramParameter *parameter, unsigned at, unsigned floats) {
        if (parameter == nullptr || floats == 0u) return;
        // No more than the program keeps.
        const unsigned kept = sceGxmProgramParameterGetArraySize(parameter) * sceGxmProgramParameterGetComponentCount(parameter);
        sceGxmSetUniformDataF(buffer, parameter, 0u, std::min(floats, kept), data + at);
    };
    set(variant.clip, u.clip, 16u);
    set(variant.scale, u.scale, 4u);
    set(variant.uv, u.uv, 4u);
    set(variant.material_color, u.material_color, 4u);
    set(variant.bones, u.bones, u.world - u.bones);
    set(variant.world, u.world, u.material - u.world);
    set(variant.material, u.material, u.lit ? 20u : 0u);
    set(variant.lights, u.lights, u.light_floats);
    set(variant.fog, u.fog, u.fogged ? 8u : 0u);
    set(variant.env, u.env, u.mapped ? 8u : 0u);
    variant.last_serial = u.serial;
    variant.last_frame = s.frame;
    variant.last_uniforms = buffer;
    return buffer;
}

// A draw's fragment values (alpha reference, fog colour, blend constants; a palette read's four), written; null when
// there is no room. The same values again: where they are.
const void *fragment_uniforms_for(State &s, std::size_t indices_to, Variant &variant, const float (&values)[8], const float *clut) {
    static const Variant *last_variant = nullptr;
    static std::uint64_t last_frame = ~0ull;
    static float last_values[8];
    static const void *last = nullptr;
    if (clut == nullptr && last_variant == &variant && last_frame == s.frame &&
        std::memcmp(last_values, values, sizeof last_values) == 0)
        return last;
    void *const buffer = uniform_room(s, indices_to, variant.uniform_bytes, variant.program,
                                      {variant.alpha_reference, variant.fog_color, variant.blend, variant.clut});
    if (buffer == nullptr) return nullptr;
    if (variant.alpha_reference != nullptr) sceGxmSetUniformDataF(buffer, variant.alpha_reference, 0u, 1u, values);
    if (variant.fog_color != nullptr) sceGxmSetUniformDataF(buffer, variant.fog_color, 0u, 3u, values + 1);
    if (variant.blend != nullptr) sceGxmSetUniformDataF(buffer, variant.blend, 0u, 4u, values + 4);
    if (clut != nullptr && variant.clut != nullptr) sceGxmSetUniformDataF(buffer, variant.clut, 0u, 4u, clut);
    last_variant = clut == nullptr ? &variant : nullptr;
    last_frame = s.frame;
    std::memcpy(last_values, values, sizeof last_values);
    last = buffer;
    return buffer;
}

// ---- Merging draws --------------------------------------------------------------
//
// The game draws a frame in thousands of small pieces, and every GXM draw costs CPU time.

// GXM's stencil for a batch: kShadowFighter (see Shadows).
struct StencilPlan {
    bool on{};
    std::uint8_t function{}, fail{}, depth_fail{}, pass{};  // the GE's numbers (GXM's: issue)
    std::uint8_t reference{}, compare{}, write{};
    bool operator==(const StencilPlan &) const = default;
};

// A batch as GXM gets it.
struct Command {
    const SceGxmVertexProgram *vertex_program{};
    SceGxmFragmentProgram *fragment{};
    const void *vertex_uniforms{}, *fragment_uniforms{};  // null: the programs have none
    SceGxmTexture texture{}, palette{};
    bool textured{}, paletted{};
    int cull{}, depth_function{}, depth_write{};
    std::uint32_t scissor[4]{};
    const std::uint8_t *vertices{};
    const std::uint16_t *indices{};
    std::uint32_t index_count{};
    bool strip{};
    bool dark{};          // writes no colour
    StencilPlan stencil;
    bool clears_depth{};  // writes the depth of the whole screen, whatever was there
};

struct Batch {
    bool active{};
    Command command;  // its geometry's end is known when the batch is
    // The state, as compared.
    const SceGxmVertexProgram *vertex_program{};
    const SceGxmFragmentProgram *fragment_program{};
    const Texture *texture{};
    std::uint32_t sampler{};
    int cull{}, depth_function{}, depth_write{};
    std::uint32_t scissor[4]{};
    float fragment_uniforms[8]{};
    const GpuVariant *gpu_variant{};
    std::uint64_t uniform_serial{};  // GpuUniforms::serial; 0 for a draw without uniforms
    std::uint32_t stride{};
    std::uint32_t epoch{};
    // Its geometry so far.
    std::uint8_t *vertices{};
    std::uint32_t vertex_count{};
    std::uint16_t *indices{};
    std::uint32_t index_count{};
    bool strip{};
    int resident = -1;
    bool palette{};
};

Batch g_batch;

// Resident vertices. The game's model vertices do not change between frames, so GPU-vertex draws read them
// from slabs in GPU memory instead of copying them into the frame's ring every frame.
constexpr std::uint32_t kResidentSlabs = 4u, kResidentSlabBytes = 1u << 20u;
constexpr std::size_t kResidentMaxBytes = kMergedRunMaxBytes;
struct ResidentSlab {
    std::uint8_t *memory{};
    std::uint32_t used{};  // bytes; any stride, each model at a multiple of its own
};
ResidentSlab g_slabs[kResidentSlabs];
// The resident places: a linear-probing table, 16,384 slots of 20 bytes.
struct ResidentEntry {
    std::uint32_t where{};  // the vertices' address; 0: empty
    std::uint16_t count{};  // vertices
    std::uint8_t stride{};
    std::uint8_t slab{};  // bits 0-1 the slab, 0x40 kept, 0x80 ring-only
    std::uint16_t first{};  // first vertex in the slab
    std::uint16_t next_check{};  // low 16 bits of the frame
    std::uint32_t whole{};
    std::uint16_t next{};  // slot of the draw that followed it, + 1; 0: none
    std::uint16_t spare{};
};
static_assert(sizeof(ResidentEntry) == 20u);
constexpr std::size_t kResidentTable = 16384u;
ResidentEntry g_resident[kResidentTable];
std::size_t g_resident_count = 0u;
std::uint16_t g_chain_slot = 0u;  // the last resident draw's slot + 1
const std::uint8_t *g_chain_end = nullptr;  // where its vertices ended

std::uint32_t resident_hash(const std::uint8_t *p, std::size_t n, std::uint32_t h = 2166136261u) {
    for (std::size_t i = 0; i + 4u <= n; i += 4u) {
        std::uint32_t w;
        std::memcpy(&w, p + i, 4u);
        h = (h ^ w) * 16777619u;
    }
    for (std::size_t i = n & ~std::size_t{3u}; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

// Everything resident dropped: between fights, after the GPU has finished with the slabs.
void resident_reset() {
    for (ResidentEntry &e : g_resident) e = ResidentEntry{};
    g_resident_count = 0u;
    g_chain_slot = 0u;
    g_chain_end = nullptr;
    for (ResidentSlab &slab : g_slabs) slab.used = 0u;
}

// Uses a kept slot: checks its contents when due and moves the chain on.
const ResidentEntry *resident_use(std::size_t at, const std::uint8_t *from, std::size_t bytes, std::uint64_t frame) {
    ResidentEntry &e = g_resident[at];
    if ((e.slab & 0x80u) != 0u) {
        g_chain_slot = 0u;
        return nullptr;
    }
    if (static_cast<std::int16_t>(static_cast<std::uint16_t>(frame) - e.next_check) >= 0) {
        if (resident_hash(from, bytes) != e.whole) {
            e.slab |= 0x80u;
            g_chain_slot = 0u;
            return nullptr;
        }
        e.next_check = static_cast<std::uint16_t>(frame + 16u + (at & 31u));
    }
    g_chain_slot = static_cast<std::uint16_t>(at + 1u);
    g_chain_end = from + bytes;
    return &e;
}

// The resident place of a GPU-vertex draw's vertices, copied there the first time; nullptr: draw them
// through the ring.
const ResidentEntry *resident_for(const DrawCall &call, std::uint32_t stride, std::uint32_t count, std::uint64_t frame) {
    if (g_slabs[0].memory == nullptr ||
        call.raw_vertices == nullptr || stride == 0u || stride > 255u || count == 0u || count > 65535u)
        return nullptr;
    const std::size_t bytes = static_cast<std::size_t>(count) * stride;
    if (bytes > kResidentMaxBytes) return nullptr;
    const std::uint8_t *from = call.raw_vertices;
    const auto where = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(from));
    const auto matches = [&](const ResidentEntry &e) {
        return e.where == where && e.count == count && e.stride == stride && (e.slab & 0x40u) != 0u;
    };
    // A draw whose vertices continue where the last resident draw's ended: try the slot that followed it last
    // time.
    const std::uint16_t previous = g_chain_slot;
    const bool continues = previous != 0u && from == g_chain_end;
    if (continues) {
        const std::uint16_t next = g_resident[previous - 1u].next;
        if (next != 0u && matches(g_resident[next - 1u])) {
            return resident_use(next - 1u, from, bytes, frame);
        }
    }
    const std::uint64_t key = (static_cast<std::uint64_t>(where) << 24u) ^ (static_cast<std::uint64_t>(count) << 8u) ^ stride;
    std::size_t at = static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ull) >> 50u) & (kResidentTable - 1u);
    for (std::size_t probe = 0; probe < 16u; ++probe, at = (at + 1u) & (kResidentTable - 1u)) {
        ResidentEntry &e = g_resident[at];
        if (matches(e)) {
            if (continues) g_resident[previous - 1u].next = static_cast<std::uint16_t>(at + 1u);
            return resident_use(at, from, bytes, frame);
        }
        if ((e.slab & 0x40u) != 0u) continue;
        // Not kept yet: find a slab with room, any stride.
        e.where = where;
        e.count = static_cast<std::uint16_t>(count);
        e.stride = static_cast<std::uint8_t>(stride);
        e.slab = 0x40u;
        ++g_resident_count;
        if (continues) g_resident[previous - 1u].next = static_cast<std::uint16_t>(at + 1u);
        int slab = -1;
        std::uint32_t first = 0u;
        for (std::uint32_t i = 0; i < kResidentSlabs && slab < 0; ++i) {
            const std::uint32_t place = (g_slabs[i].used + stride - 1u) / stride;
            if (static_cast<std::size_t>(place + count) * stride <= kResidentSlabBytes && place + count <= 65536u) {
                slab = static_cast<int>(i);
                first = place;
            }
        }
        if (slab < 0 || g_resident_count > kResidentTable * 3u / 4u) {
            e.slab |= 0x80u;
            g_chain_slot = 0u;
            log_once("resident-full", "the resident vertex slabs are full: further models' vertices go through the ring");
            return nullptr;
        }
        ResidentSlab &s = g_slabs[slab];
        std::memcpy(s.memory + static_cast<std::size_t>(first) * stride, from, bytes);
        e.slab = static_cast<std::uint8_t>(0x40u | static_cast<unsigned>(slab));
        e.first = static_cast<std::uint16_t>(first);
        e.whole = resident_hash(from, bytes);
        e.next_check = static_cast<std::uint16_t>(frame + 2u);
        s.used = (first + count) * stride;
        g_chain_slot = static_cast<std::uint16_t>(at + 1u);
        g_chain_end = from + bytes;
        return &e;
    }
    g_chain_slot = 0u;
    return nullptr;  // sixteen slots without a match: through the ring
}

// The screen's scene, held back.
//
// In a fight the game leaves the screen several times a frame to draw into a buffer of its own (the fighters'
// shadows, a glow), and comes back. Each time, GXM has to store the screen's colour and depth and load them again.
// Most of those buffers need nothing from the screen. So the screen's batches are kept here instead of going to GXM; a
// buffer's scene is drawn at once, before them, and the screen goes on afterwards in the same scene. The scene is drawn
// when something reads the screen, when a buffer its batches read is about to change, and at the flip (end_scene).
struct ScreenList {
    bool open{};
    std::vector<Command> commands;
    std::uint32_t reads{};       // what its batches read: a bit for each off-screen buffer, kReadsCopy for the copy
    unsigned parts{};            // times the frame came (back) to the screen: the screen scenes there would be without this
    // The screen's depth: whether the scene about to begin loads and stores it, and whether this frame's is in memory.
    // Not used at all: it gets no depth buffer, so the one in memory stays as it is whatever the GPU does.
    bool load_depth{}, store_depth{}, depth_in_memory{}, no_depth{};
};
constexpr std::uint32_t kReadsCopy = 1u << 31u;
ScreenList g_screen;
#if defined(D012_RENDERER_TEST)
bool g_join = true;  // half_glow_test compares it with every pass as the game has it
#else
constexpr bool g_join = true;
#endif

// The off-screen scene being gathered: its batches go to GXM when it is left, on a target the size of what they reach.
struct BufferScene {
    std::vector<Command> commands;
    unsigned reach_x{}, reach_y{};  // in surface pixels
};
BufferScene g_buffer;

// The stencil and the fragment programs' switch as GXM has them; a scene begins with neither.
StencilPlan g_bound_stencil;
void set_stencil(State &s, const StencilPlan &p) {
    static constexpr SceGxmStencilFunc kFunctions[8] = {
        SCE_GXM_STENCIL_FUNC_NEVER, SCE_GXM_STENCIL_FUNC_ALWAYS,     SCE_GXM_STENCIL_FUNC_EQUAL,   SCE_GXM_STENCIL_FUNC_NOT_EQUAL,
        SCE_GXM_STENCIL_FUNC_LESS,  SCE_GXM_STENCIL_FUNC_LESS_EQUAL, SCE_GXM_STENCIL_FUNC_GREATER, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL};
    static constexpr SceGxmStencilOp kOps[8] = {SCE_GXM_STENCIL_OP_KEEP,   SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_REPLACE,
                                                SCE_GXM_STENCIL_OP_INVERT, SCE_GXM_STENCIL_OP_INCR, SCE_GXM_STENCIL_OP_DECR,
                                                SCE_GXM_STENCIL_OP_KEEP,   SCE_GXM_STENCIL_OP_KEEP};
    const unsigned function = p.on ? p.function & 7u : 1u;
    sceGxmSetFrontStencilRef(s.context, p.reference);
    sceGxmSetFrontStencilFunc(s.context, kFunctions[function], kOps[p.fail & 7u], kOps[p.depth_fail & 7u], kOps[p.pass & 7u],
                              p.compare, p.write);
    g_bound_stencil = p;
}

// A batch to GXM, into the open scene. What is set already is left.
void issue(State &s, const Command &c) {
    if (g_bound_vertex != c.vertex_program) {
        sceGxmSetVertexProgram(s.context, c.vertex_program);
        g_bound_vertex = c.vertex_program;
        g_bound_vertex_uniforms = nullptr;
    }
    if (c.vertex_uniforms != nullptr && c.vertex_uniforms != g_bound_vertex_uniforms) {
        sceGxmSetVertexDefaultUniformBuffer(s.context, c.vertex_uniforms);
        g_bound_vertex_uniforms = c.vertex_uniforms;
    }
    if (c.fragment != s.bound_fragment) {
        sceGxmSetFragmentProgram(s.context, c.fragment);
        s.bound_fragment = c.fragment;
        g_bound_fragment_uniforms = nullptr;
    }
    if (c.fragment_uniforms != nullptr && c.fragment_uniforms != g_bound_fragment_uniforms) {
        sceGxmSetFragmentDefaultUniformBuffer(s.context, c.fragment_uniforms);
        g_bound_fragment_uniforms = c.fragment_uniforms;
    }
    if (c.paletted) sceGxmSetFragmentTexture(s.context, 1u, &c.palette);
    if (c.textured && !(g_texture_bound && std::memcmp(&g_texture_source, &c.texture, sizeof c.texture) == 0)) {
        sceGxmSetFragmentTexture(s.context, 0u, &c.texture);
        g_texture_source = c.texture;
        g_texture_bound = true;
    }
    if (c.cull != s.bound_cull) {
        sceGxmSetCullMode(s.context, static_cast<SceGxmCullMode>(c.cull));
        s.bound_cull = c.cull;
    }
    if (c.depth_function != s.bound_depth_function) {
        sceGxmSetFrontDepthFunc(s.context, static_cast<SceGxmDepthFunc>(c.depth_function));
        sceGxmSetBackDepthFunc(s.context, static_cast<SceGxmDepthFunc>(c.depth_function));
        s.bound_depth_function = c.depth_function;
    }
    if (c.depth_write != s.bound_depth_write) {
        const SceGxmDepthWriteMode mode = c.depth_write != 0 ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
        sceGxmSetFrontDepthWriteEnable(s.context, mode);
        sceGxmSetBackDepthWriteEnable(s.context, mode);
        s.bound_depth_write = c.depth_write;
    }
    if (!std::equal(std::begin(c.scissor), std::end(c.scissor), std::begin(s.bound_scissor))) {
        sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, c.scissor[0], c.scissor[1], c.scissor[2], c.scissor[3]);
        std::copy(std::begin(c.scissor), std::end(c.scissor), std::begin(s.bound_scissor));
    }
    if (!(c.stencil == g_bound_stencil)) set_stencil(s, c.stencil);
    sceGxmSetVertexStream(s.context, 0u, c.vertices);
    sceGxmDraw(s.context, c.strip ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP : SCE_GXM_PRIMITIVE_TRIANGLES,
               SCE_GXM_INDEX_FORMAT_U16, c.indices, c.index_count);
}

// ---- The fighters' shadows: what is kept of a frame (see Shadows) ---------------------
constexpr unsigned kShadowSize = 256u, kShadowPixel = 4u;  // the picture's surface; 240x136 of it, a pixel for 4x4 of the screen's
constexpr std::uint8_t kShadowFighter = 0x80u;  // the stencil's bit: a fighter, or another thing the game keeps shadows off
constexpr unsigned kShapeSize = 64u, kShapesSize = 256u;  // a shape's; the surface that holds all of a frame's
constexpr unsigned kMostSpots = (kShapesSize / kShapeSize) * (kShapesSize / kShapeSize);
constexpr float kShapeReach = 2.25f, kShapeReachMost = 8.0f;  // from its middle to its edge, in the game's units (a fighter is about 2 high)
constexpr float kShapeInside = 0.95f;       // of it
constexpr float kShapeSoft = 0.18f;         // its edge: dark at its rim, nothing so far outside
constexpr float kShadowAboveFeet = 0.4f;
constexpr unsigned kFightDarker = 2u;       // the shadows in a fight, of the game's own
struct ShadowPicture {
    bool made{};
    void *memory{}, *shape_memory{};
    SceGxmColorSurface surface{}, shapes_surface{};
    SceGxmTexture picture{}, shapes{};
    Variant *shade{}, *over{};
    SceGxmFragmentProgram *shade_program{}, *shape_program{};
    const SceGxmDepthStencilSurface *depth{};  // the scene's; only shadow_check's has one
    bool due{};      // the game lays its shadows on the screen: ours are made once the screen's scene has ended
    bool waiting{};  // the picture is made, for the screen's next scene
    float x0{}, y0{}, x1{}, y1{};  // the part of it that is used
    std::uint32_t strength{0x3F3F3Fu};
    unsigned across{2};  // the frame's shapes, side by side and as many below each other
} g_shadow_picture;

// One of the game's shadows this frame: up to 5 flat pieces for a fighter, 3 rings for a thing on the map.
constexpr unsigned kPiecePoints = 32u;
struct ShadowSpot {
    struct Piece {
        float world[16]{}, points[kPiecePoints][2]{};  // its middle and rim from above
        unsigned count{};
        float grey{}, level{};  // its own; with those below it showing through
    } pieces[8];
    unsigned count{};
    std::uint32_t vertices{};  // the first piece's address
    float x{}, y{}, z{}, low{}, high{};
    bool rings{};  // a thing's, which only the map has
};
// A model's parts for its shadow: all that hangs on one bone, whichever draws it is in, as its farthest points in 14 directions. The
// biggest ones are chosen once: trunk, limbs, a cape, hair, a weapon. A point keeps its vertex' own bones.
constexpr unsigned kPartPoints = 14u, kPartsMost = 12u;
constexpr float kPartLeast = 0.01f;  // its two longer sides multiplied: smaller ones are left out
struct PartPoint {
    std::uint32_t vertex;
    float at[3], weight[4];
    std::uint8_t bones, bone[4], part;
};
struct PartFound {  // by one draw, for one of its bones, until the parts are chosen
    unsigned bone;
    float best[kPartPoints];
    PartPoint points[kPartPoints];
};
struct ModelDraw {  // until then
    std::uint64_t seen{};  // the frame its matrices are from
    std::vector<PartFound> found;
    std::vector<float> matrices;  // the bones'
};
struct ShadowModel {
    struct Known {  // a draw, and its points
        std::uint64_t key;
        std::uint16_t from, to;
        std::uint8_t used;  // the bones they need
    };
    std::vector<Known> known;
    std::vector<PartPoint> points;
    std::vector<ModelDraw> draws;  // as `known`, until the parts are chosen
    bool chosen{}, partly{};  // partly: this frame not all its draws have been looked at
    unsigned parts{}, again{};
    std::uint64_t seen{}, made{};  // frames
};
struct ShadowBody {
    float at[3]{};
    int spot{-1};           // none: no shadow of its own
    ShadowModel *model{};   // none: the game's own pieces do
    bool chooses{};         // the first with this model this frame
    std::size_t next{};     // the model's draw expected next
    std::uint8_t got[kPartsMost]{};
    std::array<float, 2> points[kPartsMost][kPartPoints];  // from above
};
struct ShadowSpots {
    std::vector<ShadowSpot> spots;
    std::vector<ShadowBody> bodies;
    std::unordered_map<std::uint64_t, ShadowModel> models;
    unsigned work{};  // indices gone through for new models this frame
    float clip[16]{};  // the rows that take the game's world to the screen
} g_shadow_spots;

void flush_batch(State &s) {
    Batch &b = g_batch;
    if (!b.active) return;
    b.active = false;
    if (b.index_count == 0u) return;
    b.command.index_count = b.index_count;
    if (g_screen.open && s.scene == -1) g_screen.commands.push_back(b.command);
    else if (s.scene >= 0) g_buffer.commands.push_back(b.command);
    else issue(s, b.command);
}

// ---- The half-size layer ----------------------------------------------------------
//
// In heavy moments a whole run of see-through draws on the screen goes into a 480x272 layer, in the game's order,
// and the layer goes over the screen once, at the start of the next screen scene. The layer's colour is what the
// draws add; its alpha is how much of the screen behind stays (cleared to 1, multiplied by each draw's destination
// factor). So screen = colour + screen * alpha comes to the same as the draws one after another.
//
// Only draws that write no depth: characters' see-through parts (hair, cloth) stay on the screen at full size, and
// what comes after is tested against them (test 362 took them in, and lost their depth).
//
// The draws are tested against the screen's own depth. Without multisampling the layer has 4 depth samples a pixel, as many
// as the screen has pixels, so its scene loads the screen's stored depth as it is. With it a program takes the screen's depth
// over, one for each of the layer's pixels (kLayerDepthSource).

struct Layer {
    bool made{};
    bool on{};       // this frame is in a heavy moment
    bool pending{};  // it holds draws that are not on the screen yet
    bool only{};     // the screen scene being begun is for laying it down, nothing else
    void *color_memory{};
    SceGxmColorSurface surface{};
    SceGxmRenderTarget *target{};
    SceGxmTexture color{};
    SceGxmDepthStencilSurface view{};  // the screen's depth, seen as the layer's samples: without multisampling
    bool sampled{};  // can be used with it
    // Then: one sample a pixel, its depth taken from the screen's by a program, in the tiles only
    // (its surface is the off-screen scenes' 512 x 512 one: not the screen's, whose depth has to stay as it is).
    SceGxmColorSurface plain_surface{};
    SceGxmRenderTarget *plain_target{};
    SceGxmFragmentProgram *copy_empty{}, *copy{};  // (copy: into a layer that is being filled still)
    Variant *deep{};
    Variant *flat{}, *picture{};
    std::uint32_t picture_key{};
    SceGxmBlendInfo over{};  // the layer over the screen
    SceGxmFragmentProgram *clear{}, *flat_program{};  // (flat_program: without multisampling)
    // Each screen draw's program with the layer's blend, by the program it would use on the screen.
    std::unordered_map<SceGxmFragmentProgram *, SceGxmFragmentProgram *> programs;
    SceGxmFragmentProgram *last_from{}, *last_to{};

    // The screen's draws this frame and the last, in parts: a part begins where a screen scene would. In each part,
    // the weight of each run of fitting draws: run n comes after the n-th group of draws that do not fit.
    static constexpr unsigned kParts = 16u, kRuns = 16u;
    struct Part {
        std::uint32_t weight[kRuns]{};
        unsigned run{};
        bool in_misfits{};
    };
    Part now[kParts]{}, before[kParts]{};
    unsigned part{};
    bool any_part{};

    // Heavy moments.
    unsigned idle{};
    bool used{};  // a layer scene was opened this frame
    std::uint64_t last_flip_us{};
};
Layer g_layer;
#if defined(D012_RENDERER_TEST)
bool g_layer_wanted = true;  // half_glow_test compares it with everything at full size
#else
constexpr bool g_layer_wanted = true;
#endif

constexpr std::uint32_t kLayerPeriodUs = 36'000u, kLayerDrawnUs = 30'000u;  // a frame slower than both is slow
// One slow frame begins a heavy moment: the next two are being drawn when it is known. It ends after kLayerIdle frames
// that opened no layer. (Ending it once frames were drawn fast again, as tests 362 and 363 did, ended it because the layer was working: it went off and on, with slow frames in between.)
constexpr unsigned kLayerIdle = 60u;
// Weights are about 64ths of the screen covered. The least worth a layer: with no scene open, and where the open
// screen scene must be split for it.
constexpr std::uint32_t kLayerScreen = 64u, kLayerWorth = 330u, kLayerWorthSplit = 600u;

// How the screen's depth lies in memory: in tiles, or in rows if only those can be read as a texture (shadow_check).
SceGxmDepthStencilSurfaceType g_depth_layout = SCE_GXM_DEPTH_STENCIL_SURFACE_TILED;

// Triangles of the renderer's own, from the frame's buffers. The state they set is forgotten.
bool own_triangles(State &s, const PreparedVertex *vertices, std::size_t vertex_count, const std::uint16_t *indices, std::size_t index_count,
                   SceGxmFragmentProgram *fragment, const Variant &variant, SceGxmDepthFunc function, bool write, const SceGxmTexture *texture,
                   const float *values = nullptr, const SceGxmTexture *second = nullptr) {
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u}, vertex_bytes = vertex_count * sizeof(PreparedVertex);
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u}, index_bytes = index_count * sizeof(std::uint16_t);
    if (vertex_at + vertex_bytes > kVertexBytes || index_at + index_bytes > s.uniforms_at) return false;
    std::uint8_t *const v = s.vertex_memory[s.buffer] + vertex_at;
    std::memcpy(v, vertices, vertex_bytes);
    auto *index = reinterpret_cast<std::uint16_t *>(s.index_memory[s.buffer] + index_at);
    std::memcpy(index, indices, index_bytes);
    s.vertex_used = vertex_at + vertex_bytes;
    s.index_used = index_at + index_bytes;
    if (g_bound_vertex != s.vertex_program) {
        sceGxmSetVertexProgram(s.context, s.vertex_program);
        g_bound_vertex = s.vertex_program;
    }
    sceGxmSetFragmentProgram(s.context, fragment);
    if (variant.alpha_reference != nullptr || variant.fog_color != nullptr || variant.blend != nullptr || values != nullptr) {
        void *buffer = nullptr;
        const float zeros[4] = {};
        if (sceGxmReserveFragmentDefaultUniformBuffer(s.context, &buffer) >= 0 && buffer != nullptr) {
            if (variant.alpha_reference != nullptr) sceGxmSetUniformDataF(buffer, variant.alpha_reference, 0u, 1u, zeros);
            if (variant.fog_color != nullptr) sceGxmSetUniformDataF(buffer, variant.fog_color, 0u, 3u, zeros);
            if (variant.blend != nullptr) sceGxmSetUniformDataF(buffer, variant.blend, 0u, 4u, zeros);
            if (values != nullptr) sceGxmSetUniformDataF(buffer, variant.clut, 0u, 20u, values);  // (kShadowSource's five rows)
        }
    }
    if (texture != nullptr) sceGxmSetFragmentTexture(s.context, 0u, texture);
    if (second != nullptr) sceGxmSetFragmentTexture(s.context, 1u, second);
    sceGxmSetCullMode(s.context, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(s.context, function);
    sceGxmSetBackDepthFunc(s.context, function);
    const SceGxmDepthWriteMode mode = write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthWriteEnable(s.context, mode);
    sceGxmSetBackDepthWriteEnable(s.context, mode);
    const bool shadows = s.scene == kShadowScene || s.scene == kShapeScene;
    const unsigned w = shadows ? s.scene_w : s.scene == kLayerScene ? kLayerWidth : kWidth;
    const unsigned h = shadows ? s.scene_h : s.scene == kLayerScene ? kLayerHeight : kHeight;
    sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, 0u, 0u, w - 1u, h - 1u);
    sceGxmSetVertexStream(s.context, 0u, v);
    sceGxmDraw(s.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, static_cast<unsigned>(index_count));
    s.bound_fragment = nullptr;
    s.bound_cull = s.bound_depth_function = s.bound_depth_write = -1;
    std::fill(std::begin(s.bound_scissor), std::end(s.bound_scissor), ~0u);
    g_texture_bound = false;
    g_bound_fragment_uniforms = nullptr;
    return true;
}
bool own_quad(State &s, const PreparedVertex (&corners)[4], SceGxmFragmentProgram *fragment, const Variant &variant, SceGxmDepthFunc function,
              bool write, const SceGxmTexture *texture, const float *values = nullptr, const SceGxmTexture *second = nullptr) {
    constexpr std::uint16_t kOrder[6] = {0u, 1u, 2u, 2u, 1u, 3u};
    return own_triangles(s, corners, 4u, kOrder, 6u, fragment, variant, function, write, texture, values, second);
}

// A quad over the whole surface at one depth (as stored, 0 to 1).
bool layer_full_quad(State &s, SceGxmFragmentProgram *fragment, const Variant &variant, float depth, std::uint32_t color,
                     SceGxmDepthFunc function, bool write, const SceGxmTexture *texture) {
    const float z = depth * 2.0f - 1.0f;
    const PreparedVertex corners[4] = {{-1.0f, 1.0f, z, 1.0f, 0.0f, 0.0f, color, 0xFF000000u},
                                       {1.0f, 1.0f, z, 1.0f, 1.0f, 0.0f, color, 0xFF000000u},
                                       {-1.0f, -1.0f, z, 1.0f, 0.0f, 1.0f, color, 0xFF000000u},
                                       {1.0f, -1.0f, z, 1.0f, 1.0f, 1.0f, color, 0xFF000000u}};
    return own_quad(s, corners, fragment, variant, function, write, texture);
}

// A depth buffer's bytes as a texture: the depth's three, lowest first, then the stencil.
bool depth_texture(SceGxmTexture &texture, const void *memory, unsigned width, unsigned height, SceGxmDepthStencilSurfaceType layout) {
    const int code = layout == SCE_GXM_DEPTH_STENCIL_SURFACE_TILED
                         ? sceGxmTextureInitTiled(&texture, memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, 0u)
                         : sceGxmTextureInitLinearStrided(&texture, memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, width * 4u);
    if (code < 0) return false;
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    return true;
}

// The layer's scene has just begun: an empty layer, or the one being filled still.
void layer_begin(State &s) {
    Layer &l = g_layer;
    if (g_msaa != SCE_GXM_MULTISAMPLE_NONE) {
        SceGxmTexture depth;
        const float u = static_cast<float>(kWidth) / static_cast<float>(s.depth_width);
        const PreparedVertex corners[4] = {{-1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFF000000u},
                                           {1.0f, 1.0f, 0.0f, 1.0f, u, 0.0f, 0xFFFFFFFFu, 0xFF000000u},
                                           {-1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0xFFFFFFFFu, 0xFF000000u},
                                           {1.0f, -1.0f, 0.0f, 1.0f, u, 1.0f, 0xFFFFFFFFu, 0xFF000000u}};
        if (!depth_texture(depth, s.depth_memory, g_msaa == SCE_GXM_MULTISAMPLE_4X ? 2u * s.depth_width : s.depth_width, 2u * kHeight, g_depth_layout) ||
            !own_quad(s, corners, l.pending ? l.copy : l.copy_empty, *l.deep, SCE_GXM_DEPTH_FUNC_ALWAYS, true, &depth))
            log_once("layer", "the half-size layer could not be begun");
    } else if (!l.pending) {
        layer_full_quad(s, l.clear, *l.flat, 0.5f, 0xFF000000u, SCE_GXM_DEPTH_FUNC_ALWAYS, false, nullptr);
    }
    l.pending = l.used = true;
}

// A screen scene has just begun: the layer goes over the screen before anything else is drawn.
void layer_over_screen(State &s) {
    Layer &l = g_layer;
    if (!l.pending) return;
    l.pending = false;
    SceGxmFragmentProgram *const over = fragment_program_with(*l.picture, l.picture_key, l.over, g_msaa);
    if (over == nullptr || !layer_full_quad(s, over, *l.picture, 0.5f, 0xFFFFFFFFu, SCE_GXM_DEPTH_FUNC_ALWAYS, false, &l.color))
        log_once("layer-over", "the half-size layer could not be laid down");
}

// A part of the shadows' picture, in its pixels.
struct ShadowCells { float x0, y0, x1, y1; };

// The open shadow scene's quad: `cells` from the depth in `texture`, whose picture is `width` x `height` screen pixels.
bool shadow_shade(State &s, const ShadowCells &cells, const SceGxmTexture &texture, float width, float height, const float (&rows)[20]) {
    PreparedVertex corners[4];
    for (unsigned i = 0; i < 4u; ++i) {
        const float x = (i & 1u) != 0u ? cells.x1 : cells.x0, y = (i & 2u) != 0u ? cells.y1 : cells.y0;
        // (A quarter of a pixel off its middle, so that its read falls inside a pixel.)
        corners[i] = {2.0f * x / kShadowSize - 1.0f, 1.0f - 2.0f * y / kShadowSize, 0.5f, 1.0f, (kShadowPixel * x - 0.25f) / width,
                      (kShadowPixel * y - 0.25f) / height, 0xFFFFFFFFu, 0xFF000000u};
    }
    return own_quad(s, corners, g_shadow_picture.shade_program, *g_shadow_picture.shade, SCE_GXM_DEPTH_FUNC_ALWAYS, false, &texture, rows,
                    &g_shadow_picture.shapes);
}

// A rectangle of one grey in an open scene of the shadows', in the pixels of its surface.
bool shadow_flat(State &s, float x0, float y0, float x1, float y1, float size, std::uint32_t color) {
    PreparedVertex corners[4];
    for (unsigned i = 0; i < 4u; ++i)
        corners[i] = {2.0f * ((i & 1u) != 0u ? x1 : x0) / size - 1.0f, 1.0f - 2.0f * ((i & 2u) != 0u ? y1 : y0) / size, 0.5f, 1.0f, 0.0f, 0.0f, color, 0xFF000000u};
    return own_quad(s, corners, g_layer.flat_program, *g_layer.flat, SCE_GXM_DEPTH_FUNC_ALWAYS, false, nullptr);
}

// A screen scene has just begun: the shadows come off the screen, but for the fighters.
void shadow_over_screen(State &s) {
    ShadowPicture &p = g_shadow_picture;
    if (!p.waiting || g_layer.only) return;
    p.waiting = false;
    SceGxmBlendInfo off{};
    off.colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
    off.colorFunc = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
    off.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    off.colorSrc = off.colorDst = off.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    off.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
    constexpr std::uint32_t kKey = 0x10001u;  // the texture by the vertex colour
    SceGxmFragmentProgram *const program = fragment_program_with(*p.over, kKey, off, g_msaa);
    if (program == nullptr) return;
    const ShadowCells cells{p.x0, p.y0, std::min(p.x1, static_cast<float>(kWidth / kShadowPixel)), std::min(p.y1, static_cast<float>(kHeight / kShadowPixel))};
    PreparedVertex corners[4];
    for (unsigned i = 0; i < 4u; ++i) {
        const float x = (i & 1u) != 0u ? cells.x1 : cells.x0, y = (i & 2u) != 0u ? cells.y1 : cells.y0;
        corners[i] = {2.0f * kShadowPixel * x / kWidth - 1.0f, 1.0f - 2.0f * kShadowPixel * y / kHeight, 0.5f, 1.0f, x / kShadowSize, y / kShadowSize,
                      0xFF000000u | p.strength, 0xFF000000u};
    }
    StencilPlan ground;
    ground.on = true;
    ground.function = 2u;
    ground.compare = kShadowFighter;
    set_stencil(s, ground);
    if (!own_quad(s, corners, program, *p.over, SCE_GXM_DEPTH_FUNC_ALWAYS, false, &p.picture)) log_once("shadows-over", "the shadows could not be laid down");
    set_stencil(s, StencilPlan{});
}

// ---- Frames ---------------------------------------------------------------------

// The off-screen targets' sizes. A scene draws on the smallest that holds what it draws.
constexpr unsigned kTargetSizes[6][2] = {{128u, 128u}, {256u, 256u}, {512u, 288u}, {512u, 512u}, {kStride, kHeight}, {kStride, kSurfaceRows}};
struct BufferTarget {
    SceGxmRenderTarget *target{};
    unsigned w{}, h{};
};
BufferTarget buffer_target(const State &s, unsigned reach_x, unsigned reach_y, unsigned size) {
    BufferTarget last;
    for (unsigned i = 0; i < 6u; ++i) {
        const unsigned w = kTargetSizes[i][0], h = kTargetSizes[i][1];
        if (w > size || h > size || s.offscreen_targets[i] == nullptr) continue;
        last = {s.offscreen_targets[i], w, h};
        if (reach_x <= w && reach_y <= h) break;
    }
    return last;
}

// A scene given to GXM. The draws' scenes go through begin_scene, which keeps their batches.
void begin_gxm_scene(State &s, int which) {
    if (which == -1) {
        // Only the layer laid down: no depth, and the stored one stays as it is.
        const bool load = g_screen.load_depth && !g_layer.only, store = g_screen.store_depth && !g_layer.only;
        if (store) g_screen.depth_in_memory = true;
        sceGxmDepthStencilSurfaceSetForceLoadMode(&s.depth_surface, load ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED
                                                                        : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        sceGxmDepthStencilSurfaceSetForceStoreMode(&s.depth_surface, store ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED
                                                                          : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
        sceGxmBeginScene(s.context, 0u, s.target, nullptr, nullptr, s.display_sync[s.back], &s.display_surface[s.back],
                         g_layer.only || g_screen.no_depth ? nullptr : &s.depth_surface);
    } else if (which == kLayerScene) {
        s.scene_w = kLayerWidth;
        s.scene_h = kLayerHeight;
        const bool sampled = g_msaa != SCE_GXM_MULTISAMPLE_NONE;
        sceGxmBeginScene(s.context, 0u, sampled ? g_layer.plain_target : g_layer.target, nullptr, nullptr, nullptr,
                         sampled ? &g_layer.plain_surface : &g_layer.surface, sampled ? &s.offscreen_depth[0] : &g_layer.view);
    } else if (which == kShadowScene || which == kShapeScene) {
        ShadowPicture &p = g_shadow_picture;
        const bool shapes = which == kShapeScene;
        const unsigned reach = shapes ? p.across * kShapeSize : kWidth / kShadowPixel;
        const BufferTarget fit = buffer_target(s, reach, reach, shapes ? kShapesSize : kShadowSize);
        s.scene_w = fit.w;
        s.scene_h = fit.h;
        sceGxmBeginScene(s.context, 0u, fit.target, nullptr, nullptr, nullptr, shapes ? &p.shapes_surface : &p.surface, shapes ? nullptr : p.depth);
    } else {
        SceGxmRenderTarget *target = s.feedback_target;
        if (which == -3) {
            s.scene_w = s.scene_h = 0u;
        } else {
            const State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
            const BufferTarget fit = buffer_target(s, g_buffer.reach_x, g_buffer.reach_y, o.size);
            target = fit.target;
            s.scene_w = fit.w;
            s.scene_h = fit.h;
        }
        sceGxmBeginScene(s.context, 0u, target, nullptr, nullptr, nullptr,
                         which == -3 ? &s.feedback_surface : &s.offscreens[which].surface,
                         which == -3 ? nullptr : &s.offscreen_depth[s.offscreens[which].size == kStride ? 1u : 0u]);
    }
    s.scene = which;
    s.in_scene = true;
    ++s.frame_scenes;
    sceGxmSetVertexProgram(s.context, s.vertex_program);
    g_bound_vertex = s.vertex_program;
    g_bound_vertex_uniforms = nullptr;
    g_bound_fragment_uniforms = nullptr;
    g_texture_bound = false;
    // OpenGL clip space, y up, over the whole surface: the screen's 960 x 544, or for an off-screen surface a
    // 1024 x 1024 space whose top-left corner is a 512 surface, so a pixel lands in the same place at either size.
    sceGxmSetViewportEnable(s.context, SCE_GXM_VIEWPORT_ENABLED);
    if (which == -1)
        sceGxmSetViewport(s.context, kWidth / 2.0f, kWidth / 2.0f, kHeight / 2.0f, -(kHeight / 2.0f), 0.5f, 0.5f);
    else if (which == kLayerScene)
        sceGxmSetViewport(s.context, kLayerWidth / 2.0f, kLayerWidth / 2.0f, kLayerHeight / 2.0f,
                          -(kLayerHeight / 2.0f), 0.5f, 0.5f);
    else if (which == kShadowScene || which == kShapeScene) {
        const float half = (which == kShadowScene ? kShadowSize : kShapesSize) / 2.0f;
        sceGxmSetViewport(s.context, half, half, half, -half, 0.5f, 0.5f);
    }
    else
        sceGxmSetViewport(s.context, kStride / 2.0f, kStride / 2.0f, kSurfaceRows / 2.0f, -(kSurfaceRows / 2.0f), 0.5f, 0.5f);
    sceGxmSetFrontPolygonMode(s.context, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetBackPolygonMode(s.context, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetTwoSidedEnable(s.context, SCE_GXM_TWO_SIDED_DISABLED);
    set_stencil(s, StencilPlan{});
    s.bound_fragment = nullptr;
    s.bound_cull = s.bound_depth_function = s.bound_depth_write = -1;
    std::fill(std::begin(s.bound_scissor), std::end(s.bound_scissor), ~0u);
    if (which == kLayerScene) layer_begin(s);
    else if (which == -1) {
        layer_over_screen(s);
        shadow_over_screen(s);
    }
}

// Draws go to surface `which` from here on. `at_once`: the caller calls GXM itself.
void begin_scene(State &s, int which, bool at_once = false) {
    if (which == -1) {
        s.display_drawn = true;
        ++g_screen.parts;
        if (!g_screen.open) ++s.display_scenes;
        if (g_join && !g_layer.only && !at_once) {
            if (!g_screen.open) {
                g_screen.open = true;
                g_screen.reads = 0u;
            }
            s.scene = -1;
            s.in_scene = true;
            ++s.frame_scenes;
            return;
        }
    }
    if (which >= 0) {
        g_buffer.reach_x = g_buffer.reach_y = 0u;
        s.scene = which;
        s.in_scene = true;
        ++s.frame_scenes;
        return;
    }
    if (which == -1) {
        // (At once: a picture over the whole screen, which has no use for the depth: the one in memory stays. The shadows
        // laid down before it need its stencil.)
        g_screen.load_depth = g_screen.depth_in_memory && (!at_once || g_shadow_picture.waiting);
        g_screen.store_depth = !at_once || !g_screen.depth_in_memory;
        g_screen.no_depth = !g_screen.load_depth && !g_screen.store_depth;
    }
    begin_gxm_scene(s, which);
}

struct DrawMemo {
    bool valid{};
    std::uint64_t version{};
    std::uint32_t raw_stride{};
    GpuKey gpu;
    bool premultiplied{};
    BlendPlan plan;
    std::uint32_t key{};
    Variant *variant{};
    SceGxmFragmentProgram *fragment{};
    GpuVariant *gpu_variant{};
    SceGxmVertexProgram *vertex_program{};
    Texture *texture{};
    SceGxmMultisampleMode samples{};
};
DrawMemo g_memo;

// What a draw's state comes to, as emit_draw takes it.
struct Emit {
    int want{-1};  // the surface: -1 the screen's, else an off-screen one
    bool raw{};    // the GPU does the vertices
    GpuKey gpu;
    Variant *variant{};
    SceGxmFragmentProgram *fragment{};
    std::uint32_t key{};  // the variant's
    GpuVariant *gpu_variant{};
    SceGxmVertexProgram *vertex_program{};
    Texture *texture{};
    int cull{}, function{}, write{};
    std::uint32_t scissor[4]{};
    float fragment_uniforms[8]{};
    std::uint32_t sampler{};
    // A drawn buffer read as the draw's texture.
    bool noted_read{};
    std::uint32_t read_base{};
    std::uint32_t reads{};  // as ScreenList::reads
    // Into an unshown buffer.
    bool unshown{};
    std::uint32_t target{};
    State::Area writes;  // what it can write there
    // It draws over all of a rectangle (cover_of): the buffer is whole after it, or holds `valid`.
    bool makes_whole{}, extends{};
    State::Area valid;
};

// The last full draw's, for the draws after it with the same state.
struct RepeatState {
    bool valid{};
    std::uint32_t stride{};
    Emit e;
};
RepeatState g_repeat;
// Moves on each time a full draw keeps its state in g_repeat.
std::uint32_t g_repeat_epoch = 0u;

// The last draw's target when it is a shown buffer: a draw to the same one in the same frame skips the
// look-ups in s.drawn and s.shown.
struct EnterMemo {
    bool valid{};
    std::uint64_t frame{};
    std::uint32_t target{}, stride{}, format{};
};
EnterMemo g_enter;

void forget_last_draw() {
    g_memo.valid = false;
    g_repeat.valid = false;
    g_enter.valid = false;
}

// A GPU-vertex draw's vertex-program uniforms.
GpuUniforms g_gpu_uniforms;

// The scene given to GXM is over.
void end_gxm_scene(State &s) {
    sceGxmEndScene(s.context, nullptr, nullptr);
    s.in_scene = false;
    s.scene = -2;
    s.scene_written = State::Area{};
    s.scene_read = State::Area{};
}

// No scene is open for draws any more; the screen's, held back, may still go on.
void leave_scene(State &s) {
    flush_batch(s);
    if (!s.in_scene) return;
    if (s.scene == -1 && g_screen.open) {
        s.in_scene = false;
        s.scene = -2;
        return;
    }
    if (s.scene >= 0) {
        if (g_buffer.commands.empty()) {  // its first draw found no room
            s.in_scene = false;
            s.scene = -2;
            s.scene_written = s.scene_read = State::Area{};
            return;
        }
        begin_gxm_scene(s, s.scene);
        --s.frame_scenes;  // counted when its first draw came
        for (Command &c : g_buffer.commands) {
            // What it draws is on the target; its scissor need not be.
            c.scissor[2] = std::min(c.scissor[2], s.scene_w - 1u);
            c.scissor[3] = std::min(c.scissor[3], s.scene_h - 1u);
            if (c.scissor[0] <= c.scissor[2] && c.scissor[1] <= c.scissor[3]) issue(s, c);
        }
        g_buffer.commands.clear();
    }
    end_gxm_scene(s);
}

// Everything drawn so far is with the GPU, the screen's scene held back included.
// Leaves out of the screen's list what nothing can see: a batch that writes no colour, and depth that is cleared before
// anything looks at it (or, in the frame's last scene, that nothing looks at). Then what the scene does with the depth
// in memory: stored if it changes and a scene may follow, loaded if a batch looks at it, or some of it stays as it was in what is
// stored, before the whole of it is cleared. With 4x multisampling each of the two takes the GPU over 2 ms.
void settle_depth(ScreenList &list, bool last) {
    const auto looks = [](const Command &c) {
        return c.depth_function != SCE_GXM_DEPTH_FUNC_ALWAYS || (c.stencil.on && c.stencil.function != SCE_GXM_STENCIL_FUNC_ALWAYS);
    };
    const auto clears = [&](const Command &c) { return c.clears_depth && c.depth_write != 0 && !looks(c); };
    std::vector<Command> &all = list.commands;
    bool unseen = last;
    std::size_t kept = all.size();
    for (std::size_t i = all.size(); i-- != 0u;) {
        const Command &c = all[i];
        const bool leave_out = c.dark && (unseen || c.depth_write == 0);
        if (!leave_out) {
            if (looks(c)) unseen = false;
            if (clears(c)) unseen = true;
            if (--kept != i) all[kept] = c;
        }
    }
    all.erase(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(kept));
    bool writes = false, looked = false, cleared = false;
    for (const Command &c : all) {
        if (!cleared && looks(c)) looked = true;
        if (!looked && clears(c)) cleared = true;
        writes = writes || c.depth_write != 0 || c.stencil.on;
    }
    list.store_depth = !last && (writes || !list.depth_in_memory);
    list.load_depth = list.depth_in_memory && (looked || (list.store_depth && !cleared));
    list.no_depth = !last && !list.store_depth && !list.load_depth;
}

// ---- The fighters' shadows: their shapes and the picture (see Shadows) --------------

// The part of the shadows' picture that a column of the game's world takes, from `low` to `high`. False when none of it is on the
// screen.
struct ShadowColumn { float x0, z0, x1, z1, low, high; };
bool shadow_cells(const ShadowColumn &c, ShadowCells &cells) {
    const float *const m = g_shadow_spots.clip;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    unsigned behind = 0u;
    for (unsigned i = 0; i < 8u; ++i) {
        const float p[3] = {(i & 1u) != 0u ? c.x1 : c.x0, (i & 2u) != 0u ? c.high : c.low, (i & 4u) != 0u ? c.z1 : c.z0};
        const auto row = [&](unsigned k) { return m[k] * p[0] + m[k + 1u] * p[1] + m[k + 2u] * p[2] + m[k + 3u]; };
        const float w = row(12u);
        if (!(w > 1e-3f)) {
            ++behind;
            continue;
        }
        x0 = std::min(x0, row(0u) / w), x1 = std::max(x1, row(0u) / w), y0 = std::min(y0, row(4u) / w), y1 = std::max(y1, row(4u) / w);
    }
    if (behind == 8u) return false;
    if (behind != 0u) x0 = y0 = -1.0f, x1 = y1 = 1.0f;
    if (x0 >= 1.0f || x1 <= -1.0f || y0 >= 1.0f || y1 <= -1.0f) return false;
    constexpr float kAcross = kWidth / kShadowPixel, kDown = kHeight / kShadowPixel;
    // (One more at each side, also past the screen's edge, for the filter there.)
    cells = {std::max(std::floor((x0 + 1.0f) * 0.5f * kAcross) - 1.0f, 0.0f), std::max(std::floor((1.0f - y1) * 0.5f * kDown) - 1.0f, 0.0f),
             std::min(std::ceil((x1 + 1.0f) * 0.5f * kAcross) + 1.0f, kAcross + 1.0f), std::min(std::ceil((1.0f - y0) * 0.5f * kDown) + 1.0f, kDown + 1.0f)};
    return true;
}

// Which parts of a model its shadow is made of, once all its draws have been looked at: those found in several draws for the same bone
// are one (their matrices are the same), the biggest are kept.
void choose_parts(ShadowModel &model, std::uint64_t frame) {
    struct Group {
        const float *matrix;
        float best[kPartPoints];
        std::uint16_t draw[kPartPoints];
        const PartPoint *point[kPartPoints];
        float size;
    };
    static std::vector<Group> groups;
    groups.clear();
    for (std::size_t d = 0; d < model.draws.size(); ++d) {
        const ModelDraw &draw = model.draws[d];
        if (draw.seen != frame) continue;  // (not drawn this frame)
        for (const PartFound &found : draw.found) {
            const float *const matrix = draw.matrices.data() + found.bone * 12u;
            auto group = std::find_if(groups.begin(), groups.end(), [&](const Group &g) { return std::memcmp(g.matrix, matrix, 48u) == 0; });
            if (group == groups.end()) {
                group = groups.insert(groups.end(), Group{});
                group->matrix = matrix;
                std::fill(std::begin(group->best), std::end(group->best), -1e30f);
            }
            for (unsigned k = 0; k < kPartPoints; ++k)
                if (found.best[k] > group->best[k])
                    group->best[k] = found.best[k], group->draw[k] = static_cast<std::uint16_t>(d), group->point[k] = &found.points[k];
        }
    }
    for (Group &group : groups) {
        float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
        for (unsigned k = 0; k < kPartPoints; ++k) {
            const PartPoint &point = *group.point[k];
            const float *const matrices = model.draws[group.draw[k]].matrices.data();
            for (unsigned axis = 0; axis < 3u; ++axis) {
                float v = 0.0f;
                for (unsigned i = 0; i < point.bones; ++i) {
                    const float *const m = matrices + point.bone[i] * 12u + axis;
                    v += point.weight[i] * (m[0] * point.at[0] + m[3] * point.at[1] + m[6] * point.at[2] + m[9]);
                }
                low[axis] = std::min(low[axis], v), high[axis] = std::max(high[axis], v);
            }
        }
        float sides[3] = {high[0] - low[0], high[1] - low[1], high[2] - low[2]};
        std::sort(sides, sides + 3);
        group.size = sides[1] * sides[2];
    }
    std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) { return a.size > b.size; });
    // Each draw's points in a row, a vertex once for a part.
    model.parts = 0u;
    while (model.parts < std::min<std::size_t>(groups.size(), kPartsMost) && groups[model.parts].size >= kPartLeast) ++model.parts;
    model.points.clear();
    for (std::size_t d = 0; d < model.draws.size(); ++d) {
        ShadowModel::Known &known = model.known[d];
        known.from = static_cast<std::uint16_t>(model.points.size());
        known.used = 0u;
        for (unsigned part = 0; part < model.parts; ++part) {
            const std::size_t first = model.points.size();
            for (unsigned k = 0; k < kPartPoints; ++k) {
                if (groups[part].draw[k] != d) continue;
                const PartPoint &point = *groups[part].point[k];
                if (std::any_of(model.points.begin() + static_cast<std::ptrdiff_t>(first), model.points.end(), [&](const PartPoint &p) { return p.vertex == point.vertex; })) continue;
                model.points.push_back(point);
                model.points.back().part = static_cast<std::uint8_t>(part);
                for (unsigned i = 0; i < point.bones; ++i) known.used |= static_cast<std::uint8_t>(1u << point.bone[i]);
            }
        }
        known.to = static_cast<std::uint16_t>(model.points.size());
    }
    model.draws = {};
    model.chosen = true;
    model.made = frame;
}

// One dark area of a shadow, convex, from above.
struct ShadowOutline {
    float middle[2], rim[kPiecePoints][2];
    unsigned count;
    float level;
};
// A shadow's shape this frame: whose, and the part of the world it shows, x to the right and z down.
struct ShadowUse {
    const ShadowSpot *spot;
    std::size_t first, count;  // its outlines
    float reach;               // from its middle to its edges
    float high;
    ShadowCells cells;
};

// The outline of a model's part: the corners of what its points span.
bool part_outline(const std::array<float, 2> (&points)[kPartPoints], unsigned got, float level, ShadowOutline &to) {
    std::array<float, 2> sorted[kPartPoints];
    unsigned n = 0u;
    for (unsigned k = 0; k < got; ++k) {
        const std::array<float, 2> point = points[k];
        unsigned at = n++;
        for (; at > 0u && (point[0] < sorted[at - 1u][0] || (point[0] == sorted[at - 1u][0] && point[1] < sorted[at - 1u][1])); --at) sorted[at] = sorted[at - 1u];
        sorted[at] = point;
    }
    if (n < 2u) return false;
    const auto turn = [](const float *a, const float *b, const std::array<float, 2> &c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); };
    unsigned m = 0u;
    const auto add = [&](const std::array<float, 2> &point, unsigned least) {
        while (m >= least + 2u && turn(to.rim[m - 2u], to.rim[m - 1u], point) <= 1e-6f) --m;
        to.rim[m][0] = point[0], to.rim[m][1] = point[1];
        ++m;
    };
    for (unsigned i = 0; i < n; ++i) add(sorted[i], 0u);
    const unsigned lower = m - 1u;
    for (unsigned i = n - 1u; i-- > 0u;) add(sorted[i], lower);
    --m;  // (the first again)
    if (m < 3u) {  // seen from its edge: a thin strip
        const float x = sorted[n - 1u][0] - sorted[0][0], z = sorted[n - 1u][1] - sorted[0][1], far = std::hypot(x, z);
        if (far < 0.02f) return false;
        const float nx = -z / far * 0.01f, nz = x / far * 0.01f;
        const float strip[4][2] = {{sorted[0][0] - nx, sorted[0][1] - nz}, {sorted[n - 1u][0] - nx, sorted[n - 1u][1] - nz},
                                   {sorted[n - 1u][0] + nx, sorted[n - 1u][1] + nz}, {sorted[0][0] + nx, sorted[0][1] + nz}};
        std::memcpy(to.rim, strip, sizeof strip);
        m = 4u;
    }
    to.count = m;
    to.level = level;
    to.middle[0] = to.middle[1] = 0.0f;
    for (unsigned i = 0; i < m; ++i) to.middle[0] += to.rim[i][0] / static_cast<float>(m), to.middle[1] += to.rim[i][1] / static_cast<float>(m);
    return true;
}

// Where a shadow can fall on the screen, and its outlines, added to `outlines`: false when nowhere.
bool shadow_use(const ShadowSpot &spot, int number, std::vector<ShadowOutline> &outlines, ShadowUse &use) {
    const std::size_t first = outlines.size();
    float darkest = 0.0f;
    for (unsigned i = 0; i < spot.count; ++i) darkest = std::max(darkest, spot.pieces[i].level);
    ShadowOutline outline;
    for (const ShadowBody &body : g_shadow_spots.bodies) {
        if (body.spot != number || body.model == nullptr || !body.model->chosen || body.model->partly) continue;
        for (unsigned part = 0; part < body.model->parts; ++part)
            if (part_outline(body.points[part], body.got[part], darkest, outline)) outlines.push_back(outline);
    }
    if (outlines.size() == first)
        for (unsigned i = 0; i < spot.count; ++i) {  // the game's pieces: a middle, then the rim round to its first point again
            const ShadowSpot::Piece &piece = spot.pieces[i];
            if (piece.count < 5u) continue;
            std::copy_n(piece.points[0], 2, outline.middle);
            outline.count = piece.count - 2u;
            std::memcpy(outline.rim, piece.points[1], outline.count * sizeof outline.rim[0]);
            outline.level = piece.level;
            outlines.push_back(outline);
        }
    float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
    for (std::size_t i = first; i < outlines.size(); ++i)
        for (unsigned k = 0; k < outlines[i].count; ++k) {
            const float *const point = outlines[i].rim[k];
            x0 = std::min(x0, point[0]), x1 = std::max(x1, point[0]), z0 = std::min(z0, point[1]), z1 = std::max(z1, point[1]);
        }
    if (!(x1 >= x0)) return false;
    x0 -= kShapeSoft, z0 -= kShapeSoft, x1 += kShapeSoft, z1 += kShapeSoft;
    const float most = std::max({spot.x - x0, x1 - spot.x, spot.z - z0, z1 - spot.z});
    // A fighter's not much above its feet: the body itself would be in it, and a dark line around it.
    use = {&spot, first, outlines.size() - first, std::clamp(most / kShapeInside, kShapeReach, kShapeReachMost),
           spot.rings ? spot.high : std::min(spot.high, spot.y + kShadowAboveFeet), {}};
    const float edge = kShapeInside * use.reach;
    x0 = std::max(x0, spot.x - edge), x1 = std::min(x1, spot.x + edge), z0 = std::max(z0, spot.z - edge), z1 = std::min(z1, spot.z + edge);
    return shadow_cells({x0, z0, x1, z1, spot.low, use.high}, use.cells);
}

// The frame's shapes, each in its cell, white on black: each outline as dark as it is up to its rim, from there to nothing a little
// outside. Where they lie over each other the darker one counts.
bool shadow_shapes(State &s, const std::vector<ShadowUse> &uses, const std::vector<ShadowOutline> &outlines) {
    ShadowPicture &p = g_shadow_picture;
    static std::vector<PreparedVertex> vertices;
    static std::vector<std::uint16_t> indices;
    vertices.clear();
    indices.clear();
    p.across = uses.size() <= 4u ? 2u : 4u;
    for (std::size_t i = 0; i < uses.size(); ++i) {
        const ShadowUse &use = uses[i];
        const float left = static_cast<float>((i % p.across) * kShapeSize), top = static_cast<float>((i / p.across) * kShapeSize);
        const float by = 1.0f / use.reach, to = 2.0f / kShapesSize, half = kShapeSize / 2.0f;
        for (std::size_t n = use.first; n < use.first + use.count; ++n) {
            const ShadowOutline &o = outlines[n];
            const std::uint32_t dark = 0xFF000000u | static_cast<std::uint32_t>(std::clamp(o.level, 0.0f, 1.0f) * 255.0f + 0.5f) * 0x010101u;
            const auto put = [&](float x, float z, std::uint32_t color) {
                const float u = std::clamp((x - use.spot->x) * by, -kShapeInside, kShapeInside), v = std::clamp((z - use.spot->z) * by, -kShapeInside, kShapeInside);
                vertices.push_back({(left + (u + 1.0f) * half) * to - 1.0f, 1.0f - (top + (v + 1.0f) * half) * to, 0.5f, 1.0f, 0.0f, 0.0f, color, 0xFF000000u});
            };
            // The sides' directions outward.
            float side[kPiecePoints][2], area = 0.0f;
            for (unsigned k = 0; k < o.count; ++k) {
                const float *const a = o.rim[k], *const b = o.rim[k + 1u == o.count ? 0u : k + 1u];
                const float x = b[0] - a[0], z = b[1] - a[1], one = 1.0f / std::sqrt(std::max(x * x + z * z, 1e-12f));
                side[k][0] = z * one, side[k][1] = -x * one;
                area += (a[0] - o.middle[0]) * (b[1] - o.middle[1]) - (b[0] - o.middle[0]) * (a[1] - o.middle[1]);
            }
            const float out = area < 0.0f ? -kShapeSoft : kShapeSoft;
            const auto first = static_cast<std::uint16_t>(vertices.size());
            put(o.middle[0], o.middle[1], dark);
            for (unsigned k = 0; k < o.count; ++k) {
                const float *const a = o.rim[k], *const one = side[k == 0u ? o.count - 1u : k - 1u], *const two = side[k];
                const float bx = one[0] + two[0], bz = one[1] + two[1];  // between the two sides at this corner; a sharp one is rounded
                const float far = out * std::min(2.0f / std::max(bx * bx + bz * bz, 1e-3f), 1.1f / std::sqrt(std::max(bx * bx + bz * bz, 1e-3f)));
                put(a[0], a[1], dark);
                put(a[0] + bx * far, a[1] + bz * far, 0xFF000000u);
                const auto at = static_cast<std::uint16_t>(first + 1u + 2u * k), next = static_cast<std::uint16_t>(first + 1u + 2u * (k + 1u == o.count ? 0u : k + 1u));
                const auto at_out = static_cast<std::uint16_t>(at + 1u), next_out = static_cast<std::uint16_t>(next + 1u);
                indices.insert(indices.end(), {first, at, next, at, at_out, next, next, at_out, next_out});
            }
        }
    }
    begin_gxm_scene(s, kShapeScene);
    const float used = static_cast<float>(p.across * kShapeSize);
    const bool drawn = shadow_flat(s, 0.0f, 0.0f, used, used, kShapesSize, 0xFF000000u) &&
                       (indices.empty() || own_triangles(s, vertices.data(), vertices.size(), indices.data(), indices.size(), p.shape_program, *g_layer.flat,
                                                         SCE_GXM_DEPTH_FUNC_ALWAYS, false, nullptr));
    end_gxm_scene(s);
    return drawn;
}

// Where a shape lies among them, as kShadowSource takes it.
void shadow_place(std::size_t number, float (&rows)[20]) {
    rows[16] = rows[17] = static_cast<float>(kShapeSize) / kShapesSize;
    rows[18] = static_cast<float>(number % g_shadow_picture.across) * rows[16];
    rows[19] = static_cast<float>(number / g_shadow_picture.across) * rows[16];
}

// What `rows` (a matrix by rows) undoes; false when nothing does.
bool invert_rows(const float (&rows)[16], double (&out)[16]) {
    double a[4][8]{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) a[r][c] = rows[r * 4 + c];
        a[r][4 + r] = 1.0;
    }
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[best][c])) best = r;
        if (std::fabs(a[best][c]) < 1e-12) return false;
        std::swap_ranges(a[c], a[c] + 8, a[best]);
        const double by = 1.0 / a[c][c];
        for (double &v : a[c]) v *= by;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double off = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= off * a[c][k];
        }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[r * 4 + c] = a[r][4 + c];
    return true;
}

// The shadows' picture, once the screen's scene has ended and its depth is stored.
void shadow_picture(State &s) {
    ShadowPicture &p = g_shadow_picture;
    ShadowSpots &b = g_shadow_spots;
    p.due = false;
    if (!p.made || !g_screen.depth_in_memory) return;
    static std::vector<ShadowUse> uses;
    uses.clear();
    double back[16];  // from the screen to the game's world
    SceGxmTexture depth;
    if (b.spots.empty() || !invert_rows(b.clip, back) ||
        !depth_texture(depth, s.depth_memory, g_msaa == SCE_GXM_MULTISAMPLE_4X ? 2u * s.depth_width : s.depth_width,
                       g_msaa == SCE_GXM_MULTISAMPLE_NONE ? kHeight : 2u * kHeight, g_depth_layout))
        return;
    ShadowCells all{1e9f, 1e9f, -1e9f, -1e9f};
    static std::vector<ShadowOutline> outlines;
    outlines.clear();
    for (ShadowBody &body : b.bodies)
        if (body.chooses && !body.model->chosen && !body.model->partly) choose_parts(*body.model, s.frame);
    for (std::size_t i = 0; i < b.spots.size(); ++i) {
        ShadowUse use;
        if (!shadow_use(b.spots[i], static_cast<int>(i), outlines, use)) continue;
        all = {std::min(all.x0, use.cells.x0), std::min(all.y0, use.cells.y0), std::max(all.x1, use.cells.x1), std::max(all.y1, use.cells.y1)};
        uses.push_back(use);
    }
    if (uses.empty() || !shadow_shapes(s, uses, outlines)) return;
    p.x0 = all.x0, p.y0 = all.y0, p.x1 = all.x1, p.y1 = all.y1;
    // The rows from the depth buffer's coordinates and depth to the world: the screen's x, y and z are 2u - 1, 1 - 2v and 2d - 1.
    const double wide = 2.0 * s.depth_width / kWidth;
    double world[4][4];
    for (int r = 0; r < 4; ++r) {
        const double *const m = back + r * 4;
        world[r][0] = m[0] * wide, world[r][1] = -2.0 * m[1], world[r][2] = 2.0 * m[2], world[r][3] = -m[0] + m[1] - m[2] + m[3];
    }
    begin_gxm_scene(s, kShadowScene);
    bool drawn = shadow_flat(s, std::max(all.x0 - 1.0f, 0.0f), std::max(all.y0 - 1.0f, 0.0f), all.x1 + 1.0f, all.y1 + 1.0f, kShadowSize, 0xFF000000u);
    for (std::size_t i = 0; i < uses.size(); ++i) {
        const ShadowUse &use = uses[i];
        float rows[20];
        const double wide_by = 1.0 / (2.0 * use.reach), high_by = 1.0 / std::max(use.high - use.spot->low, 0.01f);
        for (int c = 0; c < 4; ++c) {
            rows[c] = static_cast<float>(world[0][c] * wide_by + (0.5 - use.spot->x * wide_by) * world[3][c]);
            rows[4 + c] = static_cast<float>(world[2][c] * wide_by + (0.5 - use.spot->z * wide_by) * world[3][c]);
            rows[8 + c] = static_cast<float>((world[1][c] - use.spot->low * world[3][c]) * high_by);
            rows[12 + c] = static_cast<float>(world[3][c]);
        }
        shadow_place(i, rows);
        drawn = shadow_shade(s, use.cells, depth, static_cast<float>(s.depth_width), static_cast<float>(kHeight), rows) && drawn;
    }
    end_gxm_scene(s);
    p.waiting = drawn;
}

// `last`: the flip's; no scene of this frame looks at the depth after it.
void end_scene(State &s, bool last = false) {
    leave_scene(s);
    if (!g_screen.open) {
        if (g_shadow_picture.due) shadow_picture(s);
        return;
    }
    if (g_join) {
        settle_depth(g_screen, last && !g_shadow_picture.due);  // (the shadows' picture is made from it)
    } else {
        g_screen.load_depth = g_screen.depth_in_memory;
        g_screen.store_depth = true;
        g_screen.no_depth = false;
    }
    if (g_shadow_picture.waiting && g_screen.depth_in_memory) g_screen.load_depth = true, g_screen.no_depth = false;
    begin_gxm_scene(s, -1);
    g_screen.open = false;
    for (const Command &c : g_screen.commands) issue(s, c);
    g_screen.commands.clear();
    end_gxm_scene(s);
    if (g_shadow_picture.due) shadow_picture(s);
}

// Before a draw to `want`: another surface's scene is left. A screen draw goes on into the layer's (or ends it:
// layer_route). An off-screen buffer that the screen's held batches read keeps what they are to read: they go first.
void go_to(State &s, int want) {
    if (want >= 0 && g_screen.open && ((g_screen.reads >> want) & 1u) != 0u) {
        end_scene(s);
        return;
    }
    if (s.in_scene && s.scene != want && !(want == -1 && s.scene == kLayerScene)) leave_scene(s);
}

// The layer on the screen, now: before anything reads the screen, and at the flip (`last`). No scene is open after it.
void layer_settle(State &s, bool last = false) {
    if (s.in_scene && s.scene == kLayerScene) end_scene(s);
    if (!g_layer.pending) return;
    end_scene(s, last);
    if (!g_layer.pending) return;  // the held screen scene has laid it down
    g_layer.only = true;
    begin_scene(s, -1);
    g_layer.only = false;
    end_scene(s);
}

constexpr unsigned kOffscreens = 6u;
constexpr std::uint64_t kOffscreenFrames = 60u;  // frames a buffer counts as drawn after the last draw into it

std::uint32_t bytes_per_pixel(std::uint32_t format) { return format == 3u ? 4u : 2u; }

// A buffer drawn into after this many frames without, or seen for the first time, is drawn for this many
// frames whether or not anything reads it yet.
constexpr std::uint64_t kTrialFrames = 30u;

State::Unshown &unshown_entry(State &s, std::uint32_t base) {
    for (State::Unshown &u : s.unshown)
        if (u.base == base) return u;
    if (s.unshown.size() >= 16u) {
        const auto oldest = std::min_element(s.unshown.begin(), s.unshown.end(),
                                             [](const State::Unshown &a, const State::Unshown &b) { return a.last < b.last; });
        s.unshown.erase(oldest);
    }
    State::Unshown u;
    u.base = base;
    u.first = u.last = s.frame;
    s.unshown.push_back(u);
    return s.unshown.back();
}

// Whether a draw into the unshown buffer at `base` goes to the GPU: during its trial, or while something reads the
// buffer. A buffer of a few draws (the screen in 256 x 128, once a frame for the effects that bend it) is read lately or
// it is left out; should something read it after all, late_picture draws it then. One of many draws goes on for
// kOffscreenFrames.
constexpr unsigned kFewDraws = 4u;
#if defined(D012_RENDERER_TEST)
std::uint64_t kReadLately = 3u;
#else
constexpr std::uint64_t kReadLately = 3u;  // frames
#endif
bool unshown_wanted(State &s, const DrawCall &call, std::uint32_t base) {
    State::Unshown &u = unshown_entry(s, base);
    if (s.frame - u.last > kOffscreenFrames) u.first = s.frame;
    if (u.last != s.frame) {
        u.draws_before = u.draws_now;
        u.draws_now = 0u;
        u.left.clear();
    }
    u.last = s.frame;
    u.stride = call.target.color_stride;
    ++u.draws_now;
    const bool few = u.draws_before <= kFewDraws && u.draws_now <= kFewDraws && call.raw_vertices == nullptr;
    const bool trial = s.frame - u.first < kTrialFrames;
    const bool read = u.ever_read && s.frame - u.read <= (few ? kReadLately : kOffscreenFrames);
    if (trial || read) return true;
    if (few) {
        u.left.push_back(call);
        u.left_frame = s.frame;
    } else {
        u.left.clear();
    }
    return false;
}

void note_read(State &s, std::uint32_t base) {
    for (State::Unshown &u : s.unshown) {
        if (u.base != base) continue;
        u.read = s.frame;
        u.ever_read = true;
        return;
    }
}

// A draw reads the buffer at `base`, whose draws were left out this frame or the last: they are drawn now. What they
// read of the screen is the picture shown, the last frame's.
void late_picture(State &s, std::uint32_t base, const psprecomp::GuestMemory &memory) {
    for (State::Unshown &u : s.unshown) {
        if (u.base != base || u.left.empty()) continue;
        const std::vector<DrawCall> left = std::exchange(u.left, {});
        if (s.frame - u.left_frame > 1u) return;
        u.read = s.frame;  // wanted from here on
        u.ever_read = true;
        for (const DrawCall &call : left) submit_draw(call, memory);  // (may move s.unshown)
        return;
    }
}

// Surface size for a buffer `stride` PSP pixels wide: 512 up to 256, else 1024.
unsigned offscreen_size(std::uint32_t stride) { return stride != 0u && stride <= 256u ? 512u : kStride; }

// Points an off-screen surface at its memory: size x size pixels, pitch a row.
bool init_offscreen_surface(State::Offscreen &o) {
    return sceGxmColorSurfaceInit(&o.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                  SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, o.size, o.size,
                                  o.pitch, o.memory) >= 0;
}

// Video memory first, main memory when it is full.
void *offscreen_alloc(std::size_t bytes, const char *name) {
    void *memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes,
                             SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, name);
    if (memory != nullptr) return memory;
    memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes,
                       SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, name);
    if (memory != nullptr) log(std::string(name) + " is in main memory (video memory is full): slower to draw into");
    return memory;
}

// The depth buffer for off-screen scenes of `size`, made the first time.
bool offscreen_depth_for(State &s, unsigned size) {
    const unsigned i = size == kStride ? 1u : 0u;
    if (s.offscreen_depth_memory[i] != nullptr) return true;
    static_assert(kStride % SCE_GXM_TILE_SIZEX == 0u && kSurfaceRows % SCE_GXM_TILE_SIZEY == 0u &&
                  (kStride / 2u) % SCE_GXM_TILE_SIZEX == 0u);
    void *memory = offscreen_alloc(4u * size * size, "d012_offscreen_depth");
    if (memory == nullptr) return false;
    if (const int code = sceGxmDepthStencilSurfaceInit(&s.offscreen_depth[i], SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                                       SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, size, memory, nullptr);
        code < 0) {
        log("sceGxmDepthStencilSurfaceInit (off-screen " + std::to_string(size) + "): 0x" +
            hex(static_cast<std::uint32_t>(code)));
        gpu_free(memory);
        return false;
    }
    s.offscreen_depth_memory[i] = memory;
    return true;
}

// Gives surface `o` memory `pitch` x `pitch`.
bool give_offscreen_memory(State &s, State::Offscreen &o, unsigned pitch) {
    const std::size_t bytes = std::size_t{4u} * pitch * pitch;
    void *memory = offscreen_alloc(bytes, "d012_offscreen");
    if (memory == nullptr) return false;
    std::memset(memory, 0, bytes);
    if (o.memory != nullptr) {
        end_scene(s);  // submits the batch, which may read the old memory
        sceGxmFinish(s.context);
        for (unsigned row = 0; row < o.pitch; ++row)
            std::memcpy(static_cast<std::uint8_t *>(memory) + std::size_t{row} * pitch * 4u,
                        static_cast<const std::uint8_t *>(o.memory) + std::size_t{row} * o.pitch * 4u,
                        std::size_t{o.pitch} * 4u);
        forget_last_draw();
        const auto *old = static_cast<const std::uint8_t *>(o.memory);
        const std::size_t old_bytes = std::size_t{4u} * o.pitch * o.pitch;
        std::erase_if(s.render_textures, [&](const State::RenderTexture &r) {
            const auto *at = static_cast<const std::uint8_t *>(r.data);
            return at >= old && at < old + old_bytes;
        });
        s.feedback_frame = ~std::uint64_t{0};
        gpu_free(o.memory);
    }
    o.memory = memory;
    o.pitch = pitch;
    return true;
}

// Gives off-screen surface `i` the size for `stride`, ending its scene first if it is open.
void size_offscreen(State &s, int i, std::uint32_t stride) {
    State::Offscreen &o = s.offscreens[static_cast<std::size_t>(i)];
    const unsigned size = offscreen_size(stride);
    if (o.size >= size) return;
    if (!offscreen_depth_for(s, size)) {
        log_once("offscreen-depth", "no memory for an off-screen depth buffer " + std::to_string(size) +
                                        " square: surfaces stay their size");
        return;
    }
    if (s.in_scene && s.scene == i) leave_scene(s);
    if (size > o.pitch && !give_offscreen_memory(s, o, size)) {
        log_once("offscreen-grow", "no memory to make an off-screen surface " + std::to_string(size) +
                                       " square: it stays " + std::to_string(o.size));
        return;
    }
    const unsigned was = o.size;
    o.size = size;
    if (!init_offscreen_surface(o)) {
        o.size = was;
        init_offscreen_surface(o);
        return;
    }
    static unsigned logged = 0u;
    if (logged < 8u) {
        ++logged;
        log("off-screen surface " + std::to_string(i) + " now " + std::to_string(size) + " square over memory " +
            std::to_string(o.pitch) + " a row");
    }
}

// The off-screen surface for the game's buffer at `base`, made when first drawn into; -1 when there is no
// memory.
int offscreen_for(State &s, std::uint32_t base, std::uint32_t stride, std::uint32_t format) {
    for (std::size_t i = 0; i < s.offscreens.size(); ++i) {
        State::Offscreen &o = s.offscreens[i];
        if (o.base != base) continue;
        if (stride != 0u && stride != o.stride) {
            o.stride = stride;
            size_offscreen(s, static_cast<int>(i), stride);
        }
        o.format = format;
        o.used = s.frame;
        return static_cast<int>(i);
    }
    static unsigned logged = 0u;
    if (logged < 24u) {
        ++logged;
        log("drawing into a buffer the game does not show, at 0x" + hex(base) + " (" + std::to_string(stride) +
            " pixels a row, format " + std::to_string(format) + ")");
    }
    const std::uint32_t want_stride = stride != 0u ? stride : 512u;
    const unsigned need = offscreen_size(want_stride);
    if (s.offscreens.size() < kOffscreens && offscreen_depth_for(s, need)) {
        State::Offscreen o;
        if (give_offscreen_memory(s, o, need)) {
            o.size = need;
            if (init_offscreen_surface(o)) {
                o.base = base;
                o.stride = want_stride;
                o.format = format;
                o.used = s.frame;
                s.offscreens.push_back(o);
                log("off-screen surface " + std::to_string(s.offscreens.size() - 1u) + ": " + std::to_string(o.size) +
                    " square, " + std::to_string((std::size_t{4u} * o.pitch * o.pitch) >> 10u) + " KiB");
                return static_cast<int>(s.offscreens.size() - 1u);
            }
            gpu_free(o.memory);
        }
    }
    if (s.offscreens.empty()) return -1;
    int oldest = -1;
    for (const bool roomy : {true, false}) {
        for (std::size_t i = 0; i < s.offscreens.size(); ++i) {
            if (static_cast<int>(i) == s.scene || (roomy && s.offscreens[i].pitch < need)) continue;
            if (oldest < 0 || s.offscreens[i].used < s.offscreens[oldest].used) oldest = static_cast<int>(i);
        }
        if (oldest >= 0) break;
    }
    if (oldest < 0) return -1;
    State::Offscreen &o = s.offscreens[oldest];
    o.base = base;
    o.reach_x = o.reach_y = 0u;  // another buffer's: its reach starts over
    o.whole = true;
    if (s.feedback_clean == oldest) s.feedback_clean = -1;
    o.stride = want_stride;
    o.format = format;
    o.used = s.frame;
    size_offscreen(s, oldest, o.stride);
    return oldest;
}

// The drawn buffer that holds video memory offset `at`: its memory, the PSP pixel of `at`, and its format.
// -1 for the screen's surfaces, 0.. for off-screen ones, -2 when none holds it.
struct Source {
    int which{-2};  // -1 the screen being drawn, -4 the picture shown, -2 none, else an off-screen buffer
    void *memory{};
    std::uint32_t x{}, y{}, stride{}, format{};
    // Pixels a row and reach: an off-screen surface's pitch, the screen's 1024; a copy of either is 1024 a row
    // with the extent of what it copied.
    unsigned pitch{kStride}, extent{kStride};
    bool open{};  // the open scene draws into it, so it cannot be read
};

Source source_for(State &s, std::uint32_t at) {
    Source found;
    const auto inside = [&](std::uint32_t base, std::uint32_t stride, std::uint32_t format) {
        if (base == ~0u || at != base) return false;
        found.x = found.y = 0u;
        found.stride = stride;
        found.format = format;
        return true;
    };
    for (std::size_t i = 0; i < s.offscreens.size(); ++i) {
        const State::Offscreen &o = s.offscreens[i];
        if (s.frame - o.used <= kOffscreenFrames && inside(o.base, o.stride, o.format)) {
            found.which = static_cast<int>(i);
            found.memory = o.memory;
            found.pitch = found.extent = o.pitch;
            found.open = s.in_scene && s.scene == static_cast<int>(i);
            return found;
        }
    }
    // The screen: this frame's picture once drawn into, else the last one shown.
    if (s.display_drawn && inside(s.display_base[s.back], s.display_stride[s.back], s.display_format[s.back])) {
        found.which = -1;
        found.memory = s.display_data[s.back];
        found.open = s.in_scene && s.scene == -1;
        return found;
    }
    if (inside(s.display_base[s.front], s.display_stride[s.front], s.display_format[s.front])) {
        found.which = -4;  // the picture shown, not the one being drawn: read as it is, without a copy
        found.memory = s.display_data[s.front];
        return found;
    }
    return found;
}

// A texture's colour and alpha as they are, for copies; null when it cannot be made.
Variant *copy_program(SceGxmFragmentProgram *&fragment) {
    static bool tried = false;
    static Variant *variant = nullptr;
    static SceGxmFragmentProgram *made = nullptr;
    if (!tried) {
        tried = true;
        static PreparedDraw copy;
        copy.textured = true;
        copy.texture_function = 3u;  // replace
        static DrawCall none;
        const BlendPlan plan = plan_blend(copy, none);
        const std::uint32_t key = variant_key(copy, plan, false);
        variant = variant_for(key);
        if (variant != nullptr && variant->usable)
            made = fragment_program_for(copy, *variant, key, plan, SCE_GXM_MULTISAMPLE_NONE);
        if (made == nullptr) log("the GPU copy's fragment program could not be made: copies go through the CPU");
    }
    fragment = made;
    return made != nullptr ? variant : nullptr;
}

// All of a surface as a texture, texel for pixel.
bool copy_texture(SceGxmTexture &texture, const void *source, unsigned pitch) {
    if (sceGxmTextureInitLinearStrided(&texture, source, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, pitch, pitch, pitch * 4u) < 0)
        return false;
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    return true;
}

// Draws parts of buffer `which` from the memory it had, as they were there.
void draw_from_before(State &s, int which, const State::Area *parts, unsigned count) {
    const State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
    if (count == 0u) return;
    go_to(s, which);
    flush_batch(s);
    SceGxmFragmentProgram *fragment = nullptr;
    Variant *const variant = copy_program(fragment);
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u};
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u};
    const std::size_t indices_to = index_at + count * 6u * sizeof(std::uint16_t);
    Command c;
    if (variant == nullptr || vertex_at + count * 4u * sizeof(PreparedVertex) > kVertexBytes || indices_to > s.uniforms_at ||
        !copy_texture(c.texture, s.feedback_memory, kStride)) {
        return;
    }
    if (!s.in_scene) begin_scene(s, which);
    c.vertex_program = s.vertex_program;
    c.fragment = fragment;
    if (variant->alpha_reference != nullptr || variant->fog_color != nullptr || variant->blend != nullptr) {
        const float zeros[8] = {};
        c.fragment_uniforms = fragment_uniforms_for(s, indices_to, *variant, zeros, nullptr);
    }
    c.textured = true;
    c.cull = SCE_GXM_CULL_NONE;
    c.depth_function = SCE_GXM_DEPTH_FUNC_ALWAYS;
    c.scissor[2] = c.scissor[3] = o.size - 1u;
    auto *const corners = reinterpret_cast<PreparedVertex *>(s.vertex_memory[s.buffer] + vertex_at);
    auto *const index = reinterpret_cast<std::uint16_t *>(s.index_memory[s.buffer] + index_at);
    for (unsigned i = 0; i < count; ++i) {
        const State::Area &a = parts[i];
        for (unsigned k = 0; k < 4u; ++k) {
            const float x = 2.0f * ((k & 1u) != 0u ? a.x1 : a.x0), y = 2.0f * ((k & 2u) != 0u ? a.y1 : a.y0);
            corners[i * 4u + k] = {2.0f * x / kStride - 1.0f, 1.0f - 2.0f * y / kSurfaceRows, 0.5f, 1.0f,
                                   x / kStride, y / kStride, 0xFFFFFFFFu, 0xFF000000u};
        }
        const std::uint16_t order[6] = {0u, 1u, 2u, 2u, 1u, 3u};
        for (unsigned k = 0; k < 6u; ++k) index[i * 6u + k] = static_cast<std::uint16_t>(i * 4u + order[k]);
        g_buffer.reach_x = std::max(g_buffer.reach_x, static_cast<unsigned>(2.0f * a.x1));
        g_buffer.reach_y = std::max(g_buffer.reach_y, static_cast<unsigned>(2.0f * a.y1));
        s.scene_written.add(a);
    }
    s.vertex_used = vertex_at + count * 4u * sizeof(PreparedVertex);
    s.index_used = indices_to;
    c.vertices = reinterpret_cast<const std::uint8_t *>(corners);
    c.indices = index;
    c.index_count = count * 6u;
    g_buffer.commands.push_back(c);
}

// Puts what buffer `which` lacks into its memory, from the memory it had: all of it, or (null: all) at least `need` and
// a few pixels around, so that a filter's reads at the edge of what it holds do not each come back for more.
void complete(State &s, int which, const State::Area *need) {
    State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
    if (o.whole) return;
    const float edge = static_cast<float>(o.size / 2u);
    State::Area to{0.0f, 0.0f, std::ceil(static_cast<float>(o.reach_x) / 2.0f), std::ceil(static_cast<float>(o.reach_y) / 2.0f)};
    if (need != nullptr) {
        State::Area part = o.valid;
        part.add(*need);
        part = {std::max(std::floor(part.x0) - 4.0f, 0.0f), std::max(std::floor(part.y0) - 4.0f, 0.0f),
                std::min(std::ceil(part.x1) + 4.0f, edge), std::min(std::ceil(part.y1) + 4.0f, edge)};
        if (part.holds(to)) need = nullptr;
        else to = part;
    }
    const State::Area v = o.valid;
    State::Area parts[4];
    unsigned count = 0u;
    const auto part = [&](float x0, float y0, float x1, float y1) {
        if (x0 < x1 && y0 < y1) parts[count++] = {x0, y0, x1, y1};
    };
    if (v.empty()) {
        part(to.x0, to.y0, to.x1, to.y1);
    } else {
        part(to.x0, to.y0, to.x1, v.y0);
        part(to.x0, v.y1, to.x1, to.y1);
        part(to.x0, std::max(v.y0, to.y0), v.x0, std::min(v.y1, to.y1));
        part(v.x1, std::max(v.y0, to.y0), to.x1, std::min(v.y1, to.y1));
    }
    if (need == nullptr) {
        o.whole = true;
    } else {
        o.valid = to;
    }
    draw_from_before(s, which, parts, count);
}

// Before the copy's memory is written: a buffer that still has a part of its picture there gets it.
void complete_all(State &s) {
    for (std::size_t i = 0; i < s.offscreens.size(); ++i) complete(s, static_cast<int>(i), nullptr);
}

// The rectangle that a 2D draw's sprites fill, whole pixels of it; empty when it is not one.
State::Area rectangle_of(const DrawCall &call) {
    const std::size_t n = call.vertices.size();
    if (!call.through || call.primitive != PrimitiveType::Sprites || !call.indices.empty() || n < 2u || n > 64u || (n & 1u) != 0u)
        return {};
    State::Area all;
    for (std::size_t i = 0; i < n; i += 2u) {
        const auto &a = call.vertices[i].position, &b = call.vertices[i + 1u].position;
        const State::Area one{std::min(a[0], b[0]), std::min(a[1], b[1]), std::max(a[0], b[0]), std::max(a[1], b[1])};
        if (i != 0u && (one.y0 != all.y0 || one.y1 != all.y1 || one.x0 != all.x1)) return {};  // side by side
        all.add(one);
    }
    all = {std::max(std::ceil(all.x0), static_cast<float>(call.viewport.scissor_x1)),
           std::max(std::ceil(all.y0), static_cast<float>(call.viewport.scissor_y1)),
           std::min(std::floor(all.x1), static_cast<float>(call.viewport.scissor_x2) + 1.0f),
           std::min(std::floor(all.y1), static_cast<float>(call.viewport.scissor_y2) + 1.0f)};
    return all.x0 < all.x1 && all.y0 < all.y1 ? all : State::Area{};
}

// The rectangle a 2D draw writes every pixel of, its colour and its alpha, whatever was there; empty when it may not.
State::Area cover_of(const DrawCall &call) {
    if (call.clear_mode ? (call.clear_flags & 3u) != 3u
                        : call.blend.enabled || call.alpha_test.enabled || (call.depth.test_enabled && call.depth.function != 1u) ||
                              call.pixel_mask_color != 0u || call.pixel_mask_alpha != 0u)
        return {};
    return rectangle_of(call);
}

// A clear of the whole screen's depth.
bool clears_screen_depth(const DrawCall &call) {
    return call.clear_mode && (call.clear_flags & 4u) != 0u && rectangle_of(call).holds({0.0f, 0.0f, kWidth / 2.0f, kHeight / 2.0f});
}

// Before a draw into a buffer that is not whole: it draws over all that is missing, or its rectangle and what is there
// make one (kept in `e` for when it is drawn), or it writes only what is there. Otherwise the buffer is completed.
void before_draw_into(State &s, int which, const State::Area &writes, const State::Area &cover, Emit &e) {
    const State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
    if (o.whole) return;
    if (!cover.empty()) {
        const State::Area &v = o.valid;
        if (cover.holds({0.0f, 0.0f, static_cast<float>(o.reach_x) / 2.0f, static_cast<float>(o.reach_y) / 2.0f})) {
            e.makes_whole = true;
            return;
        }
        const bool beside = !v.empty() && ((cover.x0 == v.x0 && cover.x1 == v.x1 && cover.y0 <= v.y1 && v.y0 <= cover.y1) ||
                                           (cover.y0 == v.y0 && cover.y1 == v.y1 && cover.x0 <= v.x1 && v.x0 <= cover.x1));
        if (v.empty() || beside || cover.holds(v)) {
            e.extends = true;
            e.valid = v;
            e.valid.add(cover);
            return;
        }
    }
    if (o.valid.holds(writes)) return;
    complete(s, which, nullptr);
}

// The copy's memory, made when first needed.
bool copy_memory(State &s) {
    if (s.feedback_memory != nullptr) return true;
    static std::uint64_t failed_at = 0u;
    static bool failed = false;
    if (failed && s.frame - failed_at < 300u) return false;
    const std::size_t bytes = 4u * kStride * kSurfaceRows;
    s.feedback_memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes,
                                  SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_feedback");
    if (s.feedback_memory == nullptr)  // (slower, but nothing is left out)
        s.feedback_memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes,
                                      SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_feedback");
    failed = s.feedback_memory == nullptr;
    failed_at = s.frame;
    if (failed) return false;
    std::memset(s.feedback_memory, 0, bytes);
    return true;
}

// A draw that covers a rectangle of the buffer it reads (the game shrinks a picture into the picture's own
// corner): the buffer goes on in the copy's memory, and what it held is the copy. Nothing is copied unless something
// needs what the draws leave out (complete). False: a copy is made instead.
#if defined(D012_RENDERER_TEST)
std::uint64_t kCopiesOver = 60u;
#else
constexpr std::uint64_t kCopiesOver = 60u;  // frames
#endif
bool swap_memory(State &s, Source &from, const State::Area &cover) {
    if (!g_join || cover.empty()) return false;
    const int which = from.which;
    if (s.offscreens[static_cast<std::size_t>(which)].pitch != kStride || !copy_memory(s)) return false;
    // Outside what was ever drawn the copy's memory must be like the buffer's. A copy of something larger leaves its
    // picture there: while such copies are made, this one is made too.
    const bool clean = s.feedback_clean == which;
    if (!clean && s.feedback_copied != 0u && s.frame - s.feedback_copied < kCopiesOver) return false;
    complete_all(s);
    if ((g_screen.reads & kReadsCopy) != 0u) end_scene(s);
    else leave_scene(s);
    State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
    std::swap(o.memory, s.feedback_memory);
    if (!init_offscreen_surface(o)) {
        std::swap(o.memory, s.feedback_memory);
        init_offscreen_surface(o);
        return false;
    }
    forget_last_draw();
    o.whole = false;
    o.valid = State::Area{};
    s.feedback_clean = which;
    if (!clean) {
        const float x = std::ceil(static_cast<float>(o.reach_x) / 2.0f), y = std::ceil(static_cast<float>(o.reach_y) / 2.0f);
        const float edge = static_cast<float>(kStride / 2u);
        State::Area beyond[2];
        unsigned count = 0u;
        if (x < edge && y > 0.0f) beyond[count++] = {x, 0.0f, edge, y};
        if (y < edge) beyond[count++] = {0.0f, y, edge, edge};
        draw_from_before(s, which, beyond, count);
    }
    s.feedback_which = which;
    s.feedback_frame = s.frame;
    s.feedback_w = s.feedback_h = kStride;
    s.feedback_dirty = State::Area{};
    from.memory = s.feedback_memory;
    from.open = false;
    log_once("rt-swap", "a draw covers a part of the buffer it reads: the buffer goes on in other memory, without a copy");
    return true;
}

// A draw that reads the buffer it draws into reads a copy, made at the first such draw of the frame.
bool gpu_copy(State &s, const void *source, unsigned source_pitch, unsigned width, unsigned height, SceGxmRenderTarget *target,
              bool of_screen, void *to) {
    SceGxmFragmentProgram *fragment = nullptr;
    Variant *const variant = copy_program(fragment);
    if (variant == nullptr) return false;
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u};
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u};
    if (vertex_at + 4u * sizeof(PreparedVertex) > kVertexBytes || index_at + 6u * sizeof(std::uint16_t) > s.uniforms_at)
        return false;
    auto *v = reinterpret_cast<PreparedVertex *>(s.vertex_memory[s.buffer] + vertex_at);
    // The part of the copy surface the source uses, texel for pixel: the screen's 960 x 544, or an off-screen
    // surface's size x size.
    const float u1 = static_cast<float>(width) / static_cast<float>(source_pitch);
    const float v1 = static_cast<float>(height) / static_cast<float>(source_pitch);
    const float x1 = 2.0f * static_cast<float>(width) / kStride - 1.0f;
    const float y1 = 1.0f - 2.0f * static_cast<float>(height) / kSurfaceRows;
    v[0] = {-1.0f, 1.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFF000000u};
    v[1] = {x1, 1.0f, 0.5f, 1.0f, u1, 0.0f, 0xFFFFFFFFu, 0xFF000000u};
    v[2] = {-1.0f, y1, 0.5f, 1.0f, 0.0f, v1, 0xFFFFFFFFu, 0xFF000000u};
    v[3] = {x1, y1, 0.5f, 1.0f, u1, v1, 0xFFFFFFFFu, 0xFF000000u};
    auto *index = reinterpret_cast<std::uint16_t *>(s.index_memory[s.buffer] + index_at);
    const std::uint16_t order[6] = {0u, 1u, 2u, 2u, 1u, 3u};
    std::memcpy(index, order, sizeof order);
    s.vertex_used = vertex_at + 4u * sizeof(PreparedVertex);
    s.index_used = index_at + 6u * sizeof(std::uint16_t);

    // The copy surface and its render target take the source's size.
    if (sceGxmColorSurfaceInit(&s.feedback_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                               SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, width, height,
                               kStride, to) < 0)
        return false;
    s.feedback_target = target;
    if (of_screen || (g_screen.reads & kReadsCopy) != 0u) end_scene(s);
    else leave_scene(s);
    begin_scene(s, -3);
    sceGxmSetFragmentProgram(s.context, fragment);
    s.bound_fragment = fragment;
    if (variant->alpha_reference != nullptr || variant->fog_color != nullptr || variant->blend != nullptr) {
        void *buffer = nullptr;
        const float zeros[8] = {};
        if (sceGxmReserveFragmentDefaultUniformBuffer(s.context, &buffer) >= 0 && buffer != nullptr) {
            if (variant->alpha_reference != nullptr) sceGxmSetUniformDataF(buffer, variant->alpha_reference, 0u, 1u, zeros);
            if (variant->fog_color != nullptr) sceGxmSetUniformDataF(buffer, variant->fog_color, 0u, 3u, zeros);
            if (variant->blend != nullptr) sceGxmSetUniformDataF(buffer, variant->blend, 0u, 4u, zeros);
        }
    }
    SceGxmTexture texture;
    if (!copy_texture(texture, source, source_pitch)) {
        leave_scene(s);
        return false;
    }
    sceGxmSetFragmentTexture(s.context, 0u, &texture);
    g_texture_bound = false;
    g_bound_fragment_uniforms = nullptr;
    sceGxmSetCullMode(s.context, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, 0u, 0u, width - 1u, height - 1u);
    sceGxmSetVertexStream(s.context, 0u, v);
    sceGxmDraw(s.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, 6u);
    leave_scene(s);
    return true;
}

bool feedback_copy(State &s, Source &from, const State::Area *read) {
    if (!copy_memory(s)) return false;
    const bool screen = from.which == -1;
    const unsigned size = screen ? 0u : s.offscreens[static_cast<std::size_t>(from.which)].size;
    // An off-screen buffer's copy covers what its draws reach, on the smallest target that holds it.
    const unsigned rx = screen ? 0u : std::min(s.offscreens[static_cast<std::size_t>(from.which)].reach_x, size);
    const unsigned ry = screen ? 0u : std::min(s.offscreens[static_cast<std::size_t>(from.which)].reach_y, size);
    const bool beyond = !screen && (rx > s.feedback_w || ry > s.feedback_h);
    const bool stale = (read != nullptr ? read->overlaps(s.feedback_dirty) : !s.feedback_dirty.empty()) || beyond;
    if (s.feedback_which != from.which || s.feedback_frame != s.frame || stale) {
        complete_all(s);
        const BufferTarget fit = screen ? BufferTarget{s.targets[0], kWidth, kHeight}
                                        : buffer_target(s, rx != 0u ? rx : size, ry != 0u ? ry : size, size);
        const unsigned width = fit.w, height = fit.h;
        if (s.feedback_clean != from.which) {
            const bool within = s.feedback_clean >= 0 && [&] {
                const State::Offscreen &o = s.offscreens[static_cast<std::size_t>(s.feedback_clean)];
                return width <= o.reach_x && height <= o.reach_y;
            }();
            if (!within) {
                s.feedback_clean = -1;
                s.feedback_copied = s.frame;
            }
        }
        const bool gpu = gpu_copy(s, from.memory, from.pitch, width, height, fit.target, screen, s.feedback_memory);
        if (!gpu) {
            end_scene(s);
            sceGxmFinish(s.context);
            if (from.pitch == kStride) {
                std::memcpy(s.feedback_memory, from.memory, std::size_t{height} * kStride * 4u);
            } else {
                for (unsigned row = 0; row < height; ++row)
                    std::memcpy(static_cast<std::uint8_t *>(s.feedback_memory) + std::size_t{row} * kStride * 4u,
                                static_cast<const std::uint8_t *>(from.memory) + std::size_t{row} * from.pitch * 4u,
                                std::size_t{width} * 4u);
            }
        }
        s.feedback_which = from.which;
        s.feedback_frame = s.frame;
        s.feedback_w = width;
        s.feedback_h = height;
        s.feedback_dirty = State::Area{};
        static unsigned logged = 0u;
        if (logged < 8u) {
            ++logged;
            log(std::string("a draw reads the buffer it draws into: it reads a copy made this frame (") +
                (gpu ? "by the GPU)" : "by the CPU)"));
        }
    }
    from.memory = s.feedback_memory;
    from.pitch = kStride;  // the extent stays the source's
    from.open = false;
    return true;
}

constexpr unsigned kPaletteSlots = 64u;
struct PaletteDraw {
    bool on{};
    std::uint32_t buffer_format{};
    float clut[4]{};
    SceGxmTexture palette{};
    const std::uint32_t *entries{};
};
PaletteDraw g_palette_draw;

std::uint32_t palette_entry(const psprecomp::GuestMemory &memory, const TextureState &t, std::uint32_t entry) {
    const auto five = [](std::uint32_t v) { return v * 255u / 31u; };
    switch (t.clut_format) {
    case 0u: {
        const std::uint32_t v = memory.load16(t.clut_address + entry * 2u);
        return 0xFF000000u | (five((v >> 11u) & 31u) << 16u) | ((((v >> 5u) & 63u) * 255u / 63u) << 8u) | five(v & 31u);
    }
    case 1u: {
        const std::uint32_t v = memory.load16(t.clut_address + entry * 2u);
        return (((v >> 15u) & 1u) * 255u) << 24u | (five((v >> 10u) & 31u) << 16u) | (five((v >> 5u) & 31u) << 8u) |
               five(v & 31u);
    }
    case 2u: {
        const std::uint32_t v = memory.load16(t.clut_address + entry * 2u);
        return (((v >> 12u) & 15u) * 17u) << 24u | (((v >> 8u) & 15u) * 17u) << 16u | (((v >> 4u) & 15u) * 17u) << 8u |
               (v & 15u) * 17u;
    }
    default: return memory.load32(t.clut_address + entry * 4u);
    }
}

bool palette_prepare(State &s, const psprecomp::GuestMemory &memory, const TextureState &t, std::uint32_t buffer_format) {
    const std::uint32_t mask = t.clut_mask, start = t.clut_offset << 4u;
    if (((mask + 1u) & mask) != 0u || (start & mask) != 0u || t.clut_shift > 15u) {
        static std::vector<std::uint64_t> said;
        const std::uint64_t which = static_cast<std::uint64_t>(t.clut_shift) << 40u | static_cast<std::uint64_t>(mask) << 16u | start;
        if (std::find(said.begin(), said.end(), which) == said.end() && said.size() < 32u) {
            said.push_back(which);
            log("a drawn buffer read as a palette texture with a selection the lookup does not do (shift " +
                std::to_string(t.clut_shift) + ", mask 0x" + hex(mask) + ", start " + std::to_string(start) +
                ", buffer format " + std::to_string(buffer_format) + "): left out");
        }
        return false;
    }
    if (s.palette_slots == nullptr) {
        s.palette_slots = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kPaletteSlots * 512u * 4u,
                                    SCE_GXM_MEMORY_ATTRIB_READ, "d012_palettes");
        if (s.palette_slots == nullptr) {
            log_once("palette-read-memory", "no memory for palettes: drawn buffers read as palette textures are left out");
            return false;
        }
    }
    // The palette, in a fresh slot.
    auto *palette = static_cast<std::uint32_t *>(s.palette_slots) + static_cast<std::size_t>(s.palette_slot) * 512u;
    s.palette_slot = (s.palette_slot + 1u) % kPaletteSlots;
    for (std::uint32_t i = 0; i < 512u; ++i) palette[i] = palette_entry(memory, t, i);
    PaletteDraw &p = g_palette_draw;
    p.entries = palette;
    if (sceGxmTextureInitLinear(&p.palette, palette, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 512u, 1u, 0u) < 0) return false;
    sceGxmTextureSetMinFilter(&p.palette, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&p.palette, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&p.palette, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&p.palette, SCE_GXM_TEXTURE_ADDR_CLAMP);
    p.clut[0] = 1.0f / static_cast<float>(1u << t.clut_shift);
    p.clut[1] = static_cast<float>(mask + 1u);
    p.clut[2] = static_cast<float>(start);
    p.clut[3] = 0.0f;
    p.buffer_format = buffer_format;
    p.on = true;
    return true;
}

// A 2D draw over the whole screen (a flash), not the HUD's: its triangles cover nine tenths of it.
bool covers_screen(const DrawCall &call) {
    const std::size_t count = call.indices.empty() ? call.vertices.size() : call.indices.size();
    if (count > 600u) return false;
    const auto at = [&](std::size_t i) {
        const std::size_t v = call.indices.empty() ? i : call.indices[i];
        const Vertex &p = call.vertices[std::min(v, call.vertices.size() - 1u)];
        return std::pair{std::clamp(p.position[0], 0.0f, 480.0f), std::clamp(p.position[1], 0.0f, 272.0f)};
    };
    float area = 0.0f;
    if (call.primitive == PrimitiveType::Sprites) {
        for (std::size_t i = 0; i + 1u < count; i += 2u) {
            const auto [ax, ay] = at(i);
            const auto [bx, by] = at(i + 1u);
            area += std::fabs((bx - ax) * (by - ay));
        }
    } else {
        const bool fan = call.primitive == PrimitiveType::TriangleFan;
        if (!fan && call.primitive != PrimitiveType::TriangleStrip && call.primitive != PrimitiveType::Triangles) return false;
        const std::size_t step = call.primitive == PrimitiveType::Triangles ? 3u : 1u;
        for (std::size_t i = 0; i + 2u < count; i += step) {
            const auto [ax, ay] = at(fan ? 0u : i);
            const auto [bx, by] = at(i + 1u);
            const auto [cx, cy] = at(i + 2u);
            area += 0.5f * std::fabs((bx - ax) * (cy - ay) - (cx - ax) * (by - ay));
        }
    }
    return area >= 0.9f * 480.0f * 272.0f;
}

// Whether a screen draw can go into the layer.
bool layer_fits(const State &s, const PreparedDraw &draw, const DrawCall &call, const Emit &e) {
    // Blended by the game: opaque only because its alpha is 1 everywhere counts too.
    if (!call.blend.enabled || call.clear_mode) return false;
    if (draw.blend) {
        if (draw.blend_equation != 0u) return false;
        switch (draw.source_factor) {  // nothing of the screen's
        case Factor::DestinationColor: case Factor::InverseDestinationColor:
        case Factor::DestinationAlpha: case Factor::InverseDestinationAlpha: return false;
        default: break;
        }
        switch (draw.destination_factor) {  // one number for the three channels
        case Factor::Zero: case Factor::One: case Factor::SourceAlpha: case Factor::InverseSourceAlpha: break;
        case Factor::Constant: case Factor::InverseConstant: break;  // in the program's alpha
        default: return false;
        }
    }
    if ((draw.color_mask & 7u) != 7u) return false;
    if (e.scissor[0] != 0u || e.scissor[1] != 0u || e.scissor[2] != kWidth - 1u || e.scissor[3] != kHeight - 1u)
        return false;
    if (e.write != 0) return false;
    if (call.through && (e.raw || call.vertices.empty() || !covers_screen(call))) return false;
    // The screen's own picture bent or tinted (the gateways' swirl): at full size, as it is.
    if (g_palette_draw.on ||
        (e.noted_read && std::find(s.shown.begin(), s.shown.end(), e.read_base) != s.shown.end()))
        return false;
    return true;
}

// About how much of the screen a fitting draw covers, in 64ths: half the box around it on the screen. A mesh with 8 or
// 16-bit positions is taken to fill their range.
std::uint32_t layer_weight(const PreparedDraw &draw, const DrawCall &call, const Emit &e) {
    if (call.through) return kLayerScreen;
    float x0 = 1.0f, x1 = -1.0f, y0 = 1.0f, y1 = -1.0f;
    bool behind = false;
    const auto take = [&](float x, float y, float w) {
        if (w < 0.01f) {
            behind = true;
            return;
        }
        x0 = std::min(x0, x / w);
        x1 = std::max(x1, x / w);
        y0 = std::min(y0, y / w);
        y1 = std::max(y1, y / w);
    };
    if (e.raw) {
        const float *const m = g_gpu_uniforms.data;  // the clip matrix's rows come first
        const auto point = [&](float x, float y, float z) {
            take(m[0] * x + m[1] * y + m[2] * z + m[3], m[4] * x + m[5] * y + m[6] * z + m[7],
                 m[12] * x + m[13] * y + m[14] * z + m[15]);
        };
        if (((call.vertex_type >> 9u) & 3u) != 0u) return 1u;  // skinned
        if (((call.vertex_type >> 7u) & 3u) == 3u) {
            const std::uint32_t step = std::max(1u, call.raw_count / 32u);
            for (std::uint32_t i = 0; i < call.raw_count; i += step) {
                float p[3];
                std::memcpy(p, call.raw_vertices + static_cast<std::size_t>(i + 1u) * call.raw_stride - sizeof p, sizeof p);
                point(p[0], p[1], p[2]);
            }
        } else {
            for (unsigned i = 0; i < 8u; ++i)
                point((i & 1u) != 0u ? 1.0f : -1.0f, (i & 2u) != 0u ? 1.0f : -1.0f, (i & 4u) != 0u ? 1.0f : -1.0f);
        }
    } else {
        for (const PreparedVertex &v : draw.vertices) take(v.x, v.y, v.w);
    }
    if (behind) return kLayerScreen / 2u;
    const float w = std::min(x1, 1.0f) - std::max(x0, -1.0f), h = std::min(y1, 1.0f) - std::max(y0, -1.0f);
    if (w <= 0.0f || h <= 0.0f) return 0u;
    return static_cast<std::uint32_t>(w * h * (static_cast<float>(kLayerScreen) / 8.0f));
}

// A screen draw's program with the layer's blend: its colour as on the screen, and the layer's alpha multiplied by
// its destination factor. (The screen's program, by which it is kept, is another for each multisampling.)
SceGxmFragmentProgram *layer_program(const PreparedDraw &draw, const DrawCall &call, const Emit &e) {
    Layer &l = g_layer;
    if (l.last_from == e.fragment && l.last_from != nullptr) return l.last_to;
    auto found = l.programs.find(e.fragment);
    if (found == l.programs.end()) {
        SceGxmBlendInfo blend = blend_info(draw, plan_blend(draw, call));
        blend.colorFunc = blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;  // an opaque draw's: one and zero
        blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
        blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
        blend.alphaDst = blend.colorDst;
        found = l.programs.emplace(e.fragment, fragment_program_with(*e.variant, e.key, blend, g_msaa != SCE_GXM_MULTISAMPLE_NONE ? SCE_GXM_MULTISAMPLE_NONE : SCE_GXM_MULTISAMPLE_4X)).first;
    }
    l.last_from = e.fragment;
    l.last_to = found->second;
    return l.last_to;
}

// Where a screen draw goes in a heavy moment: into the layer (its scene is open then; returns its program there), or
// on the screen (null, and no layer scene is open).
SceGxmFragmentProgram *layer_route(State &s, const PreparedDraw &draw, const DrawCall &call, const Emit &e) {
    Layer &l = g_layer;
    SceGxmFragmentProgram *const program = layer_fits(s, draw, call, e) ? layer_program(draw, call, e) : nullptr;
    if (!s.in_scene) {
        if (l.any_part) ++l.part;
        l.any_part = true;
    }
    const bool in_layer = s.in_scene && s.scene == kLayerScene;
    const bool counted = l.part < Layer::kParts;
    if (program == nullptr) {
        if (counted && !l.now[l.part].in_misfits) {
            l.now[l.part].in_misfits = true;
            ++l.now[l.part].run;
        }
        if (in_layer) {
            end_scene(s);
        }
        return nullptr;
    }
    if (!counted) return in_layer ? program : nullptr;
    Layer::Part &part = l.now[l.part];
    part.in_misfits = false;
    if (part.run < Layer::kRuns) part.weight[part.run] += layer_weight(draw, call, e);
    if (in_layer) return program;
    // A layer needs the screen's depth in memory: stored by an earlier scene of this frame.
    if (!s.split || s.display_scenes == 0u || (g_msaa != SCE_GXM_MULTISAMPLE_NONE && !l.sampled) || part.run >= Layer::kRuns)
        return nullptr;
    if (l.before[l.part].weight[part.run] < (s.in_scene || g_screen.open ? kLayerWorthSplit : kLayerWorth)) return nullptr;
    if (kVertexBytes - std::min<std::size_t>(s.vertex_used, kVertexBytes) < (64u << 10u) ||
        s.uniforms_at - std::min(s.index_used, s.uniforms_at) < (4u << 10u))
        return nullptr;  // no room to empty it
    end_scene(s);
    begin_scene(s, kLayerScene);
    return program;
}

// The flip: whether the next frame is in a heavy moment.
void layer_flip(State &s, std::uint64_t now) {
    Layer &l = g_layer;
    std::copy(std::begin(l.now), std::end(l.now), std::begin(l.before));
    std::fill(std::begin(l.now), std::end(l.now), Layer::Part{});
    l.part = 0u;
    l.any_part = false;
    const std::uint64_t period = l.last_flip_us != 0u ? now - l.last_flip_us : 0u;
    l.last_flip_us = now;
    const bool used = std::exchange(l.used, false);
    const std::uint32_t drawn = g_last_drawn_us.load(std::memory_order_relaxed);
    const bool possible = l.made && g_layer_wanted && s.split;
    if (!possible) {
        l.on = false;
        l.idle = 0u;
        return;
    }
    l.idle = used ? 0u : l.idle + 1u;
    if (!l.on && period > kLayerPeriodUs && drawn > kLayerDrawnUs) {
        l.on = true;
        l.idle = 0u;
        std::fill(std::begin(l.before), std::end(l.before), Layer::Part{});
    } else if (l.on && l.idle >= kLayerIdle) {
        l.on = false;
    }
}

// How much multisampling the GPU has the time for, once a frame: 0 none, 1 2x, 2 4x, up to `most`. A level less from two slow
// frames close together on (kMsaaSlow for one, one away for any other, down at kMsaaHeavy: with the display's 16.7 ms steps, frames
// of 36 ms alternate between 33 and 50), but in a heavy moment the half-size layer comes first (kMsaaLayer frames). One more after
// kMsaaCalm frames in a row without, or all of it after kMsaaEasy frames that the GPU had drawn kMsaaEasyUs after their flip.
// Slow again soon after a level came back: twice as long for that level, up to kMsaaCalmMost, so that it does not go on and off
// through a whole fight.
constexpr std::uint32_t kMsaaEasyUs = 5'000u;
constexpr unsigned kMsaaSlow = 4u, kMsaaHeavy = 7u, kMsaaEasy = 30u;
constexpr unsigned kMsaaCalm = 150u, kMsaaCalmMost = 1800u, kMsaaSoon = 300u, kMsaaSettle = 6u, kMsaaLayer = 10u;
unsigned msaa_level(std::uint64_t now, unsigned most) {
    static std::uint64_t last_flip_us = 0u;
    static unsigned level = 0u, asked = 0u, heavy = 0u, calm[3]{0u, kMsaaCalm, kMsaaCalm}, left = 0u, since_back = kMsaaSoon, settle = 0u,
                    easy = 0u;
    const std::uint64_t period = last_flip_us != 0u ? now - last_flip_us : 0u;
    last_flip_us = now;
    if (most != asked) {  // switched on the Settings page
        asked = level = most;
        heavy = 0u;
        since_back = kMsaaSoon;
    }
    const std::uint32_t drawn = g_last_drawn_us.load(std::memory_order_relaxed);
    static bool layer_was = false;
    if (g_layer.on && !layer_was) heavy = 0u, settle = kMsaaLayer;
    layer_was = g_layer.on;
    if (settle != 0u)  // frames begun before the last step down, or before the layer
        --settle;
    else if (period > kLayerPeriodUs && drawn > kLayerDrawnUs)
        heavy = std::min(heavy + kMsaaSlow, kMsaaHeavy + 1u);
    else if (heavy != 0u)
        --heavy;
    easy = period <= kLayerPeriodUs && drawn <= kMsaaEasyUs ? easy + 1u : 0u;
    const bool behind = heavy >= kMsaaHeavy;
    if (since_back < kMsaaSoon) ++since_back;
    if (behind && level != 0u) {
        calm[level] = since_back < kMsaaSoon ? std::min(calm[level] * 2u, kMsaaCalmMost) : kMsaaCalm;
        left = calm[level];
        --level;
        since_back = kMsaaSoon;
        if (level != 0u) heavy = 0u, settle = kMsaaSettle;
    } else if (behind) {
        left = calm[1];
    } else if (level < most) {
        const bool rested = !g_layer.on && --left == 0u;
        const bool idle = easy >= kMsaaEasy && calm[level + 1u] == kMsaaCalm && calm[most] == kMsaaCalm;
        if (rested || idle) {
            level = idle ? most : level + 1u;
            left = calm[2];
            since_back = easy = 0u;
        }
    }
    return level;
}

// The game's sepia effect (0x08875B40), from its object: strength, brightness, the tint as two colour differences, and whether the grey
// is inverted: only EX Revenge's is (0x08AC9AD0). The story's scenes set the rest from their scripts (0x088E2820), a fight at 0x08A4FA34.
struct SepiaLook {
    bool known{}, inverted{};
    float uniforms[8]{};  // kSepiaSource's
};
SepiaLook sepia_look(const psprecomp::GuestMemory &memory) {
    SepiaLook look;
    const std::uint32_t object = memory.load32(0x089D6040u);
    if (object < 0x08804000u || object >= 0x0BFFFF00u || (object & 3u) != 0u) return look;
    const auto number = [&](std::uint32_t at) { return std::bit_cast<float>(memory.load32(object + at)); };
    const float strength = number(4u), bright = number(8u), blue = number(12u), red = number(16u);
    if (!std::isfinite(strength) || !std::isfinite(bright) || !std::isfinite(blue) || !std::isfinite(red)) return look;
    look.known = true;
    look.inverted = (memory.load32(object + 20u) & 0xFFu) != 0u;
    const float part[3] = {0.299f, 0.587f, 0.114f};
    const float tint[3] = {1.402f * red, -0.344136f * red - 0.714136f * blue, 1.772f * blue};  // (as the game has it)
    for (int i = 0; i < 3; ++i) {
        look.uniforms[i] = std::clamp(part[i] * (1.0f + bright), 0.0f, 1.0f);
        look.uniforms[4 + i] = std::clamp(tint[i], -1.0f, 1.0f);
    }
    look.uniforms[3] = 0.016f;
    look.uniforms[7] = std::clamp(strength, 0.0f, 1.0f);
    return look;
}

// False when it cannot be made.
bool exr_filter(State &s, const Source &screen, const SepiaLook &look) {
    struct Pass {
        Variant *variant{};
        bool tried{};
        PreparedDraw copy;
        BlendPlan plan;
    };
    static Pass passes[2];
    if (!look.known) return false;
    const bool sepia = !look.inverted;
    auto &[variant, tried, copy, plan] = passes[sepia ? 1 : 0];
    const std::uint32_t kKey = (1u << 20u) | (3u << 21u) | (sepia ? 1u : 0u);
    if (!tried) {
        tried = true;
        auto made = std::make_unique<Variant>();
        if (sepia ? build_program("sepia1", kSepiaSource, true, made->program) : build_program("frag_exr3", kExRevengeSource, true, made->program)) {
            const auto *program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
            if (sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id) >= 0) {
                made->clut = sceGxmProgramFindParameterByName(program, sepia ? "uLook" : "uTexel");  // its one uniform
                made->usable = made->clut != nullptr;
            }
        }
        if (made->usable) {
            copy.textured = true;
            copy.texture_function = 3u;
            static DrawCall none;
            plan = plan_blend(copy, none);
            variant = made.get();
            s.variants.emplace(kKey, std::move(made));
        } else {
            log(std::string(sepia ? "the sepia's" : "EX Revenge's") + " own pass could not be made: the game's effect is drawn");
        }
    }
    if (variant == nullptr) return false;
    SceGxmFragmentProgram *fragment = fragment_program_for(copy, *variant, kKey, plan, g_msaa);
    if (fragment == nullptr) return false;
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u};
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u};
    if (vertex_at + 4u * sizeof(PreparedVertex) > kVertexBytes || index_at + 6u * sizeof(std::uint16_t) > s.uniforms_at)
        return false;
    // The screen as drawn so far: its scene ended, its memory read as it is.
    const Source &from = screen;
    if (from.memory == nullptr || from.pitch == 0u) return false;
    end_scene(s);
    auto *v = reinterpret_cast<PreparedVertex *>(s.vertex_memory[s.buffer] + vertex_at);
    const float u1 = static_cast<float>(kWidth) / static_cast<float>(from.pitch);
    const float v1 = static_cast<float>(kHeight) / static_cast<float>(from.pitch);
    v[0] = {-1.0f, 1.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFF000000u};
    v[1] = {1.0f, 1.0f, 0.5f, 1.0f, u1, 0.0f, 0xFFFFFFFFu, 0xFF000000u};
    v[2] = {-1.0f, -1.0f, 0.5f, 1.0f, 0.0f, v1, 0xFFFFFFFFu, 0xFF000000u};
    v[3] = {1.0f, -1.0f, 0.5f, 1.0f, u1, v1, 0xFFFFFFFFu, 0xFF000000u};
    auto *index = reinterpret_cast<std::uint16_t *>(s.index_memory[s.buffer] + index_at);
    const std::uint16_t order[6] = {0u, 1u, 2u, 2u, 1u, 3u};
    std::memcpy(index, order, sizeof order);
    SceGxmTexture texture;
    if (sceGxmTextureInitLinearStrided(&texture, from.memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, from.pitch,
                                       from.pitch, from.pitch * 4u) < 0)
        return false;
    s.vertex_used = vertex_at + 4u * sizeof(PreparedVertex);
    s.index_used = index_at + 6u * sizeof(std::uint16_t);
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    begin_scene(s, -1, true);
    sceGxmSetFragmentProgram(s.context, fragment);
    void *buffer = nullptr;
    if (sceGxmReserveFragmentDefaultUniformBuffer(s.context, &buffer) >= 0 && buffer != nullptr) {
        const float texel[4] = {1.0f / static_cast<float>(from.pitch), 1.0f / static_cast<float>(from.pitch), 0.0f, 0.0f};
        sceGxmSetUniformDataF(buffer, variant->clut, 0u, sepia ? 8u : 4u, sepia ? look.uniforms : texel);
    }
    sceGxmSetFragmentTexture(s.context, 0u, &texture);
    sceGxmSetCullMode(s.context, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, 0u, 0u, kWidth - 1u, kHeight - 1u);
    sceGxmSetVertexStream(s.context, 0u, v);
    sceGxmDraw(s.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, 6u);
    s.bound_fragment = nullptr;
    s.bound_cull = s.bound_depth_function = s.bound_depth_write = -1;
    std::fill(std::begin(s.bound_scissor), std::end(s.bound_scissor), ~0u);
    g_texture_bound = false;
    g_bound_fragment_uniforms = nullptr;
    if (s.feedback_frame == s.frame && s.feedback_which == -1)
        s.feedback_dirty.add(State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    if (sepia) {
        static std::array<float, 8> said{};
        static unsigned times = 0u;
        if (!std::equal(said.begin(), said.end(), look.uniforms) && times < 24u) {
            std::copy_n(look.uniforms, 8u, said.begin());
            ++times;
            logf("sepia by the renderer's own pass: brightness from %.3f %.3f %.3f, tint %.3f %.3f %.3f, strength %.2f", said[0], said[1], said[2],
                 said[4], said[5], said[6], said[7]);
        }
        return true;
    }
    log_once("exr", "EX Revenge drawn by the renderer's own pass (from the screen itself, straight over it)");
    return true;
}

// The part of a drawn buffer a draw reads as its texture, as a GXM texture.
bool palette_prepare(State &s, const psprecomp::GuestMemory &memory, const TextureState &t, std::uint32_t buffer_format);

Texture *render_texture(State &s, const DrawCall &call, const Source &read_from, const psprecomp::GuestMemory &memory) {
    const TextureState &t = call.texture;
    const Source &from = read_from;
    auto texture_format = static_cast<std::uint32_t>(t.format);
    bool palette_read = false;
    if (t.format == TextureFormat::Clut16 && from.format <= 2u) {
        if (!g_palette_draw.on) return nullptr;
        palette_read = true;  // a 16-bit index a pixel: the buffer's own size
    }
    // A palette read: logged for its first few, once it has its texture.
    const auto counted = [&](Texture *made) {
        if (palette_read && made != nullptr) {
            static unsigned said = 0u;
            if (said++ < 8u)
                log("a draw reads a drawn buffer as a 16-bit palette texture: looked up in its own program (buffer "
                    "format " + std::to_string(from.format) + ", shift " + std::to_string(t.clut_shift) + ", mask 0x" +
                    hex(t.clut_mask) + ", start " + std::to_string(t.clut_offset << 4u) + ")");
        }
        return made;
    };
    if (!render_read_size_ok(texture_format, from.format, palette_read)) {
        static std::vector<std::uint32_t> said;
        const std::uint32_t which = texture_format << 8u | from.format;
        if (std::find(said.begin(), said.end(), which) == said.end() && said.size() < 32u) {
            said.push_back(which);
            log("a draw reads a drawn buffer in a format it was not drawn in (texture format " +
                std::to_string(texture_format) + ", buffer " + std::to_string(from.format) + ", palette format " +
                std::to_string(t.clut_format) + ", shift " + std::to_string(t.clut_shift) + ", mask 0x" +
                hex(t.clut_mask) + "): left out");
        }
        return nullptr;
    }
    const unsigned width = 2u * t.width, height = 2u * t.height;
    if (width == 0u || height == 0u || 2u * from.x + width > from.extent || 2u * from.y + height > from.extent) {
        log_once("rt-size", "a draw reads past the end of a drawn buffer (" + std::to_string(t.width) + "x" +
                                std::to_string(t.height) + " from " + std::to_string(from.x) + "," +
                                std::to_string(from.y) + "): left out");
        return nullptr;
    }
    const void *data = static_cast<const std::uint8_t *>(from.memory) +
                       (static_cast<std::size_t>(2u * from.y) * from.pitch + 2u * from.x) * 4u;
    const bool opaque = from.format == 0u;
    for (State::RenderTexture &r : s.render_textures)
        if (r.data == data && r.width == width && r.height == height && r.pitch == from.pitch && r.opaque == opaque)
            return counted(r.texture.get());
    if (s.render_textures.size() >= 256u) {
        flush_batch(s);
        forget_last_draw();
        s.render_textures.clear();
    }
    auto texture = std::make_unique<Texture>();
    if (sceGxmTextureInitLinearStrided(&texture->gxm, data,
                                       opaque ? SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR : SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR,
                                       width, height, from.pitch * 4u) < 0) {
        log_once("rt-init", "a drawn buffer could not be made a texture");
        return nullptr;
    }
    texture->usable = true;
    static unsigned logged = 0u;
    if (logged < 24u) {
        ++logged;
        log("a draw reads a drawn buffer as its texture: 0x" + hex(t.address) + ", " + std::to_string(t.width) + "x" +
            std::to_string(t.height) + (from.which < 0 ? " (the screen)" : " (off-screen)"));
    }
    s.render_textures.push_back({data, width, height, from.pitch, opaque, std::move(texture)});
    return counted(s.render_textures.back().texture.get());
}

SceGxmDepthFunc depth_function(std::uint8_t ge) {
    switch (ge) {
    case 0u: return SCE_GXM_DEPTH_FUNC_NEVER;
    case 1u: return SCE_GXM_DEPTH_FUNC_ALWAYS;
    case 2u: return SCE_GXM_DEPTH_FUNC_EQUAL;
    case 3u: return SCE_GXM_DEPTH_FUNC_NOT_EQUAL;
    case 4u: return SCE_GXM_DEPTH_FUNC_LESS;
    case 5u: return SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
    case 6u: return SCE_GXM_DEPTH_FUNC_GREATER;
    default: return SCE_GXM_DEPTH_FUNC_GREATER_EQUAL;
    }
}

bool is_vram(std::uint32_t address) { return (address & 0x1F000000u) == 0x04000000u; }
std::uint32_t vram_offset(std::uint32_t address) { return address & 0x001FFFFFu; }

// The screen, copied by the game into its main memory: the EX Burst's screen break copies the picture shown
// (GLASS_CRACK, 0x08ACD138) and puts it on the pieces. The game's video memory never holds what the renderer drew, so the
// picture is kept here at the screen's own size, and a draw with a texture at that address reads it.
struct TakenPicture {
    std::uint32_t address{};  // the game's copy; 0: none
    std::uint32_t stride{};
    bool whole{};  // 4 bytes a pixel, not 2
    void *memory{};
    std::uint64_t checked{};  // the frame its marks were last looked at
};
TakenPicture g_taken;
constexpr std::uint32_t kTakenMarks = 32u;

// Marks in the game's copy, whose pixels nothing reads: once another thing is written there, the picture is over.
std::uint32_t taken_mark(std::uint32_t i) { return 0xD0120000u ^ (i * 0x9E3779B1u); }
std::uint32_t taken_mark_at(std::uint32_t i) { return g_taken.address + i * ((g_taken.stride * 272u * 2u / kTakenMarks) & ~3u); }

void mark_taken(psprecomp::GuestMemory &memory) {
    for (std::uint32_t i = 0; i < kTakenMarks; ++i) memory.store32(taken_mark_at(i), taken_mark(i));
}

// The picture for a texture at `address`; `which` stays -2 when it is not one taken.
Source taken_source(State &s, const psprecomp::GuestMemory &memory, const TextureState &t) {
    Source found;
    const auto format = static_cast<std::uint32_t>(t.format);
    if (g_taken.address == 0u || (t.address & 0x1FFFFFFFu) != g_taken.address || format > 3u || (format == 3u) != g_taken.whole)
        return found;
    if (g_taken.checked != s.frame) {
        g_taken.checked = s.frame;
        for (std::uint32_t i = 0; i < kTakenMarks; ++i)
            if (memory.load32(taken_mark_at(i)) != taken_mark(i)) {
                g_taken.address = 0u;
                return found;
            }
    }
    found.which = -4;
    found.memory = g_taken.memory;
    found.stride = g_taken.stride;
    found.format = g_taken.whole ? 3u : 0u;  // 565: a screen has no alpha to read
    return found;
}

// Keeps the picture shown (or this frame's so far) for a copy of the whole screen into main memory.
void take_picture(State &s, const BlockTransfer &t, psprecomp::GuestMemory &memory) {
    const std::uint32_t source = vram_offset(t.source);
    if (t.width != 480u || t.height != 272u || (t.source_x | t.source_y | t.destination_x | t.destination_y) != 0u) return;
    Source from = source_for(s, source);
    if (from.which >= 0) return;
    if (from.which == -2) {  // the buffer shown before the last flip: one picture later is what there is
        if (std::find(s.shown.begin(), s.shown.end(), source) == s.shown.end()) return;
        from.memory = s.display_data[s.front];
        from.format = s.display_format[s.front];
    }
    if (bytes_per_pixel(from.format) != t.bytes_per_pixel) return;
    if (g_taken.memory == nullptr) {
        static bool failed = false;
        if (failed) return;
        const std::size_t bytes = 4u * kStride * kSurfaceRows;
        constexpr unsigned kUse = SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
        g_taken.memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, kUse, "d012_taken");
        if (g_taken.memory == nullptr) g_taken.memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, kUse, "d012_taken");
        failed = g_taken.memory == nullptr;
        if (failed) {
            log("no memory to keep the picture the game copies: the EX Burst's screen break stays black");
            return;
        }
        std::memset(g_taken.memory, 0, bytes);
    }
    layer_settle(s);
    complete_all(s);
    end_scene(s);
    if (!gpu_copy(s, from.memory, kStride, kWidth, kHeight, s.targets[0], true, g_taken.memory)) return;
    g_taken.address = t.destination & 0x1FFFFFFFu;
    g_taken.stride = t.destination_stride;
    g_taken.whole = t.bytes_per_pixel == 4u;
    g_taken.checked = s.frame;
    mark_taken(memory);
    static unsigned logged = 0u;
    if (logged < 8u) {
        ++logged;
        log("the game copies the screen into its memory, 0x" + hex(t.destination) + ": the picture is kept for the draws that read it");
    }
}

} // namespace

// The screen's depth buffer, with room for `samples` of a pixel's.
std::size_t depth_buffer_bytes(unsigned samples) {
    const std::size_t width = (kWidth + SCE_GXM_TILE_SIZEX - 1u) & ~(SCE_GXM_TILE_SIZEX - 1u);
    const std::size_t height = (kHeight + SCE_GXM_TILE_SIZEY - 1u) & ~(SCE_GXM_TILE_SIZEY - 1u);
    return 4u * width * height * samples;
}
void *depth_alloc(bool video, unsigned samples) {
    return gpu_alloc(video ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                     depth_buffer_bytes(samples), SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_depth");
}
int init_depth_surface(State &s) {
    // 2x has a pixel's two samples one above the other: as many a row as without. 4x has two a row as well.
    const int code = sceGxmDepthStencilSurfaceInit(&s.depth_surface, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                         g_depth_layout,
                                         g_msaa == SCE_GXM_MULTISAMPLE_4X ? 2u * s.depth_width : s.depth_width, s.depth_memory, nullptr);
    if (code >= 0) sceGxmDepthStencilSurfaceSetBackgroundStencil(&s.depth_surface, 0u);  // a frame begins without shadows
    return code;
}
// One frame's vertex and index buffers: both or neither.
bool geometry_pair(std::uint8_t *&vertices, std::uint8_t *&indices) {
    vertices = static_cast<std::uint8_t *>(geometry_alloc(kVertexBytes, "d012_vertices"));
    indices = vertices != nullptr ? static_cast<std::uint8_t *>(geometry_alloc(kIndexBytes, "d012_indices"))
                                  : nullptr;
    if (indices != nullptr) return true;
    gpu_free(vertices);
    vertices = nullptr;
    return false;
}

// Points the scene at the render target, colour surfaces and depth surface for g_msaa.
int apply_msaa(State &s) {
    const bool on = g_msaa != SCE_GXM_MULTISAMPLE_NONE;
    s.target = s.targets[g_msaa];
    for (unsigned i = 0; i < s.display_count; ++i) {
        const int code = sceGxmColorSurfaceInit(&s.display_surface[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                                                SCE_GXM_COLOR_SURFACE_LINEAR,
                                                on ? SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE
                                                   : SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                                SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kWidth, kHeight, kStride,
                                                s.display_data[i]);
        if (code < 0) return code;
    }
    if (const int code = init_depth_surface(s); code < 0) return code;
    log(g_msaa == SCE_GXM_MULTISAMPLE_4X ? "4x multisampling on" : on ? "2x multisampling on" : "multisampling off");
    return 0;
}
std::atomic<bool> g_msaa_wanted{true};  // multisampling asked for, taken at the next flip
#if defined(D012_RENDERER_TEST)
bool g_msaa_held = false;  // whatever the GPU's time
unsigned g_msaa_most = 2u;
#endif

// The layer's picture: in video memory if there is room to spare for what is made later (the screen's copy, 4 MiB,
// and the game's other buffers), else in main memory.
void *layer_memory() {
    constexpr std::size_t kBytes = 4u * kLayerWidth * kLayerHeight;
    constexpr unsigned kUse = SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
    SceKernelFreeMemorySizeInfo free{};
    free.size = sizeof free;
    const bool room = sceKernelGetFreeMemorySize(&free) >= 0 && free.size_cdram >= static_cast<int>(12u << 20u);
    void *memory = room ? gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, kBytes, kUse, "d012_layer") : nullptr;
    const bool video = memory != nullptr;
    if (!video) memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kBytes, kUse, "d012_layer");
    logf("half-size glow: the layer is in %s memory (%d KiB of video memory were free)", video ? "video" : "main",
         free.size_cdram >> 10);
    return memory;
}

// The layer's memory, surfaces and programs. False if it cannot be had: everything is drawn at full size then.
bool layer_make(State &s) {
    Layer &l = g_layer;
    constexpr SceGxmMultisampleMode kMode = SCE_GXM_MULTISAMPLE_4X;
    l.color_memory = layer_memory();
    if (l.color_memory == nullptr) return false;
    if (sceGxmColorSurfaceInit(&l.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                               SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kLayerWidth,
                               kLayerHeight, kLayerWidth, l.color_memory) < 0 ||
        sceGxmTextureInitLinear(&l.color, l.color_memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, kLayerWidth, kLayerHeight, 0u) < 0)
        return false;
    sceGxmTextureSetMinFilter(&l.color, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&l.color, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&l.color, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&l.color, SCE_GXM_TEXTURE_ADDR_CLAMP);
    SceGxmRenderTargetParams target{};
    target.width = kLayerWidth;
    target.height = kLayerHeight;
    target.scenesPerFrame = 8u;
    target.multisampleMode = kMode;
    target.driverMemBlock = -1;
    if (sceGxmCreateRenderTarget(&target, &l.target) < 0) {
        l.target = nullptr;
        return false;
    }
    target.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    if (sceGxmCreateRenderTarget(&target, &l.plain_target) < 0) {
        l.plain_target = nullptr;
        return false;
    }
    if (sceGxmColorSurfaceInit(&l.plain_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kLayerWidth, kLayerHeight, kLayerWidth, l.color_memory) < 0)
        return false;
    // The screen's depth: two samples across a pixel, so as many a row as the screen has pixels. Loaded, never stored.
    if (sceGxmDepthStencilSurfaceInit(&l.view, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, g_depth_layout,
                                      s.depth_width, s.depth_memory, nullptr) < 0)
        return false;
    sceGxmDepthStencilSurfaceSetForceLoadMode(&l.view, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&l.view, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);

    const PreparedDraw plain;
    PreparedDraw textured;
    textured.textured = true;
    textured.texture_function = 3u;  // the texture's colour and alpha as they are
    const std::uint32_t flat_key = variant_key(plain, BlendPlan{}, false), picture_key = variant_key(textured, BlendPlan{}, false);
    l.flat = variant_for(flat_key);
    l.picture = variant_for(picture_key);
    if (l.flat == nullptr || !l.flat->usable || l.picture == nullptr || !l.picture->usable) return false;
    l.clear = fragment_program_with(*l.flat, flat_key, blend_info(plain, BlendPlan{}), kMode);
    l.flat_program = fragment_program_with(*l.flat, flat_key, blend_info(plain, BlendPlan{}), SCE_GXM_MULTISAMPLE_NONE);
    l.picture_key = picture_key;
    SceGxmBlendInfo &over = l.over;
    over.colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
    over.colorFunc = over.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    over.colorSrc = SCE_GXM_BLEND_FACTOR_ONE;
    over.colorDst = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    over.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
    over.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    auto made = std::make_unique<Variant>();
    if (build_program("deep1", kLayerDepthSource, true, made->program) &&
        sceGxmShaderPatcherRegisterProgram(s.patcher, reinterpret_cast<const SceGxmProgram *>(made->program.data()), &made->id) >= 0) {
        made->usable = true;
        constexpr std::uint32_t kKey = (1u << 20u) | (1u << 21u);  // (not any draw's: see EX Revenge's)
        l.deep = made.get();
        s.variants.emplace(kKey, std::move(made));
        SceGxmBlendInfo empty = blend_info(plain, BlendPlan{}), nothing = empty;
        nothing.colorMask = SCE_GXM_COLOR_MASK_NONE;
        l.copy_empty = fragment_program_with(*l.deep, kKey, empty, SCE_GXM_MULTISAMPLE_NONE);
        l.copy = fragment_program_with(*l.deep, kKey, nothing, SCE_GXM_MULTISAMPLE_NONE);
    }
    l.sampled = l.plain_target != nullptr && l.copy_empty != nullptr && l.copy != nullptr;
    if (!l.sampled) log("half-size glow: only without multisampling (its depth could not be set up)");
    return l.clear != nullptr && l.flat_program != nullptr;
}

// The console reads its depth buffer as a texture the way kShadowSource takes it: a slope in a small one, looked up in a shape
// that is white for the nearer half.
bool shadow_check(State &s, SceGxmDepthStencilSurfaceType layout, void *memory) {
    ShadowPicture &p = g_shadow_picture;
    std::memset(memory, 0, std::size_t{4u} * kShadowSize * kShadowSize);
    std::memset(p.memory, 0x55, std::size_t{4u} * kShadowSize * kShadowSize);
    SceGxmDepthStencilSurface depth{};
    if (sceGxmDepthStencilSurfaceInit(&depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, layout, kShadowSize, memory, nullptr) < 0) return false;
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&depth, 0u);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&depth, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
    p.depth = &depth;
    begin_gxm_scene(s, kShadowScene);
    PreparedVertex corners[4];
    for (unsigned i = 0; i < 4u; ++i)  // 0.1 at the left to 0.9 at the right
        corners[i] = {(i & 1u) != 0u ? 1.0f : -1.0f, (i & 2u) != 0u ? -1.0f : 1.0f, (i & 1u) != 0u ? 0.8f : -0.8f, 1.0f, 0.0f, 0.0f, 0xFF000000u, 0xFF000000u};
    bool drawn = own_quad(s, corners, g_layer.flat_program, *g_layer.flat, SCE_GXM_DEPTH_FUNC_ALWAYS, true, nullptr);
    end_gxm_scene(s);
    p.depth = nullptr;
    begin_gxm_scene(s, kShapeScene);
    drawn = drawn && shadow_flat(s, 0.0f, 0.0f, 2.0f * kShapeSize, 2.0f * kShapeSize, kShapesSize, 0xFF000000u) &&
            shadow_flat(s, kShapeSize, kShapeSize * 0.5f, 2.0f * kShapeSize, 1.0f * kShapeSize, kShapesSize, 0xFFFFFFFFu);
    end_gxm_scene(s);
    SceGxmTexture texture;
    drawn = drawn && depth_texture(texture, memory, kShadowSize, kShadowSize, layout);
    begin_gxm_scene(s, kShadowScene);
    float rows[20] = {0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f};
    shadow_place(1u, rows);  // (the second shape)
    drawn = drawn && shadow_flat(s, 0.0f, 0.0f, 64.0f, 64.0f, kShadowSize, 0xFF000000u) &&
            shadow_shade(s, {0.0f, 0.0f, 64.0f, 64.0f}, texture, 64.0f * kShadowPixel, 64.0f * kShadowPixel, rows);
    end_gxm_scene(s);
    sceGxmFinish(s.context);
    s.vertex_used = s.index_used = 0u;
    if (!drawn) return false;
    const auto *const made = static_cast<const std::uint32_t *>(p.memory);
    unsigned right = 0u;
    for (unsigned y = 0; y < 64u; ++y)
        for (unsigned x = 0; x < 64u; ++x) {
            const int value = static_cast<int>(made[y * kShadowSize + x] & 0xFFu);
            right += (x >= 30u && x < 34u) || std::abs(value - (x < 32u ? 0 : 255)) <= 2 ? 1u : 0u;  // (the edge itself is soft)
        }
    logf("shadows: the depth read back from %s: %u of 4096 right", layout == SCE_GXM_DEPTH_STENCIL_SURFACE_TILED ? "tiles" : "rows", right);
    return right == 4096u;
}

// The shadows' picture and its programs. Without it there are no shadows.
bool shadow_make(State &s) {
    ShadowPicture &p = g_shadow_picture;
    if (!g_layer.made) return false;
    if (s.offscreen_targets[0] == nullptr || s.offscreen_targets[1] == nullptr) return false;
    auto made = std::make_unique<Variant>();
    if (!build_program("shade2", kShadowSource, true, made->program)) return false;
    const auto *const program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
    if (sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id) < 0) return false;
    made->clut = sceGxmProgramFindParameterByName(program, "uCell");
    made->usable = made->clut != nullptr;
    if (!made->usable) return false;
    constexpr std::uint32_t kKey = (1u << 20u) | (2u << 21u);  // (not any draw's: see EX Revenge's)
    p.shade = made.get();
    s.variants.emplace(kKey, std::move(made));
    SceGxmBlendInfo most{};
    most.colorMask = SCE_GXM_COLOR_MASK_ALL;
    most.colorFunc = most.alphaFunc = SCE_GXM_BLEND_FUNC_MAX;  // two shadows, or two pieces, over each other: the darker one
    most.colorSrc = most.colorDst = most.alphaSrc = most.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    p.shade_program = fragment_program_with(*p.shade, kKey, most, SCE_GXM_MULTISAMPLE_NONE);
    p.shape_program = fragment_program_with(*g_layer.flat, variant_key(PreparedDraw{}, BlendPlan{}, false), most, SCE_GXM_MULTISAMPLE_NONE);
    p.over = variant_for(0x10001u);
    if (p.shade_program == nullptr || p.shape_program == nullptr || p.over == nullptr || !p.over->usable) return false;
    constexpr unsigned kUse = SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
    const auto picture = [](void *&memory, SceGxmColorSurface &surface, SceGxmTexture &texture, unsigned size, const char *name) {
        memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, std::size_t{4u} * size * size, kUse, name);
        if (memory == nullptr ||
            sceGxmColorSurfaceInit(&surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, size, size, size, memory) < 0 ||
            sceGxmTextureInitLinear(&texture, memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, size, size, 0u) < 0)
            return false;
        sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
        sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
        return true;
    };
    if (!picture(p.memory, p.surface, p.picture, kShadowSize, "d012_shadows") ||
        !picture(p.shape_memory, p.shapes_surface, p.shapes, kShapesSize, "d012_shadow_shapes"))
        return false;
    constexpr std::size_t kBytes = std::size_t{4u} * kShadowSize * kShadowSize;
    void *const memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kBytes, kUse, "d012_shadow_check");
    if (memory == nullptr) return false;
    bool works = shadow_check(s, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, memory);
    if (!works && (works = shadow_check(s, SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, memory))) {
        g_depth_layout = SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR;
        works = init_depth_surface(s) >= 0 && sceGxmDepthStencilSurfaceInit(&g_layer.view, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, g_depth_layout,
                                                                            s.depth_width, s.depth_memory, nullptr) >= 0;
        sceGxmDepthStencilSurfaceSetForceLoadMode(&g_layer.view, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
        sceGxmDepthStencilSurfaceSetForceStoreMode(&g_layer.view, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
    }
    gpu_free(memory);
    return works;
}

bool initialize(std::string &error) {
    State &s = state();
    if (s.ready) return true;
    const auto fail = [&error](const std::string &what, int code = 0) {
        error = what + (code != 0 ? " (0x" + hex(static_cast<std::uint32_t>(code)) + ")" : "");
        log("not started: " + error);
        return false;
    };

    SceGxmInitializeParams init{};
    init.flags = 0u;
    init.displayQueueMaxPendingCount = 2u;
    init.displayQueueCallback = display_callback;
    init.displayQueueCallbackDataSize = sizeof(DisplayData);
    // 32 MB; the default when that is refused
    init.parameterBufferSize = 32u << 20u;
    if (const int code = sceGxmInitialize(&init); code < 0) {
        log("a 32 MiB parameter buffer was refused (0x" + hex(static_cast<std::uint32_t>(code)) + "): the default");
        init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
        if (const int again = sceGxmInitialize(&init); again < 0) return fail("sceGxmInitialize", again);
    } else {
        log("parameter buffer 32 MiB");
    }

    // The context and its ring buffers.
    constexpr std::size_t kVdmRing = 1u << 20u, kVertexRing = 4u << 20u, kFragmentRing = 2u << 20u,
                          kFragmentUsseRing = 64u << 10u;
    SceGxmContextParams context{};
    context.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    context.hostMem = std::malloc(context.hostMemSize);
    context.vdmRingBufferMemSize = kVdmRing;
    context.vdmRingBufferMem =
        gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kVdmRing, SCE_GXM_MEMORY_ATTRIB_READ, "d012_vdm");
    context.vertexRingBufferMemSize = kVertexRing;
    context.vertexRingBufferMem =
        gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kVertexRing, SCE_GXM_MEMORY_ATTRIB_READ, "d012_vertex_ring");
    context.fragmentRingBufferMemSize = kFragmentRing;
    context.fragmentRingBufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kFragmentRing,
                                              SCE_GXM_MEMORY_ATTRIB_READ, "d012_fragment_ring");
    unsigned usse_offset = 0u;
    context.fragmentUsseRingBufferMemSize = kFragmentUsseRing;
    context.fragmentUsseRingBufferMem = usse_alloc(kFragmentUsseRing, false, usse_offset, "d012_fragment_usse_ring");
    context.fragmentUsseRingBufferOffset = usse_offset;
    if (context.hostMem == nullptr || context.vdmRingBufferMem == nullptr || context.vertexRingBufferMem == nullptr ||
        context.fragmentRingBufferMem == nullptr || context.fragmentUsseRingBufferMem == nullptr)
        return fail("no memory for the GXM context");
    if (const int code = sceGxmCreateContext(&context, &s.context); code < 0) return fail("sceGxmCreateContext", code);

    // The screen's render targets: without, with 2x and with 4x multisampling.
    for (unsigned m = 0; m < 3u; ++m) {
        SceGxmRenderTargetParams target{};
        target.flags = 0u;
        target.width = kWidth;
        target.height = kHeight;
        target.scenesPerFrame = 8u;
        target.multisampleMode = static_cast<SceGxmMultisampleMode>(m);
        target.multisampleLocations = 0u;
        target.driverMemBlock = -1;
        if (const int code = sceGxmCreateRenderTarget(&target, &s.targets[m]); code < 0) {
            if (m != 2u) return fail("sceGxmCreateRenderTarget", code);
            s.targets[m] = nullptr;
            log("no 4x render target (0x" + hex(static_cast<std::uint32_t>(code)) + "): 2x multisampling at most");
        }
    }
    {
        // Off-screen surfaces: no multisampling, several scenes a frame. 1024 x 1024 holds a PSP buffer of up to
        // 512 x 512 at twice the size. The two whole ones are needed; a scene does without the others.
        for (unsigned i = 0; i < 6u; ++i) {
            SceGxmRenderTargetParams target{};
            target.width = kTargetSizes[i][0];
            target.height = kTargetSizes[i][1];
            target.scenesPerFrame = 8u;  // GXM allows 1 to 8 (SCE_GXM_MAX_SCENES_PER_RENDERTARGET)
            target.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
            target.driverMemBlock = -1;
            const int code = sceGxmCreateRenderTarget(&target, &s.offscreen_targets[i]);
            if (code >= 0) continue;
            s.offscreen_targets[i] = nullptr;
            if (i == 3u || i == 5u) return fail("sceGxmCreateRenderTarget (off-screen)", code);
            log("the " + std::to_string(kTargetSizes[i][0]) + "x" + std::to_string(kTargetSizes[i][1]) +
                " off-screen target could not be made (0x" + hex(static_cast<std::uint32_t>(code)) + ")");
        }
    }

    for (unsigned i = 0; i < kDisplayBuffers; ++i) {
        // 1024 rows: the game may read its picture as a texture of 512 rows.
        s.display_data[i] = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 4u * kStride * kSurfaceRows,
                                      SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_display");
        if (s.display_data[i] == nullptr && i >= 2u) {
            s.display_count = i;
            log("no room for a third display buffer: using two");
            break;
        }
        if (s.display_data[i] == nullptr) return fail("no memory for the display buffers");
        std::memset(s.display_data[i], 0, 4u * kStride * kSurfaceRows);
        if (const int code = sceGxmColorSurfaceInit(&s.display_surface[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                                                    SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                                    SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kWidth, kHeight, kStride,
                                                    s.display_data[i]);
            code < 0)
            return fail("sceGxmColorSurfaceInit", code);
        if (const int code = sceGxmSyncObjectCreate(&s.display_sync[i]); code < 0)
            return fail("sceGxmSyncObjectCreate", code);
    }

    const unsigned depth_width = (kWidth + SCE_GXM_TILE_SIZEX - 1u) & ~(SCE_GXM_TILE_SIZEX - 1u);
    // In video memory: where the screen is split into scenes that keep their depth, the GPU stores and loads the
    // whole buffer at every split (about 15 MB a frame), which would otherwise go through the game core's main
    // memory.
    void *depth = s.targets[2] != nullptr ? depth_alloc(true, 4u) : nullptr;
    if (depth == nullptr) {
        if (s.targets[2] != nullptr) log("no video memory for a 4x depth buffer: 2x multisampling at most");
        s.targets[2] = nullptr;
        depth = depth_alloc(true, 2u);
    }
    if (depth == nullptr) {
        log("the depth buffer is in main memory (no room in video memory)");
        depth = depth_alloc(false, 2u);
    }
    if (depth == nullptr) return fail("no memory for the depth buffer");
    s.depth_memory = depth;
    s.depth_width = depth_width;
    // The off-screen depth buffer for 512 surfaces; the 1024 one is made when first needed.
    if (!offscreen_depth_for(s, kStride / 2u)) return fail("no memory for the off-screen depth buffer");
    // Multisampling on; the Settings page can turn it off from the next flip.
    g_msaa = s.targets[2] != nullptr ? SCE_GXM_MULTISAMPLE_4X : SCE_GXM_MULTISAMPLE_2X;
    if (const int code = apply_msaa(s); code < 0) return fail("multisampling setup", code);

    // The shader patcher.
    constexpr std::size_t kPatcherBuffer = 256u << 10u, kPatcherVertexUsse = 64u << 10u,
                          kPatcherFragmentUsse = 512u << 10u;
    SceGxmShaderPatcherParams patcher{};
    patcher.hostAllocCallback = patcher_alloc;
    patcher.hostFreeCallback = patcher_free;
    patcher.bufferMemSize = kPatcherBuffer;
    patcher.bufferMem = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kPatcherBuffer,
                                  SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_patcher");
    unsigned vertex_usse_offset = 0u, fragment_usse_offset = 0u;
    patcher.vertexUsseMemSize = kPatcherVertexUsse;
    patcher.vertexUsseMem = usse_alloc(kPatcherVertexUsse, true, vertex_usse_offset, "d012_patcher_vertex");
    patcher.vertexUsseOffset = vertex_usse_offset;
    patcher.fragmentUsseMemSize = kPatcherFragmentUsse;
    patcher.fragmentUsseMem = usse_alloc(kPatcherFragmentUsse, false, fragment_usse_offset, "d012_patcher_fragment");
    patcher.fragmentUsseOffset = fragment_usse_offset;
    if (patcher.bufferMem == nullptr || patcher.vertexUsseMem == nullptr || patcher.fragmentUsseMem == nullptr)
        return fail("no memory for the shader patcher");
    if (const int code = sceGxmShaderPatcherCreate(&patcher, &s.patcher); code < 0)
        return fail("sceGxmShaderPatcherCreate", code);

    // The one vertex program.
    if (!build_program("vert", kVertexSource, false, s.vertex_binary))
        return fail(s.compiler_loaded ? "the vertex program did not compile"
                                      : "libshacccg.suprx is missing from ur0:data (needed to build the shaders)");
    const auto *vertex = reinterpret_cast<const SceGxmProgram *>(s.vertex_binary.data());
    if (const int code = sceGxmShaderPatcherRegisterProgram(s.patcher, vertex, &s.vertex_id); code < 0)
        return fail("the vertex program was not accepted", code);
    const SceGxmProgramParameter *position = sceGxmProgramFindParameterByName(vertex, "aPosition");
    const SceGxmProgramParameter *texcoord = sceGxmProgramFindParameterByName(vertex, "aTexcoord");
    const SceGxmProgramParameter *color = sceGxmProgramFindParameterByName(vertex, "aColor");
    const SceGxmProgramParameter *extra = sceGxmProgramFindParameterByName(vertex, "aExtra");
    if (position == nullptr || texcoord == nullptr || color == nullptr || extra == nullptr)
        return fail("the vertex program lacks an attribute");
    SceGxmVertexAttribute attributes[4]{};
    attributes[0] = {0u, 0u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4u,
                     static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(position))};
    attributes[1] = {0u, 16u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2u,
                     static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(texcoord))};
    attributes[2] = {0u, 24u, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4u,
                     static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(color))};
    attributes[3] = {0u, 28u, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4u,
                     static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(extra))};
    SceGxmVertexStream stream{};
    stream.stride = sizeof(PreparedVertex);
    stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    if (const int code = sceGxmShaderPatcherCreateVertexProgram(s.patcher, s.vertex_id, attributes, 4u, &stream, 1u,
                                                                &s.vertex_program);
        code < 0)
        return fail("sceGxmShaderPatcherCreateVertexProgram", code);

    // The vertex and index buffers.
    for (unsigned i = 0; i < kFrameBuffers; ++i)
        if (!geometry_pair(s.vertex_memory[i], s.index_memory[i])) return fail("no memory for the vertices");
    bool arena = false;
    for (const std::size_t mib : {36u, 32u, 24u, 16u}) {
        if (s.arena.open(mib << 20u)) {
            log("texture memory: " + std::to_string(mib) + " MiB");
            arena = true;
            break;
        }
    }
    if (!arena) return fail("no video memory for the textures");

    static_assert(sizeof(PreparedVertex) == 32u);
    log("build: graphics test " + std::to_string(portablekit::vita_build::kGraphicsTest) +
        " (what each build changed: vita/CHANGELOG.md)");
    if (void *slabs = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kResidentSlabs * kResidentSlabBytes,
                                SCE_GXM_MEMORY_ATTRIB_READ, "d012_resident")) {
        for (std::uint32_t i = 0; i < kResidentSlabs; ++i)
            g_slabs[i].memory = static_cast<std::uint8_t *>(slabs) + static_cast<std::size_t>(i) * kResidentSlabBytes;
        log("resident vertex slabs: " + std::to_string(kResidentSlabs) + " of " +
            std::to_string(kResidentSlabBytes >> 10u) + " KiB");
    }
    preload_programs();
    convert_shipped_programs();
    g_layer.made = layer_make(s);
    if (!g_layer.made) log("half-size glow could not be set up");
    g_shadow_picture.made = shadow_make(s);
    if (!g_shadow_picture.made) log("shadows: their picture could not be set up: none are drawn");
    s.ready = true;
    log("ready: 960x544");
    return true;
}

bool available() { return state().ready; }


void emit_draw(State &s, const DrawCall &call, const Emit &e, std::uint32_t epoch);

// Whether the next frame's drawing is skipped, decided at each flip: while a dialog covers the screen.
bool g_skip_frame = false;

// Held 2D draws. The screen's 2D draws with CPU-made vertices wait in g_held until a draw of another kind, a
// block transfer or the flip. Then an alpha-tested draw that writes one depth loses its depth write when a
// later held full-screen depth clear covers it and no held draw in between reads its depth. Draws after the
// last held clear keep theirs.
struct HeldDraw {
    DrawCall call;
    float x0{}, y0{}, x1{}, y1{}, z{};
    float z_min{};  // its vertices' least depth
    bool candidate{};
};
std::vector<HeldDraw> g_held;
// The last held depth clear: no draw after it can lose its depth write, so the search stops there.
std::size_t g_held_last_clear = 0u;
bool g_held_any_clear = false;
const psprecomp::GuestMemory *g_held_memory = nullptr;
// Holding pays only where a depth clear follows an alpha-tested depth-writing draw it covers, in the same run
// of 2D draws. A frame holds when the frame before had one, whether it held or not; otherwise its 2D draws go
// straight through (same picture, depth writes kept). Character select has 1,175 such draws a frame and none
// drops a depth write: copying them cost the drawing thread its 30 fps.
struct HoldRect {
    float x0, y0, x1, y1;
};
std::vector<HoldRect> g_hold_rects;  // this run's candidates, while not holding
bool g_hold_on = true, g_hold_next = false;
// A frame holds only after a frame with a 3D draw. Menus draw only 2D: holding gains nothing there and
// copying character select's 1,175 draws a frame cost the drawing thread 40 ms.
bool g_frame_3d = false;
// And only while the port allows it: D012 allows it while the battle overlay is installed (fights and the
// world map), not in the menus (set_hold_allowed, from d012_camera.cpp's overlay hook). On by default.
std::atomic<bool> g_hold_allowed{true};

// A draw's vertex rectangle within its scissor.
HoldRect hold_rect(const DrawCall &call) {
    HoldRect r{1e9f, 1e9f, -1e9f, -1e9f};
    for (const Vertex &v : call.vertices) {
        r.x0 = std::min(r.x0, v.position[0]);
        r.x1 = std::max(r.x1, v.position[0]);
        r.y0 = std::min(r.y0, v.position[1]);
        r.y1 = std::max(r.y1, v.position[1]);
    }
    const ViewportState &v = call.viewport;
    r.x0 = std::max(r.x0, static_cast<float>(v.scissor_x1));
    r.x1 = std::min(r.x1, static_cast<float>(v.scissor_x2) + 1.0f);
    r.y0 = std::max(r.y0, static_cast<float>(v.scissor_y1));
    r.y1 = std::min(r.y1, static_cast<float>(v.scissor_y2) + 1.0f);
    return r;
}

// Notes a holdable draw that was not held, for the next frame's choice.
void note_unheld(const DrawCall &call) {
    if (call.clear_mode) {
        if ((call.clear_flags & 4u) == 0u || g_hold_rects.empty() || g_hold_next) return;
        const HoldRect c = hold_rect(call);
        for (const HoldRect &a : g_hold_rects)
            if (c.x0 <= a.x0 && c.x1 >= a.x1 && c.y0 <= a.y0 && c.y1 >= a.y1) {
                g_hold_next = true;
                return;
            }
        return;
    }
    if (call.depth.test_enabled && call.depth.write_enabled && call.alpha_test.enabled && call.blend.enabled)
        g_hold_rects.push_back(hold_rect(call));
}

// A draw whose every pixel fails the alpha test: alpha 0 (vertex or material) times the texture's, with
// the test "greater than".
bool draws_nothing(const DrawCall &call) {
    if (call.clear_mode || !call.alpha_test.enabled || call.alpha_test.function != 6u || call.vertices.empty()) return false;
    if (call.texture.enabled && call.texture.function != 0u) return false;
    if (!call.through && call.lighting_enabled) return false;
    if (!call.has_vertex_color) return (call.material_color >> 24u) == 0u;
    for (const Vertex &v : call.vertices)
        if ((v.color >> 24u) != 0u) return false;
    return true;
}

bool holdable(State &s, const DrawCall &call) {
    if (!call.through || call.raw_vertices != nullptr || call.vertices.empty() || !s.ready) return false;
    const std::uint32_t target = vram_offset(call.target.color_address);
    return std::find(s.shown.begin(), s.shown.end(), target) != s.shown.end();
}

void hold(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    HeldDraw h;
    h.call = call;
    h.x0 = h.y0 = 1e9f;
    h.x1 = h.y1 = -1e9f;
    float z0 = 1e9f, z1 = -1e9f;
    for (const Vertex &v : call.vertices) {
        h.x0 = std::min(h.x0, v.position[0]);
        h.x1 = std::max(h.x1, v.position[0]);
        h.y0 = std::min(h.y0, v.position[1]);
        h.y1 = std::max(h.y1, v.position[1]);
        z0 = std::min(z0, v.position[2]);
        z1 = std::max(z1, v.position[2]);
    }
    h.z = z1;
    h.z_min = z0;
    if (call.clear_mode && (call.clear_flags & 4u) != 0u) {
        g_held_last_clear = g_held.size();
        g_held_any_clear = true;
    }
    h.candidate = !call.clear_mode && call.depth.test_enabled && call.depth.write_enabled && call.alpha_test.enabled &&
                  call.blend.enabled && z0 == z1;
    if (g_held.capacity() == 0u) g_held.reserve(512u);
    g_held.push_back(std::move(h));
    g_held_memory = &memory;
    g_repeat.valid = false;
}

// A held draw's key for the depth-write decision (held_depth.hpp).
held::Key held_key(const HeldDraw &h) {
    const DrawCall &c = h.call;
    const ViewportState &v = c.viewport;
    held::Key k{};
    k.x0 = h.x0, k.y0 = h.y0, k.x1 = h.x1, k.y1 = h.y1;
    // Its rectangle within its scissor. Clears and candidates fill by the same rule, so a rectangle inside the
    // clear's has every pixel cleared.
    k.sx0 = std::max(h.x0, static_cast<float>(v.scissor_x1));
    k.sx1 = std::min(h.x1, static_cast<float>(v.scissor_x2) + 1.0f);
    k.sy0 = std::max(h.y0, static_cast<float>(v.scissor_y1));
    k.sy1 = std::min(h.y1, static_cast<float>(v.scissor_y2) + 1.0f);
    k.z = h.z;
    k.z_min = h.z_min;
    k.candidate = h.candidate;
    const std::uint32_t f = c.depth.function;
    k.kind = c.clear_mode                                ? ((c.clear_flags & 4u) != 0u ? held::kClear : held::kIgnore)
             : !c.depth.test_enabled || f == 0u || f == 1u ? held::kIgnore
             : f == 7u                                    ? held::kGreaterEqual
             : f == 6u                                    ? held::kGreater
                                                          : held::kOther;
    return k;
}

void flush_held() {
    g_hold_rects.clear();
    if (g_held.empty()) return;
    // Only a later depth clear can take a draw's depth write: draws after the last one keep it, and the search
    // never goes past it (held::decide).
    const std::size_t end = g_held_any_clear ? g_held_last_clear + 1u : 0u;
    static std::vector<held::Key> keys;
    static std::vector<std::uint8_t> dead_draws;
    static held::Scratch scratch;
    keys.clear();
    if (end != 0u) {
        keys.reserve(g_held.size());
        for (const HeldDraw &h : g_held) keys.push_back(held_key(h));
    }
    held::decide(keys, end, dead_draws, scratch);
    for (std::size_t i = 0; i < g_held.size(); ++i) {
        HeldDraw &a = g_held[i];
        if (!a.candidate) continue;
        const bool dead = i < dead_draws.size() && dead_draws[i] != 0u;
        if (dead) {
            a.call.depth.write_enabled = false;
            g_hold_next = true;
        }
    }
    for (const HeldDraw &h : g_held) submit_draw(h.call, *g_held_memory);
    g_held.clear();
    g_held_any_clear = false;
    g_held_last_clear = 0u;
    g_repeat.valid = false;
}

namespace {

// ---- The fighters' shadows ----------------------------------------------------------
//
// The game's are shadow volumes: under each fighter five flat pieces for its trunk and limbs, turned as they are, stretched
// straight down from a little above it to 5 units below (for things on the map three round ones). Into a buffer of its own
// (0x040CC000) it draws each one's far side into the stencil, then its near side in grey where the stage lies between. Then
// come the fighters, with a mark in the stencil. Last the buffer is shrunk to half and a quarter of it taken off the whole
// screen, but where the marks are.
//
// Here none of that is drawn. The pieces are noted (ShadowSpot): who has a shadow, where, how dark and how far down. The fighters'
// own draws, which follow, say how the body stands: of each model the biggest dozen parts (trunk, limbs, a cape), chosen once, a few
// points for each, moved as its vertices are (shadow_model_draw). Their outlines from straight above are drawn small, with a soft edge.
// When the game lays its shadows on the screen, the screen's depth says where in the world each of its points is, and the shape above
// that point how much it is in the shadow (shadow_picture). In a fight they are laid darker than the game's. What has no bones, is far
// off or has just appeared gets the game's own pieces, each an ellipse from above.
constexpr std::uint64_t kShadowsLately = 60u;  // frames; the fighters are marked while there were shadows
struct Shadows {
    enum class Stage { None, Cleared, Drawn, Shrunk, Laid } stage{};
    std::uint64_t frame{~std::uint64_t{0}}, seen{}, laid{};  // this buffer's; the last with pieces; the last that laid them down
    std::uint32_t buffer{};
    DrawCall clear;  // the buffer's, held until it is known what the buffer is for
    const psprecomp::GuestMemory *memory{};
} g_shadows;

// A draw into the shadows' buffer: a piece's far side, its near side with its grey, or something else.
enum class ShadowDraw { Unknown, Mark, Grey };
ShadowDraw shadow_draw(const DrawCall &call, float &grey) {
    const StencilState &t = call.stencil;
    if (call.through || call.clear_mode || call.texture.enabled || call.has_vertex_color || !t.test_enabled || !call.depth.test_enabled ||
        call.depth.write_enabled)
        return ShadowDraw::Unknown;
    const std::uint32_t alpha = call.blend.enabled && call.blend.source_factor == 2u ? call.material_color >> 24u : 255u;
    if (call.blend.enabled && call.blend.source_factor == 2u && call.blend.destination_factor == 3u && call.blend.equation == 0u && alpha == 0u)
        return ShadowDraw::Mark;
    const bool marked = (t.mask & 0x80u) != 0u && ((t.function == 3u && (t.reference & 0x80u) == 0u) ||
                                                   (t.function == 2u && (t.reference & 0x80u) != 0u));
    if (!marked || t.pass != 1u || t.fail != 0u || t.depth_fail != 0u) return ShadowDraw::Unknown;
    grey = static_cast<float>(((call.material_color >> 8u) & 0xFFu) * alpha) / 65025.0f;
    return ShadowDraw::Grey;
}

// The rows that take the game's world to GXM's clip space for a draw, as gpu_uniforms' for a world of its own.
void shadow_clip(const DrawCall &call, float (&rows)[16]) {
    float m[16];
    multiply4(call.projection.data(), call.view.data(), m);
    float scale[3] = {1.0f, 1.0f, 1.0f}, offset[3] = {};
    const ViewportState &vp = call.viewport;
    if (vp.x_scale != 0.0f && vp.y_scale != 0.0f) {
        scale[0] = vp.x_scale / 240.0f, offset[0] = (vp.x_offset - vp.offset_x) / 240.0f - 1.0f;
        scale[1] = -vp.y_scale / 136.0f, offset[1] = 1.0f - (vp.y_offset - vp.offset_y) / 136.0f;
        if (vp.z_scale != 0.0f) scale[2] = 2.0f * vp.z_scale / 65535.0f, offset[2] = 2.0f * vp.z_offset / 65535.0f - 1.0f;
    }
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 3; ++r) rows[r * 4 + c] = m[c * 4 + r] * scale[r] + m[c * 4 + 3] * offset[r];
        rows[12 + c] = m[c * 4 + 3];
    }
}

// A piece's near side, which comes in two halves, up and down from the middle: noted.
void shadow_piece(const DrawCall &call, float grey) {
    ShadowSpots &b = g_shadow_spots;
    float points[kPiecePoints][3];
    unsigned count = 0u;
    if (call.raw_vertices != nullptr && call.vertices.empty()) {
        const VertexFormat format = vertex_format(call.vertex_type);
        const std::uint32_t type = (call.vertex_type >> 7u) & 3u;
        if (format.position_offset == kNoVertexField || ((call.vertex_type >> 9u) & 3u) != 0u) return;
        for (; count < std::min<std::uint32_t>(call.raw_count, kPiecePoints); ++count) {
            const std::uint8_t *const at = call.raw_vertices + std::size_t{count} * call.raw_stride + format.position_offset;
            for (int k = 0; k < 3; ++k) {
                std::int16_t half;
                if (type == 3u) std::memcpy(&points[count][k], at + 4 * k, 4u);
                else if (type == 2u) std::memcpy(&half, at + 2 * k, 2u), points[count][k] = half / 32768.0f;
                else points[count][k] = static_cast<std::int8_t>(at[k]) / 128.0f;
            }
        }
    } else {
        for (; count < std::min<std::size_t>(call.vertices.size(), kPiecePoints); ++count)
            std::copy_n(call.vertices[count].position.begin(), 3, points[count]);
    }
    if (count < 3u) return;
    const auto &w = call.world;
    float low = 1e9f, high = -1e9f;
    ShadowSpot::Piece piece;
    for (unsigned i = 0; i < count; ++i) {
        const float *const v = points[i];
        const auto to = [&](int r) { return w[r] * v[0] + w[4 + r] * v[1] + w[8 + r] * v[2] + w[12 + r]; };
        piece.points[i][0] = to(0);
        piece.points[i][1] = to(2);
        low = std::min(low, to(1));
        high = std::max(high, to(1));
    }
    if (b.spots.empty()) shadow_clip(call, b.clip);
    ShadowSpot *spot = b.spots.empty() ? nullptr : &b.spots.back();
    if (spot != nullptr && std::equal(w.begin(), w.end(), spot->pieces[spot->count - 1u].world)) {  // the other half
        spot->low = std::min(spot->low, low);
        spot->high = std::max(spot->high, high);
        return;
    }
    // Another's begin with a darker piece again, lie at another height or farther off, or are other pieces.
    if (spot == nullptr || spot->count == std::size(spot->pieces) || spot->vertices != call.vertex_address || std::fabs(spot->y - w[13]) > 1e-3f ||
        grey > spot->pieces[spot->count - 1u].grey + 1e-3f || std::hypot(spot->x - w[12], spot->z - w[14]) > 3.0f) {
        if (b.spots.size() == kMostSpots) return;
        spot = &b.spots.emplace_back();
        spot->vertices = call.vertex_address;
        spot->x = w[12], spot->y = w[13], spot->z = w[14];
        spot->low = low, spot->high = high;
    }
    std::copy(w.begin(), w.end(), piece.world);
    piece.count = count;
    piece.grey = grey;
    const bool through = call.blend.enabled && call.blend.source_factor == 2u && spot->count != 0u;
    spot->rings = spot->rings || (call.material_color & 0xFFFFFFu) == 0xFFFFFFu;  // (they are white, a fighter's pieces grey)
    piece.level = grey + (through ? spot->pieces[spot->count - 1u].level * (1.0f - static_cast<float>(call.material_color >> 24u) / 255.0f) : 0.0f);
    spot->low = std::min(spot->low, low), spot->high = std::max(spot->high, high);
    spot->pieces[spot->count++] = piece;
}

// The body that a fighter's draw belongs to: its draws share the place in their world matrix. New ones find their shadow.
ShadowBody *shadow_body(const State &s, const DrawCall &call, std::uint64_t key) {  // (key: see shadow_model_draw)
    ShadowSpots &b = g_shadow_spots;
    const float *const at = &call.world[12];
    for (std::size_t i = b.bodies.size(); i-- > 0u;)
        if (std::equal(at, at + 3, b.bodies[i].at)) return &b.bodies[i];
    if (b.bodies.size() == 32u) return nullptr;
    b.bodies.reserve(32u);
    ShadowBody &body = b.bodies.emplace_back();
    std::copy_n(at, 3, body.at);
    float nearest = 3.0f;
    for (std::size_t i = 0; i < b.spots.size(); ++i) {
        const ShadowSpot &spot = b.spots[i];
        const float away = std::hypot(spot.x - at[0], spot.z - at[2]);
        const bool taken = std::any_of(b.bodies.begin(), b.bodies.end(), [i](const ShadowBody &other) { return other.spot == static_cast<int>(i); });
        if (!taken && !spot.rings && std::fabs(spot.y - at[1]) < 0.05f && away < nearest) nearest = away, body.spot = static_cast<int>(i);
    }
    if (body.spot < 0) {  // something it holds, with a matrix of its own: part of the nearest body
        nearest = 1.5f;
        for (const ShadowBody &other : b.bodies)
            if (const float away = std::hypot(other.at[0] - at[0], other.at[1] - at[1], other.at[2] - at[2]); other.spot >= 0 && away < nearest)
                nearest = away, body.spot = other.spot;
    }
    if (body.spot < 0) return &body;
    // Not on the screen, or too small there to tell from the game's pieces: nothing is done for it.
    constexpr float kLeast = 16.0f;  // pixels of the shadows' picture
    const ShadowSpot &spot = b.spots[static_cast<std::size_t>(body.spot)];
    ShadowCells cells{};
    if (!shadow_cells({spot.x - 1.0f, spot.z - 1.0f, spot.x + 1.0f, spot.z + 1.0f, spot.y - 0.1f, spot.y + 0.1f}, cells) &&
        !shadow_cells({spot.x - kShapeReach, spot.z - kShapeReach, spot.x + kShapeReach, spot.z + kShapeReach, spot.low, spot.y}, cells))
        return &body;
    if (cells.x1 - cells.x0 < kLeast) return &body;
    body.model = &b.models[key];
    body.chooses = body.model->seen != s.frame;
    if (body.chooses) body.model->partly = false;
    body.model->seen = s.frame;
    return &body;
}

// A vertex of a model as its parts need it.
struct PartSource {
    const std::uint8_t *vertices;
    std::uint32_t stride, position, weights, position_type, weight_type, bones;
    float weight(std::uint32_t vertex, std::uint32_t bone) const {
        const std::uint8_t *const at = vertices + std::size_t{vertex} * stride + weights;
        if (weight_type == 1u) return static_cast<float>(at[bone]) / 128.0f;
        std::uint16_t half;
        if (weight_type == 2u) return std::memcpy(&half, at + 2u * bone, 2u), static_cast<float>(half) / 32768.0f;
        float whole;
        return std::memcpy(&whole, at + 4u * bone, 4u), whole;
    }
    void place(std::uint32_t vertex, float (&to)[3]) const {
        const std::uint8_t *const at = vertices + std::size_t{vertex} * stride + position;
        for (std::uint32_t k = 0; k < 3u; ++k) {
            std::int16_t half;
            if (position_type == 3u) std::memcpy(&to[k], at + 4u * k, 4u);
            else if (position_type == 2u) std::memcpy(&half, at + 2u * k, 2u), to[k] = static_cast<float>(half) / 32768.0f;
            else to[k] = static_cast<float>(static_cast<std::int8_t>(at[k])) / 128.0f;
        }
    }
};

// What a draw has of each of its bones' parts: each triangle goes to the bone it hangs on most, each vertex to its triangles' bones.
void find_parts(const DrawCall &call, const PartSource &from, ModelDraw &made) {
    static std::vector<std::uint8_t> owners, heaviest;
    owners.assign(call.raw_count, 0u);
    heaviest.resize(call.raw_count);
    for (std::uint32_t vertex = 0; vertex < call.raw_count; ++vertex) {
        float most = -1.0f;
        for (unsigned bone = 0; bone < from.bones; ++bone)
            if (const float weight = from.weight(vertex, bone); weight > most) most = weight, heaviest[vertex] = static_cast<std::uint8_t>(bone);
    }
    const std::size_t count = call.indices.empty() ? call.raw_count : call.indices.size();
    const auto index = [&](std::size_t i) { return call.indices.empty() ? static_cast<std::uint32_t>(i) : std::uint32_t{call.indices[i]}; };
    const bool list = call.primitive == PrimitiveType::Triangles, fan = call.primitive == PrimitiveType::TriangleFan;
    for (std::size_t i = 2u; i < count; i += list ? 3u : 1u) {
        const std::uint32_t corners[3] = {fan ? index(0u) : index(i - 2u), index(i - 1u), index(i)};
        if (corners[0] == corners[1] || corners[1] == corners[2] || corners[0] == corners[2] || corners[0] >= call.raw_count ||
            corners[1] >= call.raw_count || corners[2] >= call.raw_count)
            continue;
        float most = -1.0f;
        unsigned owner = heaviest[corners[0]];
        const bool alike = heaviest[corners[1]] == owner && heaviest[corners[2]] == owner;
        for (unsigned bone = 0; bone < from.bones && !alike; ++bone) {
            const float weight = from.weight(corners[0], bone) + from.weight(corners[1], bone) + from.weight(corners[2], bone);
            if (weight > most) most = weight, owner = bone;
        }
        for (const std::uint32_t corner : corners) owners[corner] |= static_cast<std::uint8_t>(1u << owner);
    }
    float best[8][kPartPoints];
    std::uint32_t who[8][kPartPoints]{};
    for (auto &row : best) std::fill(std::begin(row), std::end(row), -1e30f);
    unsigned any = 0u;
    for (std::uint32_t vertex = 0; vertex < call.raw_count; ++vertex) {
        if (owners[vertex] == 0u) continue;
        any |= owners[vertex];
        float p[3], far[kPartPoints];
        from.place(vertex, p);
        for (unsigned k = 0; k < 8u; ++k) far[k] = ((k & 1u) != 0u ? p[0] : -p[0]) + ((k & 2u) != 0u ? p[1] : -p[1]) + ((k & 4u) != 0u ? p[2] : -p[2]);
        for (unsigned k = 0; k < 6u; ++k) far[8u + k] = (k & 1u) != 0u ? p[k / 2u] : -p[k / 2u];
        for (unsigned bone = 0; bone < 8u; ++bone) {
            if ((owners[vertex] >> bone & 1u) == 0u) continue;
            for (unsigned k = 0; k < kPartPoints; ++k)
                if (far[k] > best[bone][k]) best[bone][k] = far[k], who[bone][k] = vertex;
        }
    }
    for (unsigned bone = 0; bone < 8u; ++bone) {
        if ((any >> bone & 1u) == 0u) continue;
        PartFound &found = made.found.emplace_back();
        found.bone = bone;
        for (unsigned k = 0; k < kPartPoints; ++k) {
            found.best[k] = best[bone][k];
            PartPoint &point = found.points[k];
            point = PartPoint{};
            point.vertex = who[bone][k];
            from.place(point.vertex, point.at);
            float weights[8]{};  // its (up to) four heaviest
            for (unsigned i = 0; i < from.bones; ++i) weights[i] = from.weight(point.vertex, i);
            float all = 0.0f, kept = 0.0f;
            for (const float weight : weights) all += weight;
            for (; point.bones < 4u; ++point.bones) {
                float *const next = std::max_element(std::begin(weights), std::end(weights));
                if (!(*next > 0.0f)) break;
                point.bone[point.bones] = static_cast<std::uint8_t>(next - std::begin(weights));
                point.weight[point.bones] = *next;
                kept += *next;
                *next = 0.0f;
            }
            for (unsigned i = 0; i < point.bones; ++i) point.weight[i] *= all / kept;
        }
    }
}

// A fighter's draw on the screen: the points of the model's parts that are in it, as its bones stand, from above. Most have none.
constexpr unsigned kPartWork = 4000u;       // indices gone through a frame for new models
constexpr std::size_t kModelsKept = 48u;    // then those not seen lately go
constexpr std::uint64_t kPartsAgain = 90u;  // frames; a model that has got new draws is looked at anew after so many, four times at most
void shadow_model_draw(const State &s, const DrawCall &call) {
    ShadowSpots &b = g_shadow_spots;
    if (b.spots.empty() || call.bone_matrices == nullptr) return;
    const std::uint64_t key = std::uint64_t{call.raw_count} << 32u | call.vertex_address;
    ShadowBody *const body = shadow_body(s, call, key);
    if (body == nullptr || body->model == nullptr) return;
    ShadowModel &model = *body->model;
    std::vector<ShadowModel::Known> &all = model.known;
    std::size_t number = body->next;  // (they come in the same order every frame)
    if (number >= all.size() || all[number].key != key)
        number = static_cast<std::size_t>(std::find_if(all.begin(), all.end(), [key](const ShadowModel::Known &known) { return known.key == key; }) - all.begin());
    body->next = number + 1u;
    if (model.chosen && number < all.size() && all[number].from == all[number].to) return;
    const VertexFormat format = vertex_format(call.vertex_type);
    const PartSource from{call.raw_vertices, call.raw_stride, format.position_offset, format.weight_offset, (call.vertex_type >> 7u) & 3u,
                          (call.vertex_type >> 9u) & 3u, ((call.vertex_type >> 14u) & 7u) + 1u};
    if (number == all.size()) {
        if (!body->chooses) return;
        if (model.chosen) {
            if (model.again == 4u || s.frame - model.made < kPartsAgain) return;
            ++model.again;
            model.chosen = false;
            all.clear();
            number = 0u;
        }
        if (b.work >= kPartWork) {
            model.partly = true;
            return;
        }
        b.work += static_cast<unsigned>(call.indices.empty() ? call.raw_count : call.indices.size());
        all.push_back({key, 0u, 0u, 0u});
        model.draws.resize(all.size());
        if (format.position_offset != kNoVertexField && format.weight_offset != kNoVertexField && ((call.vertex_type >> 18u) & 7u) == 0u)
            find_parts(call, from, model.draws.back());
        body->next = all.size();
    }
    if (!model.chosen) {
        ModelDraw &draw = model.draws[number];
        if (body->chooses) draw.matrices.assign(call.bone_matrices, call.bone_matrices + from.bones * 12u), draw.seen = s.frame;
        return;
    }
    const ShadowModel::Known known = all[number];
    if (((s.frame + number) & 15u) == 0u) {  // another model may lie there by now
        float place[3];
        from.place(model.points[known.from].vertex, place);
        if (std::memcmp(place, model.points[known.from].at, sizeof place) != 0) {
            model = ShadowModel{};
            model.seen = s.frame;
            model.partly = true;
            return;
        }
    }
    const auto &w = call.world;
    float rows[8][8];  // for each bone x, then z
    for (std::uint32_t bone = 0; bone < 8u; ++bone) {
        if ((known.used >> bone & 1u) == 0u) continue;
        const float *const m = call.bone_matrices + bone * 12u;
        for (int c = 0; c < 4; ++c) {
            rows[bone][c] = w[0] * m[c * 3] + w[4] * m[c * 3 + 1] + w[8] * m[c * 3 + 2];
            rows[bone][4 + c] = w[2] * m[c * 3] + w[6] * m[c * 3 + 1] + w[10] * m[c * 3 + 2];
        }
        rows[bone][3] += w[12], rows[bone][7] += w[14];
    }
    for (const PartPoint *point = model.points.data() + known.from, *const end = model.points.data() + known.to; point != end; ++point) {
        float x = 0.0f, z = 0.0f;
        for (std::uint32_t i = 0; i < point->bones; ++i) {
            const float *const row = rows[point->bone[i]];
            x += point->weight[i] * (row[0] * point->at[0] + row[1] * point->at[1] + row[2] * point->at[2] + row[3]);
            z += point->weight[i] * (row[4] * point->at[0] + row[5] * point->at[1] + row[6] * point->at[2] + row[7]);
        }
        if (std::uint8_t &got = body->got[point->part]; got < kPartPoints) body->points[point->part][got++] = {x, z};
    }
}

// The PSP's stencil is its frame buffer's alpha: a draw whose stencil test always passes and sets or clears it puts one alpha
// everywhere it covers. In an off-screen buffer something may read that: the game's bloom, a small copy of the screen, is added to
// it by the alpha its copying left (its reference, 128: half).
std::atomic<bool> g_bloom{true}, g_bloom_half{false};  // off: that alpha is 0, which adds nothing
void stencil_into_alpha(const DrawCall &call, PreparedDraw &draw) {
    const StencilState &t = call.stencil;
    if (!t.test_enabled || call.clear_mode || t.function != 1u || (t.pass != 1u && t.pass != 2u) || draw.blend || draw.depth_test ||
        draw.alpha_function != 0u || (call.pixel_mask_alpha & 0xFFu) != 0u || (draw.color_mask & 7u) != 7u)
        return;
    std::uint32_t alpha = t.pass == 2u && g_bloom.load(std::memory_order_relaxed) ? t.reference & 0xFFu : 0u;
    switch (call.target.color_format) {
    case 1u: alpha = (alpha & 0x80u) != 0u ? 0xFFu : 0u; break;
    case 2u: alpha = (alpha >> 4u) * 17u; break;
    case 3u: break;
    default: return;  // 5650 has none
    }
    if (g_bloom_half.load(std::memory_order_relaxed)) alpha /= 2u;
    draw.texture_rgb_only = true;  // the alpha is the vertices'
    draw.color_mask |= 8u;
    for (PreparedVertex &v : draw.vertices) v.color = (v.color & 0x00FFFFFFu) | alpha << 24u;
}

// The stencil of a draw into the screen: a fighter's mark (the game's own draws set it with the bit in their reference), only
// while there are shadows and until they are laid down.
StencilPlan stencil_plan(const State &s, const DrawCall &call) {
    const Shadows &h = g_shadows;
    const StencilState &t = call.stencil;
    if (!t.test_enabled || call.clear_mode || h.seen + kShadowsLately < s.frame || h.laid == s.frame || t.function != 1u || t.pass != 2u ||
        t.fail != 0u || t.depth_fail != 0u)
        return {};
    StencilPlan p;
    p.on = true;
    p.function = 1u;
    p.pass = 2u;
    p.reference = (t.reference & 0x80u) != 0u ? kShadowFighter : 0u;
    p.write = kShadowFighter;
    return p;
}

// Says once of each kind of draw that this does not know, with what it takes to add it.
void shadow_unknown(const DrawCall &call, const char *what) {
    char line[300];
    std::snprintf(line, sizeof line,
                  "shadows: a %s not known: %s, stencil %u func %u ref %u mask 0x%02X ops %u %u %u, depth %u func %u write %u, blend %u %u %u eq "
                  "%u, material 0x%08X, texture %u",
                  what, call.through ? "2D" : "3D", call.stencil.test_enabled ? 1u : 0u, static_cast<unsigned>(call.stencil.function),
                  static_cast<unsigned>(call.stencil.reference), static_cast<unsigned>(call.stencil.mask), static_cast<unsigned>(call.stencil.fail),
                  static_cast<unsigned>(call.stencil.depth_fail), static_cast<unsigned>(call.stencil.pass), call.depth.test_enabled ? 1u : 0u,
                  static_cast<unsigned>(call.depth.function), call.depth.write_enabled ? 1u : 0u, call.blend.enabled ? 1u : 0u,
                  static_cast<unsigned>(call.blend.source_factor), static_cast<unsigned>(call.blend.destination_factor),
                  static_cast<unsigned>(call.blend.equation), static_cast<unsigned>(call.material_color), call.texture.enabled ? 1u : 0u);
    char key[80];
    std::snprintf(key, sizeof key, "shadow-%s-%u-%u-%u%u%u", what, static_cast<unsigned>(call.stencil.function),
                  static_cast<unsigned>(call.stencil.reference), static_cast<unsigned>(call.stencil.fail),
                  static_cast<unsigned>(call.stencil.depth_fail), static_cast<unsigned>(call.stencil.pass));
    log_once(key, line);
}

// The buffer's clear after all, when it turns out to be for something else.
void shadow_clear(State &s) {
    Shadows &h = g_shadows;
    const bool held = h.stage != Shadows::Stage::None && h.stage != Shadows::Stage::Laid && h.frame == s.frame;
    h.stage = Shadows::Stage::None;
    if (held) submit_draw(h.clear, *h.memory);
}

// The shadows' draws: true when `call` was one of them and is done with.
bool shadow_route(State &s, const DrawCall &call, const psprecomp::GuestMemory &memory) {
    using Stage = Shadows::Stage;
    Shadows &h = g_shadows;
    const std::uint32_t target = vram_offset(call.target.color_address);
    const bool reading = call.texture.enabled && !call.clear_mode && is_vram(call.texture.address);
    if (h.stage != Stage::None && h.frame != s.frame) h.stage = Stage::None;
    if (h.stage != Stage::None) {
        const bool into = target == h.buffer, reads = reading && vram_offset(call.texture.address) == h.buffer;
        if (into && !reads && h.stage <= Stage::Drawn) {
            float grey = 0.0f;
            const ShadowDraw kind = shadow_draw(call, grey);
            if (kind != ShadowDraw::Unknown) {
                h.stage = Stage::Drawn;
                if (h.seen != s.frame) {
                    g_shadow_spots.spots.clear();
                    g_shadow_spots.bodies.clear();
                }
                h.seen = s.frame;
                if (kind == ShadowDraw::Grey && g_shadow_picture.made) shadow_piece(call, grey);
                return true;
            }
            if (call.stencil.test_enabled && !call.texture.enabled) {  // a kind not seen yet: left out, and said
                shadow_unknown(call, "draw");
                return true;
            }
        }
        const bool sprites = call.through && call.primitive == PrimitiveType::Sprites && reads;
        if (sprites && into && !call.blend.enabled && call.target.color_stride == h.clear.target.color_stride) {
            h.stage = Stage::Shrunk;
            return true;
        }
        if (sprites && !into && h.stage >= Stage::Shrunk && call.blend.enabled && call.blend.equation == 2u) {
            if (h.stage != Stage::Laid && h.seen == s.frame) {
                g_shadow_picture.due = g_shadow_picture.made && s.display_drawn;
                // (Things with rings are on the map only, and on every map.)
                const auto &spots = g_shadow_spots.spots;
                const bool map = std::any_of(spots.begin(), spots.end(), [](const ShadowSpot &spot) { return spot.rings; });
                g_shadow_picture.strength = 0u;
                for (unsigned at = 0; at < 24u; at += 8u)
                    g_shadow_picture.strength |= std::min((call.blend.fixed_source >> at & 0xFFu) * (map ? 1u : kFightDarker), 0xFFu) << at;
            }
            h.laid = s.frame;
            h.stage = Stage::Laid;
            return true;
        }
        if (into || reads) {  // something else, which finds the buffer empty
            // (EX Revenge puts the screen's picture into it, over the shadows, and makes that its grey stage: see exr_filter.)
            const bool picture = into && reading && call.texture.format == TextureFormat::Clut16;
            if (h.stage != Stage::Cleared && h.stage != Stage::Laid && !picture) shadow_unknown(call, into ? "use (drawn into)" : "use (read)");
            shadow_clear(s);
        }
    }
    // A buffer that is not the screen's, cleared to nothing: it may be for the shadows.
    if (call.clear_mode && (call.clear_flags & 7u) == 3u && call.through && !call.vertices.empty() && s.ready &&
        call.target.color_format != 3u && std::find(s.shown.begin(), s.shown.end(), target) == s.shown.end() &&
        rectangle_of(call).holds({0.0f, 0.0f, kWidth / 2.0f, kHeight / 2.0f})) {
        for (const Vertex &v : call.vertices)
            if (v.color != 0u) return false;
        shadow_clear(s);  // (another's)
        h.clear = call;
        h.memory = &memory;
        h.buffer = target;
        h.frame = s.frame;
        h.stage = Stage::Cleared;
        return true;
    }
    return false;
}

}  // namespace

void submit(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    if (g_skip_frame) return;
    State &s = state();
    if (shadow_route(s, call, memory)) {
        g_repeat.valid = false;
    } else if (holdable(s, call)) {
        if (draws_nothing(call)) {
            g_repeat.valid = false;
        } else if (g_hold_on) {
            hold(call, memory);
        } else {
            note_unheld(call);
            submit_draw(call, memory);
        }
    } else {
        if (!call.through) g_frame_3d = true;
        flush_held();
        submit_draw(call, memory);
    }
}

// A draw with the previous draw's state, from the state submit_draw worked out for that draw.
bool repeat_draw(const DrawCall &call) {
    if (!g_repeat.valid) return false;
    const bool raw = call.raw_vertices != nullptr && call.vertices.empty();
    if (!raw || call.raw_stride != g_repeat.stride) return false;
    State &s = state();
    if (!s.ready) return false;
    if (call.raw_count == 0u || call.raw_count > 0x10000u) return true;
    const Emit &e = g_repeat.e;
    if (g_repeat_opaque_by_vertices && !vertex_alpha_255(call, e.gpu.color, s.frame)) return false;
    if (e.want >= 0 && !s.scene_read.empty()) return false;
    if (e.want >= 0 && !s.offscreens[static_cast<std::size_t>(e.want)].whole) return false;
    if (e.noted_read) note_read(s, e.read_base);
    go_to(s, e.want);
    if (s.feedback_frame == s.frame && s.feedback_which == e.want)  // what it draws on is not in the last copy
        s.feedback_dirty.add(e.want >= 0 ? State::Area{static_cast<float>(call.viewport.scissor_x1),
                                                        static_cast<float>(call.viewport.scissor_y1),
                                                        static_cast<float>(call.viewport.scissor_x2) + 1.0f,
                                                        static_cast<float>(call.viewport.scissor_y2) + 1.0f}
                                         : State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    if (e.want >= 0) {
        s.offscreens[static_cast<std::size_t>(e.want)].used = s.frame;
    }
    g_offscreen_mapping = e.want >= 0;
    emit_draw(s, call, e, g_repeat_epoch);
    return true;
}

void submit_repeat(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    if (g_skip_frame) return;
    State &s = state();
    if (shadow_route(s, call, memory)) {
        g_repeat.valid = false;
    } else if (holdable(s, call)) {
        if (draws_nothing(call)) {
            g_repeat.valid = false;
        } else if (g_hold_on) {
            hold(call, memory);
        } else {
            note_unheld(call);
            submit_draw(call, memory);
        }
    } else {
        if (!call.through) g_frame_3d = true;
        flush_held();
        if (!repeat_draw(call)) submit_draw(call, memory);
    }
}

// The rest of a draw once its state is worked out: its uniforms, the batch it joins or starts, its vertices
// and indices.
void emit_draw(State &s, const DrawCall &call, const Emit &e, std::uint32_t epoch) {
    const PreparedDraw &draw = s.draw;
    const int want = e.want;
    const bool raw = e.raw;
    const GpuKey &gpu = e.gpu;
    Variant *const variant = e.variant;
    SceGxmFragmentProgram *fragment = e.fragment;
    GpuVariant *const gpu_variant = e.gpu_variant;
    SceGxmVertexProgram *const vertex_program = e.vertex_program;
    Texture *const texture = e.texture;
    const int cull = e.cull, function = e.function, write = e.write;
    std::uint32_t scissor[4] = {e.scissor[0], e.scissor[1], e.scissor[2], e.scissor[3]};
    const float(&fragment_uniforms)[8] = e.fragment_uniforms;
    const std::uint32_t sampler = e.sampler;
    GpuUniforms &uniforms = g_gpu_uniforms;
    if (want >= 0) {
        State::Offscreen &o = s.offscreens[static_cast<std::size_t>(want)];
        const unsigned nx = std::min((draw.scissor_x2 + 1u) * 2u, o.size);
        const unsigned ny = std::min((draw.scissor_y2 + 1u) * 2u, o.size);
        o.reach_x = std::max(o.reach_x, nx);
        o.reach_y = std::max(o.reach_y, ny);
    }
    if (want == -1 && draw.depth_test &&
        (s.display_scenes > 1u || (s.display_scenes == 1u && !(s.in_scene && s.scene == -1) && !g_screen.open)))
        s.depth_after_split = true;
    g_depth_nudge = 0.0f;
    if (want == -1 && draw.depth_test) {
        const float toward = draw.depth_function == 6u || draw.depth_function == 7u   ? 1.0f
                             : draw.depth_function == 4u || draw.depth_function == 5u ? -1.0f
                                                                                       : 0.0f;
        const bool layer = draw.depth_write && draw.blend && draw.textured && texture != nullptr && texture->soft;
        if (!draw.depth_write || layer) g_depth_nudge = toward * kNudgeStep * static_cast<float>(kNudgeLeast + g_nudge_layers + (layer ? 0u : kNudgeOver));
        const bool first_scene = g_screen.parts == 0u || (g_screen.parts == 1u && s.in_scene && s.scene == -1);
        if (first_scene && layer && toward != 0.0f && g_nudge_layers < kNudgeLayers) ++g_nudge_layers;
    }
    if (raw) gpu_uniforms(call, gpu, uniforms);  // keeps the last draw's when the state is the same
    if (raw && g_flat_transform) {
        if (g_flat_draws.fetch_add(1u) == 0u) log("left out a draw whose transform puts every vertex at w = 0 (a dot mid-screen)");
        return;
    }

    // The geometry.
    const std::uint32_t stride = raw ? call.raw_stride : static_cast<std::uint32_t>(sizeof(PreparedVertex));
    const std::uint32_t vertex_count = raw ? call.raw_count : static_cast<std::uint32_t>(draw.vertices.size());
    const std::uint32_t source_indices = raw ? (call.indices.empty() ? call.raw_count : static_cast<std::uint32_t>(call.indices.size()))
                                             : static_cast<std::uint32_t>(draw.indices.size());
    const std::uint32_t listed_count = raw ? triangle_list_size(call.primitive, source_indices) : source_indices;
    if (listed_count == 0u) return;
    // Most battle draws are short strips.
    const bool draw_strip = raw && call.primitive == PrimitiveType::TriangleStrip && call.indices.empty();
    const std::uint32_t index_count = draw_strip ? source_indices + 3u : listed_count;

    // In a heavy moment, into the half-size layer where it can go. What opens a scene here comes before this draw's
    // place in the buffers is chosen.
    if (want == -1 && g_layer.on) {
        if (SceGxmFragmentProgram *const program = layer_route(s, draw, call, e); program != nullptr) {
            fragment = program;
            scissor[2] = kLayerWidth - 1u;
            scissor[3] = kLayerHeight - 1u;
        }
    }
    if (want == -1 && !s.in_scene && g_layer.pending) begin_scene(s, -1);

    Batch &b = g_batch;
    const ResidentEntry *const res = raw ? resident_for(call, stride, vertex_count, s.frame) : nullptr;
    const int slab = res != nullptr ? (res->slab & 3) : -1;  // its slab; the byte's high bits are flags
    bool join;
    if (epoch != 0u && b.active && b.epoch == epoch) {
        // Only room and the uniforms can differ.
        join = b.vertex_count + vertex_count <= 0x10000u && (!raw || b.uniform_serial == uniforms.serial) &&
               b.strip == draw_strip && b.resident == slab;
    } else {
        join = b.active && b.vertex_program == vertex_program && b.fragment_program == fragment &&
               b.texture == texture && b.sampler == sampler && b.cull == cull && b.depth_function == function &&
               b.depth_write == write && b.stride == stride &&
               std::equal(std::begin(scissor), std::end(scissor), std::begin(b.scissor)) &&
               std::memcmp(b.fragment_uniforms, fragment_uniforms, sizeof fragment_uniforms) == 0 &&
               b.vertex_count + vertex_count <= 0x10000u && b.strip == draw_strip && b.resident == slab;
        if (join && raw)
            join = b.gpu_variant == gpu_variant && b.uniform_serial == uniforms.serial;
    }
    const StencilPlan stencil = want == -1 && s.scene != kLayerScene ? stencil_plan(s, call) : StencilPlan{};
    if (g_palette_draw.on || b.palette || !(b.command.stencil == stencil)) join = false;
    if (raw && stencil.reference == kShadowFighter && write != 0 && ((call.vertex_type >> 9u) & 3u) != 0u) shadow_model_draw(s, call);
    // Room: a batch's vertices are one run, so a joining draw's go straight after them.
    const std::size_t vertex_bytes = static_cast<std::size_t>(vertex_count) * stride;
    const std::size_t index_bytes = static_cast<std::size_t>(index_count) * sizeof(std::uint16_t);
    const std::size_t vertex_at = ring_vertex_at(res != nullptr, join, b.vertices, b.vertex_count, stride,
                                                 s.vertex_memory[s.buffer], s.vertex_used);
    const std::size_t index_at = join ? static_cast<std::size_t>(reinterpret_cast<std::uint8_t *>(b.indices + b.index_count) -
                                                                 s.index_memory[s.buffer])
                                      : (s.index_used + 3u) & ~std::size_t{3u};
    if (!ring_fits(res != nullptr, vertex_at, vertex_bytes, kVertexBytes) || index_at + index_bytes > s.uniforms_at) {
        log_once("frame-full", "a frame has more vertices than the buffers hold: the rest of it is left out");
        return;
    }

    if (!join) {
        flush_batch(s);
        if (!s.in_scene) begin_scene(s, want);
        Command &c = b.command;
        c = Command{};
        const std::size_t indices_to = index_at + index_bytes;
        c.vertex_program = raw ? vertex_program : s.vertex_program;
        c.fragment = fragment;
        bool room = true;
        if (raw) room = (c.vertex_uniforms = vertex_uniforms(s, indices_to, *gpu_variant, uniforms)) != nullptr;
        const bool palette_read = g_palette_draw.on && variant->clut != nullptr;
        if (g_palette_draw.on && variant->clut == nullptr)
            log_once("palette-read-program", "a palette read is drawn with a program without the lookup: its picture "
                                             "comes out unfiltered");
        if (room && (variant->alpha_reference != nullptr || variant->fog_color != nullptr || variant->blend != nullptr ||
                     palette_read))
            room = (c.fragment_uniforms = fragment_uniforms_for(s, indices_to, *variant, fragment_uniforms,
                                                                palette_read ? g_palette_draw.clut : nullptr)) != nullptr;
        if (!room) {
            log_once("frame-full", "a frame has more vertices than the buffers hold: the rest of it is left out");
            return;
        }
        if (palette_read) {
            c.paletted = true;
            c.palette = g_palette_draw.palette;
        }
        if (texture != nullptr) {
            // The sampler is part of the GXM texture: a copy with this draw's, kept for the next.
            static SceGxmTexture source{}, sampled{};
            static std::uint32_t sampled_with = ~0u;
            const bool linear = draw.linear && !palette_read;
            const std::uint32_t with = (linear ? 1u : 0u) | (draw.clamp_u ? 2u : 0u) | (draw.clamp_v ? 4u : 0u);
            if (with != sampled_with || std::memcmp(&source, &texture->gxm, sizeof source) != 0) {
                source = sampled = texture->gxm;
                sampled_with = with;
                const SceGxmTextureFilter filter = linear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
                sceGxmTextureSetMinFilter(&sampled, filter);
                sceGxmTextureSetMagFilter(&sampled, filter);
                sceGxmTextureSetUAddrMode(&sampled, draw.clamp_u ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
                sceGxmTextureSetVAddrMode(&sampled, draw.clamp_v ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
            }
            c.textured = true;
            c.texture = sampled;
        }
        c.cull = cull;
        c.depth_function = function;
        c.depth_write = write;
        std::copy(std::begin(scissor), std::end(scissor), std::begin(c.scissor));
        c.strip = draw_strip;
        c.dark = (draw.color_mask & 15u) == 0u && !stencil.on;
        c.stencil = stencil;
        if (want == -1) g_screen.reads |= e.reads;
        b.active = true;
        b.vertex_program = vertex_program;
        b.fragment_program = fragment;
        b.texture = texture;
        b.sampler = sampler;
        b.cull = cull;
        b.depth_function = function;
        b.depth_write = write;
        std::copy(std::begin(scissor), std::end(scissor), std::begin(b.scissor));
        std::memcpy(b.fragment_uniforms, fragment_uniforms, sizeof fragment_uniforms);
        b.gpu_variant = gpu_variant;
        b.uniform_serial = raw ? uniforms.serial : 0u;
        b.stride = stride;
        b.strip = draw_strip;
        b.resident = slab;
        b.palette = g_palette_draw.on;
        b.vertices = res != nullptr ? g_slabs[slab].memory : s.vertex_memory[s.buffer] + vertex_at;
        b.vertex_count = 0u;
        b.indices = reinterpret_cast<std::uint16_t *>(s.index_memory[s.buffer] + index_at);
        b.index_count = 0u;
        c.vertices = b.vertices;
        c.indices = b.indices;
    }
    b.epoch = epoch;
    if (want == -1 && call.clear_mode && clears_screen_depth(call)) b.command.clears_depth = true;
    if (want >= 0) {
        State::Offscreen &o = s.offscreens[static_cast<std::size_t>(want)];
        const auto up_to = [&](float edge) {
            return static_cast<unsigned>(std::clamp(std::ceil(2.0f * edge), 0.0f, static_cast<float>(o.size)));
        };
        g_buffer.reach_x = std::max(g_buffer.reach_x, up_to(e.writes.x1));
        g_buffer.reach_y = std::max(g_buffer.reach_y, up_to(e.writes.y1));
        if (e.makes_whole) o.whole = true;
        else if (e.extends) o.valid = e.valid;
    }

    // This draw's vertices, then its triangles, numbered on from the batch's.
    if (res == nullptr) {
        void *const into = b.vertices + static_cast<std::size_t>(b.vertex_count) * stride;
        const void *const vertices =
            raw ? static_cast<const void *>(call.raw_vertices) : static_cast<const void *>(draw.vertices.data());
        copy_vertices(into, vertices, vertex_bytes);
        if (!raw && g_depth_nudge != 0.0f) {  // PSP depth ties: CPU vertices moved as the clip matrix moves the GPU's
            auto *moved = static_cast<PreparedVertex *>(into);
            for (std::size_t i = 0; i < draw.vertices.size(); ++i)
                moved[i].z = draw.vertices[i].z + g_depth_nudge * draw.vertices[i].w;
        }
    }
    const std::uint32_t number_from = res != nullptr ? res->first : b.vertex_count;
    std::uint16_t *out = b.indices + b.index_count;
    if (draw_strip) {
        IndexOut staged(out);
        const auto first = static_cast<std::uint16_t>(number_from);
        std::uint32_t joins = 0u;
        if (b.index_count != 0u) {
            staged.one(b.indices[b.index_count - 1u]);
            staged.one(first);
            joins = 2u;
            if (((b.index_count + joins) & 1u) != 0u) {
                staged.one(first);
                joins = 3u;
            }
        }
        for (std::uint32_t i = 0; i < source_indices; ++i) staged.one(static_cast<std::uint16_t>(first + i));
        const std::uint32_t listed = staged.finish();
        b.index_count += listed;
        (void)joins;
    } else if (raw) {
        const std::uint16_t *from = call.indices.empty() ? nullptr : call.indices.data();
        const std::uint32_t listed =
            triangle_list_fast(call.primitive, from, source_indices, number_from, out);
        b.index_count += listed;
    } else {
        IndexOut staged(out);
        for (std::uint32_t i = 0; i < index_count; ++i) staged.one(static_cast<std::uint16_t>(b.vertex_count + draw.indices[i]));
        b.index_count += staged.finish();
    }
    if (res == nullptr) {
        b.vertex_count += vertex_count;
        s.vertex_used = vertex_at + vertex_bytes;
    }
    s.index_used = static_cast<std::size_t>(reinterpret_cast<std::uint8_t *>(b.indices + b.index_count) - s.index_memory[s.buffer]);
}


// Effects stretch a small glow texture over the screen and add it; most of the quad adds nothing yet is
// drawn. trim_quad cuts the quad to the part of the texture that adds something; false: none of it does.
bool trim_quad(PreparedDraw &draw, const Texture &texture, unsigned width, unsigned height) {
    if (!texture.boxes || width == 0u || height == 0u) return true;
    if (!draw.textured || draw.texture_function == 1u) return true;
    if (draw.texture_rgb_only) return true;
    // A pixel whose texel has alpha 0 has alpha 0.
    const std::uint8_t ref = draw.alpha_reference;
    const bool zero_discarded = draw.alpha_function == 6u ||
                                (draw.alpha_function == 7u && ref > 0u) || (draw.alpha_function == 2u && ref != 0u) ||
                                (draw.alpha_function == 3u && ref == 0u);
    const std::int16_t *box;
    if (zero_discarded) {
        box = texture.alpha_box;
    } else {
        if (!draw.blend || draw.blend_equation != 0u || draw.source_factor != Factor::SourceAlpha) return true;
        if (draw.depth_write) return true;
        // Added: a texel with alpha but no colour adds nothing only when the pixel's colour is the texel's times
        // the vertex's; otherwise only alpha 0 adds nothing.
        if (draw.destination_factor == Factor::One)
            box = draw.texture_function == 0u && !draw.fog && !draw.separate_specular ? texture.lit_box
                                                                                       : texture.alpha_box;
        else if (draw.destination_factor == Factor::InverseSourceAlpha)
            box = texture.alpha_box;
        else
            return true;
    }
    if (draw.vertices.size() != 4u || draw.indices.size() != 6u) return true;
    PreparedVertex *v = draw.vertices.data();
    const float w = v[0].w;
    float xa = v[0].x, xb = v[0].x, ya = v[0].y, yb = v[0].y;
    for (int i = 0; i < 4; ++i) {
        if (v[i].u < 0.0f || v[i].u > 1.0f || v[i].v < 0.0f || v[i].v > 1.0f) return true;
        if (v[i].w != w) return true;
        xa = std::min(xa, v[i].x); xb = std::max(xb, v[i].x); ya = std::min(ya, v[i].y); yb = std::max(yb, v[i].y);
    }
    if (!(xb > xa) || !(yb > ya)) return true;
    // Each corner at one of the rectangle's x and y, its u following x and v following y.
    float u_at[2] = {-1.0f, -1.0f}, v_at[2] = {-1.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        const int cx = v[i].x == xa ? 0 : v[i].x == xb ? 1 : -1, cy = v[i].y == ya ? 0 : v[i].y == yb ? 1 : -1;
        if (cx < 0 || cy < 0) return true;
        if (u_at[cx] < 0.0f) u_at[cx] = v[i].u;
        else if (u_at[cx] != v[i].u) return true;
        if (v_at[cy] < 0.0f) v_at[cy] = v[i].v;
        else if (v_at[cy] != v[i].v) return true;
    }
    if (u_at[0] == u_at[1] || v_at[0] == v_at[1]) return true;
    if (box[2] < box[0] || box[3] < box[1]) return false;  // nothing in the texture adds anything
    float keep_u0 = (static_cast<float>(box[0]) - 1.0f) / static_cast<float>(width);
    float keep_u1 = (static_cast<float>(box[2]) + 2.0f) / static_cast<float>(width);
    float keep_v0 = (static_cast<float>(box[1]) - 1.0f) / static_cast<float>(height);
    float keep_v1 = (static_cast<float>(box[3]) + 2.0f) / static_cast<float>(height);
    // A repeating texture's filter takes the far edge's texels at each edge: where the rectangle reaches one
    // edge, nothing is cut at the other.
    if (!draw.clamp_u) {
        if (box[2] >= static_cast<int>(width) - 1) keep_u0 = 0.0f;
        if (box[0] <= 0) keep_u1 = 1.0f;
    }
    if (!draw.clamp_v) {
        if (box[3] >= static_cast<int>(height) - 1) keep_v0 = 0.0f;
        if (box[1] <= 0) keep_v1 = 1.0f;
    }
    // The rectangle's x for a u, along its sides.
    const auto cut = [](float a, float b, float ua, float ub, float keep0, float keep1, float &na, float &nb,
                        float &nua, float &nub) {
        // ua at a, ub at b; keep only coordinates within [keep0, keep1].
        const float lo = std::max(std::min(ua, ub), keep0), hi = std::min(std::max(ua, ub), keep1);
        if (!(hi > lo)) return false;
        const auto at = [&](float u) { return a + (u - ua) * (b - a) / (ub - ua); };
        nua = ua < ub ? lo : hi;
        nub = ua < ub ? hi : lo;
        na = at(nua);
        nb = at(nub);
        return true;
    };
    float nxa, nxb, nua, nub, nya, nyb, nva, nvb;
    if (!cut(xa, xb, u_at[0], u_at[1], keep_u0, keep_u1, nxa, nxb, nua, nub)) return false;
    if (!cut(ya, yb, v_at[0], v_at[1], keep_v0, keep_v1, nya, nyb, nva, nvb)) return false;
    if (nxa == xa && nxb == xb && nya == ya && nyb == yb) return true;
    for (int i = 0; i < 4; ++i) {
        const bool right = v[i].x == xb, bottom = v[i].y == yb;
        v[i].x = right ? nxb : nxa;
        v[i].u = right ? nub : nua;
        v[i].y = bottom ? nyb : nya;
        v[i].v = bottom ? nvb : nva;
    }
    return true;
}

void submit_draw(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    State &s = state();
    g_repeat.valid = false;  // set again below once this draw's state is worked out
    if (!s.ready) return;
    if (call.texture.enabled && !call.clear_mode && is_vram(call.texture.address))
        late_picture(s, vram_offset(call.texture.address), memory);
    // Only draws to a buffer the game shows, and none that read a buffer the game drew.
    const std::uint32_t target = vram_offset(call.target.color_address);
    int want = -1;
    if (g_enter.valid && g_enter.target == target && g_enter.frame == s.frame &&
        g_enter.stride == call.target.color_stride && g_enter.format == call.target.color_format) {
    } else {
        g_enter.valid = false;
        if (std::find(s.drawn.begin(), s.drawn.end(), target) == s.drawn.end()) {
            if (s.drawn.size() >= 32u) s.drawn.erase(s.drawn.begin());
            s.drawn.push_back(target);
        }
        // The surface it goes to: the screen's for a shown buffer, else an off-screen one of its own.
        if (std::find(s.shown.begin(), s.shown.end(), target) == s.shown.end()) {
            // Nothing reads this buffer: leave the draw out.
            if (!unshown_wanted(s, call, target)) return;
            want = offscreen_for(s, target, call.target.color_stride, call.target.color_format);
            if (want < 0) return;
        } else {
            s.display_base[s.back] = target;
            s.display_stride[s.back] = call.target.color_stride != 0u ? call.target.color_stride : 512u;
            s.display_format[s.back] = call.target.color_format;
            g_enter = EnterMemo{true, s.frame, target, call.target.color_stride, call.target.color_format};
        }
    }
    // A texture in video memory is an ordinary texture unless it is a buffer the game draws into; then it is
    // read from that buffer's surface.
    State::Area writes;
    {  // what this draw writes: a 2D draw's vertices, else its scissor (the screen's too)
        if (call.through && !call.vertices.empty()) {
            for (const Vertex &v : call.vertices) writes.add({v.position[0], v.position[1], v.position[0], v.position[1]});
            writes = {std::max(writes.x0 - 1.0f, static_cast<float>(call.viewport.scissor_x1)),
                      std::max(writes.y0 - 1.0f, static_cast<float>(call.viewport.scissor_y1)),
                      std::min(writes.x1 + 1.0f, static_cast<float>(call.viewport.scissor_x2) + 1.0f),
                      std::min(writes.y1 + 1.0f, static_cast<float>(call.viewport.scissor_y2) + 1.0f)};
        } else {
            writes = {static_cast<float>(call.viewport.scissor_x1), static_cast<float>(call.viewport.scissor_y1),
                      static_cast<float>(call.viewport.scissor_x2) + 1.0f, static_cast<float>(call.viewport.scissor_y2) + 1.0f};
        }
    }
    if (want >= 0) {
        go_to(s, want);
        if (s.in_scene && writes.overlaps(s.scene_read)) leave_scene(s);
    }
    Source read_from;
    bool noted_read = false;
    std::uint32_t read_base = 0u;
    g_palette_draw.on = false;
    if (call.texture.enabled && !call.clear_mode && is_vram(call.texture.address)) {
        read_from = source_for(s, vram_offset(call.texture.address));
        if (read_from.which == -1 && g_layer.pending) {
            layer_settle(s);
            read_from.open = false;
        }
        if (read_from.which == -1 && want != -1 && g_screen.open) {  // the screen as drawn so far
            // The open scene of the draw's own buffer goes on after it: nothing in it has read the screen, and the screen's
            // batches do not read the buffer (go_to).
            flush_batch(s);
            if (want >= 0 && s.in_scene && s.scene == want) {
                BufferScene kept = std::exchange(g_buffer, BufferScene{});
                const State::Area written = s.scene_written, was_read = s.scene_read;
                s.in_scene = false;
                end_scene(s);
                g_buffer = std::move(kept);
                s.scene = want;
                s.in_scene = true;
                s.scene_written = written;
                s.scene_read = was_read;
            } else {
                end_scene(s);
            }
        }
        const bool drawn_into =
            std::find(s.drawn.begin(), s.drawn.end(), vram_offset(call.texture.address)) != s.drawn.end();
        if (drawn_into) {
            read_base = vram_offset(call.texture.address);
            note_read(s, read_base);
            noted_read = true;
        }
        if (read_from.which == -2 && drawn_into) return;
        // What it reads of a drawn buffer, for a 2D draw.
        State::Area read;
        const bool known = read_from.which >= 0 && call.through && !call.vertices.empty();
        bool inside = known;  // of the texture: no repeats
        if (known) {
            for (const Vertex &v : call.vertices) read.add({v.texcoord[0], v.texcoord[1], v.texcoord[0], v.texcoord[1]});
            inside = read.x0 >= 0.0f && read.y0 >= 0.0f && read.x1 <= static_cast<float>(call.texture.width) &&
                     read.y1 <= static_cast<float>(call.texture.height);
            read = {read.x0 - 2.0f, read.y0 - 2.0f, read.x1 + 2.0f, read.y1 + 2.0f};  // two texels for the filter
        }
        // A buffer in two memories gets what this draw needs of it.
        const auto have_read = [&] {
            State::Offscreen &o = s.offscreens[static_cast<std::size_t>(read_from.which)];
            if (o.whole) return;
            const State::Area part{std::max(read.x0, 0.0f), std::max(read.y0, 0.0f),
                                   std::min(read.x1, static_cast<float>(call.texture.width)),
                                   std::min(read.y1, static_cast<float>(call.texture.height))};
            if (inside && o.valid.holds(part)) return;
            complete(s, read_from.which, inside ? &part : nullptr);
        };
        if (read_from.which >= 0 && read_from.which != want) have_read();
        if (read_from.which != -2 && read_from.which == want) {
            // Into the buffer it reads from: the PSP reads what is there.
            // This frame's copy, when what it reads is in it and not drawn over since: no read to keep apart from the
            // scene's writes.
            const bool in_copy = known && s.feedback_which == want && s.feedback_frame == s.frame &&
                                 !read.overlaps(s.feedback_dirty) &&
                                 std::min(s.offscreens[static_cast<std::size_t>(want)].reach_x,
                                          s.offscreens[static_cast<std::size_t>(want)].size) <= s.feedback_w &&
                                 std::min(s.offscreens[static_cast<std::size_t>(want)].reach_y,
                                          s.offscreens[static_cast<std::size_t>(want)].size) <= s.feedback_h;
            if (want >= 0 && !in_copy) complete(s, want, nullptr);
            if (want >= 0 && known && !in_copy && !read.overlaps(writes) && !read.overlaps(s.scene_written)) {
                s.scene_read.add(read);
                log_once("rt-direct", "a draw reads the off-screen buffer it draws into without a copy (what it "
                                      "reads is apart from what its scene writes)");
            } else if (want >= 0 && known && !in_copy && swap_memory(s, read_from, cover_of(call))) {
            } else if (!feedback_copy(s, read_from, known ? &read : nullptr)) {
                log_once("rt-feedback", "no memory to copy a buffer a draw reads while drawing into it: left out");
                return;
            }
        }
    }
    if (g_taken.address != 0u && call.texture.enabled && !call.clear_mode && !is_vram(call.texture.address))
        read_from = taken_source(s, memory, call.texture);
    if (want >= 0) s.scene_written.add(writes);
    if (s.feedback_frame == s.frame && s.feedback_which == want)
        s.feedback_dirty.add(want >= 0 ? writes : State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    const bool from_render = read_from.which != -2;
    SepiaLook look;
    // EX Revenge: its first draw (the effect's buffer reading the screen's red through a palette) is replaced
    // by exr_filter. For the rest of the frame every draw into that buffer, and every draw reading it except
    // the one laying it over the screen, is left out: the effect's own lookups, inversion, blur, darkening and
    // glow. The sepia of the story's scenes begins with the same draw: replaced up to the draw that lays it over the screen.
    if (s.frame == g_sepia_frame) {
        const bool into = call.target.color_address == g_exr_buffer;
        const bool reads = call.texture.enabled && call.texture.address == g_exr_buffer;
        if (reads && !into) g_sepia_frame = ~std::uint64_t{0};
        if (into || reads) return;
    } else if (s.frame == g_exr_frame) {
        const bool into = call.target.color_address == g_exr_buffer;
        const bool reads = call.texture.enabled && call.texture.address == g_exr_buffer;
        if (into || reads) return;
    } else if (g_exr_frame + 1u == s.frame && !call.through && call.target.color_address == g_exr_buffer) {
        // If the effect ended, that buffer misses its 3D draws for this one frame.
        return;
    } else if (from_render && (read_from.which == -1 || read_from.which == -4) && want >= 0 &&
               call.texture.format == TextureFormat::Clut16 && read_from.format <= 2u && call.texture.clut_shift == 0u &&
               exr_filter(s, read_from, look = sepia_look(memory))) {
        (look.inverted ? g_exr_frame : g_sepia_frame) = s.frame;
        g_exr_buffer = call.target.color_address;
        return;
    }
    if (from_render && call.texture.format == TextureFormat::Clut16 && read_from.format <= 2u &&
        !palette_prepare(s, memory, call.texture, read_from.format)) {
        return;
    }
    Emit e;
    if (want >= 0) {
        before_draw_into(s, want, writes, cover_of(call), e);
        s.offscreens[want].used = s.frame;
    }
    // A different surface from the open scene's: end that scene.
    go_to(s, want);
    PreparedDraw &draw = s.draw;
    // The game's own vertex bytes: the GPU transforms them.
    const bool raw = call.raw_vertices != nullptr && call.vertices.empty();
    GpuKey gpu;
    bool prepared = false;
    bool made_opaque_by_vertices = false;
    // Off-screen buffers are never multisampled.
    const SceGxmMultisampleMode samples = want == -1 ? g_msaa : SCE_GXM_MULTISAMPLE_NONE;
    const bool reuse = raw && g_memo.valid && g_memo.version == call.program_version &&
                       g_memo.raw_stride == call.raw_stride && g_memo.samples == samples;
    if (!reuse) g_memo.valid = false;
    if (reuse) {
        gpu = g_memo.gpu;
        prepared = call.raw_count != 0u && call.raw_count <= 0x10000u;
    } else if (raw) {
        gpu = gpu_key(call);
        draw.vertices.clear();
        draw.indices.clear();
        prepare_draw_state(call, draw, gpu.fog, gpu_separate_specular(gpu));
        prepared = call.raw_count != 0u && call.raw_count <= 0x10000u && call.raw_stride != 0u;
    } else {
        prepared = prepare_draw(call, draw) && !draw.indices.empty();
    }
    if (!prepared) return;
    if (draw.alpha_function == 1u) {
        log_once("alpha-never", "a draw with the alpha test \"never\" left out (the PSP draws nothing of it)");
        return;
    }
    if (!raw && want >= 0) stencil_into_alpha(call, draw);
    // Into an off-screen buffer: 512 x 512 PSP pixels over its surface.
    g_offscreen_mapping = want >= 0;
    if (!raw && want >= 0) {
        for (PreparedVertex &v : draw.vertices) {
            v.x = v.x * kOffscreenScaleX + (kOffscreenScaleX - 1.0f) * v.w;
            v.y = v.y * kOffscreenScaleY + (1.0f - kOffscreenScaleY) * v.w;
        }
    }

    // A 2D sprite drawn at twice the PSP's size with a smooth filter would take a quarter of its edge pixels
    // from the neighbouring texels: its texture coordinates are pulled in by a quarter of a texel.
    const bool quad = call.through && draw.vertices.size() == 4u && call.indices.empty() &&
                      (call.primitive == PrimitiveType::TriangleStrip || call.primitive == PrimitiveType::TriangleFan);
    if (!raw && quad && draw.textured && draw.linear && call.texture.width != 0u && call.texture.height != 0u) {
        // The same for a rectangle drawn as a strip or fan: each corner's coordinate moves a quarter texel towards
        // the opposite corner's.
        const float du = 0.25f / static_cast<float>(call.texture.width), dv = 0.25f / static_cast<float>(call.texture.height);
        PreparedVertex *v = draw.vertices.data();
        float u_low = v[0].u, u_high = v[0].u, v_low = v[0].v, v_high = v[0].v;
        for (int i = 1; i < 4; ++i) {
            u_low = std::min(u_low, v[i].u); u_high = std::max(u_high, v[i].u);
            v_low = std::min(v_low, v[i].v); v_high = std::max(v_high, v[i].v);
        }
        bool rectangle = true;
        for (int i = 0; i < 4; ++i)
            rectangle = rectangle && (v[i].u == u_low || v[i].u == u_high) && (v[i].v == v_low || v[i].v == v_high);
        if (rectangle) {
            for (int i = 0; i < 4; ++i) {
                if (u_high - u_low > 4.0f * du) v[i].u += v[i].u == u_low ? du : -du;
                if (v_high - v_low > 4.0f * dv) v[i].v += v[i].v == v_low ? dv : -dv;
            }
        }
    }
    if (!raw && call.through && call.primitive == PrimitiveType::Sprites && draw.textured && draw.linear &&
        call.texture.width != 0u && call.texture.height != 0u) {
        const float du = 0.25f / static_cast<float>(call.texture.width), dv = 0.25f / static_cast<float>(call.texture.height);
        for (std::size_t i = 0; i + 3u < draw.vertices.size(); i += 4u) {
            PreparedVertex *v = &draw.vertices[i];  // corner, top right, opposite corner, bottom left
            const float u0 = v[0].u, u1 = v[2].u, v0 = v[0].v, v1 = v[2].v;
            if (std::fabs(u1 - u0) > 4.0f * du) {
                const float in = u1 > u0 ? du : -du;
                v[0].u += in; v[3].u += in; v[1].u -= in; v[2].u -= in;
            }
            if (std::fabs(v1 - v0) > 4.0f * dv) {
                const float in = v1 > v0 ? dv : -dv;
                v[0].v += in; v[1].v += in; v[2].v -= in; v[3].v -= in;
            }
        }
    }

    bool premultiplied = false;
    BlendPlan plan;
    std::uint32_t key = 0u;
    Variant *variant = nullptr;
    SceGxmFragmentProgram *fragment = nullptr;
    GpuVariant *gpu_variant = nullptr;
    SceGxmVertexProgram *vertex_program = nullptr;
    Texture *texture = nullptr;
    if (reuse) {
        premultiplied = g_memo.premultiplied;
        plan = g_memo.plan;
        key = g_memo.key;
        variant = g_memo.variant;
        fragment = g_memo.fragment;
        gpu_variant = g_memo.gpu_variant;
        vertex_program = g_memo.vertex_program;
        texture = g_memo.texture;
    } else {
        // A filtered texture whose fully transparent texels the draw never shows is kept premultiplied by alpha
        // (see PREMULTIPLIED).
        premultiplied = false;
        if (draw.textured) {
            const bool tested = draw.alpha_function == 6u || (draw.alpha_function == 7u && draw.alpha_reference != 0u);
            const bool by_alpha = draw.blend && draw.blend_equation == 0u && draw.source_factor == Factor::SourceAlpha;
            premultiplied = draw.linear && !draw.texture_rgb_only && (tested || by_alpha) && !from_render;
        }
        // Its alpha is 1.0 when both its vertices' and its texture's are.
        if (draw.blend || draw.alpha_function != 0u) {
            const std::uint8_t ref = draw.alpha_reference;
            const unsigned f = draw.alpha_function;
            const bool passes = f == 0u || f == 7u || ((f == 2u || f == 5u) && ref == 0xFFu) ||
                                ((f == 3u || f == 6u) && ref != 0xFFu);
            const bool blend_ok = !draw.double_alpha &&
                                  (!draw.blend || (draw.blend_equation == 0u && draw.source_factor == Factor::SourceAlpha &&
                                                   draw.destination_factor == Factor::InverseSourceAlpha));
            bool by_vertices = false;
            bool one = !from_render && blend_ok && passes;
            if (one) {
                if (raw) {
                    const bool material_one = (call.material_color >> 24u) == 0xFFu;
                    const bool from_vertex = gpu.color != 0u && (!gpu.lit || (gpu.mask & 1u) != 0u);
                    const bool light_one = !gpu.lit || (call.lighting.ambient_alpha & 0xFFu) == 0xFFu;
                    if (!light_one || (!from_vertex && !material_one)) one = false;
                    else if (from_vertex && gpu.color != 4u) one = by_vertices = vertex_alpha_255(call, gpu.color, s.frame);
                } else {
                    std::uint32_t all = 0xFFFFFFFFu;
                    for (const PreparedVertex &v : draw.vertices) all &= v.color;
                    one = !draw.vertices.empty() && (all >> 24u) == 0xFFu;
                }
                if (one && draw.textured && !draw.texture_rgb_only && draw.texture_function != 1u) {
                    texture = texture_for(call, memory, premultiplied);
                    if (texture == nullptr || !texture->usable) return;
                    one = texture->opaque;
                    // Or every texel it can sample is, for a 2D draw (the HUD's parts of atlases).
                    if (!one && footprint_opaque(call, draw, memory)) one = true;
                }
            }
            if (one) {
                draw.blend = false;
                draw.alpha_function = 0u;
                made_opaque_by_vertices = by_vertices;
            }
        }
        // A program that keeps the alpha there needs what is under it, and the GPU then shades that too. The game tests the stencil in
        // nearly every draw of the stage and the fighters; nothing reads the screen's alpha.
        if (want == -1 && !draw.blend && draw.alpha_function == 0u && (draw.color_mask & 7u) == 7u) draw.color_mask |= 8u;
        plan = plan_blend(draw, call);
        key = variant_key(draw, plan, premultiplied);
        if (g_palette_draw.on && draw.textured)
            key = (key & ~(1u << 16u)) | (1u << 17u) | (g_palette_draw.buffer_format << 18u);
        variant = variant_for(key);
        if (variant == nullptr || !variant->usable) return;
        fragment = fragment_program_for(draw, *variant, key, plan, samples);
        if (fragment == nullptr) return;
        gpu_variant = nullptr;
        vertex_program = s.vertex_program;
        if (raw) {
            gpu_variant = gpu_variant_for(gpu);
            vertex_program = nullptr;
            if (gpu_variant != nullptr && gpu_variant->usable)
                vertex_program = gpu_program_for(*gpu_variant, call.vertex_type, call.raw_stride);
            if (vertex_program == nullptr) return;
        }
        if (draw.textured && texture == nullptr) {
            texture = from_render ? render_texture(s, call, read_from, memory) : texture_for(call, memory, premultiplied);
            if (texture == nullptr || !texture->usable) return;
        }
        if (raw) {
            if (!made_opaque_by_vertices)
            g_memo = DrawMemo{true, call.program_version, call.raw_stride, gpu, premultiplied, plan, key, variant,
                              fragment, gpu_variant, vertex_program, texture, samples};
        }
    }

    int cull = SCE_GXM_CULL_NONE;
    if (draw.cull) {
        // The faces kept are clockwise on the screen; GXM is told which to drop.
        const bool keep_clockwise = draw.front_clockwise;
        cull = keep_clockwise ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_CW;
    }
    const int function = draw.depth_test ? depth_function(draw.depth_function) : SCE_GXM_DEPTH_FUNC_ALWAYS;
    const int write = draw.depth_test && draw.depth_write ? 1 : 0;
    const std::uint32_t edge = want >= 0 ? s.offscreens[static_cast<std::size_t>(want)].size / 2u : 0u;
    const std::uint32_t last_x = want >= 0 ? edge - 1u : 479u, last_y = want >= 0 ? edge - 1u : 271u;
    const std::uint32_t scissor[4] = {std::min(draw.scissor_x1, last_x) * 2u, std::min(draw.scissor_y1, last_y) * 2u,
                                      std::min(draw.scissor_x2, last_x) * 2u + 1u,
                                      std::min(draw.scissor_y2, last_y) * 2u + 1u};
    float fragment_uniforms[8] = {};
    fragment_uniforms[0] = static_cast<float>(draw.alpha_reference) / 255.0f;
    fragment_uniforms[1] = static_cast<float>(draw.fog_color & 0xFFu) / 255.0f;
    fragment_uniforms[2] = static_cast<float>((draw.fog_color >> 8u) & 0xFFu) / 255.0f;
    fragment_uniforms[3] = static_cast<float>((draw.fog_color >> 16u) & 0xFFu) / 255.0f;
    std::copy(std::begin(plan.uniform), std::end(plan.uniform), fragment_uniforms + 4);
    const std::uint32_t sampler = texture == nullptr ? 0u
                                                     : 1u | (draw.linear ? 2u : 0u) | (draw.clamp_u ? 4u : 0u) |
                                                           (draw.clamp_v ? 8u : 0u);
    if (!raw && texture != nullptr && !trim_quad(draw, *texture, call.texture.width, call.texture.height)) return;
    e.want = want;
    e.writes = writes;
    if (read_from.which >= 0) e.reads = 1u << read_from.which;
    if (from_render && read_from.memory == s.feedback_memory) e.reads |= kReadsCopy;
    e.raw = raw;
    e.gpu = gpu;
    e.variant = variant;
    e.fragment = fragment;
    e.key = key;
    e.gpu_variant = gpu_variant;
    e.vertex_program = vertex_program;
    e.texture = texture;
    e.cull = cull;
    e.function = function;
    e.write = write;
    std::copy(std::begin(scissor), std::end(scissor), std::begin(e.scissor));
    std::copy(std::begin(fragment_uniforms), std::end(fragment_uniforms), std::begin(e.fragment_uniforms));
    e.sampler = sampler;
    e.read_base = read_base;
    e.noted_read = noted_read;
    e.unshown = want >= 0;
    e.target = target;
    // Kept for the following draws with the same state: GPU-vertex draws only.
    std::uint32_t epoch = 0u;
    if (raw) {
        g_repeat.e = e;
        g_repeat_opaque_by_vertices = made_opaque_by_vertices;
        g_repeat.stride = call.raw_stride;
        g_repeat.valid = true;
        if (++g_repeat_epoch == 0u) g_repeat_epoch = 1u;
        epoch = g_repeat_epoch;
    }
    emit_draw(s, call, e, epoch);
}

namespace {
// A hash of a paletted texture's palette; 0 for any other texture.
std::uint64_t palette_hash(const psprecomp::GuestMemory &memory, const TextureState &t) {
    const bool indexed = t.format == TextureFormat::Clut4 || t.format == TextureFormat::Clut8 ||
                         t.format == TextureFormat::Clut16 || t.format == TextureFormat::Clut32;
    if (!indexed || t.clut_address == 0u) return 0u;
    const std::uint32_t bytes = std::min<std::uint32_t>(std::max<std::uint32_t>(t.clut_load_bytes, 4u), 1024u);
    std::uint64_t h = 0xCBF29CE484222325ull ^ t.clut_address;
    if (const std::uint8_t *p = memory.raw_pointer(t.clut_address, bytes)) {
        for (std::uint32_t i = 0; i + 4u <= bytes; i += 4u) {
            std::uint32_t w;
            std::memcpy(&w, p + i, 4u);
            h = (h ^ w) * 0x100000001B3ull;
        }
    }
    return h;
}
} // namespace

void flip(std::uint32_t displayed_address) {
    flush_held();
    g_hold_on = g_hold_next && g_frame_3d && g_hold_allowed.load(std::memory_order_relaxed);
    g_hold_next = false;
    g_frame_3d = false;
    State &s = state();
    if (!s.ready) return;
    if (g_skip_frame) {
        forget_last_draw();
        g_skip_frame = vita::dialog_covers_game();
        return;
    }
    if (g_shadows.stage == Shadows::Stage::Cleared) shadow_clear(s);
    g_shadows.stage = Shadows::Stage::None;
    flush_batch(s);
    forget_last_draw();
    const std::uint32_t shown = vram_offset(displayed_address);
    const bool video = (displayed_address & 0xFF000000u) == 0u || is_vram(displayed_address);
    if (video && std::find(s.shown.begin(), s.shown.end(), shown) == s.shown.end()) {
        if (s.shown.size() >= 4u) s.shown.erase(s.shown.begin());
        s.shown.push_back(shown);
    }
    s.list_textures.clear();
    std::unique_lock written_guard(g_written_lock);
    g_written.erase(std::remove_if(g_written.begin(), g_written.end(),
                                   [&s](const Written &w) { return w.frame + 2u < s.frame; }),
                    g_written.end());
    written_guard.unlock();
    const std::uint64_t flip_start = now_us();
    if (g_shadow_picture.due) end_scene(s);  // nothing read the screen after them
    if (g_shadow_picture.waiting && !g_screen.open) begin_scene(s, -1);
    layer_settle(s, true);
    end_scene(s, true);
    g_shadow_picture.due = g_shadow_picture.waiting = false;
    g_shadow_spots.spots.clear();
    g_shadow_spots.bodies.clear();
    g_shadow_spots.work = 0u;
    if (g_shadow_spots.models.size() > kModelsKept)
        std::erase_if(g_shadow_spots.models, [&s](const auto &entry) { return entry.second.seen + 60u < s.frame; });
    const bool drawn = s.display_drawn;
    s.display_drawn = false;
    g_screen.parts = 0u;
    g_screen.depth_in_memory = false;
    s.display_scenes = 0u;
    g_nudge_layers = 0u;
    if (s.depth_after_split) s.split_left = kSplitFrames;
    else if (s.split_left != 0u) --s.split_left;
    s.split = s.split_left != 0u;
    s.depth_after_split = false;
    layer_flip(s, flip_start);

    // The first picture takes the screen from the status screen.
    static bool first = true;
    if (first && drawn) {
        first = false;
        vita::show_game_picture(true);
    }
    // Nothing drawn on the screen: what is there stays, but the frame still ends.
    if (!drawn) {
        if (s.frame_scenes != 0u) sceGxmFinish(s.context);
    } else if (vita::dialog_is_open()) {
        sceGxmFinish(s.context);
    } else {
        // Queued whether or not the game's picture is shown: the display callback puts it on the screen only when it
        // is.
        sceGxmPadHeartbeat(&s.display_surface[s.back], s.display_sync[s.back]);
        const DisplayData data{s.display_data[s.back], now_us()};
        sceGxmDisplayQueueAddEntry(s.display_sync[s.front], s.display_sync[s.back], &data);
        s.front = s.back;
        s.back = (s.back + 1u) % s.display_count;
    }
    static bool msaa_stuck = false;
    unsigned msaa_most = !g_msaa_wanted.load() ? 0u : s.targets[2] != nullptr ? 2u : 1u;
#if defined(D012_RENDERER_TEST)
    msaa_most = std::min(msaa_most, g_msaa_most);
#endif
    auto msaa_now = static_cast<SceGxmMultisampleMode>(msaa_level(flip_start, msaa_most));
#if defined(D012_RENDERER_TEST)
    if (g_msaa_held) msaa_now = static_cast<SceGxmMultisampleMode>(msaa_most);
#endif
    if (!msaa_stuck && msaa_now != g_msaa) {
        // Between frames: the next one is drawn with the other setting. The GPU need not have finished: a scene takes
        // its surfaces as they are when it begins, and a frame's first scene does not load the depth.
        const SceGxmMultisampleMode before = g_msaa;
        g_msaa = msaa_now;
        if (apply_msaa(s) < 0) {
            g_msaa = before;
            apply_msaa(s);
            log("multisampling could not be switched");
            msaa_stuck = true;
        }
    }
    if (!s.ready) return;
    s.buffer = (s.buffer + 1u) % kFrameBuffers;
    s.vertex_used = s.index_used = 0u;
    s.uniforms_at = kIndexBytes;
    s.frame_scenes = 0u;
    static std::uint32_t overlays_seen = 0u;
    if (const std::uint32_t now_overlays = portablekit::overlay_generation(); now_overlays != overlays_seen) {
        overlays_seen = now_overlays;
        if (g_resident_count != 0u) {
            sceGxmFinish(s.context);
            resident_reset();
        }
    }
    ++s.frame;
    if (s.frame % 32u == 0u) evict(s, 300u);
    g_skip_frame = vita::dialog_covers_game();
}

void block_transfer(const BlockTransfer &t, psprecomp::GuestMemory &memory) {
    flush_held();
    if (g_skip_frame) return;
    State &s = state();
    if (!s.ready || t.width == 0u || t.height == 0u || !is_vram(t.source)) return;
    if (!is_vram(t.destination)) {
        take_picture(s, t, memory);
        return;
    }
    note_read(s, vram_offset(t.source));
    Source from = source_for(s, vram_offset(t.source));
    if (from.which == -4) from.which = -1;  // the picture shown is the screen, for a transfer
    if (from.which == -2) return;  // not a drawn buffer: guest memory has it
    if (bytes_per_pixel(from.format) != t.bytes_per_pixel || from.stride != t.source_stride) {
        log_once("rt-transfer-layout", "a copy out of a drawn buffer laid out differently from it: left to guest memory");
        return;
    }
    // Where it goes: a drawn buffer that holds the destination, else one of its own.
    const std::uint32_t destination = vram_offset(t.destination);
    Source to = source_for(s, destination);
    if (to.which == -4) to.which = -1;
    if (to.which == -2) {
        const std::uint32_t format = t.bytes_per_pixel == 4u ? 3u : from.format;
        const int made = offscreen_for(s, destination, t.destination_stride, format);
        if (made < 0) return;
        if (std::find(s.drawn.begin(), s.drawn.end(), destination) == s.drawn.end()) {
            if (s.drawn.size() >= 32u) s.drawn.erase(s.drawn.begin());
            s.drawn.push_back(destination);
            g_enter.valid = false;  // it may have pushed the last draw's target out
        }
        to = source_for(s, destination);
        if (to.which == -2) return;
        // Making it may have taken over the source's surface: look the source up again.
        from = source_for(s, vram_offset(t.source));
        if (from.which == -2 || from.which == to.which) return;
    } else if (to.stride != t.destination_stride || bytes_per_pixel(to.format) != t.bytes_per_pixel) {
        log_once("rt-transfer-layout-2", "a copy into a drawn buffer laid out differently from it: left to guest memory");
        return;
    }
    const std::uint32_t sx = from.x + t.source_x, sy = from.y + t.source_y;
    const std::uint32_t dx = to.x + t.destination_x, dy = to.y + t.destination_y;
    if (2u * (sx + t.width) > from.extent || 2u * (dx + t.width) > to.extent || 2u * (sy + t.height) > from.extent ||
        2u * (dy + t.height) > to.extent)
        return;
    // The GPU must have drawn the source: end the open scene and wait for the GPU.
    layer_settle(s);
    complete_all(s);
    end_scene(s);
    sceGxmFinish(s.context);
    const std::size_t row_bytes = 2u * t.width * 4u;
    for (std::uint32_t row = 0; row < 2u * t.height; ++row) {
        std::memmove(static_cast<std::uint8_t *>(to.memory) + (static_cast<std::size_t>(2u * dy + row) * to.pitch + 2u * dx) * 4u,
                     static_cast<const std::uint8_t *>(from.memory) + (static_cast<std::size_t>(2u * sy + row) * from.pitch + 2u * sx) * 4u,
                     row_bytes);
    }
    static unsigned logged = 0u;
    if (logged < 24u) {
        ++logged;
        log("copied a drawn buffer on the GPU's side: 0x" + hex(t.source) + " to 0x" + hex(t.destination) + ", " +
            std::to_string(t.width) + "x" + std::to_string(t.height));
    }
}

void guest_memory_replaced() {
    State &s = state();
    sceGxmFinish(s.context);
    resident_reset();
    forget_last_draw();
    s.known.clear();
    s.list_textures.clear();
    s.unshown.clear();
    g_alpha_memo.clear();
    g_shadow_spots.bodies.clear();
    g_shadow_spots.spots.clear();
    g_shadow_spots.models.clear();
    g_taken.address = 0u;
}

void note_texture_write(std::uint32_t address, std::uint32_t size) {
    const std::uint32_t start = address & 0x3FFFFFFFu, end = start + size;
    const std::uint64_t frame = state().frame;
    std::lock_guard guard(g_written_lock);
    for (Written &w : g_written) {
        // The same buffer again: one range.
        if (w.start <= end && start <= w.end) {
            w.start = std::min(w.start, start);
            w.end = std::max(w.end, end);
            w.frame = frame;
            return;
        }
    }
    if (g_written.size() < 64u) g_written.push_back(Written{start, end, frame});
}

bool last_picture(const std::uint32_t *&pixels, unsigned &stride) {
    void *picture = g_last_picture.load();
    if (picture == nullptr) return false;
    pixels = static_cast<const std::uint32_t *>(picture);
    stride = kStride;
    return true;
}

bool render_thread() { return g_render_thread.load(); }
void set_render_thread(bool on) { g_render_thread.store(on); }

bool gpu_vertices() { return state().ready && !g_gpu_failed.load(); }

bool msaa() { return g_msaa_wanted.load(); }
bool bloom() { return g_bloom.load(); }
void set_bloom(bool on) {
    if (g_bloom.exchange(on) != on) log(on ? "bloom on" : "bloom off");
}
bool bloom_half() { return g_bloom_half.load(); }
void set_bloom_half(bool on) {
    if (g_bloom_half.exchange(on) != on) log(on ? "bloom at half its strength" : "bloom at the PSP's strength");
}
void set_hold_allowed(bool on) { g_hold_allowed.store(on); }
void set_msaa(bool on) { g_msaa_wanted.store(on); }

#if defined(D012_RENDERER_TEST)
void hold_msaa(bool on) { g_msaa_held = on; }
void set_msaa_most(unsigned most) { g_msaa_most = most; }
void set_half_glow(bool on) { g_layer_wanted = on; }
void set_joined_screen(bool on) { g_join = on; }
void set_read_lately(unsigned frames) { kReadLately = frames; }
void set_copies_over(unsigned frames) { kCopiesOver = frames; }
#endif

} // namespace portablekit::gpu::gxm

#endif
