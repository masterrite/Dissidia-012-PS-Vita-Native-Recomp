// The PS Vita's renderer, first slice: the GE's draws to the frame buffers the game shows, at 960 x 544,
// through GXM directly.
//
// How it works: - draw_prep.cpp does everything per vertex on the CPU, so one vertex program serves every
// draw; - the fragment program is one of a family generated from kFragmentSource by #defines, built the first
// time a draw needs it; - programs are compiled by Sony's own compiler module and the result kept in
// ux0:data/D012/shaders, so the compiler is only needed the first time each one is seen; - textures are
// decoded to RGBA8888 on the CPU into one block of video memory, keyed by their contents.
//
// Not done yet: draws to buffers the game does not show, the stencil, lines and points, the blend constant,
// CPU-written frames, mipmaps.

#if defined(__vita__)

#include "gpu/gxm_renderer.hpp"
#include "overlays.hpp"

#include "gpu/draw_prep.hpp"
#include "gpu/gxm_geometry.hpp"
#include "gpu/held_depth.hpp"
#include "gpu/texture_decode.hpp"
#include "kernel/iso_image.hpp"
#include "kernel/stall_watchdog.hpp"
#include "perf/frame_stats.hpp"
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
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <thread>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace portablekit {
void take_stick_stats(std::uint64_t &lookups, std::uint64_t &microseconds);  // hle_io.cpp
}

std::string portablekit_heap_line();

#include "bench/timed_tests.hpp"
#include "platform/vita_build.hpp"

namespace portablekit::gpu::gxm {
namespace {

// What the renderer's thread is in.
std::atomic<std::uint8_t> g_stage{0u};
std::atomic<std::uint32_t> g_stage_samples[static_cast<std::size_t>(Stage::Count)]{};
struct StageScope {
    std::uint8_t before;
    explicit StageScope(Stage stage) noexcept : before(g_stage.exchange(static_cast<std::uint8_t>(stage), std::memory_order_relaxed)) {}
    ~StageScope() { g_stage.store(before, std::memory_order_relaxed); }
};
inline void stage(Stage to) noexcept { g_stage.store(static_cast<std::uint8_t>(to), std::memory_order_relaxed); }

constexpr unsigned kWidth = 960u, kHeight = 544u, kStride = 1024u;
// Rows of every surface's memory: a PSP buffer of up to 512 x 512 at twice the size.
constexpr unsigned kSurfaceRows = 1024u;
constexpr unsigned kDisplayBuffers = 3u;
constexpr unsigned kFrameBuffers = 3u;  // vertex and index buffers in rotation
constexpr unsigned kKeepDepthFrames = 60u;  // see flip()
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

// The same pipeline with its colour maths in half precision: the SGX runs 16-bit floating point faster, and
// half precision is finer than the 8 bits a channel the screen keeps, so a colour can differ from the float
// program's by one step in 255 at most, rarely.
const char kFragmentSourceHalf[] = R"(
half4 main(
    float2 vTexcoord : TEXCOORD0, float4 vColor : COLOR0, float4 vExtra : TEXCOORD1,
    uniform sampler2D uTexture, uniform float uAlphaRef, uniform float3 uFogColor, uniform float4 uBlend) : COLOR
{
    const half one = (half)1.0;
    half4 color = (half4)vColor;
#if TEXTURED
    half4 t = (half4)tex2D(uTexture, vTexcoord);
#if PREMULTIPLIED
    t.rgb = t.a > (half)0.0 ? t.rgb / t.a : t.rgb;
#endif
#if RGB_ONLY
    t.a = one;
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
    color.rgb = min(color.rgb * (half)2.0, one);
#endif
#endif
#if SPECULAR
    color.rgb = min(color.rgb + (half3)vExtra.rgb, one);
#endif
#if FOG
    const half3 fog = (half3)uFogColor;
    color.rgb = fog + (color.rgb - fog) * (half)saturate(vExtra.a);
#endif
    const half reference = (half)uAlphaRef;
#if ALPHA_FUNCTION == 1
    discard;  // ("never": such draws are left out before a program is chosen, graphics test 155)
#elif ALPHA_FUNCTION == 2
    if (abs(color.a - reference) >= (half)0.002) discard;
#elif ALPHA_FUNCTION == 3
    if (abs(color.a - reference) < (half)0.002) discard;
#elif ALPHA_FUNCTION == 4
    if (color.a >= reference) discard;
#elif ALPHA_FUNCTION == 5
    if (color.a > reference) discard;
#elif ALPHA_FUNCTION == 6
    if (color.a <= reference) discard;
#elif ALPHA_FUNCTION == 7
    if (color.a < reference) discard;
#endif
#if DOUBLE_ALPHA
    color.a = min(color.a * (half)2.0, one);
#endif
#if SRC_PREMUL == 1
    color.rgb = color.rgb * (half3)uBlend.rgb;
#elif SRC_PREMUL == 2
    color.rgb = color.rgb * color.a;
#elif SRC_PREMUL == 3
    color.rgb = color.rgb * (one - color.a);
#elif SRC_PREMUL == 4
    color.rgb = half3((half)0.0, (half)0.0, (half)0.0);
#endif
#if ALPHA_CONST
    color.a = (half)uBlend.a;
#endif
    return color;
}
)";

void log(const std::string &line) { std::cerr << "[gxm] " << line << std::endl; }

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

// Where the frame's vertex and index buffers live.
enum class Placement : std::uint8_t { Cached, Uncached, Video };
const char *placement_name(Placement p) {
    return p == Placement::Cached ? "cached" : p == Placement::Video ? "video" : "uncached";
}
std::atomic<int> g_geometry_wanted{static_cast<int>(Placement::Uncached)};
std::atomic<bool> g_depth_video_wanted{true};
// The rest only on the renderer's thread.
bool g_memory_override = false;
Placement g_override_geometry = Placement::Uncached;
bool g_override_depth_video = true;
Placement g_geometry_asked = Placement::Uncached;
bool g_depth_asked = true;
Placement g_buffer_placement[kFrameBuffers]{};  // each frame's vertex and index buffers
std::atomic<bool> g_pipe_cache_wanted{true};
bool g_override_pipe_cache = true;
std::atomic<bool> g_pipe_cache_now{true};
std::atomic<bool> g_half_wanted{true};
std::atomic<bool> g_direct_wanted{true};
// The Settings page's choices.
std::atomic<bool> g_trim_wanted{true}, g_expand_wanted{true};
std::atomic<bool> g_opaque_wanted{true};
std::atomic<bool> g_opaque_vertices_wanted{true};
std::uint64_t g_time_opaque = 0u;  // (stats: draws a frame made opaque)
// Every vertex of a GPU-vertex draw has colour alpha 255: 8888, its top byte; 4444, its top nibble; 5551, its
// top bit.
struct AlphaMemo {
    std::uint64_t frame{};
    std::uint32_t below{};  // (the vertex found below 255, for a "not")
    bool all{};
};
std::unordered_map<std::uint64_t, AlphaMemo> g_alpha_memo;
std::uint64_t g_time_alpha_scans = 0u, g_time_alpha_reuses = 0u;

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
            ++g_time_alpha_reuses;
            return m.all;
        }
    }
    ++g_time_alpha_scans;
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
enum OpaqueWhy : int { kOpaqueVertexColour, kOpaqueTexture, kOpaqueMaterial, kOpaqueBlend, kOpaqueAlphaTest,
                       kOpaqueOtherBuffer, kOpaqueWhyCount };
std::uint64_t g_opaque_why[kOpaqueWhyCount]{}, g_opaque_why_vertices[kOpaqueWhyCount]{};
std::uint64_t g_opaque_vertex_alpha_255 = 0u, g_opaque_vertex_alpha_255_vertices = 0u;
std::uint64_t g_time_trimmed = 0u, g_time_trimmed_out = 0u;
double g_time_trimmed_pixels = 0.0;
enum TrimWhy : int {
    kTrimNoBoxes = 1, kTrimFunction, kTrimTextureAlpha, kTrimFog, kTrimBlend, kTrimDestination, kTrimDepthWrite,
    kTrimShape, kTrimCoordinates, kTrimNotRectangle, kTrimWhole, kTrimWhyCount
};
std::uint64_t g_trim_why[kTrimWhyCount]{};
std::uint64_t g_no_boxes_why[5]{};
std::uint64_t g_time_direct_reads = 0u;  // (stats: such draws)
std::atomic<bool> g_short_wanted{true};
std::atomic<bool> g_exact_alpha_wanted{true};
bool half_in_effect() { return g_half_wanted.load(std::memory_order_relaxed); }
bool exact_alpha_in_effect() { return g_exact_alpha_wanted.load(std::memory_order_relaxed); }
std::atomic<bool> g_grouped_wanted{true};
bool g_override_grouped = true;
std::atomic<bool> g_grouped_now{true};
// Each thread counts its own frames, so each drops whole frames.
std::uint8_t g_override_work = 0u;
std::atomic<std::uint8_t> g_cpu_work_now{0u};
bool g_work_gpu_off = false;  // (the GPU's draws turned off by the test, not the map test)
std::atomic<std::uint64_t> g_time_followers{0u};  // draws drawn as followers (stats)
Placement g_geometry_placement = Placement::Uncached;  // all of them (g_geometry_mixed: not all the same)
bool g_geometry_mixed = false;
bool g_depth_in_video = false;  // the screen's depth buffer

void *geometry_alloc(Placement placement, std::size_t size, const char *name) {
    const SceKernelMemBlockType type = placement == Placement::Cached ? SCE_KERNEL_MEMBLOCK_TYPE_USER_RW
                                       : placement == Placement::Video ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
                                                                        : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE;
    return gpu_alloc(type, size, SCE_GXM_MEMORY_ATTRIB_READ, name);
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
    std::uint64_t pad_us;   // when the game read the pad for this picture (0: unknown)
    std::uint64_t flip_us;  // when the game flipped to it
};

struct Variant {
    std::vector<std::uint8_t> program;  // the compiled program: GXM keeps pointers into it
    SceGxmShaderPatcherId id{};
    const SceGxmProgramParameter *alpha_reference{};
    const SceGxmProgramParameter *fog_color{};
    const SceGxmProgramParameter *blend{};
    const SceGxmProgramParameter *clut{};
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
    std::uint8_t box_why{3};
    bool opaque{};
};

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

struct State {
    bool ready{};
    SceGxmContext *context{};
    SceGxmRenderTarget *target{};
    SceGxmRenderTarget *targets[2]{};  // without and with 4x multisampling
    void *depth_memory{};
    // The main-memory one exists only while used.
    void *depth_video_memory{};
    void *depth_main_memory{};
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

    Arena arena;
    std::unordered_map<std::uint64_t, Texture> textures;
    std::unordered_map<std::uint64_t, Texture *> list_textures;
    // What each texture state last turned out to be, kept from frame to frame: its contents are hashed in
    // full one frame in four, and in between only sampled.
    struct Known {
        std::uint64_t key{};
        Texture *texture{};
        std::uint32_t sample{};
        std::uint64_t palette{};
        std::uint16_t changes{};
    };
    std::unordered_map<std::uint64_t, Known> known;
    std::uint32_t full_check_frames{};  // frames left in which every texture is hashed in full
    std::vector<std::uint32_t> decoded;

    // Buffers the game draws into without showing them: each a surface of its own at the internal scale,
    // square: `size` pixels over memory `pitch` pixels a row and `pitch` rows.
    struct Offscreen {
        std::uint32_t base{}, stride{}, format{};  // video memory offset, pixels a row, 0:5650 .. 3:8888
        unsigned size{};                            // its surface: size x size pixels (512 or 1024)
        unsigned pitch{};                           // its memory: pitch x pitch pixels, pitch a row (>= size)
        void *memory{};
        SceGxmColorSurface surface{};
        std::uint64_t used{};
        // How far its draws have reached, across and down, in surface pixels: each scene's target is the
        // smallest that covers it.
        unsigned reach_x{}, reach_y{};
    };
    std::vector<Offscreen> offscreens;
    bool scene_short = false;
    unsigned scene_w = 0u, scene_h = 0u;  // (its target's size)
    SceGxmRenderTarget *offscreen_fit[2]{};  // 128 and 256 square
    // An off-screen scene's areas, in the buffer's PSP pixels: what its draws write, and what its draws read
    // of the same buffer directly.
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
    };
    Area scene_written, scene_read;
    Area feedback_dirty;
    // Draws into it reach the GPU only while something reads it: render to texture when, and only when,
    // needed.
    struct Unshown {
        std::uint32_t base{}, stride{};
        std::uint64_t first{}, last{}, read{};
        bool ever_read{};
        std::uint32_t draws{}, kept{}, reads{};  // over the current report
    };
    std::vector<Unshown> unshown;
    // Off-screen render targets, square: [0] 512 x 512, [1] 1024 x 1024.
    SceGxmRenderTarget *offscreen_targets[3]{};
    SceGxmRenderTarget *feedback_target{};  // the copy scene's (begin_scene(-3))
    // The off-screen scenes' depth buffers, one per target size, in video memory where it has room: [0] made
    // at start, [1] when a 1024 surface is first wanted.
    SceGxmDepthStencilSurface offscreen_depth[2]{};
    void *offscreen_depth_memory[2]{};
    // Views of drawn buffers as textures.
    struct RenderTexture {
        const void *data{};
        unsigned width{}, height{}, pitch{};
        bool opaque{};
        std::unique_ptr<Texture> texture;
    };
    std::vector<RenderTexture> render_textures;
    // A copy of a buffer a draw reads while drawing into it, made once a frame.
    void *feedback_memory{};
    void *palette_slots{};
    unsigned palette_slot{};
    int feedback_which{-3};
    std::uint64_t feedback_frame{~std::uint64_t{0}};
    unsigned feedback_w{}, feedback_h{};  // the part copied, in surface pixels from the top left
    int scene{-2};               // the surface the open scene draws to: -1 the screen, 0.. an off-screen one
    bool display_drawn{};
    unsigned display_scenes{};   // scenes on it this frame
    unsigned split_frames{};     // (unused)
    bool keep_depth{};           // the screen's depth is kept between its scenes this frame
    unsigned keep_depth_frames{};  // frames it stays kept (kKeepDepthFrames after the last that needed it)
    unsigned frame_scenes{};
    bool depth_after_split{};    // a depth-tested draw came after the screen's first scene this frame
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

SceGxmMultisampleMode g_msaa = SCE_GXM_MULTISAMPLE_NONE;
std::atomic<bool> g_texture16_wanted{true};
// Paletted textures kept paletted on the GPU.
std::atomic<bool> g_palette_textures{true};
std::atomic<std::uint32_t> g_stat_draws{0}, g_stat_skipped{0}, g_stat_textures{0}, g_stat_texture_kib{0},
    g_stat_programs{0}, g_stat_vertices{0};
std::uint32_t g_frame_draws = 0, g_frame_skipped = 0, g_frame_vertices = 0;
std::uint64_t g_time_prepare = 0, g_time_texture = 0, g_time_gxm = 0, g_time_flip = 0;
// Every frame's: waiting in sceGxmBeginScene and sceGxmEndScene.
std::uint64_t g_time_scene_begin = 0, g_time_scene_end = 0, g_time_programs = 0;
std::uint32_t g_time_frames = 0, g_time_draws = 0, g_time_decodes = 0;
std::uint32_t g_time_screen_scenes = 0u, g_time_offscreen_scenes = 0u, g_time_most_screen_scenes = 0u;
std::atomic<std::uint32_t> g_stat_prepare_us{0}, g_stat_texture_us{0}, g_stat_gxm_us{0};
std::uint64_t now_us() { return sceKernelGetProcessTimeWide(); }
// The per-draw times are taken in one frame of eight only: reading the clock six times a draw, thousands of
// draws a frame, cost more than much of what it timed.
bool g_timed = true;
std::uint32_t g_timed_frames = 0;
inline std::uint64_t draw_clock() { return g_timed ? now_us() : 0u; }
std::atomic<std::uint32_t> g_texture_writes{0};
std::uint32_t g_time_skipped = 0, g_time_full_hashes = 0;

// A quick look at a texture's contents: some two hundred words of its texels and all of its palette.
struct Written {
    std::uint32_t start{}, end{};
    std::uint64_t frame{};
};
std::vector<Written> g_written;
// The game's thread adds to g_written while the renderer's reads it.
std::mutex g_written_lock;

// Rendering on its own core, and what it reports.
std::atomic<bool> g_render_thread{true};
std::atomic<std::uint64_t> g_worker_busy_us{0}, g_game_wait_us{0};
// Input-to-screen: from the game's pad read to the picture on the screen; and from the game's flip to the
// picture on the screen.
std::atomic<std::uint64_t> g_latency_sum_us{0}, g_latency_max_us{0}, g_latency_count{0};
std::atomic<std::uint64_t> g_shown_sum_us{0}, g_shown_count{0};
std::atomic<std::uint64_t> g_drawn_sum_us{0}, g_drawn_count{0};
std::atomic<std::uint32_t> g_stat_latency_avg_us{0}, g_stat_latency_max_us{0}, g_stat_shown_avg_us{0};
// Texture work split: decoding, the edge bleed, the copy into video memory, full hashes.
std::uint64_t g_time_decode_only = 0, g_time_bleed = 0, g_time_upload = 0, g_time_hash = 0;
std::uint64_t g_time_palette_reads = 0u;
std::uint64_t g_exr_frame = ~std::uint64_t{0};
std::uint32_t g_exr_buffer = 0u;
std::atomic<bool> g_exr_wanted{true};
std::uint64_t g_time_exr = 0u, g_time_exr_skipped = 0u;
unsigned g_effect_log_frames = 0u, g_effect_log_draw = 0u;
std::atomic<unsigned> g_draw_log_requested{0u};   // request_draw_log(): frames to log from the next flip
std::atomic<unsigned> g_picture_dumps{0u};          // with it: shown pictures still to write to the card

// A picture to ux0:data/D012/<name>.ppm (RGB), written on a thread of its own
// from a copy: what a draw log's frames looked like, and their off-screen
// buffers.
void write_picture(const std::string &name, const void *pixels, unsigned width, unsigned height, unsigned stride) {
    auto rgb = std::make_shared<std::vector<std::uint8_t>>(static_cast<std::size_t>(width) * height * 3u);
    const auto *in = static_cast<const std::uint8_t *>(pixels);
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x) {
            const std::uint8_t *p = in + (static_cast<std::size_t>(y) * stride + x) * 4u;   // A8B8G8R8: r, g, b, a
            std::uint8_t *q = rgb->data() + (static_cast<std::size_t>(y) * width + x) * 3u;
            q[0] = p[0], q[1] = p[1], q[2] = p[2];
        }
    std::thread([name, rgb, width, height] {
        const std::string path = "ux0:data/D012/" + name + ".ppm";
        if (std::FILE *f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", width, height);
            std::fwrite(rgb->data(), 1u, rgb->size(), f);
            std::fclose(f);
            log("picture written: " + path);
        }
    }).detach();
}
bool g_draw_log_all = false;                       // that log: every draw, not only 2D and render-to-texture ones
unsigned g_draw_log_pictures = 0u;                 // that log's frames so far: the number in its pictures' names
void note_decode(const TextureState &t, std::uint64_t us, unsigned path, unsigned cause);
std::uint64_t palette_hash(const psprecomp::GuestMemory &memory, const TextureState &t);
std::uint64_t g_time_decoded_texels = 0;
std::uint32_t g_time_largest_w = 0, g_time_largest_h = 0, g_time_redecodes = 0, g_time_fast_decodes = 0;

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
    // The words read are a cache line or more apart and seldom in the cache: each a wait on main memory, one
    // after another.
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

std::atomic<std::uint64_t> g_display_freed_us[kDisplayBuffers]{};
const void *g_display_address[kDisplayBuffers]{};

void display_callback(const void *data) {
    const auto *display = static_cast<const DisplayData *>(data);
    // Called once the GPU has finished drawing it.
    g_last_picture.store(display->address);
    // Called once the GPU has drawn the picture: from the flip to here is the GPU's time.
    if (display->flip_us != 0u) {
        const std::uint64_t drawn = now_us();
        if (drawn > display->flip_us) {
            g_drawn_sum_us.fetch_add(drawn - display->flip_us);
            g_drawn_count.fetch_add(1u);
        }
    }
    if (unsigned left = g_picture_dumps.load(); left != 0u && g_picture_dumps.compare_exchange_strong(left, left - 1u)) {
        static unsigned shown = 0u;
        write_picture("draw_log_" + std::to_string(shown++) + "_screen", display->address, kWidth, kHeight, kStride);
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
    const std::uint64_t shown = now_us();
    static const void *before = nullptr;
    for (unsigned i = 0; i < kDisplayBuffers; ++i)
        if (before != nullptr && g_display_address[i] == before) g_display_freed_us[i].store(shown);
    before = display->address;
    if (display->pad_us != 0u && shown > display->pad_us) {
        const std::uint64_t latency = shown - display->pad_us;
        g_latency_sum_us.fetch_add(latency);
        g_latency_count.fetch_add(1u);
        std::uint64_t max = g_latency_max_us.load();
        while (latency > max && !g_latency_max_us.compare_exchange_weak(max, latency)) {}
    }
    if (display->flip_us != 0u && shown > display->flip_us) {
        g_shown_sum_us.fetch_add(shown - display->flip_us);
        g_shown_count.fetch_add(1u);
    }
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

// The program files (the cache in the shader folder and the ones that came with the build), read once when
// the renderer starts, by path (test 274). A program first used during play then costs no file reads on the
// drawing thread: in test 273 the first Replay 17 stopped for 1.5 s while the drawing thread was taking
// programs (26.8% of its time against about 5%) as the replay streamed from the same memory card.
std::unordered_map<std::string, std::vector<std::uint8_t>> g_program_files;
bool g_programs_preloaded = false;

void preload_programs() {
    const std::uint64_t start = now_us();
    std::size_t bytes = 0u, count = 0u;
    for (const char *folder : {kShaderDir, "app0:shaders"}) {
        const SceUID dir = sceIoDopen(folder);
        if (dir < 0) continue;
        SceIoDirent entry{};
        while (sceIoDread(dir, &entry) > 0) {
            const std::string file = entry.d_name;
            if (file.size() < 4u || file.compare(file.size() - 4u, 4u, ".gxp") != 0) continue;
            const std::string path = std::string(folder) + "/" + file;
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
    // (%u: the Vita's printf has no %zu, and a size_t it skips shifts the arguments after it)
    std::snprintf(line, sizeof line, "%u program files read at the start (%u KiB) in %.1f ms",
                  static_cast<unsigned>(count), static_cast<unsigned>(bytes >> 10u),
                  static_cast<double>(now_us() - start) / 1e3);
    log(line);
}

// A program file: the one read at the start, else (before the start's reading, or one written since) the disk.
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
    if (g_programs_preloaded) {   // (during play: the drawing thread waited for it)
        char line[160];
        std::snprintf(line, sizeof line, "%s compiled during play in %.0f ms (saved in %s)", name.c_str(),
                      static_cast<double>(now_us() - compile_start) / 1e3, kShaderDir);
        log(line);
    }
    return true;
}

// Copied into vita/shaders_embedded, they come with the next build.
std::string variant_defines(std::uint32_t key);  // (below)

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
                      "%u half-precision fragment programs compiled in %.1f s and cached in %s; %u would not build "
                      "(those draws use the float ones)",
                      made, static_cast<double>(now_us() - start) / 1e6, kShaderDir, failed);
        log(line);
    }
}

// GXM blends with no constant colour, which the GE's fixed factors need.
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
        // What the source is multiplied by has to be something the fragment program knows: not the
        // destination's colour or alpha.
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

// The game then takes a quarter of a half-size blur of it off and adds an eighth-size glow of what is left:
// where the picture is even, about 1 - 0.247 + 0.753 of it, so here the inverted grey times 1.506, at most
// white, one sample a pixel.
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
    if (!exact_alpha_in_effect() || alpha_test_needed(draw))
        key |= static_cast<std::uint32_t>(draw.alpha_function & 7u) << 7u;
    if (draw.double_alpha) key |= 1u << 10u;
    key |= plan.premultiply << 11u;
    if (plan.alpha_constant) key |= 1u << 14u;
    (void)premultiplied;
    if (half_in_effect()) key |= 1u << 16u;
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
    std::snprintf(name, sizeof name, "frag_%03X", static_cast<unsigned>(key));  // (four digits for the newer bits)
    // (The float one under its own name, frag_ without the half bit: the name finds it among the programs
    // that came with the build and in the cache.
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
            g_stat_programs.fetch_add(1u);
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
        // Only reached for the blends plan_blend cannot arrange: the nearer of one and zero.
        const unsigned sum = (constant & 0xFFu) + ((constant >> 8u) & 0xFFu) + ((constant >> 16u) & 0xFFu);
        const bool bright = sum >= 3u * 128u;
        return bright == (factor == Factor::Constant) ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO;
    }
    }
    return SCE_GXM_BLEND_FACTOR_ONE;
}

SceGxmFragmentProgram *fragment_program_for(const PreparedDraw &draw, Variant &variant, std::uint32_t key,
                                            const BlendPlan &plan) {
    State &s = state();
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
        // The fragment program has applied the source's factor, and carries the destination's in its alpha.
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
    const std::uint64_t full = static_cast<std::uint64_t>(key) << 40u | static_cast<std::uint64_t>(blend.colorMask) << 32u |
                               static_cast<std::uint64_t>(blend.colorFunc) << 24u |
                               static_cast<std::uint64_t>(blend.colorSrc) << 16u |
                               static_cast<std::uint64_t>(blend.colorDst) << 8u |
                               static_cast<std::uint64_t>(blend.alphaSrc) << 4u | blend.alphaDst;
    const std::uint64_t cached = full ^ (g_msaa == SCE_GXM_MULTISAMPLE_4X ? 1ull << 63u : 0u);
    // Fragment programs are never released.)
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
        s.patcher, variant.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, g_msaa, &blend,
        reinterpret_cast<const SceGxmProgram *>(s.vertex_binary.data()), &program);
    log_slow_program(("fragment program " + hex(key) + " with blend " + hex(static_cast<std::uint32_t>(full))).c_str(),
                     made_start);
    if (error < 0) {
        log("fragment program " + hex(key) + " with blend " + hex(static_cast<std::uint32_t>(full)) + " refused: 0x" +
            hex(static_cast<std::uint32_t>(error)));
        program = nullptr;
    }
    s.fragment_programs.emplace(cached, program);
    return program;
}

// ---- Textures -----------------------------------------------------------------

void free_texture(State &s, Texture &texture) {
    if (texture.memory != nullptr) s.arena.release(texture.memory, texture.bytes);
    texture.memory = nullptr;
}

// Frees the textures not drawn with for `idle` frames.
void evict(State &s, std::uint64_t idle) {
    for (auto it = s.textures.begin(); it != s.textures.end();) {
        if (it->second.last_used + idle < s.frame) {
            free_texture(s, it->second);
            it = s.textures.erase(it);
        } else {
            ++it;
        }
    }
    s.list_textures.clear();
    s.known.clear();
}

// Gives every fully transparent texel that touches a visible one the mean colour of its visible neighbours.
void bleed_edges(std::vector<std::uint32_t> &texels, unsigned width, unsigned height) {
    // Only transparent texels change, and only from visible ones, so the texels can be read as they are
    // written.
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


// The same for a paletted texture, far cheaper: every fully transparent texel takes one colour, that of the
// texture's edges, worked out from its partly transparent texels, or from its opaque ones when it has none.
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
// The game's text is CLUT4 strips that it redraws as a list scrolls, a score of them a frame.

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

// Decodes a CLUT4 or CLUT8 texture into `to`.
bool decode_paletted(const psprecomp::GuestMemory &memory, const TextureState &t, bool fill_edges, std::uint32_t *to,
                     unsigned stride, std::uint8_t *indices = nullptr, std::uint32_t *palette_out = nullptr,
                     bool *opaque_out = nullptr, Texture *boxes_into = nullptr) {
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
    }
    if (boxes_into != nullptr) {
        paletted_boxes(source, row_bytes, width, height, four, palette, boxes_into->alpha_box, boxes_into->lit_box);
        boxes_into->boxes = true;
    }
    if (fill_edges) {
        // How often each index is used, then the edge colour from the partly transparent entries, as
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

// `bleed`: the draw shows nothing of a fully transparent texel, so those may take their neighbours' colour.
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
    if (known != s.known.end() && known->second.sample == sample && !written_lately(t) &&
        ((s.frame + quick) & 31u) != 0u) {
        known->second.texture->last_used = s.frame;
        s.list_textures.emplace(quick, known->second.texture);
        return known->second.texture;
    }
    ++g_time_full_hashes;
    const std::uint64_t hash_start = now_us();
    const bool palette_mode = g_palette_textures.load(std::memory_order_relaxed);
    const std::uint64_t key = texture_key(memory, t) ^ (bleed ? 0x9E3779B97F4A7C15ull : 0u) ^
                              (palette_mode ? 0x5851F42D4C957F2Dull : 0u);
    g_time_hash += now_us() - hash_start;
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
        made.box_why = big ? 1u : changes >= 3u ? 2u : 4u;
        ++g_time_decodes;
        if (known != s.known.end()) ++g_time_redecodes;
        const std::uint64_t decode_start = now_us();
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
        const bool expand = g_expand_wanted.load(std::memory_order_relaxed) && t.width <= 128u && t.height <= 128u;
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
                                    &made.opaque, box_wanted ? &made : nullptr)) {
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
                        g_time_decoded_texels += static_cast<std::uint64_t>(t.width) * t.height;
                        ++g_time_fast_decodes;
                        done = true;
                    }
                } else {
                    s.arena.release(vram, p8_bytes);
                }
            }
            {
                const std::uint64_t took = now_us() - decode_start;
                g_time_decode_only += took;
                if (done) note_decode(t, took, 0u, cause);
            }
        }
        if (!done && clut48) {
            // Straight into video memory.
            if (void *vram = allocate()) {
                if (decode_paletted(memory, t, bleed, static_cast<std::uint32_t *>(vram), stride, nullptr, nullptr,
                                    &made.opaque, box_wanted ? &made : nullptr)) {
                    g_time_decoded_texels += static_cast<std::uint64_t>(t.width) * t.height;
                    ++g_time_fast_decodes;
                    finish(vram, bytes);
                    done = true;
                } else {
                    s.arena.release(vram, bytes);
                }
            }
            {
                const std::uint64_t took = now_us() - decode_start;
                g_time_decode_only += took;
                if (done) note_decode(t, took, 1u, cause);
            }
        }
        // Not swizzled; its quads are not cut to what it adds.
        const bool sixteen = t.format == TextureFormat::Rgba5650 || t.format == TextureFormat::Rgba5551 ||
                             t.format == TextureFormat::Rgba4444;
        if (!done && sixteen && g_texture16_wanted.load(std::memory_order_relaxed) && !t.swizzled &&
            (!bleed || changes >= 3u) &&
            t.width != 0u && t.height != 0u && t.width <= 1024u && t.height <= 1024u) {
            const std::uint32_t row_texels = t.buffer_width != 0u ? t.buffer_width : t.width;
            const std::size_t total = static_cast<std::size_t>(row_texels) * t.height * 2u;  // (as decode_texture reads)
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
                        g_time_decoded_texels += static_cast<std::uint64_t>(t.width) * t.height;
                        ++g_time_fast_decodes;
                        done = true;
                    }
                } else {
                    log_once("texture-memory", "out of texture memory: some textures are left out");
                }
            }
            const std::uint64_t took = now_us() - decode_start;
            g_time_decode_only += took;
            if (done) note_decode(t, took, 4u, cause);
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
                        contributing_boxes(made, source, t.width, t.height, row_texels);  // (from the game's memory)
                    made.opaque = all_opaque(source, t.width, t.height, row_texels);
                    g_time_decoded_texels += static_cast<std::uint64_t>(t.width) * t.height;
                    ++g_time_fast_decodes;
                    finish(vram, bytes);
                    done = true;
                }
            }
            {
                const std::uint64_t took = now_us() - decode_start;
                g_time_decode_only += took;
                if (done) note_decode(t, took, 2u, cause);
            }
        }
        if (!done) {
            const bool decoded = t.width != 0u && t.height != 0u && decode_texture(memory, t, s.decoded) &&
                                 s.decoded.size() >= static_cast<std::size_t>(t.width) * t.height;
            const std::uint64_t bleed_start = now_us();
            g_time_decode_only += bleed_start - decode_start;
            if (decoded) note_decode(t, bleed_start - decode_start, 3u, cause);
            if (decoded) {
                g_time_decoded_texels += static_cast<std::uint64_t>(t.width) * t.height;
                if (static_cast<std::uint64_t>(t.width) * t.height >
                    static_cast<std::uint64_t>(g_time_largest_w) * g_time_largest_h) {
                    g_time_largest_w = t.width;
                    g_time_largest_h = t.height;
                }
                if (bleed) {
                    const bool paletted = t.format == TextureFormat::Clut16 || t.format == TextureFormat::Clut32;
                    if (paletted) fill_transparent(s.decoded, t.width, t.height);
                    else bleed_edges(s.decoded, t.width, t.height);
                }
                const std::uint64_t upload_start = now_us();
                g_time_bleed += upload_start - bleed_start;
                if (box_wanted) contributing_boxes(made, s.decoded.data(), t.width, t.height, t.width);
                made.opaque = all_opaque(s.decoded.data(), t.width, t.height, t.width);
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
                g_time_upload += now_us() - upload_start;
            }
        }
        found = s.textures.emplace(key, made).first;
        g_stat_textures.store(static_cast<std::uint32_t>(s.textures.size()));
        g_stat_texture_kib.store(static_cast<std::uint32_t>(s.arena.used() >> 10u));
    }
    found->second.last_used = s.frame;
    s.list_textures.emplace(quick, &found->second);
    s.known[quick] = State::Known{key, &found->second, sample, palette_now, changes};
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
    std::uint64_t last_serial{};  // GpuUniforms::serial of the values last uploaded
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
std::atomic<bool> g_gpu_wanted{true}, g_gpu_failed{false};
const SceGxmVertexProgram *g_bound_vertex = nullptr;
const GpuVariant *g_uniform_owner = nullptr;
// Both are forgotten when a scene begins and wherever else they are set.
const SceGxmFragmentProgram *g_fragment_uniform_owner = nullptr;
float g_fragment_uniform_values[8]{};
bool g_texture_bound = false;
SceGxmTexture g_texture_source{};
std::uint32_t g_texture_sampler = 0u;
std::uint32_t g_frame_gpu_draws = 0, g_time_gpu_draws = 0;
// GPU-vertex draws over the 150 frames between reports, by primitive and whether they come with indices, and
// what they cost the copy: vertex bytes and indices written.
std::uint32_t g_time_raw_kinds[3][2]{};
std::uint64_t g_time_raw_vertex_bytes = 0u, g_time_raw_indices = 0u;
std::uint64_t g_time_gpu = 0;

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
    else if (k.color != 0u) s += ", float aColor";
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
        // Skinning: the vertex blended through its bones, as decode_vertices does.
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
    case 4u:
        s += "    float4 col = float4(fmod(aColor, 32.0) / 31.0, fmod(floor(aColor / 32.0), 64.0) / 63.0,\n"
             "                        floor(aColor / 2048.0) / 31.0, 1.0);\n";
        break;
    case 5u:
        s += "    float4 col = float4(fmod(aColor, 32.0) / 31.0, fmod(floor(aColor / 32.0), 32.0) / 31.0,\n"
             "                        fmod(floor(aColor / 1024.0), 32.0) / 31.0, floor(aColor / 32768.0));\n";
        break;
    case 6u:
        s += "    float4 col = float4(fmod(aColor, 16.0) / 15.0, fmod(floor(aColor / 16.0), 16.0) / 15.0,\n"
             "                        fmod(floor(aColor / 256.0), 16.0) / 15.0, floor(aColor / 4096.0) / 15.0);\n";
        break;
    default: s += "    float4 col = uColor;\n"; break;
    }
    if (k.lit || k.env) {
        // The normal in world space, of unit length; for none.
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
    char name[40];
    std::snprintf(name, sizeof name, "vertg_%010llX", static_cast<unsigned long long>(packed));
    if (build_program(name, gpu_vertex_source(key), false, made->program)) {
        const auto *program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
        if (const int error = sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id); error < 0) {
            log(std::string(name) + " not accepted: 0x" + hex(static_cast<std::uint32_t>(error)));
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
            if (!made->usable) log(std::string(name) + " lacks its position or its transform");
        }
    }
    if (!made->usable) {
        // One that cannot be built: the CPU does the vertices from the next frame on.
        log(std::string("vertex program ") + name + " cannot be used: vertices go back to the CPU");
        g_gpu_failed = true;
    } else {
        g_stat_programs.fetch_add(1u);
    }
    GpuVariant *result = made.get();
    g_gpu_variants.emplace(packed, std::move(made));
    log_slow_program(name, made_start);
    return result;
}

// The vertex program of `variant` reading vertices of `vertex_type` as the game stores them.
SceGxmVertexProgram *gpu_program_for(GpuVariant &variant, std::uint32_t vertex_type, std::uint32_t stride) {
    State &s = state();
    const std::uint32_t type = vertex_type & 0x0001FFFFu;
    // Vertex programs are never released.)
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
    // Moves whenever `data` changes: equal serials mean equal values, so the batch and the uniform upload
    // compare this instead of the floats.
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

enum class UniformChange : std::uint8_t { None, Transform, Bones, Both, Other };
UniformChange g_uniform_change = UniformChange::None;
// It compares every draw in full, so it costs a little while on.)
std::atomic<bool> g_census_wanted{false};
bool batch_census() { return g_census_wanted.load(std::memory_order_relaxed); }
std::atomic<bool> g_strip_wanted{true};

// PSP depth ties. The PSP keeps depth in 16-bit steps, so surfaces in one plane tie and the later one wins
// ("greater or equal"); the Vita's GPU compares far more finely, so such a tie goes either way tile by tile
// (the floor mosaic of Edge of Madness). Each draw on the screen that writes depth in the frame's first screen
// scene moves the draws after it a 64th of a PSP depth step towards the camera, at most 16 times a frame (a
// quarter of a PSP step): a later surface wins its tie with an earlier one, as on the PSP, but never beats one
// that is a real fraction of a step in front of it (test 247's two steps froze the EX Burst background). The
// move is in the clip matrix's depth row, which every GPU-vertex draw uploads anyway: no GPU work is added.
constexpr float kNudgeStep = 2.0f / (64.0f * 65535.0f);  // a 64th of a PSP step, in clip depth
constexpr unsigned kNudgeMost = 16u;
unsigned g_nudge_writes = 0u;  // depth-writing screen draws counted this frame, at most kNudgeMost
// (Test 276) "Depth ties" (Developer page, on at every start): off, no screen draw is moved, to see whether the
// ground at the foot of the scenery still breaks (test 276's log: the dark rock bases come and go in frames whose
// draws and moves are the same, the rocks moved 13/64 of a step and the ground under them 5-12/64).
std::atomic<bool> g_depth_ties{true};
// (Test 278) "Overlays only" (on): only draws that do not write depth are moved; depth-writing draws keep their
// own depth (still counted). The labyrinth's rocks (depth-writing, a later scene) then stay behind the ground
// over their bases, while a layer drawn over another without writing depth (the ground's top layers, decals)
// still wins its ties. Off: every draw with a depth test moved, as in tests 249-277.
std::atomic<bool> g_depth_ties_overlays{true};
float g_depth_nudge = 0.0f;    // this draw's move, in clip depth

void gpu_uniforms(const DrawCall &call, const GpuKey &k, GpuUniforms &u) {
    // The same state as the last draw's: only the bones can differ.
    static std::uint64_t last_version = 0u, last_key = ~0ull;
    static float last_nudge = 0.0f;
    g_uniform_change = UniformChange::None;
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
                g_uniform_change = UniformChange::Bones;
            }
        }
        return;
    }
    const bool same_layout_key = last_key == k.packed();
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
        // View-space z, which runs negative in front of the camera: * scale.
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
        // Which groups moved.
        if (!batch_census()) {
            g_uniform_change = UniformChange::Other;
        } else if (!same_layout_key || used != g_uniform_previous_used) {
            g_uniform_change = UniformChange::Other;
        } else {
            const unsigned world_floats = (k.lit || k.env) ? 12u : 0u, bone_floats = bones < world ? world - bones : 0u;
            bool transform_moved = false, bones_moved = false, other_moved = false;
            for (unsigned i = 0; i < used && !other_moved; ++i) {
                if (std::bit_cast<std::uint32_t>(data[i]) == std::bit_cast<std::uint32_t>(g_uniform_previous[i])) continue;
                const bool in_transform = (i >= clip && i < clip + 16u) || (i >= world && i < world + world_floats) ||
                                          (k.fog && i >= fog && i < fog + 4u);
                if (in_transform) transform_moved = true;
                else if (i >= bones && i < bones + bone_floats) bones_moved = true;
                else other_moved = true;
            }
            g_uniform_change = other_moved                     ? UniformChange::Other
                               : transform_moved && bones_moved ? UniformChange::Both
                               : transform_moved                ? UniformChange::Transform
                               : bones_moved                    ? UniformChange::Bones
                                                                : UniformChange::None;
        }
        std::memcpy(g_uniform_previous, data, used * sizeof(float));
        g_uniform_previous_used = used;
        ++u.serial;
    }
    u.used = used;
    u.clip = clip; u.scale = scale; u.uv = uv; u.material_color = material_color; u.bones = bones; u.world = world;
    u.material = material; u.lights = lights; u.light_floats = light_floats; u.fog = fog; u.env = env;
    u.lit = k.lit; u.fogged = k.fog; u.mapped = k.env;
}

// Binds the program and uploads the values.
bool gpu_upload(State &s, GpuVariant &variant, SceGxmVertexProgram *program, const GpuUniforms &u) {
    const float *data = u.data;
    const unsigned used = u.used;
    if (g_bound_vertex != program) {
        sceGxmSetVertexProgram(s.context, program);
        g_bound_vertex = program;
        g_uniform_owner = nullptr;
    }
    if (g_uniform_owner == &variant && variant.last_serial == u.serial) return true;
    void *buffer = nullptr;
    if (sceGxmReserveVertexDefaultUniformBuffer(s.context, &buffer) < 0 || buffer == nullptr) return false;
    const auto set = [buffer, data](const SceGxmProgramParameter *parameter, unsigned at, unsigned floats) {
        if (parameter == nullptr || floats == 0u) return;
        // No more than the program kept of it.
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
    g_uniform_owner = &variant;
    return true;
}

// ---- Merging draws --------------------------------------------------------------
//
// The game draws a frame in thousands of small pieces, and each GXM draw has a cost of its own on the CPU.

struct Batch {
    bool active{};
    // The state, as compared.
    const SceGxmVertexProgram *vertex_program{};
    const SceGxmFragmentProgram *fragment_program{};
    const Texture *texture{};
    std::uint32_t sampler{};
    int cull{}, depth_function{}, depth_write{};
    std::uint32_t scissor[4]{};
    float fragment_uniforms[8]{};
    const GpuVariant *gpu_variant{};
    std::uint64_t uniform_serial{};  // GpuUniforms::serial; 0 for a draw without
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

// The list census found the vertices of the game's model lists unchanged in every look in battle, yet each
// GPU-vertex draw copied its vertices into the frame's ring every frame.
constexpr std::uint32_t kResidentSlabs = 4u, kResidentSlabBytes = 1u << 20u;
constexpr std::size_t kResidentMaxBytes = kMergedRunMaxBytes;
struct ResidentSlab {
    std::uint8_t *memory{};
    std::uint32_t used{};  // (bytes; any stride, each model at a multiple of its own)
};
ResidentSlab g_slabs[kResidentSlabs];
// The resident places: a flat table, a slot a key, found by linear probing; 16,384 slots of 20 bytes.
struct ResidentEntry {
    std::uint32_t where{};       // (the vertices' address; 0: empty)
    std::uint16_t count{};       // (vertices)
    std::uint8_t stride{};
    std::uint8_t slab{};         // (bits 0-1 the slab, 0x40 kept, 0x80 ring-only)
    std::uint16_t first{};       // (its first vertex in the slab)
    std::uint16_t next_check{};  // (the frame, its low 16 bits)
    std::uint32_t whole{};
    std::uint16_t next{};        // (the slot of the draw that followed it, + 1; 0: none)
    std::uint16_t spare{};
};
static_assert(sizeof(ResidentEntry) == 20u);
constexpr std::size_t kResidentTable = 16384u;
ResidentEntry g_resident[kResidentTable];
std::size_t g_resident_count = 0u;
std::uint16_t g_chain_slot = 0u;           // (the last resident draw's slot + 1)
const std::uint8_t *g_chain_end = nullptr;  // (where its vertices ended)
std::atomic<bool> g_resident_wanted{true};
std::uint64_t g_time_resident_draws = 0u, g_time_resident_bytes = 0u, g_time_resident_uploads = 0u,
              g_time_resident_changed = 0u, g_time_resident_full = 0u, g_time_resident_ring_only = 0u,
              g_time_resident_resets = 0u, g_time_resident_chained = 0u;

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
    ++g_time_resident_resets;
}

// A kept slot: its look when due, and the chain moved on.
const ResidentEntry *resident_use(std::size_t at, const std::uint8_t *from, std::size_t bytes, std::uint64_t frame) {
    ResidentEntry &e = g_resident[at];
    if ((e.slab & 0x80u) != 0u) {
        ++g_time_resident_ring_only;
        g_chain_slot = 0u;
        return nullptr;
    }
    if (static_cast<std::int16_t>(static_cast<std::uint16_t>(frame) - e.next_check) >= 0) {
        if (resident_hash(from, bytes) != e.whole) {
            ++g_time_resident_changed;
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

// The resident place of a GPU-vertex draw's vertices, copying them there the first time; nullptr: draw them
// through the ring.
const ResidentEntry *resident_for(const DrawCall &call, std::uint32_t stride, std::uint32_t count, std::uint64_t frame) {
    if (!g_resident_wanted.load(std::memory_order_relaxed) || g_slabs[0].memory == nullptr ||
        call.raw_vertices == nullptr || stride == 0u || stride > 255u || count == 0u || count > 65535u)
        return nullptr;
    const std::size_t bytes = static_cast<std::size_t>(count) * stride;
    if (bytes > kResidentMaxBytes) return nullptr;
    const std::uint8_t *from = call.raw_vertices;
    const auto where = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(from));
    const auto matches = [&](const ResidentEntry &e) {
        return e.where == where && e.count == count && e.stride == stride && (e.slab & 0x40u) != 0u;
    };
    // The draw after the last resident one, where its vertices go on: the slot that followed it last time, if
    // it is this.
    const std::uint16_t previous = g_chain_slot;
    const bool continues = previous != 0u && from == g_chain_end;
    if (continues) {
        const std::uint16_t next = g_resident[previous - 1u].next;
        if (next != 0u && matches(g_resident[next - 1u])) {
            ++g_time_resident_chained;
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
        // Not kept yet: a slab with room, any stride.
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
            ++g_time_resident_full;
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
        ++g_time_resident_uploads;
        g_chain_slot = static_cast<std::uint16_t>(at + 1u);
        g_chain_end = from + bytes;
        return &e;
    }
    g_chain_slot = 0u;
    return nullptr;  // (sixteen slots on, none: through the ring)
}

// ---- The GPU profile (test 98) ---------------------------------------------
// Every scene ends with two GXM notifications (its vertex work done, its
// fragment work done); a thread of its own waits on them in turn and notes
// the time of each (gpu_profile_thread), so each scene's GPU time is known:
// its fragments done less the later of the scene before's and its own
// submission. Summed by kind every five seconds ([gpu] lines), and laid out
// scene by scene for any frame the GPU took over 30 ms on ([gpu] heavy).
// "Record GPU profile" (SELECT menu) adds a probe frame every two seconds:
// each draw's triangles worked out on the CPU as the GPU transforms them
// (the same uniforms), their pixels summed per scene and per batch, and the
// batches covering the most logged with what they are ([gpu-probe]): what
// the GPU's time in a scene is spent drawing.
struct SceneRecord {
    std::uint64_t frame{};
    int which{-2};                     // -1 the screen, -3 the copy surface, else an off-screen one
    std::uint32_t target{};            // the buffer drawn into (VRAM offset)
    std::uint8_t screen_index{};       // the screen's scenes in the frame, from 1
    bool depth_load{}, depth_store{}, msaa{}, short_target{};
    std::int8_t display{-1};
    std::uint16_t target_w{}, target_h{};  // (an off-screen scene's target, when smaller than its surface)
    std::uint32_t draws{}, batches{}, vertices{}, indices{}, blended{}, alpha_tested{}, textured{}, cpu_vertex{};
    double pixels{-1.0};               // probe frames: the triangles' pixels
    std::uint32_t sequence{};
    std::uint64_t submit_us{}, vertex_us{}, fragment_us{};
};
constexpr std::uint32_t kProfileSlots = 128u;
SceneRecord g_scene_records[kProfileSlots];
std::atomic<std::uint32_t> g_scenes_submitted{0u}, g_scenes_timed{0u};
std::uint32_t g_scenes_reported = 0u;  // drawing thread
std::uint32_t g_scene_sequence = 0u;   // drawing thread
SceneRecord *g_scene_now = nullptr;    // the scene being drawn, when it has a record
volatile unsigned int *g_notifications = nullptr;
std::atomic<bool> g_profile_thread_running{false};

std::atomic<bool> g_gpu_profile_requested{false};
std::uint64_t g_gpu_profile_until_us = 0u, g_next_probe_us = 0u;
std::atomic<bool> g_recording{false};  // (g_gpu_profile_until_us != 0, for the profile thread)
std::atomic<std::uint64_t> g_profile_until_shown{0u};  // (g_gpu_profile_until_us, for the status screen)
bool g_probe_frame = false;
std::uint64_t g_probe_frame_number = ~0ull;

// A probe frame's batches, as made: what each one is and the pixels its draws cover.
struct BatchProbe {
    std::uint32_t scene{};             // its scene's sequence
    int which{};
    std::uint32_t target{};
    std::uint8_t screen_index{};
    double pixels{};
    std::uint32_t draws{}, vertices{};
    bool raw{}, textured{}, blend{}, fog{}, depth_test{}, depth_write{}, linear{}, color_double{};
    std::uint8_t source{}, destination{}, equation{}, alpha_function{}, alpha_reference{}, texture_function{};
    std::uint16_t texture_width{}, texture_height{};
    std::uint8_t texture_format{};
    std::uint8_t weights{};
};
struct ProbeDraw {
    std::uint32_t batch{}, scene{};
    bool raw{};
    PrimitiveType primitive{};
    float width{}, height{};
    std::uint32_t vertex_type{}, stride{}, count{}, index_count{}, bone_count{};
    VertexFormat format{};
    std::size_t vertices{}, indices{}, bones{};  // where in the job's bytes
    float clip[16]{}, position_scale{1.0f}, weight_scale{1.0f};
};
struct ProbeJob {
    std::vector<BatchProbe> batches;
    std::vector<ProbeDraw> draws;
    std::vector<std::uint8_t> bytes;
    std::map<std::uint32_t, double> scene_pixels;  // by the scene's sequence
    std::uint32_t unmeasured{};                    // draws past the bytes' limit
};
constexpr std::size_t kProbeBytes = 3u << 20u;
ProbeJob g_job;
// 0 free, 1 being filled, 2 for the pixel thread, 3 done.
std::atomic<int> g_job_state{0};
std::vector<BatchProbe> &g_probe_batches = g_job.batches;
BatchProbe *g_probe_batch = nullptr;

// A triangle with a vertex at or behind the eye counts nothing.
double clip_triangle_pixels(const float *a, const float *b, const float *c, float width, float height) {
    // The triangle cut at the eye, projected, then cut to the target's rectangle: the area of what is left,
    // exactly.
    constexpr double kNear = 1e-5;
    double poly[8][4], next[8][4];
    const float *in[3] = {a, b, c};
    unsigned n = 0u;
    for (unsigned i = 0; i < 3u; ++i) {
        const float *p = in[i], *q = in[(i + 1u) % 3u];
        const bool p_in = p[3] >= kNear, q_in = q[3] >= kNear;
        if (p_in) {
            for (unsigned k = 0; k < 4u; ++k) poly[n][k] = p[k];
            ++n;
        }
        if (p_in != q_in) {
            const double f = (kNear - p[3]) / (static_cast<double>(q[3]) - p[3]);
            for (unsigned k = 0; k < 4u; ++k) poly[n][k] = p[k] + (static_cast<double>(q[k]) - p[k]) * f;
            poly[n][3] = kNear;
            ++n;
        }
    }
    if (n < 3u) return 0.0;
    // Into pixels.
    for (unsigned i = 0; i < n; ++i) {
        const double w = poly[i][3];
        poly[i][0] = (poly[i][0] / w * 0.5 + 0.5) * width;
        poly[i][1] = (0.5 - poly[i][1] / w * 0.5) * height;
    }
    // Cut to x >= 0, x <= width, y >= 0, y <= height in turn.
    const auto cut = [&](unsigned axis, double limit, bool keep_above) {
        unsigned m = 0u;
        for (unsigned i = 0; i < n && m < 8u; ++i) {
            const double *p = poly[i], *q = poly[(i + 1u) % n];
            const bool p_in = keep_above ? p[axis] >= limit : p[axis] <= limit;
            const bool q_in = keep_above ? q[axis] >= limit : q[axis] <= limit;
            if (p_in) {
                next[m][0] = p[0];
                next[m][1] = p[1];
                ++m;
            }
            if (p_in != q_in && m < 8u) {
                const double f = (limit - p[axis]) / (q[axis] - p[axis]);
                next[m][0] = p[0] + (q[0] - p[0]) * f;
                next[m][1] = p[1] + (q[1] - p[1]) * f;
                next[m][axis] = limit;
                ++m;
            }
        }
        n = m;
        for (unsigned i = 0; i < n; ++i) {
            poly[i][0] = next[i][0];
            poly[i][1] = next[i][1];
        }
    };
    cut(0u, 0.0, true);
    if (n >= 3u) cut(0u, width, false);
    if (n >= 3u) cut(1u, 0.0, true);
    if (n >= 3u) cut(1u, height, false);
    if (n < 3u) return 0.0;
    double twice = 0.0;
    for (unsigned i = 0; i < n; ++i) {
        const unsigned j = (i + 1u) % n;
        twice += poly[i][0] * poly[j][1] - poly[j][0] * poly[i][1];
    }
    return 0.5 * std::fabs(twice);
}

void raw_clip_position(const std::uint8_t *v, const ProbeDraw &d, const float *bones, float *out) {
    const std::uint32_t type = d.vertex_type;
    const std::uint32_t position_type = (type >> 7u) & 3u;
    float p[3]{};
    for (unsigned axis = 0; axis < 3u; ++axis) {
        const std::uint8_t *at = v + d.format.position_offset;
        if (position_type == 1u) p[axis] = static_cast<float>(static_cast<std::int8_t>(at[axis]));
        else if (position_type == 2u) {
            std::int16_t s;
            std::memcpy(&s, at + axis * 2u, 2u);
            p[axis] = static_cast<float>(s);
        } else {
            std::memcpy(&p[axis], at + axis * 4u, 4u);
        }
        p[axis] *= d.position_scale;
    }
    const std::uint32_t weight_type = (type >> 9u) & 3u;
    if (weight_type != 0u && d.format.weight_offset != kNoVertexField && d.bone_count != 0u) {
        const unsigned size = weight_type == 1u ? 1u : weight_type == 2u ? 2u : 4u;
        float skinned[3]{};
        for (unsigned bone = 0; bone < d.bone_count; ++bone) {
            const std::uint8_t *at = v + d.format.weight_offset + bone * size;
            float w;
            if (weight_type == 1u) w = static_cast<float>(at[0]);
            else if (weight_type == 2u) {
                std::uint16_t s;
                std::memcpy(&s, at, 2u);
                w = static_cast<float>(s);
            } else {
                std::memcpy(&w, at, 4u);
            }
            w *= d.weight_scale;
            const float *m = bones + bone * 12u;
            for (unsigned r = 0; r < 3u; ++r)
                skinned[r] += w * (m[r * 4u] * p[0] + m[r * 4u + 1u] * p[1] + m[r * 4u + 2u] * p[2] + m[r * 4u + 3u]);
        }
        p[0] = skinned[0];
        p[1] = skinned[1];
        p[2] = skinned[2];
    }
    for (unsigned r = 0; r < 4u; ++r) {
        const float *row = d.clip + r * 4u;
        out[r] = row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
    }
}

// The profile thread: each submitted scene's two notifications waited on in order, the time each came noted.
void gpu_profile_thread() {
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    // Above the pixel thread on the same core: its times are taken the moment the GPU's notifications come.
    sceKernelChangeThreadPriority(0, 0x40);
    std::uint32_t next = 0u;
    for (;;) {
        while (next == g_scenes_submitted.load(std::memory_order_acquire))
            sceKernelDelayThread(g_recording.load(std::memory_order_relaxed) ? 250 : 20000);
        const std::uint32_t slot = next % kProfileSlots;
        SceneRecord &r = g_scene_records[slot];
        const SceGxmNotification vertex{g_notifications + slot * 2u, r.sequence};
        const SceGxmNotification fragment{g_notifications + slot * 2u + 1u, r.sequence};
        sceGxmNotificationWait(&vertex);
        r.vertex_us = now_us();
        sceGxmNotificationWait(&fragment);
        r.fragment_us = now_us();
        g_scenes_timed.store(++next, std::memory_order_release);
    }
}

void gpu_profile_flip(State &s);  // (below: the reports, at each flip)

// The pixels a probe frame's draw covers on its target.
double probe_draw_pixels(const ProbeJob &job, const ProbeDraw &d) {
    double pixels = 0.0;
    const std::uint8_t *bytes = job.bytes.data();
    const auto *ix = d.index_count != 0u ? reinterpret_cast<const std::uint16_t *>(bytes + d.indices) : nullptr;
    if (!d.raw) {
        const auto *pos = reinterpret_cast<const float *>(bytes + d.vertices);
        for (std::uint32_t k = 0; k + 2u < d.index_count; k += 3u) {
            if (ix[k] >= d.count || ix[k + 1u] >= d.count || ix[k + 2u] >= d.count) continue;
            pixels += clip_triangle_pixels(pos + ix[k] * 4u, pos + ix[k + 1u] * 4u, pos + ix[k + 2u] * 4u, d.width,
                                           d.height);
        }
        return pixels;
    }
    static std::vector<float> clip;
    clip.resize(static_cast<std::size_t>(d.count) * 4u);
    const auto *bones = reinterpret_cast<const float *>(bytes + d.bones);
    for (std::uint32_t i = 0; i < d.count; ++i)
        raw_clip_position(bytes + d.vertices + static_cast<std::size_t>(i) * d.stride, d, bones, clip.data() + i * 4u);
    const std::uint32_t count = ix != nullptr ? d.index_count : d.count;
    const auto at = [&](std::uint32_t k) -> const float * {
        const std::uint32_t i = ix != nullptr ? ix[k] : k;
        return i < d.count ? clip.data() + i * 4u : nullptr;
    };
    const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const float *pa = at(a), *pb = at(b), *pc = at(c);
        if (pa != nullptr && pb != nullptr && pc != nullptr) pixels += clip_triangle_pixels(pa, pb, pc, d.width, d.height);
    };
    if (d.primitive == PrimitiveType::TriangleStrip) {
        for (std::uint32_t k = 0; k + 2u < count; ++k) add(k, k + 1u, k + 2u);
    } else if (d.primitive == PrimitiveType::TriangleFan) {
        for (std::uint32_t k = 1; k + 1u < count; ++k) add(0u, k, k + 1u);
    } else {
        for (std::uint32_t k = 0; k + 2u < count; k += 3u) add(k, k + 1u, k + 2u);
    }
    return pixels;
}

// A probe frame's draw, kept for the pixel thread.
void record_probe_draw(const State &s, const DrawCall &call, bool raw, int want, const GpuUniforms &u,
                       std::uint32_t batch) {
    ProbeJob &job = g_job;
    ProbeDraw d;
    d.batch = batch;
    d.scene = g_scene_sequence + 1u;  // (its scene's, once it ends)
    d.raw = raw;
    d.primitive = call.primitive;
    d.width = want == -1 ? static_cast<float>(kWidth) : static_cast<float>(kStride);
    d.height = want == -1 ? static_cast<float>(kHeight) : static_cast<float>(kSurfaceRows);
    const auto append = [&](const void *from, std::size_t bytes) -> std::size_t {
        const std::size_t at = (job.bytes.size() + 3u) & ~std::size_t{3u};
        job.bytes.resize(at + bytes);
        if (bytes != 0u) std::memcpy(job.bytes.data() + at, from, bytes);
        return at;
    };
    std::size_t need = 0u;
    if (raw) {
        d.vertex_type = call.vertex_type;
        d.format = vertex_format(call.vertex_type);
        d.stride = call.raw_stride;
        d.count = call.raw_count;
        d.index_count = static_cast<std::uint32_t>(call.indices.size());
        const std::uint32_t weight_type = (call.vertex_type >> 9u) & 3u;
        d.bone_count = weight_type != 0u && call.bone_matrices != nullptr ? std::min(((call.vertex_type >> 14u) & 7u) + 1u, 8u) : 0u;
        need = static_cast<std::size_t>(d.count) * d.stride + d.index_count * 2u + d.bone_count * 48u + 16u;
        if (d.format.position_offset == kNoVertexField || d.count == 0u) return;
    } else {
        d.count = static_cast<std::uint32_t>(s.draw.vertices.size());
        d.index_count = static_cast<std::uint32_t>(s.draw.indices.size());
        need = static_cast<std::size_t>(d.count) * 16u + d.index_count * 2u + 16u;
    }
    if (job.bytes.size() + need > kProbeBytes) {
        ++job.unmeasured;
        return;
    }
    if (raw) {
        std::memcpy(d.clip, u.data + u.clip, sizeof d.clip);
        d.position_scale = u.data[u.scale];
        d.weight_scale = u.data[u.scale + 3u];
        d.vertices = append(call.raw_vertices, static_cast<std::size_t>(d.count) * d.stride);
        if (d.index_count != 0u) d.indices = append(call.indices.data(), d.index_count * 2u);
        if (d.bone_count != 0u) d.bones = append(u.data + u.bones, d.bone_count * 48u);
    } else {
        const std::size_t at = (job.bytes.size() + 3u) & ~std::size_t{3u};
        job.bytes.resize(at + static_cast<std::size_t>(d.count) * 16u);
        auto *pos = reinterpret_cast<float *>(job.bytes.data() + at);
        for (std::uint32_t i = 0; i < d.count; ++i) {
            const PreparedVertex &v = s.draw.vertices[i];
            pos[i * 4u] = v.x;
            pos[i * 4u + 1u] = v.y;
            pos[i * 4u + 2u] = v.z;
            pos[i * 4u + 3u] = v.w;
        }
        d.vertices = at;
        if (d.index_count != 0u) d.indices = append(s.draw.indices.data(), d.index_count * 2u);
    }
    job.draws.push_back(d);
}

// The pixel thread: works out a probe frame's pixels, per batch and per scene, while the game goes on.
void gpu_pixel_thread() {
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    sceKernelChangeThreadPriority(0, 0xBF);  // (the lowest a game thread takes: behind everything else there)
    for (;;) {
        if (g_job_state.load(std::memory_order_acquire) != 2) {
            sceKernelDelayThread(g_recording.load(std::memory_order_relaxed) ? 2000 : 50000);
            continue;
        }
        ProbeJob &job = g_job;
        for (const ProbeDraw &d : job.draws) {
            const double pixels = probe_draw_pixels(job, d);
            if (d.batch < job.batches.size()) job.batches[d.batch].pixels += pixels;
            job.scene_pixels[d.scene] += pixels;
        }
        g_job_state.store(3, std::memory_order_release);
    }
}
std::uint32_t g_frame_batches = 0, g_time_batches = 0;
// The timed map test's GPU-off phase: the drawing core does all its work but no batch reaches the GPU, to
// tell the drawing core's own memory traffic from the GPU's in how drawing slows the game.
bool g_gpu_draws_off = false;

// Runs are counted for the last case.
enum class NoJoin : std::uint8_t {
    Joined, NoBatch, VertexProgram, FragmentProgram, Texture, Sampler, Cull, Depth, Stride, Scissor,
    FragmentUniforms, Room, GpuVariant, UniformsTransform, UniformsBones, UniformsBoth, UniformsOther, Primitive, Count
};
constexpr const char *kNoJoinNames[] = {"joined", "first in its scene or after a flush", "vertex program",
                                        "fragment program", "texture", "sampler", "cull", "depth", "vertex size",
                                        "scissor", "fragment uniforms", "batch full", "vertex layout",
                                        "uniforms: transform only", "uniforms: bones only",
                                        "uniforms: transform and bones only", "uniforms: more than matrices", "strip or list"};
static_assert(std::size(kNoJoinNames) == static_cast<std::size_t>(NoJoin::Count));
std::array<std::uint64_t, static_cast<std::size_t>(NoJoin::Count)> g_census{};
std::uint64_t g_census_runs_transform = 0, g_census_runs_bones = 0, g_census_runs_both = 0;
std::array<std::uint64_t, 6> g_census_run_lengths{};  // with both: runs of 1, 2-3, 4-7, 8-15, 16-63, 64+
std::uint32_t g_census_run = 0;
void census_close_run() {
    if (g_census_run == 0u) return;
    const std::uint32_t n = g_census_run;
    ++g_census_run_lengths[n == 1u ? 0u : n < 4u ? 1u : n < 8u ? 2u : n < 16u ? 3u : n < 64u ? 4u : 5u];
    g_census_run = 0u;
}
std::uint64_t g_time_issue = 0, g_time_uniforms = 0, g_time_copy = 0;

void flush_batch(State &s) {
    Batch &b = g_batch;
    if (!b.active) return;
    b.active = false;
    if (b.index_count == 0u) return;
    const StageScope issuing(Stage::Issue);
    const std::uint64_t t = draw_clock();
    if (!g_gpu_draws_off) {
        sceGxmSetVertexStream(s.context, 0u, b.vertices);
        sceGxmDraw(s.context, b.strip ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP : SCE_GXM_PRIMITIVE_TRIANGLES,
                   SCE_GXM_INDEX_FORMAT_U16, b.indices, b.index_count);
    }
    ++g_frame_batches;
    if (g_scene_now != nullptr) {
        ++g_scene_now->batches;
        g_scene_now->indices += b.index_count;
    }
    g_time_issue += draw_clock() - t;
}

// ---- Frames ---------------------------------------------------------------------

void begin_scene(State &s, int which) {
    const StageScope in_scene(Stage::Scene);
    const std::uint64_t begin_start = now_us();
    if (which == -1) {
        // A frame split into several scenes on the screen keeps its depth from one to the next.
        const bool load = s.keep_depth && s.display_scenes != 0u;
        sceGxmDepthStencilSurfaceSetForceLoadMode(&s.depth_surface, load ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED
                                                                        : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        sceGxmDepthStencilSurfaceSetForceStoreMode(&s.depth_surface, s.keep_depth ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED
                                                                                 : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
        s.scene_short = false;
        sceGxmBeginScene(s.context, 0u, s.target, nullptr, nullptr, s.display_sync[s.back], &s.display_surface[s.back],
                         &s.depth_surface);
        s.display_drawn = true;
        ++s.display_scenes;
        ++g_time_screen_scenes;
        g_time_most_screen_scenes = std::max(g_time_most_screen_scenes, s.display_scenes);
    } else {
        ++g_time_offscreen_scenes;
        const unsigned size_class = which == -3 ? 0u : (s.offscreens[which].size == kStride ? 1u : 0u);
        // A 1024-wide buffer whose draws have kept above PSP row 272 for 60 frames: the top half only.
        SceGxmRenderTarget *target = which == -3 ? s.feedback_target : s.offscreen_targets[size_class];
        s.scene_w = s.scene_h = which == -3 ? 0u : s.offscreens[static_cast<std::size_t>(which)].size;
        if (which >= 0 && g_short_wanted.load(std::memory_order_relaxed)) {
            const State::Offscreen &o = s.offscreens[static_cast<std::size_t>(which)];
            const unsigned need = std::max(o.reach_x, o.reach_y);
            const auto fit = [&](SceGxmRenderTarget *t_, unsigned w_, unsigned h_) {
                target = t_;
                s.scene_w = w_;
                s.scene_h = h_;
            };
            if (need <= 128u && s.offscreen_fit[0] != nullptr) fit(s.offscreen_fit[0], 128u, 128u);
            else if (need <= 256u && s.offscreen_fit[1] != nullptr) fit(s.offscreen_fit[1], 256u, 256u);
            else if (need <= 512u && size_class == 1u) fit(s.offscreen_targets[0], 512u, 512u);
            else if (size_class == 1u && o.reach_y <= kHeight && s.offscreen_targets[2] != nullptr)
                fit(s.offscreen_targets[2], kStride, kHeight);
        }
        s.scene_short = which >= 0 && (s.scene_w < s.offscreens[static_cast<std::size_t>(which)].size ||
                                       s.scene_h < s.offscreens[static_cast<std::size_t>(which)].size);
        sceGxmBeginScene(s.context, 0u, target, nullptr, nullptr, nullptr,
                         which == -3 ? &s.feedback_surface : &s.offscreens[which].surface,
                         which == -3 ? nullptr : &s.offscreen_depth[size_class]);
    }
    g_time_scene_begin += now_us() - begin_start;
    s.scene = which;
    s.in_scene = true;
    ++s.frame_scenes;
    g_scene_now = nullptr;
    if (g_gpu_profile_until_us != 0u && g_profile_thread_running.load(std::memory_order_relaxed) &&
        g_scenes_submitted.load(std::memory_order_relaxed) - g_scenes_reported < kProfileSlots) {
        SceneRecord &r = g_scene_records[g_scenes_submitted.load(std::memory_order_relaxed) % kProfileSlots];
        r = SceneRecord{};
        r.frame = s.frame;
        r.which = which;
        r.target = which == -1 ? s.display_base[s.back] : which >= 0 ? s.offscreens[static_cast<std::size_t>(which)].base : 0u;
        r.screen_index = which == -1 ? static_cast<std::uint8_t>(s.display_scenes) : 0u;
        r.display = which == -1 ? static_cast<std::int8_t>(s.back) : std::int8_t{-1};
        r.depth_load = which == -1 && s.keep_depth && s.display_scenes > 1u;
        r.depth_store = which == -1 && s.keep_depth;
        r.msaa = which == -1 && g_msaa == SCE_GXM_MULTISAMPLE_4X;
        r.short_target = s.scene_short;
        r.target_w = static_cast<std::uint16_t>(s.scene_w);
        r.target_h = static_cast<std::uint16_t>(s.scene_h);
        r.pixels = g_probe_frame ? 0.0 : -1.0;
        g_scene_now = &r;
    }
    sceGxmSetVertexProgram(s.context, s.vertex_program);
    g_bound_vertex = s.vertex_program;
    g_uniform_owner = nullptr;
    g_fragment_uniform_owner = nullptr;
    g_texture_bound = false;
    // Clip space as OpenGL has it, y up, onto the whole surface: the screen's 960 x 544, or for an off-screen
    // surface a 1024 x 1024 space of which a 512 surface is the top-left corner, so a pixel lands in the same
    // place at either size.
    sceGxmSetViewportEnable(s.context, SCE_GXM_VIEWPORT_ENABLED);
    if (which == -1)
        sceGxmSetViewport(s.context, kWidth / 2.0f, kWidth / 2.0f, kHeight / 2.0f, -(kHeight / 2.0f), 0.5f, 0.5f);
    else
        sceGxmSetViewport(s.context, kStride / 2.0f, kStride / 2.0f, kSurfaceRows / 2.0f, -(kSurfaceRows / 2.0f), 0.5f, 0.5f);
    sceGxmSetFrontPolygonMode(s.context, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetBackPolygonMode(s.context, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetTwoSidedEnable(s.context, SCE_GXM_TWO_SIDED_DISABLED);
    sceGxmSetFrontStencilFunc(s.context, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                              SCE_GXM_STENCIL_OP_KEEP, 0u, 0u);
    s.bound_fragment = nullptr;
    s.bound_cull = s.bound_depth_function = s.bound_depth_write = -1;
    std::fill(std::begin(s.bound_scissor), std::end(s.bound_scissor), ~0u);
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
};
DrawMemo g_memo;

// What a draw's state comes to, as emit_draw takes it.
struct Emit {
    int want{-1};  // the surface: -1 the screen's, else an off-screen one
    bool raw{};    // the GPU does the vertices
    GpuKey gpu;
    Variant *variant{};
    SceGxmFragmentProgram *fragment{};
    GpuVariant *gpu_variant{};
    SceGxmVertexProgram *vertex_program{};
    Texture *texture{};
    int cull{}, function{}, write{};
    std::uint32_t scissor[4]{};
    float fragment_uniforms[8]{};
    std::uint32_t sampler{};
    // A drawn buffer the draw reads as its texture.
    bool noted_read{};
    std::uint32_t read_base{};
    // Into an unshown buffer.
    bool unshown{};
    std::uint32_t target{};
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
std::uint64_t g_time_shortcut_joins = 0u;  // repeated draws that joined so (stats)
// Frames that drew nothing on the screen, only off-screen buffers: the GPU finishes their work at the flip.
std::uint64_t g_time_offscreen_finishes = 0u;
std::uint64_t g_time_repeat_draws = 0u;  // draws taken by submit_repeat (stats)

// The last draw's target, when it is a buffer the game shows: a draw to the same one in the same frame skips
// the look-ups in s.drawn and s.shown, whose answers cannot have changed.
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

void end_scene(State &s) {
    flush_batch(s);
    if (!s.in_scene) return;
    const StageScope in_scene(Stage::Scene);
    const std::uint64_t end_start = now_us();
    if (g_scene_now != nullptr) {
        // Its two notifications: the GPU writes the scene's sequence into them as its vertex, then its
        // fragment work is done.
        SceneRecord &r = *g_scene_now;
        const std::uint32_t slot = g_scenes_submitted.load(std::memory_order_relaxed) % kProfileSlots;
        r.sequence = ++g_scene_sequence;
        r.submit_us = end_start;
        const SceGxmNotification vertex{g_notifications + slot * 2u, r.sequence};
        const SceGxmNotification fragment{g_notifications + slot * 2u + 1u, r.sequence};
        sceGxmEndScene(s.context, &vertex, &fragment);
        g_scenes_submitted.store(g_scenes_submitted.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
        g_scene_now = nullptr;
    } else {
        sceGxmEndScene(s.context, nullptr, nullptr);
    }
    g_time_scene_end += now_us() - end_start;
    if (g_draw_log_all && s.scene == -1) {
        // A logged frame: the screen as each of its scenes leaves it, to see which scene draws what.
        sceGxmFinish(s.context);
        const std::string name = "draw_log_" + std::to_string(g_draw_log_pictures) + "_pass_" +
                                 std::to_string(s.display_scenes);
        log("effect draws: screen scene " + std::to_string(s.display_scenes) + " ends after draw " +
            std::to_string(g_effect_log_draw == 0u ? 0u : g_effect_log_draw - 1u) + " (" + name + ")");
        write_picture(name, s.display_data[s.back], kWidth, kHeight, kStride);
    }
    s.in_scene = false;
    s.scene = -2;
    s.scene_written = State::Area{};
    s.scene_read = State::Area{};
}

constexpr unsigned kOffscreens = 6u;
constexpr std::uint64_t kOffscreenFrames = 60u;  // frames a buffer counts as drawn after the last draw into it
std::uint32_t g_time_offscreen_draws = 0u, g_time_feedback_copies = 0u, g_time_feedback_reused = 0u;
std::uint32_t g_time_offscreen_resizes = 0u;
std::atomic<std::uint64_t> g_time_handoff_bytes{0u};  // note_handoff_bytes  // new memory for a surface (and a wait for the GPU)
std::uint32_t g_time_unread_draws = 0u;

std::uint32_t bytes_per_pixel(std::uint32_t format) { return format == 3u ? 4u : 2u; }

// A buffer drawn into again after this many frames without, or seen for the first time, is drawn for this
// many frames whether or not anything reads it yet.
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

// Whether a draw into the unshown buffer at `base` goes to the GPU: during its trial, or while something has
// read it in the last kOffscreenFrames.
bool unshown_wanted(State &s, std::uint32_t base, std::uint32_t stride) {
    State::Unshown &u = unshown_entry(s, base);
    if (s.frame - u.last > kOffscreenFrames) u.first = s.frame;
    u.last = s.frame;
    u.stride = stride;
    ++u.draws;
    const bool trial = s.frame - u.first < kTrialFrames;
    const bool read = u.ever_read && s.frame - u.read <= kOffscreenFrames;
    if (trial || read) {
        ++u.kept;
        return true;
    }
    ++g_time_unread_draws;
    return false;
}

void note_read(State &s, std::uint32_t base) {
    for (State::Unshown &u : s.unshown) {
        if (u.base != base) continue;
        u.read = s.frame;
        u.ever_read = true;
        ++u.reads;
        return;
    }
}

// The surface size for a buffer `stride` PSP pixels a row: 512 for up to 256, else 1024.
unsigned offscreen_size(std::uint32_t stride) { return stride != 0u && stride <= 256u ? 512u : kStride; }

// Points an off-screen surface at its memory: size x size pixels, pitch a row.
bool init_offscreen_surface(State::Offscreen &o) {
    return sceGxmColorSurfaceInit(&o.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                  SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, o.size, o.size,
                                  o.pitch, o.memory) >= 0;
}

// Video memory first; main memory when it is full.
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
        end_scene(s);  // (submits the batch, which may read the old memory)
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
        ++g_time_offscreen_resizes;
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
    if (s.in_scene && s.scene == i) end_scene(s);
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

// The off-screen surface for the game's buffer at `base`, made when it is first drawn into; -1 when there is
// no memory.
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
    o.reach_x = o.reach_y = 0u;  // (another buffer's: how far its draws reach starts over)
    o.stride = want_stride;
    o.format = format;
    o.used = s.frame;
    size_offscreen(s, oldest, o.stride);
    return oldest;
}

// A drawn buffer that holds video memory offset `at`: its memory, the PSP pixel `at` is in it, and its
// format; -1 for the screen's surfaces, 0.. for off-screen ones, -2 when no drawn buffer holds it.
struct Source {
    int which{-2};  // -1 the screen being drawn, -4 the picture shown, -2 none, else an off-screen buffer
    void *memory{};
    std::uint32_t x{}, y{}, stride{}, format{};
    // Its memory's pixels a row, and how far it reaches: an off-screen surface's pitch for both, the screen's
    // 1024 for both; a copy of either is 1024 a row with the extent of what it copied.
    unsigned pitch{kStride}, extent{kStride};
    bool open{};  // the open scene draws into it (it cannot be read)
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
        found.which = -4;  // the picture shown: not the screen being drawn, so read as it is, without a copy
        found.memory = s.display_data[s.front];
        return found;
    }
    return found;
}

// A draw that reads the buffer it draws into reads a copy of it, made at the first such draw of the frame.
bool gpu_copy(State &s, const void *source, unsigned source_pitch, unsigned width, unsigned height) {
    static bool tried = false;
    static Variant *variant = nullptr;
    static SceGxmFragmentProgram *fragment = nullptr;
    if (!tried) {
        tried = true;
        static PreparedDraw copy;
        copy.textured = true;
        copy.texture_function = 3u;  // replace: the texture's colour and alpha as they are
        static DrawCall none;
        const BlendPlan plan = plan_blend(copy, none);
        const std::uint32_t key = variant_key(copy, plan, false);
        variant = variant_for(key);
        if (variant != nullptr && variant->usable) fragment = fragment_program_for(copy, *variant, key, plan);
        if (fragment == nullptr) log("the GPU copy's fragment program could not be made: copies go through the CPU");
    }
    if (fragment == nullptr) return false;
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u};
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u};
    if (vertex_at + 4u * sizeof(PreparedVertex) > kVertexBytes || index_at + 6u * sizeof(std::uint16_t) > kIndexBytes)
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

    // The copy surface and its render target take the source's size: the screen's own or an off-screen one's.
    if (sceGxmColorSurfaceInit(&s.feedback_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                               SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, width, height,
                               kStride, s.feedback_memory) < 0)
        return false;
    s.feedback_target = width == kWidth && height == kHeight                             ? s.targets[0]
                        : width == 128u && height == 128u && s.offscreen_fit[0] != nullptr ? s.offscreen_fit[0]
                        : width == 256u && height == 256u && s.offscreen_fit[1] != nullptr ? s.offscreen_fit[1]
                        : width == kStride && height == kHeight && s.offscreen_targets[2] != nullptr
                            ? s.offscreen_targets[2]
                        : width == kStride ? s.offscreen_targets[1]
                                           : s.offscreen_targets[0];
    end_scene(s);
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
    if (sceGxmTextureInitLinearStrided(&texture, source, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, source_pitch,
                                       source_pitch, source_pitch * 4u) < 0) {
        end_scene(s);
        return false;
    }
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmSetFragmentTexture(s.context, 0u, &texture);
    g_texture_bound = false;
    g_fragment_uniform_owner = nullptr;
    sceGxmSetCullMode(s.context, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(s.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(s.context, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, 0u, 0u, width - 1u, height - 1u);
    sceGxmSetVertexStream(s.context, 0u, v);
    sceGxmDraw(s.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, index, 6u);
    end_scene(s);
    return true;
}

bool feedback_copy(State &s, Source &from, const State::Area *read) {
    if (s.feedback_memory == nullptr) {
        static std::uint64_t failed_at = 0u;
        static bool failed = false;
        if (failed && s.frame - failed_at < 300u) return false;
        const std::size_t bytes = 4u * kStride * kSurfaceRows;
        s.feedback_memory = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes,
                                      SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_feedback");
        if (s.feedback_memory == nullptr) {
            failed = true;
            failed_at = s.frame;
            return false;
        }
        failed = false;
        std::memset(s.feedback_memory, 0, bytes);
        if (sceGxmColorSurfaceInit(&s.feedback_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kStride,
                                   kSurfaceRows, kStride, s.feedback_memory) < 0)
            log("the copy surface could not be set up: copies go through the CPU");
    }
    const bool screen = from.which == -1;
    const unsigned size = screen ? 0u : s.offscreens[static_cast<std::size_t>(from.which)].size;
    // An off-screen buffer's copy covers what its draws reach (all they have drawn), on the smallest target
    // that holds it.
    const unsigned rx = screen ? 0u : std::min(s.offscreens[static_cast<std::size_t>(from.which)].reach_x, size);
    const unsigned ry = screen ? 0u : std::min(s.offscreens[static_cast<std::size_t>(from.which)].reach_y, size);
    const bool beyond = !screen && (rx > s.feedback_w || ry > s.feedback_h);
    const bool stale = (read != nullptr ? read->overlaps(s.feedback_dirty) : !s.feedback_dirty.empty()) || beyond;
    if (s.feedback_which != from.which || s.feedback_frame != s.frame || stale) {
        unsigned width = screen ? kWidth : size, height = screen ? kHeight : size;
        if (!screen && g_short_wanted.load(std::memory_order_relaxed)) {
            if (rx == 0u || ry == 0u) {
            } else if (rx <= 128u && ry <= 128u && s.offscreen_fit[0] != nullptr) {
                width = height = 128u;
            } else if (rx <= 256u && ry <= 256u && s.offscreen_fit[1] != nullptr) {
                width = height = 256u;
            } else if (rx <= 512u && ry <= 512u) {
                width = height = 512u;
            } else if (size == kStride && ry <= kHeight && s.offscreen_targets[2] != nullptr) {
                width = kStride;
                height = kHeight;
            }
        }
        const bool gpu = gpu_copy(s, from.memory, from.pitch, width, height);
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
        ++g_time_feedback_copies;
        static unsigned logged = 0u;
        if (logged < 8u) {
            ++logged;
            log(std::string("a draw reads the buffer it draws into: it reads a copy made this frame (") +
                (gpu ? "by the GPU)" : "by the CPU)"));
        }
    } else {
        ++g_time_feedback_reused;  // what it reads not drawn into since the last copy
    }
    from.memory = s.feedback_memory;
    from.pitch = kStride;  // (the extent stays the source's)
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

// False when it cannot be.
bool exr_filter(State &s, const Source &screen) {
    static Variant *variant = nullptr;
    static bool tried = false;
    static PreparedDraw copy;
    static BlendPlan plan;
    constexpr std::uint32_t kKey = (1u << 20u) | (3u << 21u);
    if (!tried) {
        tried = true;
        auto made = std::make_unique<Variant>();
        if (build_program("frag_exr3", kExRevengeSource, true, made->program)) {
            const auto *program = reinterpret_cast<const SceGxmProgram *>(made->program.data());
            if (sceGxmShaderPatcherRegisterProgram(s.patcher, program, &made->id) >= 0) {
                made->clut = sceGxmProgramFindParameterByName(program, "uTexel");  // (its one uniform)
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
            log("EX Revenge's own pass could not be made: the game's effect is drawn");
        }
    }
    if (variant == nullptr) return false;
    SceGxmFragmentProgram *fragment = fragment_program_for(copy, *variant, kKey, plan);
    if (fragment == nullptr) return false;
    const std::size_t vertex_at = (s.vertex_used + 31u) & ~std::size_t{31u};
    const std::size_t index_at = (s.index_used + 3u) & ~std::size_t{3u};
    if (vertex_at + 4u * sizeof(PreparedVertex) > kVertexBytes || index_at + 6u * sizeof(std::uint16_t) > kIndexBytes)
        return false;
    // The screen as drawn so far: its scene ended, its memory read as it is.
    const Source &from = screen;
    if (from.memory == nullptr || from.pitch == 0u) return false;
    if (s.in_scene) end_scene(s);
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
    begin_scene(s, -1);
    sceGxmSetFragmentProgram(s.context, fragment);
    void *buffer = nullptr;
    if (sceGxmReserveFragmentDefaultUniformBuffer(s.context, &buffer) >= 0 && buffer != nullptr) {
        const float texel[4] = {1.0f / static_cast<float>(from.pitch), 1.0f / static_cast<float>(from.pitch), 0.0f, 0.0f};
        sceGxmSetUniformDataF(buffer, variant->clut, 0u, 4u, texel);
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
    g_fragment_uniform_owner = nullptr;
    if (s.feedback_frame == s.frame && s.feedback_which == -1)
        s.feedback_dirty.add(State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    ++g_time_exr;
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
        palette_read = true;  // (a 16-bit index a pixel: the buffer's own size)
    }
    // A palette read: counted, and said for its first few, once it has its texture.
    const auto counted = [&](Texture *made) {
        if (palette_read && made != nullptr) {
            ++g_time_palette_reads;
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

} // namespace

// The screen's depth buffer: room for four samples a pixel, whichever is on.
std::size_t depth_buffer_bytes() {
    const std::size_t width = (kWidth + SCE_GXM_TILE_SIZEX - 1u) & ~(SCE_GXM_TILE_SIZEX - 1u);
    const std::size_t height = (kHeight + SCE_GXM_TILE_SIZEY - 1u) & ~(SCE_GXM_TILE_SIZEY - 1u);
    return 4u * width * height * 4u;
}
void *depth_alloc(bool video) {
    return gpu_alloc(video ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                     depth_buffer_bytes(), SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_depth");
}
int init_depth_surface(State &s) {
    const bool on = g_msaa == SCE_GXM_MULTISAMPLE_4X;
    return sceGxmDepthStencilSurfaceInit(&s.depth_surface, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                         SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, s.depth_width * (on ? 2u : 1u),
                                         s.depth_memory, nullptr);
}

// One frame's vertex and index buffers in `placement`: both or neither.
bool geometry_pair(Placement placement, std::uint8_t *&vertices, std::uint8_t *&indices) {
    vertices = static_cast<std::uint8_t *>(geometry_alloc(placement, kVertexBytes, "d012_vertices"));
    indices = vertices != nullptr ? static_cast<std::uint8_t *>(geometry_alloc(placement, kIndexBytes, "d012_indices"))
                                  : nullptr;
    if (indices != nullptr) return true;
    gpu_free(vertices);
    vertices = nullptr;
    return false;
}

void note_geometry_placement() {
    g_geometry_placement = g_buffer_placement[0];
    g_geometry_mixed = false;
    for (unsigned i = 1; i < kFrameBuffers; ++i) g_geometry_mixed = g_geometry_mixed || g_buffer_placement[i] != g_geometry_placement;
}

bool pipe_cache_in_effect() { return g_memory_override ? g_override_pipe_cache : g_pipe_cache_wanted.load(std::memory_order_relaxed); }
bool grouped_in_effect() { return g_memory_override ? g_override_grouped : g_grouped_wanted.load(std::memory_order_relaxed); }

std::string describe_memory() {
    return std::string("vertex and index buffers ") + (g_geometry_mixed ? "partly in the memory asked for" : placement_name(g_geometry_placement)) +
           ", depth buffer in " + (g_depth_in_video ? "video" : "main") + " memory, pipe indices " + (pipe_cache_in_effect() ? "kept by each side" : "read at every item") +
           ", repeated draws " + (grouped_in_effect() ? "grouped in the pipe" : "one item each");
}

// Frame buffer i's vertex and index buffers moved to `want`, the GPU done with them.
bool move_geometry_buffer(State &s, unsigned i, Placement want) {
    std::uint8_t *vertices = nullptr, *indices = nullptr;
    Placement got = want;
    const bool beside = geometry_pair(want, vertices, indices);
    gpu_free(s.vertex_memory[i]);
    gpu_free(s.index_memory[i]);
    s.vertex_memory[i] = s.index_memory[i] = nullptr;
    if (!beside && !geometry_pair(want, vertices, indices)) {
        got = g_buffer_placement[i];
        if (!geometry_pair(got, vertices, indices)) {
            got = Placement::Uncached;
            if (!geometry_pair(got, vertices, indices)) return false;
        }
    }
    s.vertex_memory[i] = vertices;
    s.index_memory[i] = indices;
    g_buffer_placement[i] = got;
    return true;
}

// The screen's depth buffer moved, the GPU done with it: a new one first, else it stays where it is.
void move_depth(State &s, bool video) {
    void *&home = video ? s.depth_video_memory : s.depth_main_memory;
    const bool made = home == nullptr;
    if (made) home = depth_alloc(video);
    if (home == nullptr) {
        log(std::string("the depth buffer stays in ") + (g_depth_in_video ? "video" : "main") + " memory (no room in " +
            (video ? "video" : "main") + " memory)");
        return;
    }
    void *old = s.depth_memory;
    s.depth_memory = home;
    if (const int code = init_depth_surface(s); code < 0) {
        s.depth_memory = old;
        init_depth_surface(s);
        if (made) {
            gpu_free(home);
            home = nullptr;
        }
        log("the depth buffer could not move (0x" + hex(static_cast<std::uint32_t>(code)) + ")");
        return;
    }
    g_depth_in_video = video;
    // Main memory is given back when the buffer leaves it; video memory is kept.
    if (video && s.depth_main_memory != nullptr) {
        gpu_free(s.depth_main_memory);
        s.depth_main_memory = nullptr;
    }
}

// Takes the memory asked for at a flip, between scenes: the GPU first finishes what it has.
void apply_memory(State &s) {
    const Placement want_geometry =
        g_memory_override ? g_override_geometry : static_cast<Placement>(g_geometry_wanted.load());
    const bool want_depth = g_memory_override ? g_override_depth_video : g_depth_video_wanted.load();
    if (want_geometry == g_geometry_asked && want_depth == g_depth_asked) return;
    g_geometry_asked = want_geometry;
    g_depth_asked = want_depth;
    sceGxmFinish(s.context);
    if (want_depth != g_depth_in_video) move_depth(s, want_depth);
    for (unsigned i = 0; i < kFrameBuffers; ++i) {
        if (g_buffer_placement[i] == want_geometry && s.vertex_memory[i] != nullptr) continue;
        if (!move_geometry_buffer(s, i, want_geometry)) {
            s.ready = false;
            log("stopped: no memory for the vertex buffers at all");
            return;
        }
    }
    note_geometry_placement();
    s.vertex_used = s.index_used = 0u;
    log("memory: " + describe_memory());
}

// Points the scene at the render target, colour surfaces and depth surface for g_msaa.
int apply_msaa(State &s) {
    const bool on = g_msaa == SCE_GXM_MULTISAMPLE_4X;
    s.target = s.targets[on ? 1 : 0];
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
    log(on ? "4x multisampling on" : "multisampling off");
    return 0;
}
std::atomic<bool> g_msaa_wanted{true};  // 4x multisampling asked for (taken at the next flip)


void register_timed_tests();  // (below, with the flip code)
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
    // The default when 32 is refused.)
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
    // (The GPU profile's notifications and thread are set up only when "Record GPU profile" is first chosen:
    // gpu_profile_flip.

    // Two render targets, without and with 4x multisampling, so a tap can switch between them.
    for (unsigned m = 0; m < 2u; ++m) {
        SceGxmRenderTargetParams target{};
        target.flags = 0u;
        target.width = kWidth;
        target.height = kHeight;
        target.scenesPerFrame = 8u;
        target.multisampleMode = m == 0u ? SCE_GXM_MULTISAMPLE_NONE : SCE_GXM_MULTISAMPLE_4X;
        target.multisampleLocations = 0u;
        target.driverMemBlock = -1;
        if (const int code = sceGxmCreateRenderTarget(&target, &s.targets[m]); code < 0)
            return fail("sceGxmCreateRenderTarget", code);
    }
    // 4x multisampling on; the Settings page can turn it and render to texture off, from the first flip.
    g_msaa = SCE_GXM_MULTISAMPLE_4X;
    {
        // Off-screen surfaces: no multisampling, several scenes a frame. 1024 x 1024: a PSP buffer of up to
        // 512 x 512 at twice the size.
        for (unsigned i = 0; i < 2u; ++i) {
            SceGxmRenderTargetParams target{};
            target.width = i == 0u ? kStride / 2u : kStride;
            target.height = i == 0u ? kSurfaceRows / 2u : kSurfaceRows;
            target.scenesPerFrame = 8u;  // GXM allows 1 to 8 (SCE_GXM_MAX_SCENES_PER_RENDERTARGET)
            target.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
            target.driverMemBlock = -1;
            if (const int code = sceGxmCreateRenderTarget(&target, &s.offscreen_targets[i]); code < 0)
                return fail("sceGxmCreateRenderTarget (off-screen)", code);
        }
        // The top half of [1], for a buffer that draws only there.
        SceGxmRenderTargetParams half{};
        half.width = kStride;
        half.height = kHeight;
        half.scenesPerFrame = 8u;
        half.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
        half.driverMemBlock = -1;
        // 128 and 256 square, for buffers whose draws keep to a corner.
        for (unsigned i = 0; i < 2u; ++i) {
            SceGxmRenderTargetParams small{};
            small.width = small.height = i == 0u ? 128u : 256u;
            small.scenesPerFrame = 8u;
            small.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
            small.driverMemBlock = -1;
            if (sceGxmCreateRenderTarget(&small, &s.offscreen_fit[i]) < 0) s.offscreen_fit[i] = nullptr;
        }
        if (const int code = sceGxmCreateRenderTarget(&half, &s.offscreen_targets[2]); code < 0) {
            log("the half-height off-screen target could not be made (0x" + hex(static_cast<std::uint32_t>(code)) +
                "): off-screen buffers are drawn whole");
            s.offscreen_targets[2] = nullptr;
        }
    }

    for (unsigned i = 0; i < kDisplayBuffers; ++i) {
        // 1024 rows: the game may read its picture as a texture of 512 rows.
        s.display_data[i] = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 4u * kStride * kSurfaceRows,
                                      SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE, "d012_display");
        if (s.display_data[i] == nullptr && i >= 2u) {
            s.display_count = i;
            log("no room for a third display buffer: two, as before test 149");
            break;
        }
        if (s.display_data[i] == nullptr) return fail("no memory for the display buffers");
        g_display_address[i] = s.display_data[i];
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
    // In video memory by default: where the screen is split into scenes that keep their depth, the GPU stores
    // and loads the whole buffer at every split, some 15 MB a frame without multisampling, which went through
    // the main memory the game's core uses.
    g_depth_asked = g_depth_video_wanted.load();
    void *depth = g_depth_asked ? depth_alloc(true) : nullptr;
    g_depth_in_video = depth != nullptr;
    if (depth == nullptr) {
        if (g_depth_asked) log("the depth buffer is in main memory (no room in video memory)");
        depth = depth_alloc(false);
    }
    if (depth == nullptr) return fail("no memory for the depth buffer");
    s.depth_memory = depth;
    (g_depth_in_video ? s.depth_video_memory : s.depth_main_memory) = depth;
    s.depth_width = depth_width;
    // The off-screen depth buffer for 512 surfaces; the 1024 one is made when a 1024 surface is first wanted.
    if (!offscreen_depth_for(s, kStride / 2u)) return fail("no memory for the off-screen depth buffer");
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

    // The vertex and index buffers, where the Settings page asks; video memory that runs out leaves the rest
    // uncached.
    g_geometry_asked = static_cast<Placement>(g_geometry_wanted.load());
    for (unsigned i = 0; i < kFrameBuffers; ++i) {
        g_buffer_placement[i] = g_geometry_asked;
        if (!geometry_pair(g_geometry_asked, s.vertex_memory[i], s.index_memory[i])) {
            g_buffer_placement[i] = Placement::Uncached;
            if (g_geometry_asked == Placement::Uncached ||
                !geometry_pair(Placement::Uncached, s.vertex_memory[i], s.index_memory[i]))
                return fail("no memory for the vertices");
        }
    }
    note_geometry_placement();
    log("memory: " + describe_memory());
    bool arena = false;
    for (const std::size_t mib : {40u, 32u, 24u, 16u}) {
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
    register_timed_tests();
    if (void *slabs = gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kResidentSlabs * kResidentSlabBytes,
                                SCE_GXM_MEMORY_ATTRIB_READ, "d012_resident")) {
        for (std::uint32_t i = 0; i < kResidentSlabs; ++i)
            g_slabs[i].memory = static_cast<std::uint8_t *>(slabs) + static_cast<std::size_t>(i) * kResidentSlabBytes;
        log("resident vertex slabs: " + std::to_string(kResidentSlabs) + " of " +
            std::to_string(kResidentSlabBytes >> 10u) + " KiB");
    }
    preload_programs();
    if (g_half_wanted.load()) convert_shipped_programs();
    s.ready = true;
    log("ready: 960x544");
    return true;
}

bool available() { return state().ready; }

// What the last GPU-vertex draw worked out from the GE's state: the next one made with the same state takes
// it from here.
std::uint32_t g_time_memo_draws = 0;

std::atomic<std::uint64_t> g_submit_us{0};
void submit_draw(const DrawCall &call, const psprecomp::GuestMemory &memory);
void emit_draw(State &s, const DrawCall &call, const Emit &e, std::uint64_t t3, std::uint32_t epoch);

// The time in here, against the worker's, shows what reading the command lists themselves costs.
void finish_gpu_for_test() {
    sceGxmFinish(state().context);
    sceGxmDisplayQueueFinish();
}
void register_timed_tests() {
    portablekit::bench::TimedTestHost host;
    host.log = [](const char *line) { log(line); };
    host.finish_gpu = finish_gpu_for_test;
    host.set_gpu_draws_off = [](bool off) { g_gpu_draws_off = off; };
    host.start_cpu_profile = [](const char *label) { stall_watchdog::start_cpu_profile(label); };
    host.stop_cpu_profile = [] { stall_watchdog::stop_cpu_profile(); };
    host.start_block_samples = [](const char *label) { stall_watchdog::start_block_samples(label); };
    host.stop_block_samples = [] { stall_watchdog::stop_block_samples(); };
    host.game_thread_times = [](std::uint64_t &run_us, std::uint32_t &interrupt_preempts, std::uint32_t &thread_preempts) {
        vita::ThreadTimes times;
        if (!vita::game_thread_times(times)) return false;
        run_us = times.run_us;
        interrupt_preempts = times.interrupt_preempts;
        thread_preempts = times.thread_preempts;
        return true;
    };
    host.set_render_memory = [](const portablekit::bench::RenderMemory *memory) {
        using portablekit::bench::GeometryMemory;
        g_memory_override = memory != nullptr;
        if (memory != nullptr) {
            g_override_geometry = memory->geometry == GeometryMemory::Cached  ? Placement::Cached
                                  : memory->geometry == GeometryMemory::Video ? Placement::Video
                                                                              : Placement::Uncached;
            g_override_depth_video = memory->depth_in_video;
            g_override_pipe_cache = memory->pipe_index_cache;
            g_override_grouped = memory->grouped_draws;
        }
        g_override_work = memory != nullptr ? memory->cpu_work : 0u;
        g_cpu_work_now.store(g_override_work, std::memory_order_relaxed);
        // (The GPU's draws are turned off on every other frame, at each flip: flip.
        if (g_work_gpu_off && g_override_work != 1u) g_gpu_draws_off = false;
        g_work_gpu_off = g_override_work == 1u;
        g_pipe_cache_now.store(pipe_cache_in_effect(), std::memory_order_relaxed);
        g_grouped_now.store(grouped_in_effect(), std::memory_order_relaxed);
        apply_memory(state());
    };
    host.render_memory = [](portablekit::bench::RenderMemory &out) {
        using portablekit::bench::GeometryMemory;
        out.geometry = g_geometry_placement == Placement::Cached  ? GeometryMemory::Cached
                       : g_geometry_placement == Placement::Video ? GeometryMemory::Video
                                                                  : GeometryMemory::Uncached;
        out.depth_in_video = g_depth_in_video;
        out.pipe_index_cache = pipe_cache_in_effect();
        out.grouped_draws = grouped_in_effect();
        out.cpu_work = g_override_work;
        out.mixed = g_geometry_mixed;
        return true;
    };
    host.describe_config = [] {
        static char text[512];
        std::snprintf(text, sizeof text, "build %d; batching %s; overlay preload %s; call tracking off outside profiles; %s",
                      portablekit::vita_build::kGraphicsTest, std::getenv("D012_NO_BATCHING") ? "OFF" : "on",
                      std::getenv("D012_NO_OVERLAY_PRELOAD") ? "OFF" : "on", describe_memory().c_str());
        return static_cast<const char *>(text);
    };
    portablekit::bench::set_timed_test_host(host);
}

// Whether the next frame's drawing is skipped, decided at each flip: during the timed test's drawing-off
// phases, and while a dialog covers the screen.
bool g_skip_frame = false;
bool skip_next_frame() { return portablekit::bench::drawing_suspended() || vita::dialog_covers_game(); }

static void advance_map_probe() { portablekit::bench::on_flip(now_us()); }

// The screen's 2D draws with vertices made here wait in g_held until a draw of another kind, a block transfer
// or the flip. Then each that is alpha-tested and writes one depth goes without its depth write when a later
// held depth clear over the whole screen covers it first and no held draw between reads its depth (one whose
// depth test could come out otherwise). After the last held draw nothing is known: the rest keep theirs.
struct HeldDraw {
    DrawCall call;
    float x0{}, y0{}, x1{}, y1{}, z{};
    float z_min{};  // its vertices' least depth
    bool candidate{};
};
std::vector<HeldDraw> g_held;
// The last held depth clear: no draw after it can lose its depth write, so none is looked at past it.
std::size_t g_held_last_clear = 0u;
bool g_held_any_clear = false;
const psprecomp::GuestMemory *g_held_memory = nullptr;
std::uint32_t g_time_held_dropped = 0u, g_time_held_kept = 0u, g_time_drew_nothing = 0u;
// Holding only pays where a depth clear comes after an alpha-tested depth-writing draw it covers, in the same run
// of such 2D draws. A frame holds when the frame before had one, seen whether it held or not; otherwise its 2D
// draws go straight to the screen, as before test 258 (the same picture: they keep their depth writes).
// (Character select: 1175 such draws a frame, none dropping a depth write, the copies cost the drawer its 30 fps.)
struct HoldRect {
    float x0, y0, x1, y1;
};
std::vector<HoldRect> g_hold_rects;  // this run's candidates, while not holding
bool g_hold_on = true, g_hold_next = false;
// (Test 276) A frame holds only after a frame with a 3D draw. Menus draw only 2D: there holding gains nothing
// (the GPU took 10 ms of character select's frame) and copying 1,175 draws a frame cost the drawing thread
// 40 ms (test 276's first log, character select after a battle: busy 56 ms a frame). Before, a battle's HUD
// left holding on and character select kept it on (its draws do lose their depth writes to a later clear),
// while a character select reached from the title never started it.
bool g_frame_3d = false;
// (Test 277) And only while the port allows it: D012 allows it while the battle overlay is installed (fights and
// the world map), not in the menus (set_hold_allowed, from d012_camera.cpp's overlay hook). On by default.
std::atomic<bool> g_hold_allowed{true};
std::uint32_t g_time_held_frames = 0u, g_time_unheld_draws = 0u;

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

// Notes, for the next frame's choice, a held kind of draw that is not held.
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

// A draw whose every pixel the alpha test throws away: alpha 0 (vertex or material) times the texture's, and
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
    // Its rectangle within its scissor: a clear's and a candidate's fill by the same rule, so a rectangle
    // inside the clear's has every pixel cleared.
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
    // Only a later depth clear can take a draw's depth write: a draw after the last one keeps it, and the
    // search for one never goes past it. (Test 276: the decisions from held::decide, the same as test 258's
    // search of every later draw, without its square: character select's 1,175 held draws took the drawing
    // thread 100 ms a frame.)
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
            ++g_time_held_dropped;
            g_hold_next = true;
        } else {
            ++g_time_held_kept;
        }
    }
    for (const HeldDraw &h : g_held) submit_draw(h.call, *g_held_memory);
    g_held.clear();
    g_held_any_clear = false;
    g_held_last_clear = 0u;
    g_repeat.valid = false;
}

void submit(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    if (g_skip_frame) return;
    const std::uint64_t start = draw_clock();
    State &s = state();
    if (holdable(s, call)) {
        if (draws_nothing(call)) {
            ++g_time_drew_nothing;
            g_repeat.valid = false;
        } else if (g_hold_on) {
            hold(call, memory);
        } else {
            note_unheld(call);
            ++g_time_unheld_draws;
            submit_draw(call, memory);
        }
    } else {
        if (!call.through) g_frame_3d = true;
        flush_held();
        submit_draw(call, memory);
    }
    g_submit_us.fetch_add(draw_clock() - start, std::memory_order_relaxed);
}

// A draw with the previous draw's state, from the state submit_draw worked out for that draw.
bool repeat_draw(const DrawCall &call) {
    if (!g_repeat.valid) return false;
    const bool raw = call.raw_vertices != nullptr && call.vertices.empty();
    if (!raw || call.raw_stride != g_repeat.stride) return false;
    State &s = state();
    if (!s.ready) return false;
    const StageScope in_draw(Stage::Enter);
    ++g_time_repeat_draws;
    if (call.raw_count == 0u || call.raw_count > 0x10000u) return true;
    const Emit &e = g_repeat.e;
    if (g_repeat_opaque_by_vertices && !vertex_alpha_255(call, e.gpu.color, s.frame)) {
        --g_time_repeat_draws;
        return false;
    }
    if (e.want >= 0 && !s.scene_read.empty()) {
        --g_time_repeat_draws;
        return false;
    }
    if (e.unshown) {
        for (State::Unshown &u : s.unshown) {
            if (u.base != e.target) continue;
            ++u.draws;
            ++u.kept;
            break;
        }
    }
    if (e.noted_read) note_read(s, e.read_base);
    if (s.in_scene && s.scene != e.want) end_scene(s);
    if (s.feedback_frame == s.frame && s.feedback_which == e.want)  // what it draws on: not in the last copy
        s.feedback_dirty.add(e.want >= 0 ? State::Area{static_cast<float>(call.viewport.scissor_x1),
                                                        static_cast<float>(call.viewport.scissor_y1),
                                                        static_cast<float>(call.viewport.scissor_x2) + 1.0f,
                                                        static_cast<float>(call.viewport.scissor_y2) + 1.0f}
                                         : State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    if (e.want >= 0) {
        s.offscreens[static_cast<std::size_t>(e.want)].used = s.frame;
        ++g_time_offscreen_draws;
    }
    g_offscreen_mapping = e.want >= 0;
    stage(Stage::State);
    emit_draw(s, call, e, draw_clock(), g_repeat_epoch);
    return true;
}

void submit_repeat(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    if (g_skip_frame) return;
    const std::uint64_t start = draw_clock();
    State &s = state();
    if (holdable(s, call)) {
        if (draws_nothing(call)) {
            ++g_time_drew_nothing;
            g_repeat.valid = false;
        } else if (g_hold_on) {
            hold(call, memory);
        } else {
            note_unheld(call);
            ++g_time_unheld_draws;
            submit_draw(call, memory);
        }
    } else {
        if (!call.through) g_frame_3d = true;
        flush_held();
        if (!repeat_draw(call)) submit_draw(call, memory);
    }
    g_submit_us.fetch_add(draw_clock() - start, std::memory_order_relaxed);
}

// The rest of a draw once its state is worked out: its uniforms, the batch it joins or starts, and its
// vertices and indices.
void emit_draw(State &s, const DrawCall &call, const Emit &e, std::uint64_t t3, std::uint32_t epoch) {
    const PreparedDraw &draw = s.draw;
    const int want = e.want;
    const bool raw = e.raw;
    const GpuKey &gpu = e.gpu;
    Variant *const variant = e.variant;
    SceGxmFragmentProgram *const fragment = e.fragment;
    GpuVariant *const gpu_variant = e.gpu_variant;
    SceGxmVertexProgram *const vertex_program = e.vertex_program;
    Texture *const texture = e.texture;
    const int cull = e.cull, function = e.function, write = e.write;
    const std::uint32_t(&scissor)[4] = e.scissor;
    const float(&fragment_uniforms)[8] = e.fragment_uniforms;
    const std::uint32_t sampler = e.sampler;
    GpuUniforms &uniforms = g_gpu_uniforms;
    if (want >= 0) {
        State::Offscreen &o = s.offscreens[static_cast<std::size_t>(want)];
        const unsigned nx = std::min((draw.scissor_x2 + 1u) * 2u, o.size);
        const unsigned ny = std::min((draw.scissor_y2 + 1u) * 2u, o.size);
        o.reach_x = std::max(o.reach_x, nx);
        o.reach_y = std::max(o.reach_y, ny);
        if (s.in_scene && s.scene == want && (nx > s.scene_w || ny > s.scene_h)) end_scene(s);
    }
    if (want == -1 && draw.depth_test && (s.display_scenes > 1u || (s.display_scenes == 1u && !(s.in_scene && s.scene == -1))))
        s.depth_after_split = true;
    const std::uint64_t tu = draw_clock();
    stage(Stage::Uniforms);
    g_depth_nudge = 0.0f;
    if (want == -1 && draw.depth_test && g_depth_ties.load(std::memory_order_relaxed)) {
        const float toward = draw.depth_function == 6u || draw.depth_function == 7u   ? 1.0f
                             : draw.depth_function == 4u || draw.depth_function == 5u ? -1.0f
                                                                                       : 0.0f;
        g_depth_nudge = toward * kNudgeStep * static_cast<float>(g_nudge_writes);
        if (draw.depth_write && g_depth_ties_overlays.load(std::memory_order_relaxed)) g_depth_nudge = 0.0f;
        const bool first_scene = s.display_scenes == 0u || (s.display_scenes == 1u && s.in_scene && s.scene == -1);
        // (test 276) The draw log: each screen draw's move, for the ground at the foot of the scenery (test
        // 275's labyrinth log, frame 14: the nearest strip of ground missing while the draws matched the
        // frames on either side). After the draw's own lines; a draw that repeats the last one's state has none.
        if (g_effect_log_frames != 0u && (g_draw_log_all || !call.through)) {
            char line[200];
            std::snprintf(line, sizeof line,
                          "effect draw depth: moved %u/64 of a PSP step %s (func %u, write %u, scene %s), %u vertices%s",
                          static_cast<unsigned>(std::fabs(g_depth_nudge) / kNudgeStep + 0.5f),
                          toward > 0.0f ? "forward" : toward < 0.0f ? "back" : "(none)",
                          static_cast<unsigned>(draw.depth_function), draw.depth_write ? 1u : 0u,
                          first_scene ? "first" : "later", raw ? static_cast<unsigned>(call.raw_count)
                                                               : static_cast<unsigned>(call.vertices.size()),
                          raw ? " (GPU)" : "");
            log(line);
        }
        if (first_scene && draw.depth_write && toward != 0.0f && g_nudge_writes < kNudgeMost) ++g_nudge_writes;
    }
    if (raw) gpu_uniforms(call, gpu, uniforms);  // (it keeps the last draw's when the state is the same)
    g_time_uniforms += draw_clock() - tu;
    stage(Stage::State);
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
    // Most battle draws are short strips.)
    const bool draw_strip = raw && call.primitive == PrimitiveType::TriangleStrip && call.indices.empty() &&
                            g_strip_wanted.load(std::memory_order_relaxed);
    const std::uint32_t index_count = draw_strip ? source_indices + 3u : listed_count;

    Batch &b = g_batch;
    const ResidentEntry *const res = raw ? resident_for(call, stride, vertex_count, s.frame) : nullptr;
    const int slab = res != nullptr ? (res->slab & 3) : -1;  // (its slab; the byte's high bits are flags)
    bool join;
    if (epoch != 0u && b.active && b.epoch == epoch && !batch_census()) {
        // Only room and the uniforms can differ.
        join = b.vertex_count + vertex_count <= 0x10000u && (!raw || b.uniform_serial == uniforms.serial) &&
               b.strip == draw_strip && b.resident == slab;
        if (join) ++g_time_shortcut_joins;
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
    if (g_palette_draw.on || b.palette) join = false;
    static const bool no_batching = std::getenv("D012_NO_BATCHING") != nullptr;
    const bool would_join = join;
    if (no_batching) join = false;
    if (batch_census()) {
        // The census: the first condition that failed.
        NoJoin why = NoJoin::Joined;
        if (!would_join) {
            if (!b.active) why = NoJoin::NoBatch;
            else if (b.vertex_program != vertex_program) why = NoJoin::VertexProgram;
            else if (b.fragment_program != fragment) why = NoJoin::FragmentProgram;
            else if (b.texture != texture) why = NoJoin::Texture;
            else if (b.sampler != sampler) why = NoJoin::Sampler;
            else if (b.cull != cull) why = NoJoin::Cull;
            else if (b.depth_function != function || b.depth_write != write) why = NoJoin::Depth;
            else if (b.stride != stride) why = NoJoin::Stride;
            else if (!std::equal(std::begin(scissor), std::end(scissor), std::begin(b.scissor))) why = NoJoin::Scissor;
            else if (std::memcmp(b.fragment_uniforms, fragment_uniforms, sizeof fragment_uniforms) != 0)
                why = NoJoin::FragmentUniforms;
            else if (b.vertex_count + vertex_count > 0x10000u) why = NoJoin::Room;
            else if (raw && b.gpu_variant != gpu_variant) why = NoJoin::GpuVariant;
            else if (b.strip != draw_strip) why = NoJoin::Primitive;
            else
                why = g_uniform_change == UniformChange::Transform ? NoJoin::UniformsTransform
                      : g_uniform_change == UniformChange::Bones   ? NoJoin::UniformsBones
                      : g_uniform_change == UniformChange::Both    ? NoJoin::UniformsBoth
                                                                   : NoJoin::UniformsOther;
        }
        ++g_census[static_cast<std::size_t>(why)];
        const bool would_transform = why == NoJoin::Joined || why == NoJoin::UniformsTransform;
        const bool would_bones = why == NoJoin::Joined || why == NoJoin::UniformsBones;
        const bool would_both = would_transform || would_bones || why == NoJoin::UniformsBoth;
        if (!would_transform) ++g_census_runs_transform;
        if (!would_bones) ++g_census_runs_bones;
        if (!would_both) {
            ++g_census_runs_both;
            census_close_run();
        }
        ++g_census_run;
    }
    // Room: a batch's vertices are one run, so a joining draw's go straight after them.
    const std::size_t vertex_bytes = static_cast<std::size_t>(vertex_count) * stride;
    const std::size_t index_bytes = static_cast<std::size_t>(index_count) * sizeof(std::uint16_t);
    const std::size_t vertex_at = ring_vertex_at(res != nullptr, join, b.vertices, b.vertex_count, stride,
                                                 s.vertex_memory[s.buffer], s.vertex_used);
    const std::size_t index_at = join ? static_cast<std::size_t>(reinterpret_cast<std::uint8_t *>(b.indices + b.index_count) -
                                                                 s.index_memory[s.buffer])
                                      : (s.index_used + 3u) & ~std::size_t{3u};
    if (!ring_fits(res != nullptr, vertex_at, vertex_bytes, kVertexBytes) || index_at + index_bytes > kIndexBytes) {
        log_once("frame-full", "a frame has more vertices than the buffers hold: the rest of it is left out");
        ++g_frame_skipped;
        return;
    }

    if (!join) {
        flush_batch(s);
        if (!s.in_scene) begin_scene(s, want);
        stage(Stage::Set);
        const std::uint64_t t4 = draw_clock();
        if (raw) {
            if (!gpu_upload(s, *gpu_variant, vertex_program, uniforms)) {
                ++g_frame_skipped;
                return;
            }
        } else if (g_bound_vertex != s.vertex_program) {
            sceGxmSetVertexProgram(s.context, s.vertex_program);
            g_bound_vertex = s.vertex_program;
        }
        if (fragment != s.bound_fragment) {
            sceGxmSetFragmentProgram(s.context, fragment);
            s.bound_fragment = fragment;
            g_fragment_uniform_owner = nullptr;
        }
        const bool palette_read = g_palette_draw.on && variant->clut != nullptr;
        if (g_palette_draw.on && variant->clut == nullptr)
            log_once("palette-read-program", "a palette read is drawn with a program without the lookup: its picture "
                                             "comes out unfiltered");
        if ((variant->alpha_reference != nullptr || variant->fog_color != nullptr || variant->blend != nullptr ||
             palette_read) &&
            (palette_read || !(g_fragment_uniform_owner == fragment &&
                               std::memcmp(g_fragment_uniform_values, fragment_uniforms, sizeof(g_fragment_uniform_values)) == 0))) {
            void *buffer = nullptr;
            g_fragment_uniform_owner = nullptr;
            if (sceGxmReserveFragmentDefaultUniformBuffer(s.context, &buffer) >= 0 && buffer != nullptr) {
                g_fragment_uniform_owner = palette_read ? nullptr : fragment;  // (a palette read's: written each time)
                std::memcpy(g_fragment_uniform_values, fragment_uniforms, sizeof(g_fragment_uniform_values));
                if (variant->alpha_reference != nullptr)
                    sceGxmSetUniformDataF(buffer, variant->alpha_reference, 0u, 1u, fragment_uniforms);
                if (variant->fog_color != nullptr) sceGxmSetUniformDataF(buffer, variant->fog_color, 0u, 3u, fragment_uniforms + 1);
                if (variant->blend != nullptr) sceGxmSetUniformDataF(buffer, variant->blend, 0u, 4u, fragment_uniforms + 4);
                if (palette_read) sceGxmSetUniformDataF(buffer, variant->clut, 0u, 4u, g_palette_draw.clut);
            }
        }
        if (palette_read) sceGxmSetFragmentTexture(s.context, 1u, &g_palette_draw.palette);
        const bool linear = draw.linear && !palette_read;
        const std::uint32_t bound_sampler = (linear ? 1u : 0u) | (draw.clamp_u ? 2u : 0u) | (draw.clamp_v ? 4u : 0u);
        if (texture != nullptr && g_texture_bound && g_texture_sampler == bound_sampler &&
            std::memcmp(&g_texture_source, &texture->gxm, sizeof(SceGxmTexture)) == 0) {
        } else if (texture != nullptr) {
            g_texture_source = texture->gxm;
            g_texture_sampler = bound_sampler;
            g_texture_bound = true;
            // The sampler is part of GXM's texture: a copy with this draw's.
            SceGxmTexture sampled = texture->gxm;
            const SceGxmTextureFilter filter = linear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
            sceGxmTextureSetMinFilter(&sampled, filter);
            sceGxmTextureSetMagFilter(&sampled, filter);
            sceGxmTextureSetUAddrMode(&sampled, draw.clamp_u ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
            sceGxmTextureSetVAddrMode(&sampled, draw.clamp_v ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
            sceGxmSetFragmentTexture(s.context, 0u, &sampled);
        }
        if (cull != s.bound_cull) {
            sceGxmSetCullMode(s.context, static_cast<SceGxmCullMode>(cull));
            s.bound_cull = cull;
        }
        if (function != s.bound_depth_function) {
            sceGxmSetFrontDepthFunc(s.context, static_cast<SceGxmDepthFunc>(function));
            sceGxmSetBackDepthFunc(s.context, static_cast<SceGxmDepthFunc>(function));
            s.bound_depth_function = function;
        }
        if (write != s.bound_depth_write) {
            const SceGxmDepthWriteMode mode = write != 0 ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
            sceGxmSetFrontDepthWriteEnable(s.context, mode);
            sceGxmSetBackDepthWriteEnable(s.context, mode);
            s.bound_depth_write = write;
        }
        if (!std::equal(std::begin(scissor), std::end(scissor), std::begin(s.bound_scissor))) {
            sceGxmSetRegionClip(s.context, SCE_GXM_REGION_CLIP_OUTSIDE, scissor[0], scissor[1], scissor[2], scissor[3]);
            std::copy(std::begin(scissor), std::end(scissor), std::begin(s.bound_scissor));
        }
        g_time_issue += draw_clock() - t4;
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
    }
    b.epoch = epoch;

    if (g_scene_now != nullptr) {
        SceneRecord &r = *g_scene_now;
        ++r.draws;
        r.vertices += vertex_count;
        if (draw.blend) ++r.blended;
        if (draw.alpha_function != 0u) ++r.alpha_tested;
        if (texture != nullptr) ++r.textured;
        if (!raw) ++r.cpu_vertex;
        if (g_probe_frame && g_job_state.load(std::memory_order_relaxed) == 1) {
            if (!join || g_probe_batch == nullptr) {
                BatchProbe p;
                p.scene = g_scene_sequence + 1u;  // (its scene's, once it ends)
                p.which = want;
                p.target = r.target;
                p.screen_index = r.screen_index;
                p.raw = raw;
                p.textured = texture != nullptr;
                p.blend = draw.blend;
                p.fog = draw.fog;
                p.depth_test = draw.depth_test;
                p.depth_write = draw.depth_write;
                p.linear = draw.linear;
                p.color_double = draw.color_double;
                p.source = static_cast<std::uint8_t>(draw.source_factor);
                p.destination = static_cast<std::uint8_t>(draw.destination_factor);
                p.equation = draw.blend_equation;
                p.alpha_function = draw.alpha_function;
                p.alpha_reference = draw.alpha_reference;
                p.texture_function = draw.texture_function;
                p.texture_width = call.texture.width;
                p.texture_height = call.texture.height;
                p.texture_format = static_cast<std::uint8_t>(call.texture.format);
                p.weights = ((call.vertex_type >> 9u) & 3u) != 0u ? static_cast<std::uint8_t>(((call.vertex_type >> 14u) & 7u) + 1u) : 0u;
                g_probe_batches.push_back(p);
                g_probe_batch = &g_probe_batches.back();
            }
            ++g_probe_batch->draws;
            g_probe_batch->vertices += vertex_count;
            record_probe_draw(s, call, raw, want, uniforms,
                              static_cast<std::uint32_t>(g_probe_batch - g_probe_batches.data()));
        }
    }

    // This draw's vertices, then its triangles, numbered on from the batch's.
    const std::uint64_t tc = draw_clock();
    stage(Stage::Copy);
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
    stage(Stage::Indices);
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
        ++g_frame_gpu_draws;
        ++g_time_raw_kinds[1][0];
        g_time_raw_vertex_bytes += vertex_bytes;
        g_time_raw_indices += listed;
        (void)joins;
    } else if (raw) {
        const std::uint16_t *from = call.indices.empty() ? nullptr : call.indices.data();
        const std::uint32_t listed =
            triangle_list_fast(call.primitive, from, source_indices, number_from, out);
        b.index_count += listed;
        ++g_frame_gpu_draws;
        const unsigned kind = call.primitive == PrimitiveType::TriangleStrip ? 1u
                              : call.primitive == PrimitiveType::TriangleFan ? 2u : 0u;
        ++g_time_raw_kinds[kind][from != nullptr ? 1 : 0];
        g_time_raw_vertex_bytes += vertex_bytes;
        g_time_raw_indices += listed;
    } else {
        IndexOut staged(out);
        for (std::uint32_t i = 0; i < index_count; ++i) staged.one(static_cast<std::uint16_t>(b.vertex_count + draw.indices[i]));
        b.index_count += staged.finish();
    }
    if (res == nullptr) {
        b.vertex_count += vertex_count;
        s.vertex_used = vertex_at + vertex_bytes;
    } else {
        ++g_time_resident_draws;
        g_time_resident_bytes += vertex_bytes;
    }
    g_time_copy += draw_clock() - tc;
    s.index_used = static_cast<std::size_t>(reinterpret_cast<std::uint8_t *>(b.indices + b.index_count) - s.index_memory[s.buffer]);
    g_frame_vertices += vertex_count;
    ++g_frame_draws;
    g_time_gxm += draw_clock() - t3;
    ++g_time_draws;
}


// Effects stretch a small glow texture over the screen and add it, and most of the quad's pixels add nothing,
// yet each is drawn.
int trim_quad(PreparedDraw &draw, const Texture &texture, unsigned width, unsigned height, float target_w,
              float target_h) {
    if (!texture.boxes || width == 0u || height == 0u) return -kTrimNoBoxes;
    if (!draw.textured || draw.texture_function == 1u) return -kTrimFunction;
    if (draw.texture_rgb_only) return -kTrimTextureAlpha;
    // A pixel whose texel has alpha 0 has alpha 0.
    const std::uint8_t ref = draw.alpha_reference;
    const bool zero_discarded = draw.alpha_function == 6u ||
                                (draw.alpha_function == 7u && ref > 0u) || (draw.alpha_function == 2u && ref != 0u) ||
                                (draw.alpha_function == 3u && ref == 0u);
    const std::int16_t *box;
    if (zero_discarded) {
        box = texture.alpha_box;
    } else {
        if (!draw.blend || draw.blend_equation != 0u || draw.source_factor != Factor::SourceAlpha) return -kTrimBlend;
        if (draw.depth_write) return -kTrimDepthWrite;
        // Added: a texel with alpha and no colour adds nothing only when the pixel's colour is the texel's
        // times the vertex's; else only one of alpha 0 does.
        if (draw.destination_factor == Factor::One)
            box = draw.texture_function == 0u && !draw.fog && !draw.separate_specular ? texture.lit_box
                                                                                       : texture.alpha_box;
        else if (draw.destination_factor == Factor::InverseSourceAlpha)
            box = texture.alpha_box;
        else
            return -kTrimDestination;
    }
    if (draw.vertices.size() != 4u || draw.indices.size() != 6u) return -kTrimShape;
    PreparedVertex *v = draw.vertices.data();
    const float w = v[0].w;
    float xa = v[0].x, xb = v[0].x, ya = v[0].y, yb = v[0].y;
    for (int i = 0; i < 4; ++i) {
        if (v[i].u < 0.0f || v[i].u > 1.0f || v[i].v < 0.0f || v[i].v > 1.0f) return -kTrimCoordinates;
        if (v[i].w != w) return -kTrimNotRectangle;
        xa = std::min(xa, v[i].x); xb = std::max(xb, v[i].x); ya = std::min(ya, v[i].y); yb = std::max(yb, v[i].y);
    }
    if (!(xb > xa) || !(yb > ya)) return -kTrimNotRectangle;
    // Each corner at one of the rectangle's x and y, its u following x and v following y.
    float u_at[2] = {-1.0f, -1.0f}, v_at[2] = {-1.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        const int cx = v[i].x == xa ? 0 : v[i].x == xb ? 1 : -1, cy = v[i].y == ya ? 0 : v[i].y == yb ? 1 : -1;
        if (cx < 0 || cy < 0) return -kTrimNotRectangle;
        if (u_at[cx] < 0.0f) u_at[cx] = v[i].u;
        else if (u_at[cx] != v[i].u) return -kTrimNotRectangle;
        if (v_at[cy] < 0.0f) v_at[cy] = v[i].v;
        else if (v_at[cy] != v[i].v) return -kTrimNotRectangle;
    }
    if (u_at[0] == u_at[1] || v_at[0] == v_at[1]) return -kTrimNotRectangle;
    if (box[2] < box[0] || box[3] < box[1]) return 2;  // (nothing in the texture adds anything)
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
    if (!cut(xa, xb, u_at[0], u_at[1], keep_u0, keep_u1, nxa, nxb, nua, nub)) return 2;
    if (!cut(ya, yb, v_at[0], v_at[1], keep_v0, keep_v1, nya, nyb, nva, nvb)) return 2;
    if (nxa == xa && nxb == xb && nya == ya && nyb == yb) return -kTrimWhole;
    const double before = static_cast<double>(xb - xa) * (yb - ya), after = static_cast<double>(nxb - nxa) * (nyb - nya);
    g_time_trimmed_pixels += (before - after) / (static_cast<double>(w) * w) * 0.25 * target_w * target_h;
    for (int i = 0; i < 4; ++i) {
        const bool right = v[i].x == xb, bottom = v[i].y == yb;
        v[i].x = right ? nxb : nxa;
        v[i].u = right ? nub : nua;
        v[i].y = bottom ? nyb : nya;
        v[i].v = bottom ? nvb : nva;
    }
    return 1;
}

void submit_draw(const DrawCall &call, const psprecomp::GuestMemory &memory) {
    State &s = state();
    g_repeat.valid = false;  // (set again below once this draw's state is worked out)
    if (!s.ready) return;
    // D012_SKIP_TEXTURE=<address> (env.txt): draws with that texture are left
    // out, to tell whether a picture that is wrong comes from them.
    static const std::uint32_t skip_texture = [] {
        const char *text = std::getenv("D012_SKIP_TEXTURE");
        const std::uint32_t address = text != nullptr ? static_cast<std::uint32_t>(std::strtoul(text, nullptr, 16)) : 0u;
        if (address != 0u) log("draws with the texture at 0x" + hex(address) + " are left out (D012_SKIP_TEXTURE)");
        return address;
    }();
    if (skip_texture != 0u && call.texture.enabled && !call.clear_mode &&
        (call.texture.address & 0x3FFFFFFFu) == (skip_texture & 0x3FFFFFFFu))
        return;
    const StageScope in_draw(Stage::Enter);
    // Only what is drawn to a buffer the game shows; and nothing that reads a buffer the game drew.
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
        // The surface it goes to: the screen's for a buffer the game shows, else an off-screen one of its
        // own.
        if (std::find(s.shown.begin(), s.shown.end(), target) == s.shown.end()) {
            // Nothing reads this buffer: the draw is left out.
            if (!unshown_wanted(s, target, call.target.color_stride)) {
                ++g_frame_skipped;
                return;
            }
            want = offscreen_for(s, target, call.target.color_stride, call.target.color_format);
            if (want < 0) {
                ++g_frame_skipped;
                return;
            }
        } else {
            s.display_base[s.back] = target;
            s.display_stride[s.back] = call.target.color_stride != 0u ? call.target.color_stride : 512u;
            s.display_format[s.back] = call.target.color_format;
            g_enter = EnterMemo{true, s.frame, target, call.target.color_stride, call.target.color_format};
        }
    }
    // A texture in video memory is an ordinary one unless it is a buffer the game draws into: then it is read
    // from that buffer's surface.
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
        if (s.in_scene && s.scene != want) end_scene(s);
        if (s.in_scene && writes.overlaps(s.scene_read)) end_scene(s);
    }
    Source read_from;
    bool noted_read = false;
    std::uint32_t read_base = 0u;
    g_palette_draw.on = false;
    if (call.texture.enabled && !call.clear_mode && is_vram(call.texture.address)) {
        read_from = source_for(s, vram_offset(call.texture.address));
        const bool drawn_into =
            std::find(s.drawn.begin(), s.drawn.end(), vram_offset(call.texture.address)) != s.drawn.end();
        if (drawn_into) {
            read_base = vram_offset(call.texture.address);
            note_read(s, read_base);
            noted_read = true;
        }
        if (read_from.which == -2 && drawn_into) {
            ++g_frame_skipped;
            return;
        }
        if (read_from.which != -2 && read_from.which == want) {
            // Into the buffer it reads from: the PSP reads what is there.
            State::Area read;
            const bool known = want >= 0 && call.through && !call.vertices.empty() &&
                               g_direct_wanted.load(std::memory_order_relaxed);
            if (known) {
                for (const Vertex &v : call.vertices) read.add({v.texcoord[0], v.texcoord[1], v.texcoord[0], v.texcoord[1]});
                read = {read.x0 - 2.0f, read.y0 - 2.0f, read.x1 + 2.0f, read.y1 + 2.0f};  // (two texels for the filter)
            }
            // This frame's copy, when what it reads is in it and not drawn over since: no read to keep apart from
            // the scene's writes.
            const bool in_copy = known && s.feedback_which == want && s.feedback_frame == s.frame &&
                                 !read.overlaps(s.feedback_dirty) &&
                                 std::min(s.offscreens[static_cast<std::size_t>(want)].reach_x,
                                          s.offscreens[static_cast<std::size_t>(want)].size) <= s.feedback_w &&
                                 std::min(s.offscreens[static_cast<std::size_t>(want)].reach_y,
                                          s.offscreens[static_cast<std::size_t>(want)].size) <= s.feedback_h;
            if (want >= 0 && known && !in_copy && !read.overlaps(writes) && !read.overlaps(s.scene_written)) {
                s.scene_read.add(read);
                ++g_time_direct_reads;
                log_once("rt-direct", "a draw reads the off-screen buffer it draws into without a copy (what it "
                                      "reads is apart from what its scene writes)");
            } else if (!feedback_copy(s, read_from, known ? &read : nullptr)) {
                log_once("rt-feedback", "no memory to copy a buffer a draw reads while drawing into it: left out");
                ++g_frame_skipped;
                return;
            }
        }
    }
    if (want >= 0) s.scene_written.add(writes);
    if (s.feedback_frame == s.frame && s.feedback_which == want)
        s.feedback_dirty.add(want >= 0 ? writes : State::Area{-1e9f, -1e9f, 1e9f, 1e9f});
    const bool from_render = read_from.which != -2;
    // Its first draw, the effect's buffer reading the screen's red through a palette, is replaced by
    // exr_filter; for the rest of the frame every draw into that buffer, and every draw reading it but the
    // first laying it over the screen, is left out: the effect's own lookups, inversion, blur, darkening and
    // glow.)
    if (s.frame == g_exr_frame) {
        const bool into = call.target.color_address == g_exr_buffer;
        const bool reads = call.texture.enabled && call.texture.address == g_exr_buffer;
        if (into || reads) {
            ++g_time_exr_skipped;
            return;
        }
    } else if (g_exr_frame + 1u == s.frame && !call.through && call.target.color_address == g_exr_buffer) {
        // If it ended, that buffer misses its 3D draws for this one frame.)
        ++g_time_exr_skipped;
        return;
    } else if (g_exr_wanted.load(std::memory_order_relaxed) && from_render && (read_from.which == -1 || read_from.which == -4) && want >= 0 &&
               call.texture.format == TextureFormat::Clut16 && read_from.format <= 2u && call.texture.clut_shift == 0u &&
               exr_filter(s, read_from)) {
        g_exr_frame = s.frame;
        g_exr_buffer = call.target.color_address;
        ++g_time_exr_skipped;
        return;
    }
    if (from_render && call.texture.format == TextureFormat::Clut16 && read_from.format <= 2u &&
        !palette_prepare(s, memory, call.texture, read_from.format)) {
        ++g_frame_skipped;  // (said why)
        return;
    }
    // Another surface than the open scene's: that scene ends.
    if (s.in_scene && s.scene != want) end_scene(s);
    if (want >= 0) {
        s.offscreens[want].used = s.frame;
        ++g_time_offscreen_draws;
    }
    PreparedDraw &draw = s.draw;
    stage(Stage::Prepare);
    const std::uint64_t t0 = draw_clock();
    // The game's own vertex bytes: the GPU does the vertices.
    const bool raw = call.raw_vertices != nullptr && call.vertices.empty();
    GpuKey gpu;
    bool prepared = false;
    bool made_opaque_by_vertices = false;
    const bool reuse = raw && g_memo.valid && g_memo.version == call.program_version && g_memo.raw_stride == call.raw_stride;
    if (!reuse) g_memo.valid = false;
    if (reuse) {
        gpu = g_memo.gpu;
        prepared = call.raw_count != 0u && call.raw_count <= 0x10000u;
        ++g_time_memo_draws;
    } else if (raw) {
        gpu = gpu_key(call);
        draw.vertices.clear();
        draw.indices.clear();
        prepare_draw_state(call, draw, gpu.fog, gpu_separate_specular(gpu));
        prepared = call.raw_count != 0u && call.raw_count <= 0x10000u && call.raw_stride != 0u;
    } else {
        prepared = prepare_draw(call, draw) && !draw.indices.empty();
    }
    const std::uint64_t t1 = draw_clock();
    g_time_prepare += t1 - t0;
    if (!prepared) return;
    if (draw.alpha_function == 1u) {
        ++g_frame_skipped;
        log_once("alpha-never", "a draw with the alpha test \"never\" left out (the PSP draws nothing of it)");
        return;
    }
    stage(Stage::Programs);
    // Into an off-screen buffer: 512 x 512 PSP pixels over its surface.
    g_offscreen_mapping = want >= 0;
    if (!raw && want >= 0) {
        for (PreparedVertex &v : draw.vertices) {
            v.x = v.x * kOffscreenScaleX + (kOffscreenScaleX - 1.0f) * v.w;
            v.y = v.y * kOffscreenScaleY + (1.0f - kOffscreenScaleY) * v.w;
        }
    }

    // A 2D sprite drawn at twice the PSP's size with a smooth filter would take a quarter of its edge pixels
    // from the texels next to its own in the texture: its texture coordinates are drawn in by a quarter of a
    // texel.
    const bool quad = call.through && draw.vertices.size() == 4u && call.indices.empty() &&
                      (call.primitive == PrimitiveType::TriangleStrip || call.primitive == PrimitiveType::TriangleFan);
    if (!raw && quad && draw.textured && draw.linear && call.texture.width != 0u && call.texture.height != 0u) {
        // The same for a rectangle drawn as a strip or a fan: each corner's coordinate goes a quarter of a
        // texel towards the opposite corner's.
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
    const std::uint64_t t2 = t1;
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
        // A filtered texture whose fully transparent texels the draw never shows is kept with its colours
        // multiplied by alpha; see PREMULTIPLIED.
        premultiplied = false;
        if (draw.textured) {
            const bool tested = draw.alpha_function == 6u || (draw.alpha_function == 7u && draw.alpha_reference != 0u);
            const bool by_alpha = draw.blend && draw.blend_equation == 0u && draw.source_factor == Factor::SourceAlpha;
            premultiplied = draw.linear && !draw.texture_rgb_only && (tested || by_alpha) && !from_render;
        }
        // Its alpha is 1.0 when its vertices' is and its texture's is.
        if (g_opaque_wanted.load(std::memory_order_relaxed) && (draw.blend || draw.alpha_function != 0u)) {
            const std::uint8_t ref = draw.alpha_reference;
            const unsigned f = draw.alpha_function;
            const bool passes = f == 0u || f == 7u || ((f == 2u || f == 5u) && ref == 0xFFu) ||
                                ((f == 3u || f == 6u) && ref != 0xFFu);
            const bool blend_ok = !draw.double_alpha &&
                                  (!draw.blend || (draw.blend_equation == 0u && draw.source_factor == Factor::SourceAlpha &&
                                                   draw.destination_factor == Factor::InverseSourceAlpha));
            int why = -1;
            bool by_vertices = false;
            if (from_render) why = kOpaqueOtherBuffer;
            else if (!blend_ok) why = kOpaqueBlend;
            else if (!passes) why = kOpaqueAlphaTest;
            bool one = why < 0;
            if (one) {
                if (raw) {
                    const bool material_one = (call.material_color >> 24u) == 0xFFu;
                    const bool from_vertex = gpu.color != 0u && (!gpu.lit || (gpu.mask & 1u) != 0u);
                    const bool light_one = !gpu.lit || (call.lighting.ambient_alpha & 0xFFu) == 0xFFu;
                    if (!light_one || (!from_vertex && !material_one)) {
                        why = kOpaqueMaterial;
                    } else if (from_vertex && gpu.color != 4u && !g_opaque_vertices_wanted.load(std::memory_order_relaxed)) {
                        why = kOpaqueVertexColour;
                    } else if (from_vertex && gpu.color != 4u) {
                        if (vertex_alpha_255(call, gpu.color, s.frame)) {
                            ++g_opaque_vertex_alpha_255;
                            g_opaque_vertex_alpha_255_vertices += call.raw_count;
                            by_vertices = true;
                        } else {
                            why = kOpaqueVertexColour;
                        }
                    }
                } else {
                    std::uint32_t all = 0xFFFFFFFFu;
                    for (const PreparedVertex &v : draw.vertices) all &= v.color;
                    if (draw.vertices.empty() || (all >> 24u) != 0xFFu) why = kOpaqueMaterial;
                }
                one = why < 0;
                if (one && draw.textured && !draw.texture_rgb_only && draw.texture_function != 1u) {
                    stage(Stage::Texture);
                    texture = texture_for(call, memory, premultiplied);
                    if (texture == nullptr || !texture->usable) {
                        ++g_frame_skipped;
                        return;
                    }
                    one = texture->opaque;
                    if (!one) why = kOpaqueTexture;
                }
            }
            if (one) {
                draw.blend = false;
                draw.alpha_function = 0u;
                ++g_time_opaque;
                made_opaque_by_vertices = by_vertices;
            } else if (why >= 0) {
                ++g_opaque_why[why];
                g_opaque_why_vertices[why] += raw ? call.raw_count : static_cast<std::uint32_t>(draw.vertices.size());
            }
        }
        plan = plan_blend(draw, call);
        key = variant_key(draw, plan, premultiplied);
        if (g_palette_draw.on && draw.textured)
            key = (key & ~(1u << 16u)) | (1u << 17u) | (g_palette_draw.buffer_format << 18u);
        variant = variant_for(key);
        if (variant == nullptr || !variant->usable) {
            ++g_frame_skipped;
            return;
        }
        fragment = fragment_program_for(draw, *variant, key, plan);
        if (fragment == nullptr) {
            ++g_frame_skipped;
            return;
        }
        gpu_variant = nullptr;
        vertex_program = s.vertex_program;
        if (raw) {
            gpu_variant = gpu_variant_for(gpu);
            vertex_program = nullptr;
            if (gpu_variant != nullptr && gpu_variant->usable)
                vertex_program = gpu_program_for(*gpu_variant, call.vertex_type, call.raw_stride);
            if (vertex_program == nullptr) {
                ++g_frame_skipped;
                return;
            }
        }
        const std::uint64_t t_programs = draw_clock();
        g_time_programs += t_programs - t2;
        if (draw.textured && texture == nullptr) {
            stage(Stage::Texture);
            texture = from_render ? render_texture(s, call, read_from, memory) : texture_for(call, memory, premultiplied);
            if (g_timed) g_time_texture += now_us() - t_programs;
            if (texture == nullptr || !texture->usable) {
                ++g_frame_skipped;
                return;
            }
        }
        if (raw) {
            if (!made_opaque_by_vertices)
            g_memo = DrawMemo{true, call.program_version, call.raw_stride, gpu, premultiplied, plan, key, variant,
                              fragment, gpu_variant, vertex_program, texture};
        }
    }
    // A full-screen rectangle in one colour (2D, no texture, no vertex colour: the material's), as the game
    // flashes the screen: one line a frame while there is one, to time the flash (graphics test 242).
    if (call.through && !call.texture.enabled && !call.has_vertex_color && !call.clear_mode && call.vertices.size() >= 2u &&
        (call.material_color >> 24u) != 0u) {
        float fx0 = 1e9f, fx1 = -1e9f, fy0 = 1e9f, fy1 = -1e9f;
        for (const Vertex &v : call.vertices) {
            fx0 = std::min(fx0, v.position[0]);
            fx1 = std::max(fx1, v.position[0]);
            fy0 = std::min(fy0, v.position[1]);
            fy1 = std::max(fy1, v.position[1]);
        }
        static std::uint64_t flash_frame = ~std::uint64_t{0};
        static unsigned flash_lines = 0u;
        static std::uint64_t flash_first_us = 0u, flash_last_frame = 0u;
        if (fx0 <= 0.0f && fy0 <= 0.0f && fx1 >= 480.0f && fy1 >= 272.0f && flash_frame != s.frame && flash_lines < 400u) {
            const std::uint64_t now = now_us();
            if (flash_last_frame + 1u != s.frame) flash_first_us = now;   // a new flash
            flash_frame = flash_last_frame = s.frame;
            ++flash_lines;
            char line[200];
            std::snprintf(line, sizeof line, "full-screen flash: colour 0x%08X, blend %s %u %u, %.0f ms into it (frame %llu)",
                          call.material_color, call.blend.enabled ? "on" : "off", call.blend.source_factor,
                          call.blend.destination_factor, static_cast<double>(now - flash_first_us) / 1000.0,
                          static_cast<unsigned long long>(s.frame));
            log(line);
        }
    }
    if (g_effect_log_frames != 0u && (g_draw_log_all || call.through || want != -1 || from_render)) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const Vertex &v : call.vertices) {
            x0 = std::min(x0, v.position[0]);
            x1 = std::max(x1, v.position[0]);
            y0 = std::min(y0, v.position[1]);
            y1 = std::max(y1, v.position[1]);
        }
        char line[400];
        std::snprintf(line, sizeof line,
                      "effect draw %u: into 0x%08X (format %u, stride %u) %s x %.0f-%.0f y %.0f-%.0f (%u vertices); "
                      "texture %s0x%08X %ux%u format %u, palette shift %u mask 0x%X; blend %s %u %u eq %u fix 0x%06X "
                      "0x%06X; %s%s",
                      g_effect_log_draw++, call.target.color_address, call.target.color_format, call.target.color_stride,
                      call.through ? "2D" : "3D", call.vertices.empty() ? 0.0f : x0, call.vertices.empty() ? 0.0f : x1,
                      call.vertices.empty() ? 0.0f : y0, call.vertices.empty() ? 0.0f : y1,
                      static_cast<unsigned>(call.vertices.size()),
                      call.texture.enabled ? "" : "(off) ", call.texture.address, call.texture.width, call.texture.height,
                      static_cast<unsigned>(call.texture.format), call.texture.clut_shift, call.texture.clut_mask,
                      call.blend.enabled ? "on" : "off", call.blend.source_factor, call.blend.destination_factor,
                      call.blend.equation, call.blend.fixed_source & 0xFFFFFFu, call.blend.fixed_destination & 0xFFFFFFu,
                      g_palette_draw.on ? "palette read; " : "", from_render ? "reads a drawn buffer" : "");
        log(line);
        {
            // The colours the texture is combined with: the texture function,
            // the vertex colours' range (or the material colour) and alpha.
            std::uint32_t lo = 0xFFFFFFFFu, hi = 0u;
            unsigned alpha_lo = 255u, alpha_hi = 0u;
            for (const Vertex &v : call.vertices) {
                lo = std::min(lo, v.color & 0xFFFFFFu);
                hi = std::max(hi, v.color & 0xFFFFFFu);
                alpha_lo = std::min(alpha_lo, static_cast<unsigned>(v.color >> 24u));
                alpha_hi = std::max(alpha_hi, static_cast<unsigned>(v.color >> 24u));
            }
            char colours[240];
            std::snprintf(colours, sizeof colours,
                          "effect draw %u colours: tfx %u tcc %u double %u; vertex colour %s rgb 0x%06X-0x%06X alpha "
                          "%u-%u; material 0x%08X; alpha test %s %u ref %u; clear 0x%X",
                          g_effect_log_draw - 1u, call.texture.function, call.texture.alpha_from_texture ? 1u : 0u,
                          call.texture.color_double ? 1u : 0u, call.has_vertex_color ? "yes" : "no",
                          call.vertices.empty() ? 0u : lo, hi, call.vertices.empty() ? 0u : alpha_lo, alpha_hi,
                          call.material_color, call.alpha_test.enabled ? "on" : "off", call.alpha_test.function,
                          call.alpha_test.reference, call.clear_flags);
            log(colours);
            {
                // Depth and stencil: what decides which pixels the draw reaches (the stencil is not
                // drawn yet: the GE keeps it in the frame buffer's alpha).
                float z_lo = 1e9f, z_hi = -1e9f;
                for (const Vertex &v : call.vertices) {
                    z_lo = std::min(z_lo, v.position[2]);
                    z_hi = std::max(z_hi, v.position[2]);
                }
                char tests[260];
                std::snprintf(tests, sizeof tests,
                              "effect draw %u tests: depth %s func %u write %u, range %u-%u, vertex z %.0f-%.0f; stencil %s "
                              "func %u ref %u mask 0x%X, ops %u %u %u; clear mode %u; colour mask 0x%X alpha mask 0x%X",
                              g_effect_log_draw - 1u, call.depth.test_enabled ? "on" : "off", call.depth.function,
                              call.depth.write_enabled ? 1u : 0u, call.depth.range_near, call.depth.range_far,
                              call.vertices.empty() ? 0.0f : z_lo, call.vertices.empty() ? 0.0f : z_hi,
                              call.stencil.test_enabled ? "on" : "off", call.stencil.function, call.stencil.reference,
                              call.stencil.mask, call.stencil.fail, call.stencil.depth_fail, call.stencil.pass,
                              call.clear_mode ? 1u : 0u, call.pixel_mask_color, call.pixel_mask_alpha);
                log(tests);
            }
            if (g_draw_log_all && !call.vertices.empty() && call.vertices.size() <= 8u) {
                std::string vs = "effect draw " + std::to_string(g_effect_log_draw - 1u) + " vertices (primitive " +
                                 std::to_string(static_cast<unsigned>(call.primitive)) + "):";
                for (const Vertex &v : call.vertices) {
                    char one[96];
                    std::snprintf(one, sizeof one, " (%.0f %.0f %.0f uv %.1f %.1f #%08X)", v.position[0], v.position[1],
                                  v.position[2], v.texcoord[0], v.texcoord[1], v.color);
                    vs += one;
                }
                log(vs);
            }
            // A paletted texture: its palette's place and what its texels' alpha comes to (the
            // index histogram, which swizzling does not change, through the palette).
            const auto format = call.texture.format;
            if (call.texture.enabled && (format == TextureFormat::Clut4 || format == TextureFormat::Clut8)) {
                const bool four = format == TextureFormat::Clut4;
                const std::uint32_t texels = std::max<std::uint32_t>(call.texture.buffer_width, call.texture.width) *
                                             call.texture.height;
                const std::uint32_t bytes = four ? texels / 2u : texels;
                const std::uint32_t clut_bytes = std::clamp<std::uint32_t>(call.texture.clut_load_bytes, 4u, 1024u);
                const std::uint8_t *data = memory.raw_pointer(call.texture.address, bytes);
                const std::uint8_t *clut =
                    call.texture.clut_address != 0u ? memory.raw_pointer(call.texture.clut_address, clut_bytes) : nullptr;
                char summary[260];
                if (data != nullptr && clut != nullptr && bytes != 0u) {
                    std::uint32_t count[256] = {};
                    for (std::uint32_t i = 0; i < bytes; ++i) {
                        if (four) {
                            ++count[data[i] & 15u];
                            ++count[data[i] >> 4u];
                        } else {
                            ++count[data[i]];
                        }
                    }
                    double alpha = 0.0, clear = 0.0, opaque = 0.0, total = 0.0;
                    for (std::uint32_t i = 0; i < 256u; ++i) {
                        if (count[i] == 0u) continue;
                        const std::uint32_t entry = ((i >> call.texture.clut_shift) & call.texture.clut_mask) |
                                                    call.texture.clut_offset << 4u;
                        const std::uint32_t a = clut_entry(clut, clut_bytes, call.texture.clut_format, entry) >> 24u;
                        alpha += static_cast<double>(a) * count[i];
                        clear += a == 0u ? count[i] : 0u;
                        opaque += a == 255u ? count[i] : 0u;
                        total += count[i];
                    }
                    std::snprintf(summary, sizeof summary,
                                  "effect draw %u palette: at 0x%08X format %u, %u bytes loaded; texels' alpha: mean %.0f, "
                                  "%.0f%% clear, %.0f%% opaque",
                                  g_effect_log_draw - 1u, call.texture.clut_address, call.texture.clut_format, clut_bytes,
                                  alpha / total, 100.0 * clear / total, 100.0 * opaque / total);
                } else {
                    std::snprintf(summary, sizeof summary, "effect draw %u palette: at 0x%08X (not readable)",
                                  g_effect_log_draw - 1u, call.texture.clut_address);
                }
                log(summary);
            }
        }
        if (g_palette_draw.on && g_palette_draw.entries != nullptr) {
            const std::uint32_t first = call.texture.clut_offset << 4u;
            const std::uint32_t count = std::min<std::uint32_t>(call.texture.clut_mask + 1u, 64u);
            std::string entries = "effect draw " + std::to_string(g_effect_log_draw - 1u) + " palette from " +
                                  std::to_string(first) + ":";
            for (std::uint32_t i = 0; i < count; ++i) entries += " " + hex(g_palette_draw.entries[(first + i) & 511u]);
            log(entries);
        }
    }
    const std::uint64_t t3 = draw_clock();
    stage(Stage::State);

    int cull = SCE_GXM_CULL_NONE;
    if (draw.cull) {
        // The faces kept are clockwise on the screen: GXM is told which to drop.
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
    if (!raw && texture != nullptr && g_trim_wanted.load(std::memory_order_relaxed)) {
        const int trimmed = trim_quad(draw, *texture, call.texture.width, call.texture.height,
                                      want == -1 ? static_cast<float>(kWidth) : static_cast<float>(kStride),
                                      want == -1 ? static_cast<float>(kHeight) : static_cast<float>(kSurfaceRows));
        if (trimmed == 2) {
            ++g_time_trimmed_out;
            return;
        }
        if (trimmed == 1) ++g_time_trimmed;
        if (trimmed < 0 && -trimmed < kTrimWhyCount) ++g_trim_why[-trimmed];
        if (trimmed == -kTrimNoBoxes) ++g_no_boxes_why[std::min<unsigned>(texture->box_why, 4u)];
    }
    Emit e;
    e.want = want;
    e.raw = raw;
    e.gpu = gpu;
    e.variant = variant;
    e.fragment = fragment;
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
    // Kept for the draws after this one with its state: only a GPU-vertex draw's.
    std::uint32_t epoch = 0u;
    if (raw) {
        g_repeat.e = e;
        g_repeat_opaque_by_vertices = made_opaque_by_vertices;
        g_repeat.stride = call.raw_stride;
        g_repeat.valid = true;
        if (++g_repeat_epoch == 0u) g_repeat_epoch = 1u;
        epoch = g_repeat_epoch;
    }
    emit_draw(s, call, e, t3, epoch);
}

namespace {
struct DecodeCost {
    std::uint32_t address{}, width{}, height{}, format{}, clut_format{}, decodes{}, path{};
    bool swizzled{};
    std::uint64_t us{};
    std::uint32_t causes[3]{};
};
std::vector<DecodeCost> g_decode_costs;
void note_decode(const TextureState &t, std::uint64_t us, unsigned path, unsigned cause) {
    for (DecodeCost &c : g_decode_costs)
        if (c.address == t.address && c.width == t.width && c.height == t.height &&
            c.format == static_cast<std::uint32_t>(t.format) && c.swizzled == t.swizzled &&
            c.clut_format == t.clut_format && c.path == path) {
            ++c.decodes;
            c.us += us;
            ++c.causes[cause < 3u ? cause : 2u];
            return;
        }
    if (g_decode_costs.size() < 256u) {
        DecodeCost c{t.address, t.width, t.height, static_cast<std::uint32_t>(t.format), t.clut_format, 1u, path,
                     t.swizzled, us, {}};
        ++c.causes[cause < 3u ? cause : 2u];
        g_decode_costs.push_back(c);
    }
}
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
const char *format_name(std::uint32_t format) {
    static const char *const names[] = {"5650", "5551", "4444", "8888", "clut4", "clut8", "clut16", "clut32", "dxt1", "dxt3", "dxt5"};
    return format < sizeof names / sizeof names[0] ? names[format] : "?";
}
std::string decode_cost_report(double frames) {
    std::sort(g_decode_costs.begin(), g_decode_costs.end(), [](const DecodeCost &a, const DecodeCost &b) { return a.us > b.us; });
    std::string text = "texture decodes, costliest:";
    for (std::size_t i = 0; i < g_decode_costs.size() && i < 2u; ++i) {
        const DecodeCost &c = g_decode_costs[i];
        char one[260];
        const double texels = static_cast<double>(c.width) * c.height * c.decodes;
        static const char *const paths[] = {"kept paletted", "palette widened", "8888 copied", "decoded",
                                            "16-bit copied"};
        std::snprintf(one, sizeof one,
                      "%s 0x%08X%s %ux%u %s%s%s, %s, %u decodes (%u new, %u palette changed, %u texels changed), "
                      "%.2f ms a frame, %.0f ns a texel",
                      i == 0u ? "" : ";", c.address, (c.address >> 24u) == 0x04u ? " (video memory)" : "", c.width,
                      c.height, format_name(c.format),
                      c.format >= 4u && c.format <= 7u ? (c.clut_format == 3u ? " (palette 8888)" : c.clut_format == 0u ? " (palette 5650)" : c.clut_format == 1u ? " (palette 5551)" : " (palette 4444)") : "",
                      c.swizzled ? " swizzled" : "", paths[c.path < 5u ? c.path : 3u], c.decodes, c.causes[0], c.causes[1],
                      c.causes[2], static_cast<double>(c.us) / 1000.0 / frames,
                      texels > 0.0 ? static_cast<double>(c.us) * 1000.0 / texels : 0.0);
        text += " ";
        text += one;
    }
    if (g_decode_costs.empty()) text += " none";
    g_decode_costs.clear();
    return text;
}
} // namespace

void flip(std::uint32_t displayed_address, std::uint64_t pad_us) {
    flush_held();
    g_hold_on = g_hold_next && g_frame_3d && g_hold_allowed.load(std::memory_order_relaxed);
    g_hold_next = false;
    g_frame_3d = false;
    if (g_hold_on) ++g_time_held_frames;
    State &s = state();
    if (!s.ready) return;
    if (g_skip_frame) {
        forget_last_draw();
        apply_memory(s);  // (the Settings page is a dialog: its frames are skipped)
        g_pipe_cache_now.store(pipe_cache_in_effect(), std::memory_order_relaxed);
        g_grouped_now.store(grouped_in_effect(), std::memory_order_relaxed);
        advance_map_probe();
        g_skip_frame = skip_next_frame();
        return;
    }
    const StageScope flipping(Stage::Flip);
    flush_batch(s);
    forget_last_draw();
    if (g_timed) ++g_timed_frames;
    g_timed = ((s.frame + 1u) & 7u) == 0u;
    const std::uint32_t shown = vram_offset(displayed_address);
    const bool video = (displayed_address & 0xFF000000u) == 0u || is_vram(displayed_address);
    if (video && std::find(s.shown.begin(), s.shown.end(), shown) == s.shown.end()) {
        if (s.shown.size() >= 4u) s.shown.erase(s.shown.begin());
        s.shown.push_back(shown);
    }
    g_stat_draws.store(g_frame_draws);
    g_stat_skipped.store(g_frame_skipped);
    g_stat_vertices.store(g_frame_vertices);
    g_time_skipped += g_frame_skipped;
    g_time_gpu_draws += g_frame_gpu_draws;
    g_frame_gpu_draws = 0u;
    g_time_batches += g_frame_batches;
    g_frame_batches = 0u;
    g_frame_draws = g_frame_skipped = g_frame_vertices = 0u;
    s.list_textures.clear();
    std::unique_lock written_guard(g_written_lock);
    g_written.erase(std::remove_if(g_written.begin(), g_written.end(),
                                   [&s](const Written &w) { return w.frame + 2u < s.frame; }),
                    g_written.end());
    written_guard.unlock();
    // Every 150 frames: where the renderer's time went, per frame.
    if (++g_time_frames >= 150u) {
        const auto per_frame = [](std::uint64_t us) { return static_cast<std::uint32_t>(us / std::max(g_timed_frames, 1u)); };
        g_stat_prepare_us.store(per_frame(g_time_prepare));
        g_stat_texture_us.store(per_frame(g_time_texture));
        g_stat_gxm_us.store(per_frame(g_time_gxm));
        char line[800];
        std::snprintf(line, sizeof line,
                      "per frame: prepare %.2f ms, textures %.2f ms, draw %.2f ms (GXM calls %.2f, uniforms %.2f, copies %.2f), flip %.2f ms; "
                      "%u draws in %u batches (%u GPU-vertex, %.1f left out), %u vertices, %.1f full hashes, %.1f decodes; %u textures %u KiB",
                      g_time_prepare / 1000.0 / std::max(g_timed_frames, 1u), g_time_texture / 1000.0 / std::max(g_timed_frames, 1u),
                      g_time_gxm / 1000.0 / std::max(g_timed_frames, 1u), g_time_issue / 1000.0 / std::max(g_timed_frames, 1u),
                      g_time_uniforms / 1000.0 / std::max(g_timed_frames, 1u), g_time_copy / 1000.0 / std::max(g_timed_frames, 1u),
                      g_time_flip / 1000.0 / g_time_frames, static_cast<unsigned>(g_time_draws / g_time_frames),
                      static_cast<unsigned>(g_time_batches / g_time_frames),
                      static_cast<unsigned>(g_time_gpu_draws / g_time_frames),
                      static_cast<double>(g_time_skipped) / g_time_frames, static_cast<unsigned>(g_stat_vertices.load()),
                      static_cast<double>(g_time_full_hashes) / g_time_frames,
                      static_cast<double>(g_time_decodes) / g_time_frames, static_cast<unsigned>(s.textures.size()),
                      static_cast<unsigned>(s.arena.used() >> 10u));
        log(line);
        std::snprintf(line, sizeof line,
                      "scenes per frame: %.2f ms in sceGxmBeginScene, %.2f ms in sceGxmEndScene; programs %.2f ms",
                      g_time_scene_begin / 1000.0 / g_time_frames, g_time_scene_end / 1000.0 / g_time_frames,
                      g_time_programs / 1000.0 / std::max(g_timed_frames, 1u));
        log(line);
        g_time_scene_begin = g_time_scene_end = g_time_programs = 0u;
        {
            const auto a_frame = [](std::uint64_t n) { return static_cast<double>(n) / g_time_frames; };
            std::snprintf(line, sizeof line,
                          "GPU-vertex draws a frame: lists %.0f (%.0f with indices), strips %.0f (%.0f), fans %.0f (%.0f); "
                          "%.0f KiB of vertices copied and %.0f indices listed a frame; triangle lists %s",
                          a_frame(g_time_raw_kinds[0][0] + g_time_raw_kinds[0][1]), a_frame(g_time_raw_kinds[0][1]),
                          a_frame(g_time_raw_kinds[1][0] + g_time_raw_kinds[1][1]), a_frame(g_time_raw_kinds[1][1]),
                          a_frame(g_time_raw_kinds[2][0] + g_time_raw_kinds[2][1]), a_frame(g_time_raw_kinds[2][1]),
                          a_frame(g_time_raw_vertex_bytes) / 1024.0, a_frame(g_time_raw_indices),
                          "two indices at a time");
            log(line);
            for (auto &kind : g_time_raw_kinds) kind[0] = kind[1] = 0u;
            g_time_raw_vertex_bytes = g_time_raw_indices = 0u;
        }
        // Where the texture time went, and the renderer's own core.
        std::snprintf(line, sizeof line,
                      "draws that reused the last draw's state: %.0f a frame, %.0f more through the repeat path (%.0f "
                      "of them joining their batch at once, %.0f handed over as followers); frames drawing only "
                      "off-screen (the GPU finished at the flip): %.2f a frame; "
                      "render to texture: %.1f draws into "
                      "unshown buffers and %.2f copies of a buffer drawn into itself a frame (%.2f draws reading "
                      "it without one); scenes a frame: %.2f on "
                      "the screen (most %u), %.2f off-screen; off-screen memory grown: %u",
                      static_cast<double>(g_time_memo_draws) / g_time_frames,
                      static_cast<double>(g_time_repeat_draws) / g_time_frames,
                      static_cast<double>(g_time_shortcut_joins) / g_time_frames,
                      static_cast<double>(g_time_followers.exchange(0u)) / g_time_frames,
                      static_cast<double>(g_time_offscreen_finishes) / g_time_frames,
                      static_cast<double>(g_time_offscreen_draws) / g_time_frames,
                      static_cast<double>(g_time_feedback_copies) / g_time_frames,
                      static_cast<double>(g_time_direct_reads) / g_time_frames,
                      static_cast<double>(g_time_screen_scenes) / g_time_frames, g_time_most_screen_scenes,
                      static_cast<double>(g_time_offscreen_scenes) / g_time_frames, g_time_offscreen_resizes);
        {
            const std::string whole = line;
            const std::size_t at = whole.find("render to texture:");
            if (at != std::string::npos) {
                log(whole.substr(0u, at));
                log(whole.substr(at));
            } else {
                log(whole);
            }
        }
        {
            const double f = g_time_frames;
            char more[400];
            std::snprintf(more, sizeof more,
                          "effects: %.1f quads a frame cut to what their texture adds (%.0f pixels a frame left out), "
                          "%.1f not drawn (nothing to add); left whole, a frame: %.1f no rectangles (%.1f a drawn "
                          "buffer, %.1f over 1024, %.1f rewritten often, %.1f other), "
                          "%.1f not modulated, %.1f no texture alpha, %.1f fog, %.1f not blended by its alpha, "
                          "%.1f other destination",
                          static_cast<double>(g_time_trimmed) / f, g_time_trimmed_pixels / f,
                          static_cast<double>(g_time_trimmed_out) / f, g_trim_why[kTrimNoBoxes] / f,
                          g_no_boxes_why[3] / f, g_no_boxes_why[1] / f, g_no_boxes_why[2] / f,
                          (g_no_boxes_why[0] + g_no_boxes_why[4]) / f,
                          g_trim_why[kTrimFunction] / f, g_trim_why[kTrimTextureAlpha] / f, g_trim_why[kTrimFog] / f,
                          g_trim_why[kTrimBlend] / f, g_trim_why[kTrimDestination] / f);
            log(more);
            std::snprintf(more, sizeof more,
                          "effects, left whole a frame: %.1f depth written, %.1f not 4 corners, %.1f coordinates "
                          "past 0-1, %.1f not a rectangle, %.1f all of it adds; %.1f draws a frame drawn opaque "
                          "(blending and alpha test off: alpha 1.0 everywhere)",
                          g_trim_why[kTrimDepthWrite] / f, g_trim_why[kTrimShape] / f, g_trim_why[kTrimCoordinates] / f,
                          g_trim_why[kTrimNotRectangle] / f, g_trim_why[kTrimWhole] / f, g_time_opaque / f);
            log(more);
            std::snprintf(more, sizeof more,
                          "HUD (2D draws held to the end of the frame): %.1f a frame without depth write (a later depth "
                          "clear covers them first), %.1f alpha-tested kept it; %.1f a frame left out, drawing nothing "
                          "(alpha 0); held in %.0f%% of frames, %.1f a frame drawn at once (nothing to drop the frame before)",
                          g_time_held_dropped / f, g_time_held_kept / f, g_time_drew_nothing / f,
                          100.0 * g_time_held_frames / f, g_time_unheld_draws / f);
            log(more);
            std::snprintf(more, sizeof more,
                          "opaque: vertex alpha all 255 %.1f/%.0f (drawn opaque if their texture is); not, a frame "
                          "(draws/vertices): vertex alpha below 255 %.1f/%.0f; texture %.1f/%.0f; material or light "
                          "%.1f/%.0f; blend %.1f/%.0f; alpha test %.1f/%.0f; another buffer %.1f/%.0f",
                          g_opaque_vertex_alpha_255 / f, g_opaque_vertex_alpha_255_vertices / f,
                          g_opaque_why[kOpaqueVertexColour] / f, g_opaque_why_vertices[kOpaqueVertexColour] / f,
                          g_opaque_why[kOpaqueTexture] / f, g_opaque_why_vertices[kOpaqueTexture] / f,
                          g_opaque_why[kOpaqueMaterial] / f, g_opaque_why_vertices[kOpaqueMaterial] / f,
                          g_opaque_why[kOpaqueBlend] / f, g_opaque_why_vertices[kOpaqueBlend] / f,
                          g_opaque_why[kOpaqueAlphaTest] / f, g_opaque_why_vertices[kOpaqueAlphaTest] / f,
                          g_opaque_why[kOpaqueOtherBuffer] / f, g_opaque_why_vertices[kOpaqueOtherBuffer] / f);
            log(more);
            {
                std::uint32_t used = 0u, room = 0u;
                for (const ResidentSlab &slab : g_slabs) {
                    used += slab.used;
                    room += kResidentSlabBytes;
                }
                std::snprintf(more, sizeof more,
                              "resident vertices: %.0f draws a frame from GPU memory, %.0f KiB a frame not copied; "
                              "%.1f uploads a frame, %.1f changed, %.0f ring-only draws a frame, %.0f found by the "
                              "chain; slabs %u of %u KiB used%s%s",
                              g_time_resident_draws / f, static_cast<double>(g_time_resident_bytes) / 1024.0 / f,
                              g_time_resident_uploads / f, g_time_resident_changed / f, g_time_resident_ring_only / f,
                              g_time_resident_chained / f, used >> 10u, room >> 10u, g_time_resident_full != 0u ? " (full: some through the ring)" : "",
                              g_time_resident_resets != 0u ? "; reset (an overlay)" : "");
                log(more);
                g_time_resident_draws = g_time_resident_bytes = g_time_resident_uploads = g_time_resident_changed = 0u;
                g_time_resident_full = g_time_resident_ring_only = g_time_resident_resets = 0u;
                g_time_resident_chained = 0u;
            }
            log(decode_cost_report(f));
            if (g_time_exr != 0u) {
                std::snprintf(more, sizeof more, "EX Revenge: %.2f of the renderer's own passes a frame, %.1f of the "
                              "game's effect draws a frame left out for them", g_time_exr / f, g_time_exr_skipped / f);
                log(more);
                g_time_exr = g_time_exr_skipped = 0u;
            }
            if (g_time_palette_reads != 0u) {
                std::snprintf(more, sizeof more, "palette reads: %.2f draws a frame read a drawn buffer as a 16-bit "
                              "palette texture (looked up in their own program)", g_time_palette_reads / f);
                log(more);
                g_time_palette_reads = 0u;
            }
            {
                const MergeCounts mc = merge_counts_take();
                std::snprintf(more, sizeof more,
                              "merged draws: %.0f model-list draws a frame handed on as %.0f (%s)", mc.draws_in / f,
                              mc.draws_out / f, merge_draws_on() ? "on" : "off");
                log(more);
            }
            std::snprintf(more, sizeof more, "opaque check: %.0f vertex scans, %.0f answers reused a frame",
                          g_time_alpha_scans / f, g_time_alpha_reuses / f);
            log(more);
            g_time_alpha_scans = g_time_alpha_reuses = 0u;
            if (compiler_shadow_on()) {
                const ShadowCensus sc = compiler_shadow_take();
                std::snprintf(more, sizeof more,
                              "compiler shadow (1 call in 1009 checked): %.1f checked a frame (%.1f not compilable), %.0f%% "
                              "with a record of the same structure; of those %.1f%% replayed exactly, %.2f a frame "
                              "mismatching (%.2f of %.1f draws and returns)",
                              sc.calls / f, sc.not_compilable / f,
                              sc.calls != 0u ? 100.0 * static_cast<double>(sc.with_record) / static_cast<double>(sc.calls) : 0.0,
                              sc.with_record != 0u ? 100.0 * static_cast<double>(sc.replayed_exactly) / static_cast<double>(sc.with_record) : 0.0,
                              sc.mismatched_calls / f, sc.mismatched_draws / f, sc.draws_checked / f);
                log(more);
                const std::vector<ShadowField> &fields = shadow_fields();
                std::vector<std::pair<std::uint64_t, std::string>> by;
                for (std::size_t k = 0; k < fields.size() && k + 1u < static_cast<std::size_t>(ShadowCensus::kFields); ++k)
                    if (sc.by_field[k] != 0u) by.emplace_back(sc.by_field[k], fields[k].name);
                if (sc.by_field[ShadowCensus::kFields - 1] != 0u)
                    by.emplace_back(sc.by_field[ShadowCensus::kFields - 1], "the draw's own fields");
                std::sort(by.begin(), by.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
                std::string text = "compiler shadow, mismatching by field (draws and returns):";
                for (std::size_t k = 0; k < by.size() && k < 6u; ++k)
                    text += (k == 0u ? " " : ", ") + by[k].second + " " + std::to_string(by[k].first);
                if (by.empty()) text += " none";
                log(text);
                static const std::pair<std::uint32_t, const char *> kBlockers[] = {
                    {0x0Au, "call"}, {0x08u, "jump"}, {0x09u, "conditional jump"}, {0x07u, "bounding box"},
                    {0x0Cu, "end"}, {0x0Eu, "signal"}, {0x0Fu, "finish"}, {0x14u, "origin"}, {0x05u, "bezier"},
                    {0x06u, "spline"}, {0xC4u, "palette load"}, {0xCBu, "texture flush"}, {0xEAu, "transfer"}};
                std::string blocked = "compiler shadow, not compilable by command (calls):";
                bool any = false;
                for (const auto &[command, name] : kBlockers)
                    if (sc.blocked_by[command] != 0u) {
                        blocked += std::string(any ? ", " : " ") + name + " " + std::to_string(sc.blocked_by[command]);
                        any = true;
                    }
                if (!any) blocked += " none";
                log(blocked);
            }
            g_time_opaque = 0u;
            g_time_held_dropped = g_time_held_kept = g_time_drew_nothing = 0u;
            g_time_held_frames = g_time_unheld_draws = 0u;
            for (auto &n : g_opaque_why) n = 0u;
            for (auto &n : g_opaque_why_vertices) n = 0u;
            g_opaque_vertex_alpha_255 = g_opaque_vertex_alpha_255_vertices = 0u;
            g_time_trimmed = g_time_trimmed_out = 0u;
            g_time_trimmed_pixels = 0.0;
            for (auto &n : g_trim_why) n = 0u;
            for (auto &n : g_no_boxes_why) n = 0u;
        }
        // Each unshown buffer: its draws, how many reached the GPU, its reads.
        if (!s.unshown.empty()) {
            std::string buffers = "unshown buffers (draws a frame, drawn, read):";
            for (State::Unshown &u : s.unshown) {
                if (u.draws == 0u && u.reads == 0u) continue;
                char one[96];
                std::snprintf(one, sizeof one, " 0x%06X/%u %.1f %.1f %.1f;", static_cast<unsigned>(u.base),
                              static_cast<unsigned>(u.stride), static_cast<double>(u.draws) / g_time_frames,
                              static_cast<double>(u.kept) / g_time_frames, static_cast<double>(u.reads) / g_time_frames);
                buffers += one;
                u.draws = u.kept = u.reads = 0u;
            }
            std::snprintf(line, sizeof line, " %.1f draws a frame left out, nothing reads them",
                          static_cast<double>(g_time_unread_draws) / g_time_frames);
            log(buffers + line);
        }
        // What keeps draws from reusing the last one's state: GE commands that changed it between draws, over
        // these frames, most first.
        log("estimated handoff " +
            std::to_string(static_cast<unsigned>(g_time_handoff_bytes.exchange(0u) / g_time_frames / 1024u)) +
            " KiB/frame (state and copied geometry)");
        log("state changes that stopped draws reusing the last one's (GE command, count over " +
            std::to_string(g_time_frames) + " frames): " + program_change_report());
        if (batch_census()) {
            // The batch census, a frame.
            census_close_run();
            const double f = static_cast<double>(g_time_frames);
            std::uint64_t draws = 0u;
            for (const std::uint64_t n : g_census) draws += n;
            std::string census = "batches a frame: " + std::to_string(static_cast<unsigned>(g_time_batches / g_time_frames)) +
                               " now; with each draw's own transform " +
                               std::to_string(static_cast<unsigned>(g_census_runs_transform / f + 0.5)) +
                               ", own bones " + std::to_string(static_cast<unsigned>(g_census_runs_bones / f + 0.5)) +
                               ", both " + std::to_string(static_cast<unsigned>(g_census_runs_both / f + 0.5)) +
                               " | why a draw did not join the one before (a frame):";
            char one[96];
            for (std::size_t i = 0; i < g_census.size(); ++i) {
                if (g_census[i] == 0u) continue;
                std::snprintf(one, sizeof one, " %s %.0f;", kNoJoinNames[i], static_cast<double>(g_census[i]) / f);
                census += one;
            }
            std::uint64_t runs = 0u;
            for (const std::uint64_t n : g_census_run_lengths) runs += n;
            if (runs != 0u) {
                static const char *const sizes[] = {"1", "2-3", "4-7", "8-15", "16-63", "64+"};
                census += " | runs with both (draws a run: share of runs):";
                for (std::size_t i = 0; i < g_census_run_lengths.size(); ++i) {
                    std::snprintf(one, sizeof one, " %s %.0f%%", sizes[i],
                                  100.0 * static_cast<double>(g_census_run_lengths[i]) / static_cast<double>(runs));
                    census += one;
                }
            }
            (void)draws;
            log(census);
            g_census.fill(0u);
            g_census_run_lengths.fill(0u);
            g_census_runs_transform = g_census_runs_bones = g_census_runs_both = 0u;
        }
        g_time_unread_draws = 0u;
        {
            char reused[160];
            std::snprintf(reused, sizeof reused,
                          "reads of a buffer drawn into, a frame: %.2f copies, %.2f the last copy reused",
                          static_cast<double>(g_time_feedback_copies) / g_time_frames,
                          static_cast<double>(g_time_feedback_reused) / g_time_frames);
            log(reused);
        }
        g_time_offscreen_draws = g_time_feedback_copies = g_time_offscreen_resizes = g_time_feedback_reused = 0u;
        g_time_direct_reads = 0u;
        g_time_screen_scenes = g_time_offscreen_scenes = g_time_most_screen_scenes = 0u;
        g_time_memo_draws = 0u;
        g_time_repeat_draws = 0u;
        g_time_shortcut_joins = 0u;
        g_time_offscreen_finishes = 0u;
        std::snprintf(line, sizeof line,
                      "textures per frame: hash %.2f ms, decode %.2f ms, edges %.2f ms, copy %.2f ms; "
                      "%.1f decodes (%.1f of a texture whose contents changed, %.1f paletted), %.0f texels, largest %ux%u",
                      g_time_hash / 1000.0 / g_time_frames, g_time_decode_only / 1000.0 / g_time_frames,
                      g_time_bleed / 1000.0 / g_time_frames, g_time_upload / 1000.0 / g_time_frames,
                      static_cast<double>(g_time_decodes) / g_time_frames,
                      static_cast<double>(g_time_redecodes) / g_time_frames,
                      static_cast<double>(g_time_fast_decodes) / g_time_frames,
                      static_cast<double>(g_time_decoded_texels) / g_time_frames, g_time_largest_w, g_time_largest_h);
        log(line);
        {
            const std::uint64_t count = g_latency_count.exchange(0u), sum = g_latency_sum_us.exchange(0u);
            const std::uint64_t max = g_latency_max_us.exchange(0u);
            const std::uint64_t shown_count = g_shown_count.exchange(0u), shown_sum = g_shown_sum_us.exchange(0u);
            const std::uint64_t drawn_count = g_drawn_count.exchange(0u), drawn_sum = g_drawn_sum_us.exchange(0u);
            g_stat_latency_avg_us.store(count != 0u ? static_cast<std::uint32_t>(sum / count) : 0u);
            g_stat_latency_max_us.store(static_cast<std::uint32_t>(max));
            g_stat_shown_avg_us.store(shown_count != 0u ? static_cast<std::uint32_t>(shown_sum / shown_count) : 0u);
            std::snprintf(line, sizeof line,
                          "%s: game waited %.2f ms a frame for it, it was busy %.2f ms a frame (%.2f in draws); pad to screen "
                          "%.1f ms (most %.1f ms), flip to screen %.1f ms (to drawn %.1f ms)",
                          g_render_thread.load() ? "rendering on its own core" : "rendering on the game's thread",
                          g_game_wait_us.exchange(0u) / 1000.0 / g_time_frames,
                          g_worker_busy_us.exchange(0u) / 1000.0 / g_time_frames,
                          g_submit_us.exchange(0u) / 1000.0 / std::max(g_timed_frames, 1u), g_stat_latency_avg_us.load() / 1000.0,
                          max / 1000.0, g_stat_shown_avg_us.load() / 1000.0,
                          drawn_count != 0u ? drawn_sum / 1000.0 / drawn_count : 0.0);
            log(line);
        }
        g_time_hash = g_time_decode_only = g_time_bleed = g_time_upload = g_time_decoded_texels = 0u;
        g_time_largest_w = g_time_largest_h = g_time_redecodes = g_time_fast_decodes = 0u;
        const IsoImage::ReadStats disc = IsoImage::take_read_stats();
        std::uint64_t lookups = 0, lookup_us = 0;
        take_stick_stats(lookups, lookup_us);
        if (disc.reads != 0u || lookups != 0u) {
            std::snprintf(line, sizeof line,
                          "files over those %u frames: disc %u reads, %u KiB, %.1f ms; memory stick %u look-ups, %.1f ms",
                          static_cast<unsigned>(g_time_frames), static_cast<unsigned>(disc.reads),
                          static_cast<unsigned>(disc.bytes >> 10u), disc.microseconds / 1000.0,
                          static_cast<unsigned>(lookups), lookup_us / 1000.0);
            log(line);
        }
        g_time_prepare = g_time_texture = g_time_gxm = g_time_flip = g_time_gpu = g_time_issue = g_time_uniforms = g_time_copy = 0u;
        g_timed_frames = 0u;
        g_time_gpu_draws = g_time_batches = 0u;
        g_time_frames = g_time_draws = g_time_decodes = g_time_skipped = g_time_full_hashes = 0u;
    }
    const std::uint64_t flip_start = now_us();
    end_scene(s);
    const bool drawn = s.display_drawn;
    s.display_drawn = false;
    s.display_scenes = 0u;
    g_nudge_writes = 0u;
    // The screen's depth is kept between its scenes for a while after the last frame that needed it, not only
    // the frame after: an effect that splits the frame on and off kept losing its depth on the frames after
    // one that did not split.
    if (s.depth_after_split) s.keep_depth_frames = kKeepDepthFrames;
    else if (s.keep_depth_frames != 0u) --s.keep_depth_frames;
    s.keep_depth = s.keep_depth_frames != 0u;
    s.depth_after_split = false;

    // The first picture takes the screen from the status screen.
    static bool first = true;
    if (first && drawn) {
        first = false;
        vita::show_game_picture(true);
    }
    // Nothing drawn on the screen: what is there stays, but the frame still ends below.
    if (!drawn) {
        if (s.frame_scenes != 0u) {
            const StageScope finish(Stage::GpuFinish);
            sceGxmFinish(s.context);
            ++g_time_offscreen_finishes;
        }
    } else if (vita::dialog_is_open()) {
        const StageScope finish(Stage::GpuFinish);
        sceGxmFinish(s.context);
    } else {
        // Queued whether the game's picture is shown or not: the display callback puts it on the screen only
        // when it is.
        sceGxmPadHeartbeat(&s.display_surface[s.back], s.display_sync[s.back]);
        DisplayData data{s.display_data[s.back]};
        data.pad_us = pad_us;
        data.flip_us = now_us();
        const StageScope queue_entry(Stage::DisplayQueue);
        sceGxmDisplayQueueAddEntry(s.display_sync[s.front], s.display_sync[s.back], &data);
        s.front = s.back;
        s.back = (s.back + 1u) % s.display_count;
    }
    g_time_flip += now_us() - flip_start;
    // 4x multisampling only while the screen is not split into scenes that keep their depth: each split
    // stores and loads a 4x depth buffer and resolves the picture.
    static bool msaa_stuck = false;
    static unsigned split_lately = 0u;
    if (s.keep_depth) split_lately = 1800u;
    else if (split_lately != 0u) --split_lately;
    const bool msaa_now = g_msaa_wanted.load() && split_lately == 0u;
    if (!msaa_stuck && msaa_now != (g_msaa == SCE_GXM_MULTISAMPLE_4X)) {
        // Between scenes: the next one is drawn the other way.
        sceGxmFinish(s.context);
        g_msaa = msaa_now ? SCE_GXM_MULTISAMPLE_4X : SCE_GXM_MULTISAMPLE_NONE;
        if (apply_msaa(s) < 0) {
            g_msaa = msaa_now ? SCE_GXM_MULTISAMPLE_NONE : SCE_GXM_MULTISAMPLE_4X;
            apply_msaa(s);
            log("multisampling could not be switched");
            msaa_stuck = true;
        }
    }
    apply_memory(s);
        g_pipe_cache_now.store(pipe_cache_in_effect(), std::memory_order_relaxed);
        g_grouped_now.store(grouped_in_effect(), std::memory_order_relaxed);
    if (!s.ready) return;
    s.buffer = (s.buffer + 1u) % kFrameBuffers;
    s.vertex_used = s.index_used = 0u;
    s.frame_scenes = 0u;
    if (g_draw_log_all) {
        // The logged frame's off-screen buffers, once the GPU has drawn them.
        sceGxmFinish(s.context);
        const unsigned frame = g_draw_log_pictures++;
        for (std::size_t i = 0; i < s.offscreens.size(); ++i) {
            const State::Offscreen &o = s.offscreens[i];
            if (o.memory == nullptr || o.size == 0u) continue;
            write_picture("draw_log_" + std::to_string(frame) + "_offscreen_" + std::to_string(i) + "_at_" + hex(o.base),
                          o.memory, o.size, o.size, o.pitch);
        }
    }
    if (g_effect_log_frames != 0u && --g_effect_log_frames == 0u) {
        log("effect draws: end of the log");
        g_draw_log_all = false;
    }
    if (const unsigned asked = g_draw_log_requested.exchange(0u); asked != 0u) {
        g_effect_log_frames = asked;
        g_draw_log_all = true;
        g_effect_log_draw = 0u;
        log("effect draws (asked for by a tap): every draw of the next " + std::to_string(asked) + " frames follows");
    }
    if (g_effect_log_frames != 0u) log("effect draws: a frame begins");
    static std::uint32_t overlays_seen = 0u;
    if (const std::uint32_t now_overlays = portablekit::overlay_generation(); now_overlays != overlays_seen) {
        overlays_seen = now_overlays;
        if (g_resident_count != 0u) {
            sceGxmFinish(s.context);
            resident_reset();
        }
    }
    ++s.frame;
    if (g_work_gpu_off) g_gpu_draws_off = (s.frame & 1u) != 0u;
    gpu_profile_flip(s);
    if (s.frame % 32u == 0u) {
        evict(s, 300u);
        g_stat_textures.store(static_cast<std::uint32_t>(s.textures.size()));
        g_stat_texture_kib.store(static_cast<std::uint32_t>(s.arena.used() >> 10u));
    }
    advance_map_probe();
    g_profile_until_shown.store(g_gpu_profile_until_us, std::memory_order_relaxed);
    g_skip_frame = skip_next_frame();
}

namespace {

struct GpuWindow {
    std::uint64_t start_us{}, frames{};
    double busy{}, idle{}, most{}, vertex_lead{};
    double screen_ms{}, offscreen_ms{}, copy_ms{}, display_wait{};
    std::uint32_t screen{}, offscreen{}, copies{}, leads{};
    std::map<std::uint32_t, std::pair<double, std::uint32_t>> targets;  // off-screen buffer: ms, scenes
};
GpuWindow g_gpu_window;
struct TimedScene {
    SceneRecord record;
    double ms{};
};
std::vector<TimedScene> g_gpu_frame;  // the frame being gathered
std::uint64_t g_gpu_frame_number = ~0ull, g_last_heavy_us = 0u, g_previous_fragment_us = 0u;
std::vector<TimedScene> g_probe_scenes;  // a probe frame waiting for its pixels
bool g_probe_waiting = false;

std::string scene_name(const SceneRecord &r) {
    char text[32];
    if (r.which == -1) std::snprintf(text, sizeof text, "screen#%u", static_cast<unsigned>(r.screen_index));
    else if (r.which == -3) std::snprintf(text, sizeof text, "copy");
    else std::snprintf(text, sizeof text, "0x%06X", static_cast<unsigned>(r.target));
    return text;
}

std::string scene_detail(const SceneRecord &r) {
    char text[260];
    std::snprintf(text, sizeof text, "%u draws, %u batches, %u vertices, %u blended, %u alpha-tested, %u textured, %u CPU-vertex%s%s%s%s",
                  r.draws, r.batches, r.vertices, r.blended, r.alpha_tested, r.textured, r.cpu_vertex,
                  r.depth_load ? ", depth loaded" : "", r.depth_store ? ", depth stored" : "", r.msaa ? ", 4x" : "",
                  r.short_target ? (", target " + std::to_string(r.target_w) + "x" + std::to_string(r.target_h)).c_str() : "");
    return text;
}

// A probe frame's report: its GPU time against the pixels its draws cover, each scene's, and the 15 batches
// covering the most.
double scene_pixels(const SceneRecord &r) {
    const auto found = g_job.scene_pixels.find(r.sequence);
    return found != g_job.scene_pixels.end() ? found->second : 0.0;
}

void report_probe(const std::vector<TimedScene> &frame) {
    double frame_ms = 0.0;
    for (const TimedScene &scene : frame) frame_ms += scene.ms;
        double pixels = 0.0;
        for (const TimedScene &scene : frame) pixels += scene_pixels(scene.record);
        char line[300];
        std::snprintf(line, sizeof line,
                      "[gpu-probe] a frame: %.1f ms on the GPU in %u scenes, %.2f million pixels in its triangles "
                      "(%.1f ns a pixel)",
                      frame_ms, static_cast<unsigned>(frame.size()), pixels / 1e6,
                      pixels > 0.0 ? frame_ms * 1e6 / pixels : 0.0);
        log(line);
        for (const TimedScene &scene : frame) {
            char one[400];
            std::snprintf(one, sizeof one, "[gpu-probe]   %s: %.2f ms, %.3f million pixels (%.1f ns a pixel); %s",
                          scene_name(scene.record).c_str(), scene.ms, scene_pixels(scene.record) / 1e6,
                          scene_pixels(scene.record) > 0.0 ? scene.ms * 1e6 / scene_pixels(scene.record) : 0.0,
                          scene_detail(scene.record).c_str());
            log(one);
        }
        std::vector<const BatchProbe *> order;
        order.reserve(g_probe_batches.size());
        for (const BatchProbe &b : g_probe_batches) order.push_back(&b);
        std::sort(order.begin(), order.end(), [](const BatchProbe *a, const BatchProbe *b) { return a->pixels > b->pixels; });
        static const char *const factors[] = {"0", "1", "Cs", "1-Cs", "Cd", "1-Cd", "As", "1-As", "Ad", "1-Ad", "K", "1-K"};
        static const char *const equations[] = {"add", "sub", "rsub", "min", "max", "absdiff"};
        static const char *const alpha[] = {"", "never", "==", "!=", "<", "<=", ">", ">="};
        double listed = 0.0;
        for (std::size_t i = 0; i < order.size() && i < 15u; ++i) {
            const BatchProbe &b = *order[i];
            listed += b.pixels;
            char one[400];
            SceneRecord where{};
            where.which = b.which;
            where.target = b.target;
            where.screen_index = b.screen_index;
            std::snprintf(one, sizeof one,
                          "[gpu-probe]   batch %.3f Mpx: %s, %u draws, %u vertices, %s%s; blend %s; alpha test %s%s; "
                          "texture %s; fog %s%s; depth test %s, write %s",
                          b.pixels / 1e6, scene_name(where).c_str(), b.draws, b.vertices, b.raw ? "GPU-vertex" : "CPU-vertex",
                          b.weights != 0u ? (", skinned " + std::to_string(b.weights)).c_str() : "",
                          b.blend ? (std::string(factors[b.source % 12u]) + "*src " + equations[b.equation % 6u] + " " +
                                     factors[b.destination % 12u] + "*dst").c_str()
                                  : "off",
                          b.alpha_function != 0u ? alpha[b.alpha_function & 7u] : "off",
                          b.alpha_function != 0u ? (" " + std::to_string(b.alpha_reference)).c_str() : "",
                          b.textured ? (std::to_string(b.texture_width) + "x" + std::to_string(b.texture_height) + " format " +
                                        std::to_string(b.texture_format) + (b.linear ? " linear" : " nearest") + " function " +
                                        std::to_string(b.texture_function))
                                           .c_str()
                                     : "none",
                          b.fog ? "on" : "off", b.color_double ? ", colour doubled" : "", b.depth_test ? "on" : "off",
                          b.depth_write ? "on" : "off");
            log(one);
        }
        char tail[200];
        std::snprintf(tail, sizeof tail, "[gpu-probe]   (%u batches; those 15 cover %.0f%% of the frame's pixels)",
                      static_cast<unsigned>(g_probe_batches.size()), pixels > 0.0 ? 100.0 * listed / pixels : 0.0);
        log(tail);
    if (g_job.unmeasured != 0u) {
        char more[120];
        std::snprintf(more, sizeof more, "[gpu-probe]   (%u draws not measured: past the probe's %u MiB)",
                      g_job.unmeasured, static_cast<unsigned>(kProbeBytes >> 20u));
        log(more);
    }
}

void close_gpu_frame() {
    if (g_gpu_frame.empty()) return;
    double frame_ms = 0.0;
    for (const TimedScene &scene : g_gpu_frame) frame_ms += scene.ms;
    GpuWindow &w = g_gpu_window;
    ++w.frames;
    w.busy += frame_ms;
    w.most = std::max(w.most, frame_ms);
    const std::uint64_t now = now_us();
    const bool probe = g_gpu_frame.front().record.frame == g_probe_frame_number;
    if ((frame_ms > 50.0 && now - g_last_heavy_us >= 250'000u) || probe) {
        if (frame_ms > 50.0) g_last_heavy_us = now;
        char head[80];
        std::snprintf(head, sizeof head, "[gpu] %s frame, %.1f ms on the GPU:", probe ? "probe" : "heavy", frame_ms);
        std::string line = head;
        for (const TimedScene &scene : g_gpu_frame) {
            char one[300];
            std::snprintf(one, sizeof one, " | %s %.1f ms (%s)", scene_name(scene.record).c_str(), scene.ms,
                          scene_detail(scene.record).c_str());
            line += one;
        }
        log(line);
    }
    if (probe) {
        if (g_job_state.load(std::memory_order_acquire) == 3) {
            report_probe(g_gpu_frame);
            g_job_state.store(0, std::memory_order_release);
        } else {
            g_probe_scenes = g_gpu_frame;  // (reported once its pixels are worked out)
            g_probe_waiting = true;
        }
    }
    g_gpu_frame.clear();
}

void gpu_profile_flip(State &s) {
    // Probe frames while "Record GPU profile" runs: one every two seconds.
    const std::uint64_t now = now_us();
    if (g_gpu_profile_requested.exchange(false)) {
        if (g_gpu_profile_until_us != 0u) {
            log("[gpu-probe] already recording: that one goes on");
        } else {
            if (!g_profile_thread_running.load()) {
                g_notifications = sceGxmGetNotificationRegion();
                if (g_notifications != nullptr) {
                    for (std::uint32_t i = 0; i < kProfileSlots * 2u; ++i) g_notifications[i] = 0u;
                    try {
                        std::thread(gpu_profile_thread).detach();
                        std::thread(gpu_pixel_thread).detach();
                        g_profile_thread_running.store(true);
                    } catch (const std::exception &) {
                        log("[gpu] the GPU profile's threads could not start: no GPU times");
                    }
                }
            }
            g_gpu_profile_until_us = now + 40'000'000u;
            g_recording.store(true);
            g_next_probe_us = now + 1'000'000u;
            g_last_heavy_us = 0u;
            log("[gpu-probe] recording 40 s: each scene's GPU time, every frame over 50 ms on the GPU scene by "
                "scene, and a probe frame every 2 seconds (each draw's pixels, worked out on another thread)");
        }
    }
    // The probe frame just drawn: its draws to the pixel thread.
    if (g_probe_frame && g_job_state.load(std::memory_order_relaxed) == 1) g_job_state.store(2, std::memory_order_release);
    g_probe_frame = false;
    if (g_gpu_profile_until_us != 0u) {
        if (now >= g_gpu_profile_until_us) {
            g_gpu_profile_until_us = 0u;
            g_recording.store(false);
            log("[gpu-probe] complete");
        } else if (now >= g_next_probe_us && g_profile_thread_running.load(std::memory_order_relaxed) &&
                   g_job_state.load(std::memory_order_acquire) == 0) {
            g_next_probe_us = now + 2'000'000u;
            g_probe_frame = true;
            g_probe_frame_number = s.frame;
            g_job.batches.clear();
            g_job.batches.reserve(4096u);
            g_job.draws.clear();
            g_job.bytes.clear();
            g_job.bytes.reserve(kProbeBytes);
            g_job.scene_pixels.clear();
            g_job.unmeasured = 0u;
            g_probe_batch = nullptr;
            g_job_state.store(1, std::memory_order_relaxed);
        }
    }
    if (g_probe_waiting && g_job_state.load(std::memory_order_acquire) == 3) {
        report_probe(g_probe_scenes);
        g_probe_waiting = false;
        g_job_state.store(0, std::memory_order_release);
    }
    const std::uint32_t timed = g_scenes_timed.load(std::memory_order_acquire);
    GpuWindow &w = g_gpu_window;
    if (w.start_us == 0u) w.start_us = now;
    while (g_scenes_reported != timed) {
        const SceneRecord r = g_scene_records[g_scenes_reported % kProfileSlots];
        ++g_scenes_reported;
        if (r.frame != g_gpu_frame_number) {
            close_gpu_frame();
            g_gpu_frame_number = r.frame;
        }
        std::uint64_t from = std::max(g_previous_fragment_us, r.submit_us);
        if (r.display >= 0 && static_cast<unsigned>(r.display) < kDisplayBuffers) {
            const std::uint64_t freed = g_display_freed_us[static_cast<unsigned>(r.display)].load();
            if (freed > from && freed < r.fragment_us) {
                w.display_wait += static_cast<double>(freed - from) / 1000.0;
                from = freed;
            }
        }
        const double ms = r.fragment_us > from ? static_cast<double>(r.fragment_us - from) / 1000.0 : 0.0;
        if (g_previous_fragment_us != 0u && r.submit_us > g_previous_fragment_us)
            w.idle += static_cast<double>(r.submit_us - g_previous_fragment_us) / 1000.0;
        g_previous_fragment_us = std::max(g_previous_fragment_us, r.fragment_us);
        if (r.fragment_us > r.vertex_us) {
            w.vertex_lead += static_cast<double>(r.fragment_us - r.vertex_us) / 1000.0;
            ++w.leads;
        }
        if (r.which == -1) {
            w.screen_ms += ms;
            ++w.screen;
        } else if (r.which == -3) {
            w.copy_ms += ms;
            ++w.copies;
        } else {
            w.offscreen_ms += ms;
            ++w.offscreen;
            auto &target = w.targets[r.target];
            target.first += ms;
            ++target.second;
        }
        g_gpu_frame.push_back({r, ms});
    }
    if (w.frames == 0u) w.start_us = now;  // (nothing recorded: no line)
    if (now - w.start_us >= 5'000'000u && w.frames != 0u) {
        const double f = static_cast<double>(w.frames);
        std::string targets;
        for (const auto &[base, use] : w.targets) {
            char one[64];
            std::snprintf(one, sizeof one, "%s0x%06X %.2f ms in %.2f", targets.empty() ? "" : ", ",
                          static_cast<unsigned>(base), use.first / f, use.second / f);
            targets += one;
        }
        char line[640];
        std::snprintf(line, sizeof line,
                      "[gpu] per frame (%llu frames): GPU busy %.1f ms (most %.1f), idle %.1f, waiting for a display "
                      "buffer %.1f; the screen %.2f scenes, "
                      "%.1f ms; off-screen %.2f scenes, %.1f ms (%s); copies %.2f, %.1f ms; a scene's vertex work done "
                      "%.2f ms before its fragments on average",
                      static_cast<unsigned long long>(w.frames), w.busy / f, w.most, w.idle / f, w.display_wait / f, w.screen / f,
                      w.screen_ms / f, w.offscreen / f, w.offscreen_ms / f, targets.c_str(), w.copies / f, w.copy_ms / f,
                      w.leads != 0u ? w.vertex_lead / w.leads : 0.0);
        log(line);
        w = GpuWindow{};
        w.start_us = now;
    }
}

} // namespace

void block_transfer(const BlockTransfer &t) {
    flush_held();
    if (g_skip_frame) return;
    State &s = state();
    if (!s.ready || t.width == 0u || t.height == 0u) return;
    if (!is_vram(t.source) || !is_vram(t.destination)) return;
    note_read(s, vram_offset(t.source));
    Source from = source_for(s, vram_offset(t.source));
    if (from.which == -4) from.which = -1;  // (the picture shown: the screen, for a transfer)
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
            g_enter.valid = false;  // (it may have pushed the last draw's target out)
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
    // The GPU has to have drawn the source: the open scene ends, and the CPU waits for the GPU.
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

std::uint64_t clock_us() { return now_us(); }

bool last_picture(const std::uint32_t *&pixels, unsigned &stride) {
    void *picture = g_last_picture.load();
    if (picture == nullptr) return false;
    pixels = static_cast<const std::uint32_t *>(picture);
    stride = kStride;
    return true;
}

bool render_thread() { return g_render_thread.load(); }
void set_render_thread(bool on) { g_render_thread.store(on); }

void set_stage(Stage to) noexcept { stage(to); }

void note_handoff_bytes(std::size_t bytes) noexcept {
    g_time_handoff_bytes.fetch_add(bytes, std::memory_order_relaxed);
}
void note_reader_job(std::uint64_t us) noexcept { portablekit::bench::note_reader_job(us); }
void note_reader_blocked(std::uint64_t us) noexcept { portablekit::bench::note_reader_blocked(us); }
void note_drawer_wake() noexcept { portablekit::bench::note_drawer_wake(); }
std::atomic<bool> g_reader_busy{false};
std::atomic<std::uint32_t> g_reader_samples{0u}, g_reader_busy_samples{0u};
std::array<std::atomic<std::uint32_t>, static_cast<std::size_t>(ReaderStage::Count)> g_reader_stage_samples{};
void set_reader_busy(bool busy) noexcept { g_reader_busy.store(busy, std::memory_order_relaxed); }
void sample_stage() noexcept {
    const std::uint8_t now = g_stage.load(std::memory_order_relaxed);
    if (now < static_cast<std::uint8_t>(Stage::Count)) g_stage_samples[now].fetch_add(1u, std::memory_order_relaxed);
    g_reader_samples.fetch_add(1u, std::memory_order_relaxed);
    if (g_reader_busy.load(std::memory_order_relaxed)) {
        g_reader_busy_samples.fetch_add(1u, std::memory_order_relaxed);
        const std::uint8_t reading = g_reader_stage.load(std::memory_order_relaxed);
        if (reading < static_cast<std::uint8_t>(ReaderStage::Count))
            g_reader_stage_samples[reading].fetch_add(1u, std::memory_order_relaxed);
    }
}
std::string take_stage_report() {
    static const char *const names[] = {"idle", "between draws", "handing a draw over", "entering a draw", "its state", "its programs",
                                        "its texture", "comparing with the batch", "its uniforms", "setting GXM state",
                                        "copying vertices", "listing triangles", "sceGxmDraw", "beginning and ending scenes", "the flip", "pipe queue", "recycling slots", "display queue entry", "GPU finish at flip"};
    static_assert(sizeof(names) / sizeof(*names) == static_cast<unsigned>(Stage::Count));
    std::uint32_t counts[static_cast<std::size_t>(Stage::Count)], total = 0u;
    for (std::size_t i = 0; i < static_cast<std::size_t>(Stage::Count); ++i) total += counts[i] = g_stage_samples[i].exchange(0u);
    if (total == 0u) return {};
    std::string out;
    char one[64];
    double reader_share = 0.0;
    {
        const std::uint32_t seen = g_reader_samples.exchange(0u), busy = g_reader_busy_samples.exchange(0u);
        reader_share = seen != 0u ? static_cast<double>(busy) / seen : 0.0;
        std::snprintf(one, sizeof one, "lists read %.1f%% of the time | drawing: ", 100.0 * reader_share);
        out += one;
    }
    for (std::size_t i = 0; i < static_cast<std::size_t>(Stage::Count); ++i) {
        if (i == static_cast<unsigned>(Stage::Queue)) out += "\n[pipe] ";
        std::snprintf(one, sizeof one, "%s%s %.1f%%", i == 0u || i == static_cast<unsigned>(Stage::Queue) ? "" : "; ", names[i], 100.0 * counts[i] / total);
        out += one;
    }
    {
        static const char *const reading[] = {"commands", "its state", "indices", "vertices", "handing a draw over",
                                              "waiting for room"};
        static_assert(sizeof(reading) / sizeof(*reading) == static_cast<unsigned>(ReaderStage::Count));
        std::uint32_t by[static_cast<std::size_t>(ReaderStage::Count)], all = 0u;
        for (std::size_t i = 0; i < static_cast<std::size_t>(ReaderStage::Count); ++i)
            all += by[i] = g_reader_stage_samples[i].exchange(0u);
        if (all != 0u) {
            out += "\n[reader] ";
            for (std::size_t i = 0; i < static_cast<std::size_t>(ReaderStage::Count); ++i) {
                std::snprintf(one, sizeof one, "%s%s %.1f%%", i == 0u ? "" : "; ", reading[i], 100.0 * by[i] / all);
                out += one;
            }
        }
        // The words it read since the last report, a frame.
        {
            static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
            const auto now = std::chrono::steady_clock::now();
            const double seconds = std::chrono::duration<double>(now - last).count();
            last = now;
            const std::uint64_t words = reader_words_take();
            const MatrixReads matrix = reader_matrix_take();
            const double frame_ms = perf::last_frame_ms();
            if (seconds > 0.0 && frame_ms > 0.0 && words != 0u) {
                const double per_frame = frame_ms / 1000.0 / seconds;
                char line[160];
                // (test 283) the matrix data: BONE / WORLD words read as commands, and the blocks the
                // "Bypass: model matrices" switch gives as floats (13 words each)
                std::snprintf(line, sizeof line, "; %.0f words a frame; matrices: %.0f words as commands, %.0f blocks "
                              "as floats", static_cast<double>(words) * per_frame,
                              static_cast<double>(matrix.command_words) * per_frame,
                              static_cast<double>(matrix.blocks) * per_frame);
                out += line;
            }
        }
    }
    // The three cores side by side, in ms of each frame: the game's own code, the list reader, the drawing
    // thread.
    const double frame = perf::last_frame_ms();
    if (frame > 0.0) {
        char cores[200];
        std::snprintf(cores, sizeof cores,
                      "\n[cores] per frame (%.1f ms): guest residual %.1f ms | list reader %.1f ms | drawing %.1f ms "
                      "(30 fps needs each under 33)",
                      frame, perf::last_guest_ms(), frame * reader_share, frame * (1.0 - static_cast<double>(counts[0]) / total));
        out += cores;
        out += "; " + portablekit_heap_line();
    }
    return out;
}

void note_worker_busy(std::uint64_t us) { g_worker_busy_us.fetch_add(us); }
void note_game_wait(std::uint64_t us) { g_game_wait_us.fetch_add(us); }

std::string latency_line() {
    char text[160];
    std::snprintf(text, sizeof text, "%s; pad to screen %.0f ms (most %.0f), flip to screen %.0f ms",
                  g_render_thread.load() ? "Render core 2" : "Render on game core",
                  g_stat_latency_avg_us.load() / 1000.0, g_stat_latency_max_us.load() / 1000.0,
                  g_stat_shown_avg_us.load() / 1000.0);
    return text;
}

bool gpu_vertices() { return state().ready && g_gpu_wanted.load() && !g_gpu_failed.load(); }

bool msaa() { return g_msaa_wanted.load(); }
bool depth_ties() { return g_depth_ties.load(); }
void set_hold_allowed(bool on) { g_hold_allowed.store(on); }
void set_depth_ties(bool on) { g_depth_ties.store(on); }
bool depth_ties_overlays() { return g_depth_ties_overlays.load(); }
void set_depth_ties_overlays(bool on) { g_depth_ties_overlays.store(on); }
void set_msaa(bool on) { g_msaa_wanted.store(on); }

bool pipe_index_cache() { return g_pipe_cache_now.load(std::memory_order_relaxed); }
bool grouped_draws() { return g_grouped_now.load(std::memory_order_relaxed); }
std::uint8_t cpu_work() { return g_cpu_work_now.load(std::memory_order_relaxed); }
bool odd_frame() { return (state().frame & 1u) != 0u; }
void request_gpu_profile() { g_gpu_profile_requested.store(true); }

void request_draw_log(unsigned frames) {
    g_picture_dumps.store(std::min(frames, 8u));
    g_draw_log_requested.store(std::min(frames, 8u));
}
std::uint64_t gpu_profile_until_us() { return g_profile_until_shown.load(std::memory_order_relaxed); }
bool half_shading_wanted() { return g_half_wanted.load(); }
void set_half_shading(bool on) { g_half_wanted.store(on); }
bool exact_alpha_wanted() { return g_exact_alpha_wanted.load(); }
bool short_offscreen_wanted() { return g_short_wanted.load(); }
bool strip_batches_wanted() { return g_strip_wanted.load(); }
void set_strip_batches(bool on) { g_strip_wanted.store(on); }
bool batch_census_wanted() { return g_census_wanted.load(); }
void set_batch_census(bool on) { g_census_wanted.store(on); }
bool direct_reads_wanted() { return g_direct_wanted.load(); }
bool trim_effects_wanted() { return g_trim_wanted.load(); }
void set_trim_effects(bool on) { g_trim_wanted.store(on); }
bool opaque_draws_wanted() { return g_opaque_wanted.load(); }
bool opaque_vertices_wanted() { return g_opaque_vertices_wanted.load(); }
void set_opaque_vertices(bool on) { g_opaque_vertices_wanted.store(on); }
void set_opaque_draws(bool on) { g_opaque_wanted.store(on); }
bool expand_palettes_wanted() { return g_expand_wanted.load(); }
void set_expand_palettes(bool on) { g_expand_wanted.store(on); }

void set_direct_reads(bool on) { g_direct_wanted.store(on); }

void set_short_offscreen(bool on) { g_short_wanted.store(on); }
void set_exact_alpha(bool on) { g_exact_alpha_wanted.store(on); }
bool grouped_draws_wanted() { return g_grouped_wanted.load(); }
void set_grouped_draws(bool on) { g_grouped_wanted.store(on); }
void note_followers(std::uint32_t count) noexcept { g_time_followers.fetch_add(count, std::memory_order_relaxed); }
bool pipe_index_cache_wanted() { return g_pipe_cache_wanted.load(); }
void set_pipe_index_cache(bool on) { g_pipe_cache_wanted.store(on); }

std::string status_line() {
    if (!state().ready) return "Renderer: not running";
    char text[160];
    std::snprintf(text, sizeof text, "Renderer(%s): %u draws (%u out) %u tex; ms prep %.1f tex %.1f gxm %.1f",
                  g_gpu_failed.load() ? "CPU, GPU failed" : g_gpu_wanted.load() ? "GPU vtx" : "CPU vtx",
                  static_cast<unsigned>(g_stat_draws.load()), static_cast<unsigned>(g_stat_skipped.load()),
                  static_cast<unsigned>(g_stat_textures.load()), g_stat_prepare_us.load() / 1000.0,
                  g_stat_texture_us.load() / 1000.0, g_stat_gxm_us.load() / 1000.0);
    return text;
}

} // namespace portablekit::gpu::gxm

#endif
