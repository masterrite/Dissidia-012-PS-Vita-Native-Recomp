#include "../profile.hpp"
#include "ge_state.hpp"
#include "gxm_geometry.hpp"
#include "ge_census.hpp"

#include "perf/frame_stats.hpp"
#include "psprecomp/common.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <atomic>
#include <unordered_map>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace portablekit::gpu {
std::atomic<std::uint8_t> g_reader_stage{0u};

namespace {

// Display list opcodes.
enum Command : std::uint32_t {
    kNop = 0x00,
    kVertexAddress = 0x01,
    kIndexAddress = 0x02,
    kPrimitive = 0x04,
    kBezier = 0x05,
    kSpline = 0x06,
    kBoundingBox = 0x07,
    kJump = 0x08,
    kConditionalJump = 0x09,
    kCall = 0x0A,
    kReturn = 0x0B,
    kEnd = 0x0C,
    kSignal = 0x0E,
    kFinish = 0x0F,
    kBase = 0x10,
    kVertexType = 0x12,
    kOffsetAddress = 0x13,
    kOrigin = 0x14,
    kLightingEnable = 0x17,
    kLightEnable0 = 0x18,  // to 0x1B, one per light
    kCullFaceEnable = 0x1D,
    kTextureMapEnable = 0x1E,
    kFogEnable = 0x1F,
    kAlphaBlendEnable = 0x21,
    kAlphaTestEnable = 0x22,
    kDepthTestEnable = 0x23,
    kStencilTestEnable = 0x24,
    kBoneMatrixNumber = 0x2A,
    kBoneMatrixData = 0x2B,
    kWorldMatrixNumber = 0x3A,
    kWorldMatrixData = 0x3B,
    kViewMatrixNumber = 0x3C,
    kViewMatrixData = 0x3D,
    kProjMatrixNumber = 0x3E,
    kProjMatrixData = 0x3F,
    kTexGenMatrixNumber = 0x40,
    kTexGenMatrixData = 0x41,
    kViewportXScale = 0x42,
    kViewportYScale = 0x43,
    kViewportZScale = 0x44,
    kViewportXCenter = 0x45,
    kViewportYCenter = 0x46,
    kViewportZCenter = 0x47,
    kTexScaleU = 0x48,
    kTexScaleV = 0x49,
    kTexOffsetU = 0x4A,
    kTexOffsetV = 0x4B,
    kOffsetX = 0x4C,
    kOffsetY = 0x4D,
    // Read off the game rather than recalled: 0x53 carries the material update mask, 0x55 and 0x56 carry
    // colours, 0x58 carries an alpha and 0x5B a float.
    kReverseNormal = 0x51,
    kMaterialUpdate = 0x53,
    kMaterialEmissive = 0x54,
    kMaterialAmbient = 0x55,
    kMaterialDiffuse = 0x56,
    kMaterialSpecular = 0x57,
    kMaterialAlpha = 0x58,
    kMaterialSpecularPower = 0x5B,
    kAmbientColor = 0x5C,
    kAmbientAlpha = 0x5D,
    kLightMode = 0x5E,
    kLightType0 = 0x5F,
    kLightPosition0 = 0x63,
    kLightDirection0 = 0x6F,
    kLightAttenuation0 = 0x7B,
    kSpotExponent0 = 0x87,
    kSpotCutoff0 = 0x8B,
    kLightColor0 = 0x8F,
    kLightColorEnd = 0x9A,
    kCull = 0x9B,
    kFrameBufferPointer = 0x9C,
    kFrameBufferWidth = 0x9D,
    kDepthBufferPointer = 0x9E,
    kDepthBufferWidth = 0x9F,
    kTextureAddress0 = 0xA0,
    kTextureBufferWidth0 = 0xA8,
    kClutAddress = 0xB0,
    kClutAddressUpper = 0xB1,
    kTextureSize0 = 0xB8,
    kTextureMode = 0xC2,
    kTextureFormat = 0xC3,
    kLoadClut = 0xC4,
    kClutFormat = 0xC5,
    kTextureFilter = 0xC6,
    kTextureWrap = 0xC7,
    kTextureFunction = 0xC9,
    kTextureFlush = 0xCB,
    // Fog: 0xCD and 0xCE are floats, 0xCF a colour.
    kFogEnd = 0xCD,
    kFogScale = 0xCE,
    kFogColor = 0xCF,
    kFrameBufferPixelFormat = 0xD2,
    kClearMode = 0xD3,
    kScissor1 = 0xD4,
    kScissor2 = 0xD5,
    kMinZ = 0xD6,
    kMaxZ = 0xD7,
    kAlphaTest = 0xDB,
    kStencilTest = 0xDC,
    kStencilOp = 0xDD,
    kDepthTest = 0xDE,
    kBlendMode = 0xDF,
    kBlendFixedA = 0xE0,
    kBlendFixedB = 0xE1,
    kDepthWriteDisable = 0xE7,
    kPixelMaskColor = 0xE8,
    kPixelMaskAlpha = 0xE9,
    // Block transfer registers, read off a trace of the quest reward screen, which copies the 16-bit
    // framebuffer at 0x04000000 to 0x093E7EF0 in main memory and then textures from there as 512x512 5650
    // with a row length of 512: 0xB2 0x000000 0xB3 0x040100 source 0x04000000, row length 256 0xB4 0x3E7EF0
    // 0xB5 0x090100 destination 0x093E7EF0, row length 256 0xEB 0, 0xEC 0        source and destination
    // position 0xEE 0x043CFF         size: 255 | 271 << 10, so 256 x 272 0xEA 1            start, 4 bytes a
    // pixel As with the texture pointers, the width register carries the high byte of the address. 256 four-
    // byte pixels are the 512 two-byte pixels of a framebuffer row, so the kick's bit 0 selects 4 bytes a
    // pixel over 2.
    kTransferSourceAddress = 0xB2,
    kTransferSourceWidth = 0xB3,
    kTransferDestinationAddress = 0xB4,
    kTransferDestinationWidth = 0xB5,
    kTransferStart = 0xEA,
    kTransferSourcePosition = 0xEB,
    kTransferDestinationPosition = 0xEC,
    kTransferSize = 0xEE,
};

// GE pointers carry their high byte in the companion width register; when that byte is zero the address is an
// offset inside VRAM.
std::uint32_t resolve_ge_address(std::uint32_t address) {
    return (address & 0xFF000000u) == 0u ? (address | 0x04000000u) : address;
}

float decode_float24(std::uint32_t data) {
    const std::uint32_t bits = data << 8u;
    float value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::uint32_t expand_color(std::uint32_t value, std::uint32_t format) {
    switch (format) {
    case 4u: {  // 5650
        const std::uint32_t r = (value & 0x1Fu) * 255u / 31u;
        const std::uint32_t g = ((value >> 5u) & 0x3Fu) * 255u / 63u;
        const std::uint32_t b = ((value >> 11u) & 0x1Fu) * 255u / 31u;
        return 0xFF000000u | (b << 16u) | (g << 8u) | r;
    }
    case 5u: {  // 5551
        const std::uint32_t r = (value & 0x1Fu) * 255u / 31u;
        const std::uint32_t g = ((value >> 5u) & 0x1Fu) * 255u / 31u;
        const std::uint32_t b = ((value >> 10u) & 0x1Fu) * 255u / 31u;
        const std::uint32_t a = ((value >> 15u) & 1u) * 255u;
        return (a << 24u) | (b << 16u) | (g << 8u) | r;
    }
    case 6u: {  // 4444
        const std::uint32_t r = (value & 0xFu) * 17u;
        const std::uint32_t g = ((value >> 4u) & 0xFu) * 17u;
        const std::uint32_t b = ((value >> 8u) & 0xFu) * 17u;
        const std::uint32_t a = ((value >> 12u) & 0xFu) * 17u;
        return (a << 24u) | (b << 16u) | (g << 8u) | r;
    }
    default:
        return value;  // 8888
    }
}

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1u) & ~(alignment - 1u);
}

// A float into the state, by its bits: whether it changed anything.
static bool store_float(float &slot, float value) {
    std::uint32_t was, now;
    std::memcpy(&was, &slot, 4u);
    std::memcpy(&now, &value, 4u);
    slot = value;
    return was != now;
}

// One of a 3x4 matrix's words into its 4x4, with the fixed fourth column it implies: whether that changed
// anything.
static bool store_matrix_word(std::array<float, 16> &matrix, std::uint32_t at, float value) {
    bool changed = store_float(matrix[at], value);
    changed = store_float(matrix[3], 0.0f) || changed;
    changed = store_float(matrix[7], 0.0f) || changed;
    changed = store_float(matrix[11], 0.0f) || changed;
    changed = store_float(matrix[15], 1.0f) || changed;
    return changed;
}

void identity(std::array<float, 16> &matrix) {
    matrix.fill(0.0f);
    matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
}

} // namespace

namespace {

// Where each field of a vertex lies, from decode_vertices; kNoField when the vertex type has none.
constexpr std::uint32_t kNoField = 0xFFFFFFFFu;
struct VertexLayout {
    std::uint32_t texcoord_type{};
    std::uint32_t color_type{};
    std::uint32_t weight_count{};
    std::uint32_t weight_offset{kNoField};
    std::uint32_t texcoord_offset{kNoField};
    std::uint32_t color_offset{kNoField};
    std::uint32_t normal_offset{kNoField};
    std::uint32_t position_offset{kNoField};
    std::uint32_t stride{};
    bool through{};
    bool skinned{};
};

template <typename T>
[[gnu::always_inline]] inline T read_raw(const std::uint8_t *at) {
    T value{};
    std::memcpy(&value, at, sizeof(value));
    return value;
}

// A component of `Type`, signed or unsigned, as decode_vertices reads it.
template <std::uint32_t Type, bool Signed>
[[gnu::always_inline]] inline float read_field(const std::uint8_t *at) {
    if constexpr (Type == 1u) {
        return Signed ? static_cast<float>(static_cast<std::int8_t>(at[0])) : static_cast<float>(at[0]);
    } else if constexpr (Type == 2u) {
        const std::uint16_t value = read_raw<std::uint16_t>(at);
        return Signed ? static_cast<float>(static_cast<std::int16_t>(value)) : static_cast<float>(value);
    } else if constexpr (Type == 3u) {
        return read_raw<float>(at);
    } else {
        return 0.0f;
    }
}

constexpr std::uint32_t kFieldSize[4] = {0u, 1u, 2u, 4u};

// decode_vertices for a contiguous run of one morph target, with the weight, normal and position formats
// fixed at compile time.
template <std::uint32_t WeightType, std::uint32_t NormalType, std::uint32_t PositionType>
void decode_run(const std::uint8_t *data, std::uint32_t count, const VertexLayout &layout, Vertex *out,
                const float *bone_matrices) {
    constexpr std::uint32_t normal_size = kFieldSize[NormalType];
    constexpr std::uint32_t position_size = kFieldSize[PositionType];
    constexpr std::uint32_t weight_size = kFieldSize[WeightType];
    const std::uint32_t texcoord_type = layout.texcoord_type;
    const std::uint32_t texcoord_size = kFieldSize[texcoord_type];
    const float texcoord_scale = texcoord_type == 1u ? 1.0f / 128.0f
                                                     : (texcoord_type == 2u && !layout.through ? 1.0f / 32768.0f : 1.0f);
    constexpr float normal_scale = NormalType == 1u ? 1.0f / 128.0f : (NormalType == 2u ? 1.0f / 32768.0f : 1.0f);
    const float position_scale = layout.through ? 1.0f
                                                : (PositionType == 1u ? 1.0f / 128.0f
                                                                      : (PositionType == 2u ? 1.0f / 32768.0f : 1.0f));
    constexpr float weight_scale = WeightType == 1u ? 1.0f / 128.0f : (WeightType == 2u ? 1.0f / 32768.0f : 1.0f);
    const std::uint32_t color_type = layout.color_type;
    const bool skinned = WeightType != 0u && layout.skinned;
    const std::uint32_t bones = std::min(layout.weight_count, 8u);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t *base = data + static_cast<std::size_t>(i) * layout.stride;
        Vertex vertex{};
        if (layout.texcoord_offset != kNoField) {
            const std::uint8_t *at = base + layout.texcoord_offset;
            switch (texcoord_type) {
            case 1u:
                vertex.texcoord[0] = read_field<1u, false>(at) * texcoord_scale;
                vertex.texcoord[1] = read_field<1u, false>(at + texcoord_size) * texcoord_scale;
                break;
            case 2u:
                vertex.texcoord[0] = read_field<2u, false>(at) * texcoord_scale;
                vertex.texcoord[1] = read_field<2u, false>(at + texcoord_size) * texcoord_scale;
                break;
            default:
                vertex.texcoord[0] = read_field<3u, false>(at) * texcoord_scale;
                vertex.texcoord[1] = read_field<3u, false>(at + texcoord_size) * texcoord_scale;
                break;
            }
        }
        if (layout.color_offset != kNoField) {
            const std::uint8_t *at = base + layout.color_offset;
            const std::uint32_t raw = color_type == 7u ? read_raw<std::uint32_t>(at) : read_raw<std::uint16_t>(at);
            vertex.color = expand_color(raw, color_type);
        }
        if constexpr (NormalType != 0u) {
            const std::uint8_t *at = base + layout.normal_offset;
            for (std::uint32_t axis = 0; axis < 3u; ++axis)
                vertex.normal[axis] = read_field<NormalType, true>(at + axis * normal_size) * normal_scale;
        }
        if constexpr (PositionType != 0u) {
            const std::uint8_t *at = base + layout.position_offset;
            for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                float value = read_field<PositionType, true>(at + axis * position_size);
                if (PositionType == 2u && axis == 2u && layout.through)
                    value = static_cast<float>(read_raw<std::uint16_t>(at + axis * position_size));
                vertex.position[axis] = value * position_scale;
            }
        }
        if constexpr (WeightType != 0u) {
            if (skinned) {
                const std::uint8_t *at = base + layout.weight_offset;
                std::array<float, 3> position{};
                std::array<float, 3> normal{};
                for (std::uint32_t bone = 0; bone < bones; ++bone) {
                    const float weight = read_field<WeightType, false>(at + bone * weight_size) * weight_scale;
                    if (weight == 0.0f) continue;
                    const float *m = bone_matrices + bone * 12u;
                    for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                        position[axis] += weight * (vertex.position[0] * m[axis] + vertex.position[1] * m[3u + axis] +
                                                    vertex.position[2] * m[6u + axis] + m[9u + axis]);
                        normal[axis] += weight * (vertex.normal[0] * m[axis] + vertex.normal[1] * m[3u + axis] +
                                                  vertex.normal[2] * m[6u + axis]);
                    }
                }
                vertex.position[0] = position[0];
                vertex.position[1] = position[1];
                vertex.position[2] = position[2];
                vertex.normal = normal;
            }
        }
        out[i] = vertex;
    }
}

using DecodeRun = void (*)(const std::uint8_t *, std::uint32_t, const VertexLayout &, Vertex *, const float *);

template <std::uint32_t WeightType, std::uint32_t NormalType>
constexpr std::array<DecodeRun, 4> runs_for_position() {
    return {nullptr, &decode_run<WeightType, NormalType, 1u>, &decode_run<WeightType, NormalType, 2u>,
            &decode_run<WeightType, NormalType, 3u>};
}

template <std::uint32_t WeightType>
constexpr std::array<std::array<DecodeRun, 4>, 4> runs_for_normal() {
    return {runs_for_position<WeightType, 0u>(), runs_for_position<WeightType, 1u>(),
            runs_for_position<WeightType, 2u>(), runs_for_position<WeightType, 3u>()};
}

// By weight, normal and position format.
constexpr std::array<std::array<std::array<DecodeRun, 4>, 4>, 4> kDecodeRuns{
    runs_for_normal<0u>(), runs_for_normal<1u>(), runs_for_normal<2u>(), runs_for_normal<3u>()};

bool fast_decode_enabled() {
    static const bool disabled = portablekit::env("NO_FAST_DECODE") != nullptr;
    return !disabled && !perf::alternate_off(perf::NewPath::Decode);
}

} // namespace

VertexFormat vertex_format(std::uint32_t vertex_type) noexcept {
    // The same placement as decode_vertices below.
    static constexpr std::uint32_t kComponentSize[4] = {0u, 1u, 2u, 4u};
    static constexpr std::uint32_t kColorSize[8] = {0u, 0u, 0u, 0u, 2u, 2u, 2u, 4u};
    std::uint32_t offset = 0u;
    std::uint32_t biggest = 1u;
    const auto place = [&](std::uint32_t component, std::uint32_t components) {
        if (component == 0u) return kNoVertexField;
        offset = align_up(offset, component);
        biggest = std::max(biggest, component);
        const std::uint32_t at = offset;
        offset += component * components;
        return at;
    };
    VertexFormat format{};
    format.weight_offset = place(kComponentSize[(vertex_type >> 9u) & 3u], ((vertex_type >> 14u) & 7u) + 1u);
    format.texcoord_offset = place(kComponentSize[vertex_type & 3u], 2u);
    format.color_offset = place(kColorSize[(vertex_type >> 2u) & 7u], 1u);
    format.normal_offset = place(kComponentSize[(vertex_type >> 5u) & 3u], 3u);
    format.position_offset = place(kComponentSize[(vertex_type >> 7u) & 3u], 3u);
    format.stride = align_up(offset, biggest);
    return format;
}

std::uint32_t decode_vertices(const GuestMemory &memory, std::uint32_t address, std::uint32_t vertex_type,
                              std::uint32_t count, std::vector<Vertex> &out, const float *bone_matrices) {
    // Field order is weights, texcoords, color, normal, position; every field is aligned to its component
    // size and the vertex to the largest of them.
    const std::uint32_t texcoord_type = vertex_type & 3u;
    const std::uint32_t color_type = (vertex_type >> 2u) & 7u;
    const std::uint32_t normal_type = (vertex_type >> 5u) & 3u;
    const std::uint32_t position_type = (vertex_type >> 7u) & 3u;
    const std::uint32_t weight_type = (vertex_type >> 9u) & 3u;
    const std::uint32_t weight_count = ((vertex_type >> 14u) & 7u) + 1u;
    const std::uint32_t morph_count = ((vertex_type >> 18u) & 7u) + 1u;
    const bool through = (vertex_type & (1u << 23u)) != 0u;

    static constexpr std::uint32_t kComponentSize[4] = {0u, 1u, 2u, 4u};
    static constexpr std::uint32_t kColorSize[8] = {0u, 0u, 0u, 0u, 2u, 2u, 2u, 4u};

    std::uint32_t offset = 0u;
    std::uint32_t biggest = 1u;
    const auto place = [&](std::uint32_t component, std::uint32_t components) {
        if (component == 0u) return std::uint32_t{0xFFFFFFFFu};
        offset = align_up(offset, component);
        biggest = std::max(biggest, component);
        const std::uint32_t at = offset;
        offset += component * components;
        return at;
    };

    const std::uint32_t weight_offset = place(kComponentSize[weight_type], weight_count);
    const bool skinned = weight_type != 0u && bone_matrices != nullptr && !through;
    const std::uint32_t texcoord_offset = place(kComponentSize[texcoord_type], 2u);
    const std::uint32_t color_component = kColorSize[color_type];
    const std::uint32_t color_offset = place(color_component, 1u);
    const std::uint32_t normal_offset = place(kComponentSize[normal_type], 3u);
    const std::uint32_t position_offset = place(kComponentSize[position_type], 3u);
    const std::uint32_t stride = align_up(offset, biggest) * morph_count;
    if (stride == 0u) return 0u;

    // Resolve the whole vertex run once and read it directly; a run that is not contiguous in host memory
    // falls back to checked loads.
    const std::uint8_t *data =
        count != 0u ? memory.raw_pointer(address, static_cast<std::size_t>(count) * stride) : nullptr;
    static const bool check_decode = portablekit::env("CHECK_DECODE") != nullptr;
    const DecodeRun fast_run = data != nullptr && morph_count == 1u && position_type != 0u
                                   ? kDecodeRuns[weight_type][normal_type][position_type]
                                   : nullptr;
    if (fast_run != nullptr && (fast_decode_enabled() || check_decode)) {
        VertexLayout layout{};
        layout.texcoord_type = texcoord_type;
        layout.color_type = color_type;
        layout.weight_count = weight_count;
        layout.weight_offset = weight_offset;
        layout.texcoord_offset = texcoord_offset;
        layout.color_offset = color_offset;
        layout.normal_offset = normal_offset;
        layout.position_offset = position_offset;
        layout.stride = stride;
        layout.through = through;
        layout.skinned = skinned;
        out.resize(count);
        fast_run(data, count, layout, out.data(), bone_matrices);
        if (!check_decode) return stride;
    }
    // <prefix>_CHECK_DECODE: the fast run's vertices, compared below with the general loop's.
    static std::vector<Vertex> fast_copy;
    const bool compare = check_decode && fast_run != nullptr;
    if (compare) fast_copy = out;
    const auto load8 = [&](std::uint32_t at) -> std::uint8_t {
        return data != nullptr ? data[at - address] : memory.load8(at);
    };
    const auto load16 = [&](std::uint32_t at) -> std::uint16_t {
        if (data == nullptr) return memory.load16(at);
        std::uint16_t value{};
        std::memcpy(&value, data + (at - address), sizeof(value));
        return value;
    };
    const auto load32 = [&](std::uint32_t at) -> std::uint32_t {
        if (data == nullptr) return memory.load32(at);
        std::uint32_t value{};
        std::memcpy(&value, data + (at - address), sizeof(value));
        return value;
    };

    const auto read_unsigned = [&](std::uint32_t at, std::uint32_t type) -> float {
        switch (type) {
        case 1u: return static_cast<float>(load8(at));
        case 2u: return static_cast<float>(load16(at));
        case 3u: {
            const std::uint32_t bits = load32(at);
            float value{};
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        default: return 0.0f;
        }
    };

    const auto read_component = [&](std::uint32_t at, std::uint32_t type) -> float {
        switch (type) {
        case 1u: return static_cast<float>(static_cast<std::int8_t>(load8(at)));
        case 2u: return static_cast<float>(static_cast<std::int16_t>(load16(at)));
        case 3u: {
            const std::uint32_t bits = load32(at);
            float value{};
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        default: return 0.0f;
        }
    };

    out.clear();
    out.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t base = address + i * stride;
        Vertex vertex{};
        if (texcoord_offset != 0xFFFFFFFFu) {
            // Texture coordinates are unsigned; reading them signed wrapped the upper half of every 8- and
            // 16-bit UV range to negative values.
            const std::uint32_t component = kComponentSize[texcoord_type];
            const float scale = texcoord_type == 1u ? 1.0f / 128.0f
                                                    : (texcoord_type == 2u && !through ? 1.0f / 32768.0f : 1.0f);
            vertex.texcoord[0] = read_unsigned(base + texcoord_offset, texcoord_type) * scale;
            vertex.texcoord[1] = read_unsigned(base + texcoord_offset + component, texcoord_type) * scale;
        }
        if (color_offset != 0xFFFFFFFFu) {
            const std::uint32_t raw = color_component == 2u ? load16(base + color_offset)
                                                            : load32(base + color_offset);
            vertex.color = expand_color(raw, color_type);
        }
        if (normal_offset != 0xFFFFFFFFu) {
            const std::uint32_t component = kComponentSize[normal_type];
            const float scale = normal_type == 1u ? 1.0f / 128.0f
                                                  : (normal_type == 2u ? 1.0f / 32768.0f : 1.0f);
            for (std::uint32_t axis = 0; axis < 3u; ++axis)
                vertex.normal[axis] = read_component(base + normal_offset + axis * component, normal_type) * scale;
        }
        if (position_offset != 0xFFFFFFFFu) {
            const std::uint32_t component = kComponentSize[position_type];
            // Screen-space vertices keep their integer units; transformed ones are normalized by their
            // component size.
            const float scale = through ? 1.0f
                                        : (position_type == 1u ? 1.0f / 128.0f
                                                               : (position_type == 2u ? 1.0f / 32768.0f : 1.0f));
            for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                float value = read_component(base + position_offset + axis * component, position_type);
                // Through-mode Z is unsigned in the 16-bit case.
                if (through && axis == 2u && position_type == 2u)
                    value = static_cast<float>(load16(base + position_offset + axis * component));
                vertex.position[axis] = value * scale;
            }
        }
        if (skinned) {
            // A skinned vertex is stored in its bones' space: the GE blends it by its weights through the
            // bone matrices, and the result is what the world matrix then sees.
            const std::uint32_t component = kComponentSize[weight_type];
            const float weight_scale = weight_type == 1u ? 1.0f / 128.0f
                                                         : (weight_type == 2u ? 1.0f / 32768.0f : 1.0f);
            std::array<float, 3> position{};
            std::array<float, 3> normal{};
            for (std::uint32_t bone = 0; bone < weight_count && bone < 8u; ++bone) {
                const float weight =
                    read_unsigned(base + weight_offset + bone * component, weight_type) * weight_scale;
                if (weight == 0.0f) continue;
                // PSP 3x4 matrices are three basis rows plus a translation row, used as a row vector: p' = p
                // * M.
                const float *m = bone_matrices + bone * 12u;
                for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                    position[axis] += weight * (vertex.position[0] * m[axis] + vertex.position[1] * m[3u + axis] +
                                                vertex.position[2] * m[6u + axis] + m[9u + axis]);
                    normal[axis] += weight * (vertex.normal[0] * m[axis] + vertex.normal[1] * m[3u + axis] +
                                              vertex.normal[2] * m[6u + axis]);
                }
            }
            vertex.position[0] = position[0];
            vertex.position[1] = position[1];
            vertex.position[2] = position[2];
            vertex.normal = normal;
        }
        out.push_back(vertex);
    }
    if (compare) {
        static std::uint64_t checked = 0u;
        static std::uint64_t differed = 0u;
        ++checked;
        if (fast_copy.size() != out.size() ||
            std::memcmp(fast_copy.data(), out.data(), out.size() * sizeof(Vertex)) != 0) {
            if (++differed <= 20u)
                std::cout << "[decode-check] vertex type 0x" << std::hex << vertex_type << std::dec << " differs over "
                          << out.size() << " vertices\n";
        }
        if (checked % 100000u == 0u)
            std::cout << "[decode-check] " << checked << " runs compared, " << differed << " differed" << std::endl;
    }
    return stride;
}

namespace {
// Diagnostics: how often each command moved program_version.
std::array<std::atomic<std::uint32_t>, 256> g_program_changes{};
// Draws, and draws made with the previous draw's program_version.
std::atomic<std::uint32_t> g_draws_seen{0u}, g_draws_same_program{0u};
} // namespace

std::string program_change_report(unsigned top) {
    std::vector<std::pair<std::uint32_t, unsigned>> counts;
    std::uint64_t total = 0u;
    for (unsigned c = 0; c < 256u; ++c)
        if (const std::uint32_t n = g_program_changes[c].exchange(0u, std::memory_order_relaxed); n != 0u) {
            counts.emplace_back(n, c);
            total += n;
        }
    std::sort(counts.begin(), counts.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    const std::uint32_t draws = g_draws_seen.exchange(0u, std::memory_order_relaxed);
    const std::uint32_t same = g_draws_same_program.exchange(0u, std::memory_order_relaxed);
    std::string out = std::to_string(same) + " of " + std::to_string(draws) + " draws with the previous draw's state; " +
                      std::to_string(total) + " changes";
    char one[32];
    for (std::size_t i = 0; i < counts.size() && i < top; ++i) {
        std::snprintf(one, sizeof one, "%s0x%02X %u", i == 0 ? " (" : ", ", counts[i].second,
                      static_cast<unsigned>(counts[i].first));
        out += one;
    }
    if (!counts.empty()) out += ")";
    return out;
}

void GeState::handle_command(const GuestMemory &memory, std::uint32_t command, std::uint32_t data) {
    const bool same = registers_[command] == data;
    registers_[command] = data;
    switch (command) {
    case kNop: case kVertexAddress: case kIndexAddress: case kBase: case kOffsetAddress:
    case kBoneMatrixNumber: case kBoneMatrixData:
        break;
    default: {
        // The state version moves when the state does: a register written again with the value it holds
        // changes nothing a draw is made with.
        const bool acts = command == kTransferStart || command == kLoadClut || command == kTextureFlush;
        const bool matrix = command >= kWorldMatrixNumber && command <= kTexGenMatrixData;
        if (!version_by_change_ || (!matrix && (!same || acts))) ++state_version_;
        if (matrix) break;
        // Uniforms of the vertex program do not choose the programs or the texture.
        if (command >= kViewportXScale && command <= kOffsetY) break;
        if (command >= kMaterialEmissive && command <= kLightColorEnd && command != kLightMode &&
            !(command >= kLightType0 && command < kLightPosition0))
            break;
        // These act when written, whatever they hold.
        static const bool strict = portablekit::env("STRICT_PROGRAM_VERSION") != nullptr;
        const bool acts_on_program = command == kTransferStart || (strict && (command == kLoadClut || command == kTextureFlush));
        if ((!same && command != kTextureFlush) || acts_on_program) {
            ++program_version_;
            g_program_changes[command & 0xFFu].fetch_add(1u, std::memory_order_relaxed);
        }
        break;
    }
    }
    // Which of 0x53..0x5C actually carries the colour the guest sets is worth reading off the game rather
    // than recalling: <prefix>_TRACE_MATERIAL reports every distinct value each of them is given.
    if (command >= 0x53u && command <= 0x5Cu)
    if (static const bool trace = portablekit::env("TRACE_MATERIAL") != nullptr; trace) {
        static std::map<std::uint32_t, std::map<std::uint32_t, std::uint64_t>> seen;
        auto &values = seen[command];
        if (++values[data] == 1u && values.size() <= 24u)
            std::cout << "[material] cmd=0x" << std::hex << command << " value=0x" << data << std::dec << "\n";
    }
    // <prefix>_TRACE_LIGHTING does the same for the registers around that run that lighting and fog may live
    // in: the enables after 0x17, 0x50..0x52, 0x5D..0x9A and 0xC8..0xD0.
    if ((command >= 0x18u && command <= 0x20u) || (command >= 0x50u && command <= 0x52u) ||
        (command >= 0x5Du && command <= 0x9Au) || (command >= 0xC8u && command <= 0xD0u))
    if (static const bool trace = portablekit::env("TRACE_LIGHTING") != nullptr; trace) {
        static std::map<std::uint32_t, std::map<std::uint32_t, std::uint64_t>> seen;
        auto &values = seen[command];
        if (++values[data] == 1u && values.size() <= 16u)
            std::cout << "[lighting] cmd=0x" << std::hex << command << " value=0x" << data << std::dec
                      << " float=" << decode_float24(data) << "\n";
    }
    switch (command) {
    // Addresses in a display list are relative: BASE supplies four high bits and OFFSET_ADDR is added on top
    // of them.
    case kVertexAddress: vertex_address_ = relative_address(data); break;
    case kIndexAddress: index_address_ = relative_address(data); break;
    case kBase: base_extended_ = (data & 0x000F0000u) << 8u; break;
    case kVertexType: vertex_type_ = data; break;
    case kOffsetAddress: offset_address_ = data << 8u; break;
    case kOrigin: break;  // handled in execute(), where the list pc is known

    case kCullFaceEnable: culling_enabled_ = (data & 1u) != 0u; break;
    case kCull: cull_clockwise_ = (data & 1u) != 0u; break;
    case kTextureMapEnable: texture_.enabled = (data & 1u) != 0u; break;
    case kLightingEnable: lighting_enabled_ = (data & 1u) != 0u; break;
    case kAlphaBlendEnable: blend_.enabled = (data & 1u) != 0u; break;
    case kAlphaTestEnable: alpha_test_.enabled = (data & 1u) != 0u; break;
    case kDepthTestEnable: depth_.test_enabled = (data & 1u) != 0u; break;
    case kStencilTestEnable: stencil_.test_enabled = (data & 1u) != 0u; break;
    case kStencilTest:
        stencil_.function = data & 7u;
        stencil_.reference = (data >> 8u) & 0xFFu;
        stencil_.mask = (data >> 16u) & 0xFFu;
        break;
    case kStencilOp:
        stencil_.fail = data & 7u;
        stencil_.depth_fail = (data >> 8u) & 7u;
        stencil_.pass = (data >> 16u) & 7u;
        break;
    case kDepthWriteDisable: depth_.write_enabled = (data & 1u) == 0u; break;
    case kDepthTest: depth_.function = data & 7u; break;
    case kMinZ: depth_.range_near = static_cast<std::uint16_t>(data); break;
    case kMaxZ: depth_.range_far = static_cast<std::uint16_t>(data); break;

    case kAlphaTest:
        alpha_test_.function = data & 7u;
        alpha_test_.reference = (data >> 8u) & 0xFFu;
        alpha_test_.mask = (data >> 16u) & 0xFFu;
        break;
    case kBlendMode:
        blend_.source_factor = data & 0xFu;
        blend_.destination_factor = (data >> 4u) & 0xFu;
        blend_.equation = (data >> 8u) & 0xFu;
        break;
    case kBlendFixedA: blend_.fixed_source = data; break;
    case kBlendFixedB: blend_.fixed_destination = data; break;

    case kFrameBufferPointer:
        target_.color_address = resolve_ge_address((target_.color_address & 0xFF000000u) | data);
        break;
    case kFrameBufferWidth:
        target_.color_stride = data & 0xFFFFu;
        target_.color_address =
            resolve_ge_address((target_.color_address & 0x00FFFFFFu) | ((data << 8u) & 0xFF000000u));
        break;
    case kDepthBufferPointer:
        target_.depth_address = resolve_ge_address((target_.depth_address & 0xFF000000u) | data);
        break;
    case kDepthBufferWidth:
        target_.depth_stride = data & 0xFFFFu;
        target_.depth_address =
            resolve_ge_address((target_.depth_address & 0x00FFFFFFu) | ((data << 8u) & 0xFF000000u));
        break;
    case kFrameBufferPixelFormat: target_.color_format = data & 3u; break;
    // Bits that draws leave alone in the frame buffer.
    case kPixelMaskColor: pixel_mask_color_ = data; break;
    case kPixelMaskAlpha: pixel_mask_alpha_ = data & 0xFFu; break;

    case kTextureAddress0: texture_.address = resolve_ge_address((texture_.address & 0xFF000000u) | data); break;
    case kTextureBufferWidth0:
        texture_.buffer_width = data & 0xFFFFu;
        texture_.address = resolve_ge_address((texture_.address & 0x00FFFFFFu) | ((data << 8u) & 0xFF000000u));
        break;
    case kTextureSize0:
        texture_.width = static_cast<std::uint16_t>(1u << (data & 0xFu));
        texture_.height = static_cast<std::uint16_t>(1u << ((data >> 8u) & 0xFu));
        break;
    case kTextureFormat: texture_.format = static_cast<TextureFormat>(data & 0xFu); break;
    case kTextureMode: texture_.swizzled = (data & 1u) != 0u; break;
    case kClutAddress: texture_.clut_address = resolve_ge_address((texture_.clut_address & 0xFF000000u) | data); break;
    case kClutAddressUpper:
        texture_.clut_address = resolve_ge_address((texture_.clut_address & 0x00FFFFFFu) | ((data << 8u) & 0xFF000000u));
        break;
    case kClutFormat:
        texture_.clut_format_word = (command << 24u) | data;
        texture_.clut_format = data & 3u;
        texture_.clut_shift = (data >> 2u) & 0x1Fu;
        texture_.clut_mask = (data >> 8u) & 0xFFu;
        texture_.clut_offset = (data >> 16u) & 0x1Fu;
        break;
    case kTextureFilter:
        texture_.min_filter = data & 7u;
        texture_.mag_filter = (data >> 8u) & 1u;
        break;
    case kTextureWrap:
        texture_.wrap_s = data & 1u;
        texture_.wrap_t = (data >> 8u) & 1u;
        break;
    case kTextureFunction:
        texture_.function = data & 7u;
        texture_.alpha_from_texture = ((data >> 8u) & 1u) != 0u;
        texture_.color_double = ((data >> 16u) & 1u) != 0u;
        break;
    case kTexScaleU: texture_.scale_u = decode_float24(data); break;
    case kTexScaleV: texture_.scale_v = decode_float24(data); break;
    case kTexOffsetU: texture_.offset_u = decode_float24(data); break;
    case kTexOffsetV: texture_.offset_v = decode_float24(data); break;

    case kViewportXScale: viewport_.x_scale = decode_float24(data); break;
    case kViewportYScale: viewport_.y_scale = decode_float24(data); break;
    case kViewportZScale: viewport_.z_scale = decode_float24(data); break;
    case kViewportXCenter: viewport_.x_offset = decode_float24(data); break;
    case kViewportYCenter: viewport_.y_offset = decode_float24(data); break;
    case kViewportZCenter: viewport_.z_offset = decode_float24(data); break;
    case kScissor1:
        viewport_.scissor_x1 = data & 0x3FFu;
        viewport_.scissor_y1 = (data >> 10u) & 0x3FFu;
        break;
    case kScissor2:
        viewport_.scissor_x2 = data & 0x3FFu;
        viewport_.scissor_y2 = (data >> 10u) & 0x3FFu;
        break;
    // The offset is an unsigned 16-bit value with 4 fractional bits; the bits above it are not part of it.
    case kOffsetX: viewport_.offset_x = static_cast<float>(data & 0xFFFFu) / 16.0f; break;
    case kOffsetY: viewport_.offset_y = static_cast<float>(data & 0xFFFFu) / 16.0f; break;

    // The material registers; each write moves material_version_.
    case kMaterialAmbient:
        material_color_ = (material_color_ & 0xFF000000u) | (data & 0x00FFFFFFu);
        if (!same || !version_by_change_) ++material_version_;
        break;
    case kMaterialAlpha:
        material_color_ = (material_color_ & 0x00FFFFFFu) | ((data & 0xFFu) << 24u);
        if (!same || !version_by_change_) ++material_version_;
        break;
    case kReverseNormal: lighting_.reverse_normals = (data & 1u) != 0u; if (!same || !version_by_change_) ++material_version_; break;
    case kMaterialUpdate: lighting_.material_update = data & 7u; if (!same || !version_by_change_) ++material_version_; break;
    case kMaterialEmissive: lighting_.material_emissive = data & 0x00FFFFFFu; if (!same || !version_by_change_) ++material_version_; break;
    case kMaterialDiffuse: lighting_.material_diffuse = data & 0x00FFFFFFu; if (!same || !version_by_change_) ++material_version_; break;
    case kMaterialSpecular: lighting_.material_specular = data & 0x00FFFFFFu; if (!same || !version_by_change_) ++material_version_; break;
    case kMaterialSpecularPower: lighting_.specular_power = decode_float24(data); if (!same || !version_by_change_) ++material_version_; break;
    case kLightMode: lighting_.mode = data & 1u; if (!same || !version_by_change_) ++material_version_; break;

    // The lighting environment: global ambient, lights and fog parameters; each write moves
    // environment_version_.
    case kAmbientColor: lighting_.ambient_color = data & 0x00FFFFFFu; if (!same || !version_by_change_) ++environment_version_; break;
    case kAmbientAlpha: lighting_.ambient_alpha = data & 0xFFu; if (!same || !version_by_change_) ++environment_version_; break;
    case kLightEnable0:
    case kLightEnable0 + 1:
    case kLightEnable0 + 2:
    case kLightEnable0 + 3:
        lighting_.lights[command - kLightEnable0].enabled = (data & 1u) != 0u;
        if (!same || !version_by_change_) ++environment_version_;
        break;

    case kFogEnable: fog_.enabled = (data & 1u) != 0u; break;
    case kFogEnd: fog_.end = decode_float24(data); if (!same || !version_by_change_) ++environment_version_; break;
    case kFogScale: fog_.scale = decode_float24(data); if (!same || !version_by_change_) ++environment_version_; break;
    case kFogColor: fog_.color = data & 0x00FFFFFFu; if (!same || !version_by_change_) ++environment_version_; break;

    case kWorldMatrixNumber: world_write_index_ = data & 0xFu; break;
    case kViewMatrixNumber: view_write_index_ = data & 0xFu; break;
    case kProjMatrixNumber: projection_write_index_ = data & 0xFu; break;
    case kTexGenMatrixNumber: texture_write_index_ = data & 0xFu; break;
    case kBoneMatrixNumber: bone_write_index_ = data & 0x7Fu; break;

    case kWorldMatrixData:
    case kViewMatrixData:
    case kTexGenMatrixData:
    case kProjMatrixData:
    case kBoneMatrixData: {
        // 3x4 matrices arrive as 12 values, three basis rows then a translation row; the projection matrix
        // has all 16.
        const float value = decode_float24(data);
        const auto store_3x4 = [&](std::array<float, 16> &matrix, std::uint32_t &index) {
            if (index < 12u && store_matrix_word(matrix, (index / 3u) * 4u + (index % 3u), value) && version_by_change_)
                ++state_version_;
            ++index;
        };
        if (command == kProjMatrixData) {
            if (projection_write_index_ < 16u && store_float(projection_[projection_write_index_], value) &&
                version_by_change_)
                ++state_version_;
            ++projection_write_index_;
        } else if (command == kWorldMatrixData) {
            store_3x4(world_, world_write_index_);
        } else if (command == kViewMatrixData) {
            store_3x4(view_, view_write_index_);
        } else if (command == kTexGenMatrixData) {
            store_3x4(texture_matrix_, texture_write_index_);
        } else {
            if (bone_write_index_ < bone_matrices_.size()) bone_matrices_[bone_write_index_] = value;
            ++bone_write_index_;
        }
        break;
    }

    case kLightType0:
    case kLightType0 + 1:
    case kLightType0 + 2:
    case kLightType0 + 3: {
        LightState &light = lighting_.lights[command - kLightType0];
        light.kind = data & 3u;
        light.type = (data >> 8u) & 3u;
        if (!same || !version_by_change_) ++environment_version_;
        break;
    }

    case kClearMode:
        // Bit 0 enables clear mode; bits 8..10 select which buffers it writes.
        clear_mode_ = (data & 1u) != 0u;
        clear_flags_ = (data >> 8u) & 7u;
        break;

    case kTransferSourceAddress:
    case kTransferSourceWidth:
    case kTransferDestinationAddress:
    case kTransferDestinationWidth:
    case kTransferSourcePosition:
    case kTransferDestinationPosition:
    case kTransferSize:
        break;  // read from registers_ when the transfer starts
    case kTransferStart: {
        BlockTransfer transfer{};
        const auto address = [&](std::uint32_t low, std::uint32_t width) {
            return resolve_ge_address(((registers_[width] << 8u) & 0xFF000000u) | (registers_[low] & 0x00FFFFFFu));
        };
        transfer.source = address(kTransferSourceAddress, kTransferSourceWidth);
        transfer.source_stride = registers_[kTransferSourceWidth] & 0xFFFFu;
        transfer.destination = address(kTransferDestinationAddress, kTransferDestinationWidth);
        transfer.destination_stride = registers_[kTransferDestinationWidth] & 0xFFFFu;
        transfer.source_x = registers_[kTransferSourcePosition] & 0x3FFu;
        transfer.source_y = (registers_[kTransferSourcePosition] >> 10u) & 0x3FFu;
        transfer.destination_x = registers_[kTransferDestinationPosition] & 0x3FFu;
        transfer.destination_y = (registers_[kTransferDestinationPosition] >> 10u) & 0x3FFu;
        transfer.width = (registers_[kTransferSize] & 0x3FFu) + 1u;
        transfer.height = ((registers_[kTransferSize] >> 10u) & 0x3FFu) + 1u;
        transfer.bytes_per_pixel = (data & 1u) != 0u ? 4u : 2u;
        static const bool trace = portablekit::env("TRACE_FB_TEXTURES") != nullptr;
        if (trace)
            std::cout << "[fbtex] block transfer 0x" << std::hex << transfer.source << std::dec << " ("
                      << transfer.source_x << "," << transfer.source_y << " row " << transfer.source_stride
                      << ") -> 0x" << std::hex << transfer.destination << std::dec << " (" << transfer.destination_x
                      << "," << transfer.destination_y << " row " << transfer.destination_stride << ") "
                      << transfer.width << "x" << transfer.height << " x" << transfer.bytes_per_pixel << " bytes\n";
        census::note_transfer(transfer, registers_);
        if (transfer_sink_) transfer_sink_(transfer);
        break;
    }

    case kLoadClut: {
        // Blocks of 32 bytes.
        const std::uint32_t blocks = (data & 0x7Fu) == 0x40u ? 0x40u : (data & 0x3Fu);
        if (blocks != 0u) {
            texture_.clut_load_bytes = blocks * 32u;
            texture_.clut_max_bytes = std::max(texture_.clut_max_bytes, texture_.clut_load_bytes);
        }
        break;
    }

    case kNop:
        if ((data >> 16u) == kMarkerTag && marker_sink_) marker_sink_(data & 0xFFFFu);
        break;
    case kTextureFlush:
        break;

    // Texture coordinate generation: read from the registers with the rest of a draw's state.
    case 0xC0:
    case 0xC1:
        break;

    default:
        // The per-light runs: three floats per light for positions, directions and attenuations, one float
        // for the spot exponent and cutoff, and three colours per light.
        if (command >= kLightPosition0 && command < kLightDirection0) {
            const std::uint32_t at = command - kLightPosition0;
            lighting_.lights[at / 3u].position[at % 3u] = decode_float24(data);
        } else if (command >= kLightDirection0 && command < kLightAttenuation0) {
            const std::uint32_t at = command - kLightDirection0;
            lighting_.lights[at / 3u].direction[at % 3u] = decode_float24(data);
        } else if (command >= kLightAttenuation0 && command < kSpotExponent0) {
            const std::uint32_t at = command - kLightAttenuation0;
            lighting_.lights[at / 3u].attenuation[at % 3u] = decode_float24(data);
        } else if (command >= kSpotExponent0 && command < kSpotCutoff0) {
            lighting_.lights[command - kSpotExponent0].spot_exponent = decode_float24(data);
        } else if (command >= kSpotCutoff0 && command < kLightColor0) {
            lighting_.lights[command - kSpotCutoff0].spot_cutoff = decode_float24(data);
        } else if (command >= kLightColor0 && command <= kLightColorEnd) {
            const std::uint32_t at = command - kLightColor0;
            LightState &light = lighting_.lights[at / 3u];
            std::uint32_t &color = at % 3u == 0u ? light.ambient : at % 3u == 1u ? light.diffuse : light.specular;
            color = data & 0x00FFFFFFu;
        } else {
            ++unhandled_commands_;
            trace_unhandled(command, data);
            break;
        }
        if (!same || !version_by_change_) ++environment_version_;
        break;
    }
}

namespace {

struct VramCopy {
    std::uint32_t destination{};
    std::uint32_t source{};
    std::uint32_t size{};
};
std::vector<VramCopy> &vram_copies() {
    static std::vector<VramCopy> copies;
    return copies;
}

} // namespace

void note_vram_copy(std::uint32_t destination, std::uint32_t source, std::uint32_t size) {
    census::note_vram_copy(destination, source, size);
    std::vector<VramCopy> &copies = vram_copies();
    copies.erase(std::remove_if(copies.begin(), copies.end(),
                                [&](const VramCopy &copy) { return copy.destination == destination; }),
                 copies.end());
    if (copies.size() >= 64u) copies.erase(copies.begin());
    copies.push_back({destination & 0x1FFFFFFFu, source & 0x1FFFFFFFu, size});
}

bool find_vram_copy(std::uint32_t address, std::uint32_t &source, std::uint32_t &destination) {
    address &= 0x1FFFFFFFu;
    const std::vector<VramCopy> &copies = vram_copies();
    for (auto it = copies.rbegin(); it != copies.rend(); ++it) {
        if (address >= it->destination && address - it->destination < it->size) {
            source = it->source;
            destination = it->destination;
            return true;
        }
    }
    return false;
}

// <prefix>_TRACE_FB_TEXTURES also lists the commands the GE state ignores, with the first few values of each,
// so copies the renderer never sees show up next to the textures that read their result.
namespace {
struct IgnoredCommand {
    std::uint64_t count{};
    std::uint32_t first_value{};
};
std::map<std::uint32_t, IgnoredCommand> &ignored_commands() {
    static std::map<std::uint32_t, IgnoredCommand> commands;
    return commands;
}
} // namespace

void GeState::trace_unhandled(std::uint32_t command, std::uint32_t data) {
    census::note_unhandled(command, data);
    IgnoredCommand &entry = ignored_commands()[command];
    if (entry.count == 0u) entry.first_value = data;
    ++entry.count;
    static const bool trace = portablekit::env("TRACE_FB_TEXTURES") != nullptr;
    if (!trace || entry.count > 4u) return;
    std::cout << "[fbtex] unhandled GE command 0x" << std::hex << command << " data=0x" << data << std::dec << "\n";
}

void GeState::report_ignored_commands() {
    if (ignored_commands().empty()) return;
    std::cout << "GE commands ignored: " << ignored_commands().size() << " distinct\n";
    for (const auto &[command, entry] : ignored_commands())
        std::cout << "  0x" << std::hex << command << std::dec << " x" << entry.count << " first=0x" << std::hex
                  << entry.first_value << std::dec << "\n";
}

void GeState::fill_draw_state(DrawCall &call) const {
    call.through = (vertex_type_ & (1u << 23u)) != 0u;
    call.texture = texture_;
    call.target = target_;
    call.blend = blend_;
    call.depth = depth_;
    call.alpha_test = alpha_test_;
    call.stencil = stencil_;
    call.viewport = viewport_;
    call.culling_enabled = culling_enabled_;
    call.cull_clockwise = cull_clockwise_;
    call.clear_mode = clear_mode_;
    call.clear_flags = clear_flags_;
    call.pixel_mask_color = pixel_mask_color_;
    call.pixel_mask_alpha = pixel_mask_alpha_;
    call.vertex_type = vertex_type_;
    call.vertex_address = vertex_address_;
    call.material_color = material_color_;
    call.lighting_enabled = lighting_enabled_;
    call.has_vertex_color = ((vertex_type_ >> 2u) & 7u) != 0u;
    call.lighting = lighting_;
    call.fog = fog_;
    call.environment_version = environment_version_;
    call.material_version = material_version_;
    call.world = world_;
    call.view = view_;
    call.projection = projection_;
    call.texture_matrix = texture_matrix_;
    call.texture_map = registers_[0xC0] & 0xFFFFFFu;
    call.texture_env_lights = registers_[0xC1] & 0xFFFFFFu;
    call.state_version = state_version_;
    call.program_version = program_version_;
    g_draws_seen.fetch_add(1u, std::memory_order_relaxed);
    if (program_version_ == last_draw_program_version_)
        g_draws_same_program.fetch_add(1u, std::memory_order_relaxed);
    last_draw_program_version_ = program_version_;
}

// The display-list compiler's shadow run.
namespace {
std::atomic<bool> g_shadow_on{true};  // (on: checking that replays of called lists are exact)
struct ShadowCounts {
    std::atomic<std::uint64_t> calls{}, with_record{}, replayed_exactly{}, mismatched_calls{}, mismatched_draws{},
        draws_checked{}, not_compilable{};
    std::atomic<std::uint64_t> blocked_by[256]{};
    std::atomic<std::uint64_t> by_field[ShadowCensus::kFields]{};
};
ShadowCounts g_shadow;
struct ShadowRecord {
    std::vector<std::uint32_t> structure;
    std::vector<std::vector<std::pair<std::uint32_t, unsigned char>>> patches;  // draws, then the return
    std::vector<std::array<std::uint32_t, 4>> draw_fields;  // (addresses relative: list_leave)
    std::vector<std::uint32_t> draw_how;
};
std::unordered_map<std::uint32_t, ShadowRecord> g_shadow_records;  // (the list reader's alone)
std::uint32_t g_shadow_sample = 1009u;  // one call in this many checked (a prime)
std::uint32_t g_shadow_turn = 0u;
// Each command's bytes of the draw state.
std::array<std::vector<std::uint32_t>, 256> g_command_bytes;
bool g_command_bytes_built = false;

// A command a replay cannot stand for: control, memory actions, curved surfaces, the origin.
bool shadow_blocks(std::uint32_t command) {
    switch (command) {
    case kBezier: case kSpline: case kBoundingBox: case kJump: case 0x09u: case kCall: case kEnd: case kSignal:
    case kFinish: case kOrigin: case kTransferStart:
        return true;
    default:
        return false;
    }
}

std::vector<std::pair<std::uint32_t, unsigned char>> shadow_patch(const std::array<std::uint64_t, 4> &seen,
                                                                   const std::vector<unsigned char> &state) {
    std::vector<unsigned char> mark(state.size(), 0u);
    std::vector<std::pair<std::uint32_t, unsigned char>> patch;
    for (std::uint32_t c = 0; c < 256u; ++c) {
        if (((seen[c >> 6u] >> (c & 63u)) & 1u) == 0u) continue;
        for (const std::uint32_t at : g_command_bytes[c])
            if (at < state.size() && mark[at] == 0u) {
                mark[at] = 1u;
                patch.emplace_back(at, state[at]);
            }
    }
    return patch;
}

bool shadow_replays(const std::vector<unsigned char> &entry,
                    const std::vector<std::pair<std::uint32_t, unsigned char>> &patch,
                    const std::vector<unsigned char> &decoded) {
    if (entry.size() != decoded.size()) return false;
    std::vector<unsigned char> replay = entry;
    for (const auto &[at, value] : patch) replay[at] = value;
    if (replay == decoded) return true;
    const std::vector<ShadowField> &fields = shadow_fields();
    for (std::size_t k = 0; k < fields.size() && k + 1u < static_cast<std::size_t>(ShadowCensus::kFields); ++k) {
        const ShadowField &field = fields[k];
        if (std::memcmp(replay.data() + field.at, decoded.data() + field.at, field.size) != 0)
            g_shadow.by_field[k].fetch_add(1u, std::memory_order_relaxed);
    }
    return false;
}
} // namespace

namespace {
#if defined(__vita__)
std::atomic<bool> g_merge_on{true};
#else
std::atomic<bool> g_merge_on{false};
#endif
std::atomic<std::uint64_t> g_merge_in{0u}, g_merge_out{0u};
} // namespace
void set_merge_draws(bool on) { g_merge_on.store(on, std::memory_order_relaxed); }
namespace {
std::atomic<std::uint64_t> g_reader_words{0u};
std::atomic<std::uint64_t> g_reader_matrix_words{0u}, g_reader_matrix_blocks{0u};
} // namespace
std::uint64_t reader_words_take() { return g_reader_words.exchange(0u, std::memory_order_relaxed); }
MatrixReads reader_matrix_take() {
    return {g_reader_matrix_words.exchange(0u, std::memory_order_relaxed),
            g_reader_matrix_blocks.exchange(0u, std::memory_order_relaxed)};
}
bool merge_draws_on() { return g_merge_on.load(std::memory_order_relaxed); }
MergeCounts merge_counts_take() {
    return {g_merge_in.exchange(0u, std::memory_order_relaxed), g_merge_out.exchange(0u, std::memory_order_relaxed)};
}

void GeState::flush_pending() {
    if (!pending_active_) return;
    pending_active_ = false;
    g_merge_out.fetch_add(1u, std::memory_order_relaxed);
    if (draw_sink_) draw_sink_(pending_);
}

// A draw on its way to the sink: merged into the one waiting when it can be, else after it.
void GeState::merge_sink(DrawCall &call, std::uint32_t index_type) {
    const bool mergeable = merge_now_ && !list_frames_.empty() && call.raw_vertices != nullptr &&
                           call.vertices.empty() && call.indices.empty() && index_type == 0u && call.raw_count >= 3u &&
                           (call.primitive == PrimitiveType::Triangles || call.primitive == PrimitiveType::TriangleStrip);
    if (mergeable) g_merge_in.fetch_add(1u, std::memory_order_relaxed);
    if (mergeable && pending_active_ && pending_depth_ == list_frames_.size() &&
        pending_.state_version == call.state_version && pending_.vertex_type == call.vertex_type &&
        pending_.raw_stride == call.raw_stride && pending_end_ == call.raw_vertices &&
        pending_.raw_count + call.raw_count <= 65535u &&
        static_cast<std::size_t>(pending_.raw_count + call.raw_count) * call.raw_stride <= kMergedRunMaxBytes) {
        const auto list = [&](PrimitiveType primitive, std::uint32_t count, std::uint32_t base) {
            const std::size_t at = pending_.indices.size();
            pending_.indices.resize(at + static_cast<std::size_t>(count) * 3u);
            const std::uint32_t listed = triangle_list_fast(primitive, nullptr, count, base, pending_.indices.data() + at);
            pending_.indices.resize(at + listed);
        };
        if (!pending_listed_) {
            list(pending_.primitive, pending_.raw_count, 0u);
            pending_.primitive = PrimitiveType::Triangles;
            pending_listed_ = true;
        }
        list(call.primitive, call.raw_count, pending_.raw_count);
        pending_.raw_count += call.raw_count;
        pending_.primitive_count = static_cast<std::uint32_t>(pending_.indices.size());
        pending_end_ = call.raw_vertices + static_cast<std::size_t>(call.raw_count) * call.raw_stride;
        return;
    }
    flush_pending();
    if (mergeable) {
        pending_ = call;
        pending_active_ = true;
        pending_listed_ = false;
        pending_depth_ = list_frames_.size();
        pending_end_ = call.raw_vertices + static_cast<std::size_t>(call.raw_count) * call.raw_stride;
        return;
    }
    if (draw_sink_) draw_sink_(call);
}

void set_compiler_shadow(bool on) { g_shadow_on.store(on, std::memory_order_relaxed); }
bool compiler_shadow_on() { return g_shadow_on.load(std::memory_order_relaxed); }
void set_compiler_shadow_sample(std::uint32_t one_in) { g_shadow_sample = one_in == 0u ? 1u : one_in; }
ShadowCensus compiler_shadow_take() {
    ShadowCensus c;
    c.calls = g_shadow.calls.exchange(0u, std::memory_order_relaxed);
    c.with_record = g_shadow.with_record.exchange(0u, std::memory_order_relaxed);
    c.replayed_exactly = g_shadow.replayed_exactly.exchange(0u, std::memory_order_relaxed);
    c.mismatched_calls = g_shadow.mismatched_calls.exchange(0u, std::memory_order_relaxed);
    c.mismatched_draws = g_shadow.mismatched_draws.exchange(0u, std::memory_order_relaxed);
    c.draws_checked = g_shadow.draws_checked.exchange(0u, std::memory_order_relaxed);
    c.not_compilable = g_shadow.not_compilable.exchange(0u, std::memory_order_relaxed);
    for (int k = 0; k < 256; ++k) c.blocked_by[k] = g_shadow.blocked_by[k].exchange(0u, std::memory_order_relaxed);
    for (int k = 0; k < ShadowCensus::kFields; ++k)
        c.by_field[k] = g_shadow.by_field[k].exchange(0u, std::memory_order_relaxed);
    return c;
}

std::vector<unsigned char> GeState::shadow_state_bytes() const {
    DrawCall call{};
    fill_draw_state(call);
    const auto *base = reinterpret_cast<const unsigned char *>(&call);
    const std::size_t at0 = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.through) - base);
    std::vector<unsigned char> bytes(base + at0, base + sizeof(DrawCall));
    const auto zero = [&](const auto &field) {
        const std::size_t at = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&field) - base) - at0;
        std::memset(bytes.data() + at, 0, sizeof field);
    };
    zero(call.vertex_address);
    zero(call.index_address);
    zero(call.primitive_count);
    zero(call.raw_vertices);
    zero(call.raw_count);
    zero(call.raw_stride);
    zero(call.bone_matrices);
    zero(call.state_version);
    zero(call.program_version);
    zero(call.environment_version);
    zero(call.material_version);
    return bytes;
}

// Each command's bytes of the draw state, probed: on a fresh state, and again on one with texturing, lighting
// and its four lights, fog, blending and the tests enabled, each command is given sixteen values in turn and
// every byte that moves is its.
void GeState::build_command_bytes(const GuestMemory &memory) {
    std::array<std::vector<unsigned char>, 256> marks;
    const std::uint32_t values[8] = {0x000000u, 0xFFFFFFu, 0x5A5A5Au, 0xA5A5A5u,
                                     0x0F0F0Fu, 0xF0F0F0u, 0x123456u, 0x654321u};
    for (int start = 0; start < 2; ++start) {
        for (std::uint32_t c = 0; c < 256u; ++c) {
            if (shadow_blocks(c) || c == kPrimitive || c == kCall || c == kReturn) continue;
            GeState probe;
            if (start == 1) {
                for (const std::uint32_t on : {0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x1Eu, 0x1Fu, 0x21u, 0x22u, 0x23u,
                                               0x24u})
                    probe.handle_command(memory, on, 1u);
            }
            std::vector<unsigned char> before = probe.shadow_state_bytes();
            std::vector<unsigned char> &mark = marks[c];
            if (mark.empty()) mark.assign(before.size(), 0u);
            for (int k = 0; k < 16; ++k) {
                probe.handle_command(memory, c, (values[k & 7] ^ static_cast<std::uint32_t>(k) * 0x010101u) & 0xFFFFFFu);
                const std::vector<unsigned char> after = probe.shadow_state_bytes();
                for (std::size_t i = 0; i < after.size(); ++i)
                    if (after[i] != before[i]) mark[i] = 1u;
                before = after;
            }
        }
    }
    for (std::uint32_t c = 0; c < 256u; ++c) {
        g_command_bytes[c].clear();
        for (std::size_t i = 0; i < marks[c].size(); ++i)
            if (marks[c][i] != 0u) g_command_bytes[c].push_back(static_cast<std::uint32_t>(i));
    }
    g_command_bytes_built = true;
}

// The draw state's fields, by name, where they lie in shadow_state_bytes, for the shadow run's account of
// what mismatches.
const std::vector<ShadowField> &shadow_fields() {
    static const std::vector<ShadowField> fields = [] {
        const DrawCall c{};
        const auto *base = reinterpret_cast<const unsigned char *>(&c);
        const std::size_t at0 = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&c.through) - base);
        std::vector<ShadowField> f;
        const auto add = [&](const char *name, const auto &field) {
            f.push_back({name,
                         static_cast<std::uint32_t>(reinterpret_cast<const unsigned char *>(&field) - base - at0),
                         static_cast<std::uint32_t>(sizeof field)});
        };
        add("through", c.through); add("texture", c.texture); add("target", c.target); add("blend", c.blend);
        add("depth", c.depth); add("alpha test", c.alpha_test); add("stencil", c.stencil);
        add("viewport", c.viewport); add("culling", c.culling_enabled); add("cull direction", c.cull_clockwise);
        add("clear mode", c.clear_mode); add("clear flags", c.clear_flags); add("colour mask", c.pixel_mask_color);
        add("alpha mask", c.pixel_mask_alpha); add("vertex type", c.vertex_type);
        add("material colour", c.material_color); add("lighting on", c.lighting_enabled);
        add("vertex colour", c.has_vertex_color); add("lighting", c.lighting); add("fog", c.fog);
        add("world", c.world); add("view", c.view); add("projection", c.projection);
        add("texture matrix", c.texture_matrix); add("texture map", c.texture_map);
        add("texture lights", c.texture_env_lights);
        return f;
    }();
    return fields;
}

void GeState::list_enter(std::uint32_t target) {
    ListFrame f;
    f.target = target;
    f.shadow = shadow_now_ && g_shadow_turn++ % g_shadow_sample == 0u;
    if (f.shadow) {
        f.entry = shadow_state_bytes();
        f.entry_vertex = vertex_address_;
        f.entry_index = index_address_;
        f.entry_base = base_extended_;
        f.entry_offset = offset_address_;
    }
    list_frames_.push_back(std::move(f));
}

void GeState::list_leave() {
    if (list_frames_.empty()) return;
    ListFrame f = std::move(list_frames_.back());
    list_frames_.pop_back();
    if (!f.shadow) return;
    g_shadow.calls.fetch_add(1u, std::memory_order_relaxed);
    if (f.blocked) {
        g_shadow.not_compilable.fetch_add(1u, std::memory_order_relaxed);
        for (std::uint32_t c = 0; c < 256u; ++c)
            if (((f.seen[c >> 6u] >> (c & 63u)) & 1u) != 0u && shadow_blocks(c))
                g_shadow.blocked_by[c].fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    const std::vector<unsigned char> exit_state = shadow_state_bytes();
    for (std::size_t i = 0; i < f.draw_fields.size(); ++i) {
        const auto relative = [&](std::uint32_t address, std::uint32_t how, std::uint32_t entry_address) {
            if ((how & 1u) == 0u) return address - entry_address;
            return address - ((how & 2u) != 0u ? 0u : f.entry_base) - ((how & 4u) != 0u ? 0u : f.entry_offset);
        };
        const std::uint32_t how = f.draw_how[i];
        f.draw_fields[i][2] = relative(f.draw_fields[i][2], how & 7u, f.entry_vertex);
        f.draw_fields[i][3] = relative(f.draw_fields[i][3], how >> 3u, f.entry_index);
    }
    ShadowRecord &record = g_shadow_records[f.target];
    if (!record.structure.empty() && record.structure == f.structure &&
        record.patches.size() == f.draw_states.size() + 1u) {
        g_shadow.with_record.fetch_add(1u, std::memory_order_relaxed);
        std::uint64_t bad = 0u;
        for (std::size_t i = 0; i < f.draw_states.size(); ++i) {
            const bool state_ok = shadow_replays(f.entry, record.patches[i], f.draw_states[i]);
            const bool own_ok = record.draw_fields[i] == f.draw_fields[i] && record.draw_how[i] == f.draw_how[i];
            if (!own_ok) g_shadow.by_field[ShadowCensus::kFields - 1].fetch_add(1u, std::memory_order_relaxed);
            if (!state_ok || !own_ok) ++bad;
        }
        if (!shadow_replays(f.entry, record.patches.back(), exit_state)) ++bad;
        g_shadow.draws_checked.fetch_add(f.draw_states.size() + 1u, std::memory_order_relaxed);
        if (bad == 0u) {
            g_shadow.replayed_exactly.fetch_add(1u, std::memory_order_relaxed);
        } else {
            g_shadow.mismatched_calls.fetch_add(1u, std::memory_order_relaxed);
            g_shadow.mismatched_draws.fetch_add(bad, std::memory_order_relaxed);
        }
    }
    record.structure = std::move(f.structure);
    record.patches.clear();
    for (std::size_t i = 0; i < f.draw_states.size(); ++i)
        record.patches.push_back(shadow_patch(f.draw_seen[i], f.draw_states[i]));
    record.patches.push_back(shadow_patch(f.seen, exit_state));
    record.draw_fields = std::move(f.draw_fields);
    record.draw_how = std::move(f.draw_how);
}

void GeState::draw_primitive(const GuestMemory &memory, std::uint32_t data) {
    if (!list_frames_.empty() && list_frames_.back().shadow) {
        ListFrame &sf = list_frames_.back();
        sf.draw_states.push_back(shadow_state_bytes());
        sf.draw_fields.push_back({data >> 16u & 7u, data & 0xFFFFu, vertex_address_, index_address_});
        sf.draw_seen.push_back(sf.seen);
        sf.draw_how.push_back(sf.vertex_how | sf.index_how << 3u);
    }
    const std::uint32_t count = data & 0xFFFFu;
    const auto primitive = static_cast<PrimitiveType>((data >> 16u) & 7u);
    if (count == 0u || vertex_address_ == 0u) return;

    const std::uint32_t index_type = (vertex_type_ >> 11u) & 3u;
    struct BackToCommands {
        ~BackToCommands() { reader_stage(ReaderStage::Commands); }
    } back_to_commands;
    reader_stage(ReaderStage::State);
    // One DrawCall is reused for every draw, so its vertex and index vectors keep their capacity instead of
    // being allocated and freed per draw.
    DrawCall &call = call_;
    call.vertices.clear();
    call.indices.clear();
    if (fill_every_draw_ || call.state_version != state_version_ || state_version_ == 0u)
        fill_draw_state(call);
    else
        call.vertex_address = vertex_address_;
    call.primitive = primitive;
    call.index_address = index_type != 0u ? index_address_ : 0u;
    call.primitive_count = count;

    // <prefix>_TRACE_RENDER: from here to the decoded vertices is "decode".
    const bool split = perf::split_enabled();
    const std::uint64_t split_start = split ? perf::split_ticks() : 0u;
    std::uint32_t vertex_count = count;
    std::uint32_t first_vertex = 0u;
    if (index_type != 0u && index_address_ != 0u) {
        reader_stage(ReaderStage::Indices);
        // A list that points its indices outside RAM is malformed; skip the draw rather than faulting the
        // whole runtime on it.
        if (!memory.contains(index_address_, count * (index_type == 1u ? 1u : index_type == 2u ? 2u : 4u))) return;
        const std::uint32_t index_size = index_type == 1u ? 1u : index_type == 2u ? 2u : 4u;
        // Resolve the index run once; a run that is not contiguous in host memory falls back to checked
        // loads.
        const std::uint8_t *raw = memory.raw_pointer(index_address_, static_cast<std::size_t>(count) * index_size);
        call.indices.resize(count);
        std::uint32_t lowest = 0xFFFFFFFFu;
        std::uint32_t highest = 0u;
        // One loop per index size, chosen once: no per-index branch on the size or on where the indices are
        // read from.
        std::uint16_t *to = call.indices.data();
        const auto read = [&](auto load) {
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint32_t index = load(i);
                lowest = index < lowest ? index : lowest;
                highest = index > highest ? index : highest;
                to[i] = static_cast<std::uint16_t>(index);
            }
        };
        if (raw != nullptr && index_type == 1u) {
            read([&](std::uint32_t i) -> std::uint32_t { return raw[i]; });
        } else if (raw != nullptr && index_type == 2u) {
            read([&](std::uint32_t i) -> std::uint32_t {
                std::uint16_t value{};
                std::memcpy(&value, raw + i * 2u, sizeof(value));
                return value;
            });
        } else if (raw != nullptr) {
            read([&](std::uint32_t i) {
                std::uint32_t value{};
                std::memcpy(&value, raw + i * 4u, sizeof(value));
                return value;
            });
        } else if (index_type == 1u) {
            read([&](std::uint32_t i) -> std::uint32_t { return memory.load8(index_address_ + i); });
        } else if (index_type == 2u) {
            read([&](std::uint32_t i) -> std::uint32_t { return memory.load16(index_address_ + i * 2u); });
        } else {
            read([&](std::uint32_t i) { return memory.load32(index_address_ + i * 4u); });
        }
        // Games draw a mesh as many indexed prims into one shared vertex buffer.
        if (count != 0u) {
            first_vertex = lowest;
            if (lowest != 0u)
                for (std::uint16_t &index : call.indices) index = static_cast<std::uint16_t>(index - lowest);
        }
        vertex_count = count != 0u ? highest - lowest + 1u : 0u;
        // Indices are kept as 16 bits, rebased: a span wider than that cannot be drawn right, and a stray
        // 32-bit index made it hundreds of MB of decoded vertices.
        if (vertex_count > 0x10000u) {
            static unsigned said = 0u;
            if (said++ < 8u)
                std::cout << "[ge] draw skipped: indices span " << vertex_count << " vertices (index type "
                          << index_type << ", " << count << " indices)" << std::endl;
            return;
        }
    }

    reader_stage(ReaderStage::Vertices);
    const std::uint32_t probe = decode_vertices(memory, vertex_address_, vertex_type_, 0u, call.vertices);
    if (probe == 0u) return;
    const std::uint32_t first_address = vertex_address_ + first_vertex * probe;
    if (!memory.contains(first_address, static_cast<std::size_t>(probe) * vertex_count)) return;
    call.raw_vertices = nullptr;
    call.raw_count = 0u;
    call.raw_stride = 0u;
    call.bone_matrices = nullptr;
    std::uint32_t stride = 0u;
    const bool triangles = primitive == PrimitiveType::Triangles || primitive == PrimitiveType::TriangleStrip ||
                           primitive == PrimitiveType::TriangleFan;
    const bool one_morph = ((vertex_type_ >> 18u) & 7u) == 0u;
    const bool positioned = ((vertex_type_ >> 7u) & 3u) != 0u;
    if (raw_vertices_ && !call.through && triangles && one_morph && positioned && vertex_count != 0u) {
        call.raw_vertices = memory.raw_pointer(first_address, static_cast<std::size_t>(probe) * vertex_count);
        if (call.raw_vertices != nullptr) {
            call.raw_count = vertex_count;
            call.raw_stride = probe;
            call.bone_matrices = bone_matrices_.data();
            stride = probe;
        }
    }
    if (call.raw_vertices == nullptr || raw_also_decoded_)
        stride = decode_vertices(memory, first_address, vertex_type_, vertex_count, call.vertices,
                                 bone_matrices_.data());
    if (split) perf::add_split(perf::Split::Decode, perf::split_ticks() - split_start);
    if (stride == 0u || (call.vertices.empty() && call.raw_vertices == nullptr)) return;
    // A prim leaves VADDR/IADDR alone but advances the pointer it consumed, so a run of prims can share one
    // setup.
    if (index_type != 0u && index_address_ != 0u)
        index_address_ += count * (index_type == 1u ? 1u : index_type == 2u ? 2u : 4u);
    else
        vertex_address_ += stride * count;

    // Which register values a lit draw is actually made with: one line per distinct combination of vertex
    // type, enables and material registers, printed with every non-zero register lighting may read.
    if (static const bool trace = portablekit::env("TRACE_LIGHTING") != nullptr; trace && lighting_enabled_ && !call.vertices.empty()) {
        static std::map<std::vector<std::uint32_t>, std::uint64_t> seen;
        std::vector<std::uint32_t> key{vertex_type_};
        for (std::uint32_t command = 0x18u; command <= 0x1Fu; ++command) key.push_back(registers_[command]);
        for (std::uint32_t command = 0x50u; command <= 0x5Eu; ++command) key.push_back(registers_[command]);
        if (++seen[key] == 1u && seen.size() <= 256u) {
            std::cout << "[lit-draw] vtype=0x" << std::hex << vertex_type_ << " verts=" << std::dec
                      << call.vertices.size() << " n0=(" << call.vertices[0].normal[0] << ","
                      << call.vertices[0].normal[1] << "," << call.vertices[0].normal[2] << ") c0=0x" << std::hex
                      << call.vertices[0].color << " regs";
            for (std::uint32_t command = 0x18u; command <= 0x1Fu; ++command)
                std::cout << " " << command << ":" << registers_[command];
            for (std::uint32_t command = 0x50u; command <= 0x9Au; ++command)
                if (registers_[command] != 0u) std::cout << " " << command << ":" << registers_[command];
            std::cout << std::dec << "\n";
        }
    }

    // <prefix>_CHECK_STATE_VERSION: draws with equal state versions must have equal state.
    if (static const bool check = portablekit::env("CHECK_STATE_VERSION") != nullptr; check) {
        static DrawCall last;
        static std::uint64_t same = 0, bad = 0;
        const auto eq = [](const auto &x, const auto &y) { return std::memcmp(&x, &y, sizeof x) == 0; };
        if (last.state_version == call.state_version) {
            ++same;
            const bool equal = eq(last.texture, call.texture) && eq(last.target, call.target) && eq(last.blend, call.blend) &&
                               eq(last.depth, call.depth) && eq(last.alpha_test, call.alpha_test) &&
                               eq(last.stencil, call.stencil) && eq(last.viewport, call.viewport) &&
                               eq(last.lighting, call.lighting) && eq(last.fog, call.fog) && last.world == call.world &&
                               last.view == call.view && last.projection == call.projection &&
                               last.texture_matrix == call.texture_matrix && last.through == call.through &&
                               last.culling_enabled == call.culling_enabled && last.cull_clockwise == call.cull_clockwise &&
                               last.clear_mode == call.clear_mode && last.clear_flags == call.clear_flags &&
                               last.pixel_mask_color == call.pixel_mask_color && last.pixel_mask_alpha == call.pixel_mask_alpha &&
                               last.vertex_type == call.vertex_type && last.material_color == call.material_color &&
                               last.lighting_enabled == call.lighting_enabled && last.texture_map == call.texture_map &&
                               last.texture_env_lights == call.texture_env_lights;
            if (!equal && ++bad <= 10u) std::cout << "[state-version] MISMATCH at draw " << draw_count_ << "\n";
        }
        if ((draw_count_ & 0xFFFFu) == 0u) std::cout << "[state-version] " << same << " same-version draws, " << bad << " bad\n";
        last = call;
    }
    ++draw_count_;
    vertex_count_ += call.raw_vertices != nullptr ? call.raw_count : call.vertices.size();
    census::note_draw(memory, call, registers_);
    reader_stage(ReaderStage::Handoff);
    merge_sink(call, index_type);
    reader_stage(ReaderStage::Commands);
}

namespace {

// PATCHDIVISION, PATCHPRIMITIVE and PATCHFACING: how finely a patch is cut, what it is drawn as, and whether
// its triangles wind the other way.
constexpr std::uint32_t kPatchDivision = 0x36u;
constexpr std::uint32_t kPatchPrimitive = 0x37u;
constexpr std::uint32_t kPatchFacing = 0x38u;

// The four control points that shape a surface at one parameter along one direction: the first of them, and
// the weight of each.
struct PatchWeights {
    std::uint32_t first{};
    std::array<float, 4> weight{};
};

// A cubic B-spline over `count` control points has count + 4 knots, one apart.
std::vector<float> spline_knots(std::uint32_t count, bool clamp_start, bool clamp_end) {
    std::vector<float> knots(count + 4u);
    for (std::uint32_t i = 0; i < knots.size(); ++i) knots[i] = static_cast<float>(static_cast<int>(i) - 3);
    if (clamp_start)
        for (std::uint32_t i = 0; i < 3u; ++i) knots[i] = 0.0f;
    if (clamp_end)
        for (std::uint32_t i = count + 1u; i < count + 4u; ++i) knots[i] = static_cast<float>(count - 3u);
    return knots;
}

// The non-zero basis functions at `t`: they belong to control points span - 3.. span.
PatchWeights spline_weights(const std::vector<float> &knots, std::uint32_t count, float t) {
    const int last_span = static_cast<int>(count) - 1;
    const int span = std::clamp(static_cast<int>(t) + 3, 3, last_span);
    std::array<float, 4> basis{1.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 4> left{};
    std::array<float, 4> right{};
    for (int j = 1; j <= 3; ++j) {
        left[static_cast<std::size_t>(j)] = t - knots[static_cast<std::size_t>(span + 1 - j)];
        right[static_cast<std::size_t>(j)] = knots[static_cast<std::size_t>(span + j)] - t;
        float saved = 0.0f;
        for (int r = 0; r < j; ++r) {
            const float denominator =
                right[static_cast<std::size_t>(r + 1)] + left[static_cast<std::size_t>(j - r)];
            const float term = denominator != 0.0f ? basis[static_cast<std::size_t>(r)] / denominator : 0.0f;
            basis[static_cast<std::size_t>(r)] = saved + right[static_cast<std::size_t>(r + 1)] * term;
            saved = left[static_cast<std::size_t>(j - r)] * term;
        }
        basis[static_cast<std::size_t>(j)] = saved;
    }
    return {static_cast<std::uint32_t>(span - 3), basis};
}

// Bezier: every three control points start a cubic, and neighbouring cubics share their end points.
PatchWeights bezier_weights(std::uint32_t index, std::uint32_t divisions, std::uint32_t cubics) {
    const std::uint32_t cubic = std::min(index / divisions, cubics - 1u);
    const float t = static_cast<float>(index - cubic * divisions) / static_cast<float>(divisions);
    const float s = 1.0f - t;
    return {cubic * 3u, {s * s * s, 3.0f * t * s * s, 3.0f * t * t * s, t * t * t}};
}

std::uint32_t blend_color(const std::array<const Vertex *, 16> &points, const std::array<float, 16> &weights) {
    std::uint32_t out = 0u;
    for (std::uint32_t shift = 0u; shift < 32u; shift += 8u) {
        float channel = 0.0f;
        for (std::size_t k = 0; k < 16u; ++k)
            channel += weights[k] * static_cast<float>((points[k]->color >> shift) & 0xFFu);
        out |= static_cast<std::uint32_t>(std::clamp(channel + 0.5f, 0.0f, 255.0f)) << shift;
    }
    return out;
}

bool trace_patches() {
    static const bool enabled = portablekit::env("TRACE_PATCHES") != nullptr;
    return enabled;
}

} // namespace

void GeState::draw_patch(const GuestMemory &memory, std::uint32_t command, std::uint32_t data) {
    const bool spline = command == kSpline;
    const std::uint32_t u_count = data & 0xFFu;
    const std::uint32_t v_count = (data >> 8u) & 0xFFu;
    // Bits 16-17 and 18-19 give each direction's ends: set is open, the end runs through its last control
    // point; clear is closed.
    const bool u_clamp_start = ((data >> 16u) & 1u) != 0u;
    const bool u_clamp_end = ((data >> 16u) & 2u) != 0u;
    const bool v_clamp_start = ((data >> 18u) & 1u) != 0u;
    const bool v_clamp_end = ((data >> 18u) & 2u) != 0u;
    if (u_count < 4u || v_count < 4u || vertex_address_ == 0u) return;
    if (!spline && ((u_count - 1u) % 3u != 0u || (v_count - 1u) % 3u != 0u)) return;

    std::uint32_t u_divisions = std::max(registers_[kPatchDivision] & 0xFFu, 1u);
    std::uint32_t v_divisions = std::max((registers_[kPatchDivision] >> 8u) & 0xFFu, 1u);
    const std::uint32_t u_spans = spline ? u_count - 3u : (u_count - 1u) / 3u;
    const std::uint32_t v_spans = spline ? v_count - 3u : (v_count - 1u) / 3u;
    // Keep the result within 16-bit indices.
    while ((u_spans * u_divisions + 1u) * (v_spans * v_divisions + 1u) > 0xFFFFu && (u_divisions > 1u || v_divisions > 1u)) {
        if (u_divisions >= v_divisions) --u_divisions;
        else --v_divisions;
    }
    const std::uint32_t u_samples = u_spans * u_divisions + 1u;
    const std::uint32_t v_samples = v_spans * v_divisions + 1u;
    const std::uint32_t mode = registers_[kPatchPrimitive] & 3u;
    const bool reverse = (registers_[kPatchFacing] & 1u) != 0u;

    if (trace_patches()) {
        static std::map<std::vector<std::uint32_t>, std::uint64_t> seen;
        const std::vector<std::uint32_t> key{command, data, registers_[kPatchDivision], registers_[kPatchPrimitive],
                                             registers_[kPatchFacing], vertex_type_};
        if (++seen[key] == 1u && seen.size() <= 64u)
            std::cout << "[patch] " << (spline ? "spline" : "bezier") << " data=0x" << std::hex << data
                      << " div=0x" << registers_[kPatchDivision] << " prim=0x" << registers_[kPatchPrimitive]
                      << " facing=0x" << registers_[kPatchFacing] << " vtype=0x" << vertex_type_ << std::dec
                      << " -> " << u_samples << "x" << v_samples << " samples\n";
    }

    // The control points, in rows of u_count, through the index buffer when there is one.
    const std::uint32_t count = u_count * v_count;
    const std::uint32_t index_type = (vertex_type_ >> 11u) & 3u;
    const std::uint32_t index_size = index_type == 1u ? 1u : index_type == 2u ? 2u : 4u;
    std::vector<std::uint32_t> point_index(count);
    std::uint32_t lowest = 0u;
    std::uint32_t highest = count - 1u;
    if (index_type != 0u && index_address_ != 0u) {
        if (!memory.contains(index_address_, count * index_size)) return;
        lowest = 0xFFFFFFFFu;
        highest = 0u;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t at = index_address_ + i * index_size;
            const std::uint32_t index = index_type == 1u ? memory.load8(at) : index_type == 2u ? memory.load16(at) : memory.load32(at);
            point_index[i] = index;
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        }
    } else {
        for (std::uint32_t i = 0; i < count; ++i) point_index[i] = i;
    }
    std::vector<Vertex> points;
    const std::uint32_t probe = decode_vertices(memory, vertex_address_, vertex_type_, 0u, points);
    if (probe == 0u) return;
    const std::uint32_t first_address = vertex_address_ + lowest * probe;
    const std::uint32_t decoded = highest - lowest + 1u;
    if (!memory.contains(first_address, static_cast<std::size_t>(probe) * decoded)) return;
    const std::uint32_t stride = decode_vertices(memory, first_address, vertex_type_, decoded, points, bone_matrices_.data());
    if (stride == 0u || points.size() < decoded) return;
    if (index_type != 0u && index_address_ != 0u) index_address_ += count * index_size;
    else vertex_address_ += stride * count;

    const bool has_texcoord = (vertex_type_ & 3u) != 0u;
    const std::vector<float> u_knots = spline ? spline_knots(u_count, u_clamp_start, u_clamp_end) : std::vector<float>{};
    const std::vector<float> v_knots = spline ? spline_knots(v_count, v_clamp_start, v_clamp_end) : std::vector<float>{};
    const auto weights_at = [&](bool along_u, std::uint32_t index) {
        const std::uint32_t divisions = along_u ? u_divisions : v_divisions;
        if (!spline) return bezier_weights(index, divisions, along_u ? u_spans : v_spans);
        const float t = static_cast<float>(index) / static_cast<float>(divisions);
        return spline_weights(along_u ? u_knots : v_knots, along_u ? u_count : v_count, t);
    };
    std::vector<PatchWeights> u_weights(u_samples);
    std::vector<PatchWeights> v_weights(v_samples);
    for (std::uint32_t i = 0; i < u_samples; ++i) u_weights[i] = weights_at(true, i);
    for (std::uint32_t j = 0; j < v_samples; ++j) v_weights[j] = weights_at(false, j);

    DrawCall &call = call_;
    call.vertices.clear();
    call.indices.clear();
    fill_draw_state(call);
    call.primitive = mode == 2u ? PrimitiveType::Points : mode == 1u ? PrimitiveType::Lines : PrimitiveType::Triangles;
    call.index_address = index_type != 0u ? index_address_ : 0u;
    call.primitive_count = count;
    call.vertices.reserve(static_cast<std::size_t>(u_samples) * v_samples);
    std::array<const Vertex *, 16> around{};
    std::array<float, 16> weight{};
    for (std::uint32_t j = 0; j < v_samples; ++j) {
        for (std::uint32_t i = 0; i < u_samples; ++i) {
            const PatchWeights &wu = u_weights[i];
            const PatchWeights &wv = v_weights[j];
            for (std::uint32_t b = 0; b < 4u; ++b) {
                for (std::uint32_t a = 0; a < 4u; ++a) {
                    const std::uint32_t k = b * 4u + a;
                    around[k] = &points[point_index[(wv.first + b) * u_count + wu.first + a] - lowest];
                    weight[k] = wu.weight[a] * wv.weight[b];
                }
            }
            Vertex out{};
            out.position = {0.0f, 0.0f, 0.0f, 0.0f};
            for (std::size_t k = 0; k < 16u; ++k) {
                for (std::size_t c = 0; c < 4u; ++c) out.position[c] += weight[k] * around[k]->position[c];
                for (std::size_t c = 0; c < 3u; ++c) out.normal[c] += weight[k] * around[k]->normal[c];
                for (std::size_t c = 0; c < 2u; ++c) out.texcoord[c] += weight[k] * around[k]->texcoord[c];
            }
            // Without texture coordinates of its own a surface is textured by where on it a point lies.
            if (!has_texcoord)
                out.texcoord = {static_cast<float>(i) / static_cast<float>(u_samples - 1u),
                                static_cast<float>(j) / static_cast<float>(v_samples - 1u)};
            out.color = blend_color(around, weight);
            call.vertices.push_back(out);
        }
    }
    const auto at = [&](std::uint32_t i, std::uint32_t j) { return static_cast<std::uint16_t>(j * u_samples + i); };
    if (call.primitive == PrimitiveType::Triangles) {
        for (std::uint32_t j = 0; j + 1u < v_samples; ++j) {
            for (std::uint32_t i = 0; i + 1u < u_samples; ++i) {
                const std::array<std::uint16_t, 6> quad =
                    reverse ? std::array<std::uint16_t, 6>{at(i, j), at(i, j + 1u), at(i + 1u, j), at(i, j + 1u),
                                                           at(i + 1u, j + 1u), at(i + 1u, j)}
                            : std::array<std::uint16_t, 6>{at(i, j), at(i + 1u, j), at(i, j + 1u), at(i + 1u, j),
                                                           at(i + 1u, j + 1u), at(i, j + 1u)};
                call.indices.insert(call.indices.end(), quad.begin(), quad.end());
            }
        }
    } else if (call.primitive == PrimitiveType::Lines) {
        for (std::uint32_t j = 0; j < v_samples; ++j)
            for (std::uint32_t i = 0; i + 1u < u_samples; ++i) call.indices.insert(call.indices.end(), {at(i, j), at(i + 1u, j)});
        for (std::uint32_t i = 0; i < u_samples; ++i)
            for (std::uint32_t j = 0; j + 1u < v_samples; ++j) call.indices.insert(call.indices.end(), {at(i, j), at(i, j + 1u)});
    }
    ++draw_count_;
    vertex_count_ += call.vertices.size();
    census::note_draw(memory, call, registers_);
    reader_stage(ReaderStage::Handoff);
    flush_pending();
    if (draw_sink_) draw_sink_(call);
    reader_stage(ReaderStage::Commands);
}

void GeState::matrix_block(const GuestMemory &memory, std::uint32_t marker, const std::uint32_t (&floats)[12]) {
    // The number command as handle_command does it, then the 12 data commands as execute_list's own cases do
    // them, each with the data word the game would have written: the command, then the float's top 24 bits.
    const bool world = (marker & 0x8000u) != 0u;
    handle_command(memory, world ? kWorldMatrixNumber : kBoneMatrixNumber, marker & 0x7FFFu);
    if (world) {
        static constexpr std::uint8_t kSlot[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
        for (const std::uint32_t f : floats) {
            const std::uint32_t data = f >> 8u;
            registers_[kWorldMatrixData] = data;
            if (world_write_index_ < 12u && store_matrix_word(world_, kSlot[world_write_index_], decode_float24(data)) &&
                version_by_change_)
                ++state_version_;
            if (!version_by_change_) ++state_version_;
            ++world_write_index_;
        }
    } else {
        for (const std::uint32_t f : floats) {
            const std::uint32_t data = f >> 8u;
            registers_[kBoneMatrixData] = data;
            if (bone_write_index_ < bone_matrices_.size()) bone_matrices_[bone_write_index_] = decode_float24(data);
            ++bone_write_index_;
        }
    }
}

std::uint32_t GeState::execute(const GuestMemory &memory, std::uint32_t pc, std::uint32_t stall, bool &finished) {
    try {
        const std::uint32_t at = execute_list(memory, pc, stall, finished);
        flush_pending();
        return at;
    } catch (...) {
        pending_active_ = false;  // (thrown: dropped, as the rest of the list is)
        throw;
    }
}

std::uint32_t GeState::execute_list(const GuestMemory &memory, std::uint32_t pc, std::uint32_t stall, bool &finished) {
    shadow_now_ = g_shadow_on.load(std::memory_order_relaxed);
    shadow_memory_ = &memory;
    merge_now_ = g_merge_on.load(std::memory_order_relaxed);
    if (shadow_now_ && !g_command_bytes_built) build_command_bytes(memory);
    finished = false;
    ++state_version_;
    if (world_[15] == 0.0f) {
        identity(world_);
        identity(view_);
        identity(projection_);
        identity(texture_matrix_);
    }

    // <prefix>_TRACE_GE_LIST=N[:M[:W]]: every command word of display list runs N to N+M-1, counted from the
    // first, to read what a screen is built from when it draws nothing sensible: the first W words of each
    // run.
    struct ListTrace {
        std::uint64_t first{~0ull};
        std::uint64_t count{};
        std::uint64_t words{20000u};
    };
    static const ListTrace list_trace = [] {
        ListTrace trace;
        const char *text = portablekit::env("TRACE_GE_LIST");
        if (text == nullptr) return trace;
        char *end = nullptr;
        trace.first = std::strtoull(text, &end, 0);
        trace.count = 1u;
        if (end != nullptr && *end == ':') trace.count = std::strtoull(end + 1, &end, 0);
        if (end != nullptr && *end == ':') trace.words = std::strtoull(end + 1, nullptr, 0);
        return trace;
    }();
    static std::uint64_t runs = 0;
    const std::uint64_t run = runs++;
    const bool dump = run >= list_trace.first && run - list_trace.first < list_trace.count;
    if (dump) std::cerr << "[ge-list] run " << run << " from " << psprecomp::hex32(pc) << "\n";

    std::uint32_t page_pc = 1u;  // (no page: never equal to a word's page)
    const std::uint8_t *page = nullptr;
    // (the words read, for the [reader] line: counted once a call, as the loop leaves)
    std::uint32_t steps = 0;
    // (and the matrix data: words read as BONE / WORLD commands, matrix blocks read as floats)
    std::uint32_t matrix_words = 0, matrix_blocks = 0;
    struct Count {
        std::uint32_t &steps, &matrix_words, &matrix_blocks;
        ~Count() {
            g_reader_words.fetch_add(steps, std::memory_order_relaxed);
            if (matrix_words != 0u) g_reader_matrix_words.fetch_add(matrix_words, std::memory_order_relaxed);
            if (matrix_blocks != 0u) g_reader_matrix_blocks.fetch_add(matrix_blocks, std::memory_order_relaxed);
        }
    } count{steps, matrix_words, matrix_blocks};
    for (; steps < 2'000'000u; ++steps) {
        if (stall != 0u && pc == stall) return pc;
        std::uint32_t word;
        if ((pc & ~0xFFFu) != page_pc) {
            page_pc = pc & ~0xFFFu;
            page = memory.raw_pointer(page_pc, 0x1000u);
        }
        if (page != nullptr) {
            std::memcpy(&word, page + (pc & 0xFFFu), 4u);  // (little-endian hosts only, as the rest of the renderer)
        } else if (const std::uint8_t *at = memory.raw_pointer(pc, 4u)) {
            std::memcpy(&word, at, 4u);
        } else {
            if (!memory.contains(pc, 4u)) return pc;
            word = memory.load32(pc);
        }
        if (dump && steps < list_trace.words)
            std::cerr << "[ge-list] " << psprecomp::hex32(pc) << " " << psprecomp::hex32(word) << "\n";
        if (pending_active_) {
            const std::uint32_t next_command = word >> 24u;
            if (next_command == kBoneMatrixNumber || next_command == kBoneMatrixData || next_command == kEnd ||
                next_command == kSignal || next_command == kFinish || next_command == kTransferStart ||
                (next_command == kNop && ((word & 0x00FFFFFFu) >> 16u) == kMarkerTag) ||  // (a port marker)
                (word >> 15u) == (kMatrixTag << 1u))  // (a bone matrix block: a BOFS word, as a command)
                flush_pending();
        }
        if (shadow_now_ && !list_frames_.empty() && list_frames_.back().shadow) {
            ListFrame &lf = list_frames_.back();
            const std::uint32_t seen_command = word >> 24u;
            lf.structure.push_back(seen_command == 0x2Bu ? (word & 0xFF000000u) : word);
            if (seen_command == 0x01u || seen_command == 0x02u) {
                const bool base_own = ((lf.seen[0] >> 0x10u) & 1u) != 0u;
                const bool offset_own = ((lf.seen[0] >> 0x13u) & 1u) != 0u;
                (seen_command == 0x01u ? lf.vertex_how : lf.index_how) =
                    1u | (base_own ? 2u : 0u) | (offset_own ? 4u : 0u);
            }
            lf.seen[seen_command >> 6u] |= std::uint64_t{1} << (seen_command & 63u);
            if (shadow_blocks(seen_command)) lf.blocked = true;
        }
        const std::uint32_t command = word >> 24u;
        const std::uint32_t data = word & 0x00FFFFFFu;
        // Where the camera came from: the display list the game built holds the view matrix as commands, and
        // that address is the one thing about the camera the host can always point at.
        if (command == kViewMatrixNumber) view_matrix_source_ = pc;
        pc += 4u;

        switch (command) {
        case kJump:
            pc = relative_address(data) & 0x0FFFFFFCu;
            continue;
        case kOrigin:
            // ORIGIN makes later relative addresses count from this command.
            offset_address_ = pc - 4u;
            continue;
        case kConditionalJump:
            // The bounding-box test is not evaluated; taking the jump would skip geometry, so fall through to
            // the next command instead.
            continue;
        case kCall:
            call_stack_.push_back(pc);
            pc = relative_address(data) & 0x0FFFFFFCu;
            list_enter(pc);
            continue;
        case kReturn:
            if (!call_stack_.empty()) {
                pc = call_stack_.back();
                call_stack_.pop_back();
                list_leave();
            }
            continue;
        case kEnd:
            finished = true;
            return pc;
        case kFinish:
            if (signal_sink_) signal_sink_(0x10000u | (data & 0xFFFFu), pc);
            continue;
        case kSignal: {
            // SIGNAL's top byte is its behaviour. 0x01-0x03 interrupt the CPU with the low 16 bits; 0x10 and
            // up are list flow the GE does itself, with a target address split between this command and the
            // END that follows: 0x10 jumps, 0x11 calls, 0x12 returns.
            const std::uint32_t behaviour = data >> 16u;
            if (behaviour >= 0x10u && behaviour <= 0x12u && memory.contains(pc, 4u) &&
                (memory.load32(pc) >> 24u) == kEnd) {
                const std::uint32_t target = ((data & 0xFFFFu) << 16u | (memory.load32(pc) & 0xFFFFu)) & 0x0FFFFFFCu;
                pc += 4u;  // the END is part of the signal
                switch (behaviour) {
                case 0x10u:  // jump
                    pc = target;
                    break;
                case 0x11u:  // call
                    call_stack_.push_back(pc);
                    pc = target;
                    list_enter(pc);
                    break;
                default:  // 0x12: return
                    if (!call_stack_.empty()) {
                        pc = call_stack_.back();
                        call_stack_.pop_back();
                        list_leave();
                    }
                    break;
                }
                continue;
            }
            if (behaviour >= 0x10u) {
                // Relative and origin-relative jumps and calls, and the table forms, have not been traced in
                // a game yet.
                trace_unhandled(0x0E00u | behaviour, data);
                continue;
            }
            if (signal_sink_) signal_sink_(data & 0xFFFFu, pc);
            continue;
        }
        case kPrimitive:
            draw_primitive(memory, data);
            continue;
        case kBezier:
        case kSpline:
            draw_patch(memory, command, data);
            continue;
        // The three commands an overworld frame sends most after bone data: done here exactly as
        // handle_command does them, without its checks for the rest.
        case kNop: {
            if ((data >> 16u) == kMatrixTag) {
                // A matrix block: its 12 floats, unless the stall is inside it (then stop at the marker, as
                // the GE would stop inside the commands; it is read again from there).
                if (stall != 0u && stall - pc < 48u) return pc - 4u;
                std::uint32_t floats[12];
                if (page != nullptr && (pc & ~0xFFFu) == page_pc && (pc & 0xFFFu) <= 0x1000u - 48u) {
                    std::memcpy(floats, page + (pc & 0xFFFu), 48u);
                } else if (const std::uint8_t *at = memory.raw_pointer(pc, 48u)) {
                    std::memcpy(floats, at, 48u);
                } else {
                    if (!memory.contains(pc, 48u)) return pc - 4u;
                    for (unsigned k = 0; k < 12u; ++k) floats[k] = memory.load32(pc + 4u * k);
                }
                if (shadow_now_ && !list_frames_.empty() && list_frames_.back().shadow) {
                    // The compiler shadow's record: the 12 commands these floats stand for.
                    ListFrame &lf = list_frames_.back();
                    const std::uint32_t c = (data & 0x8000u) != 0u ? kWorldMatrixData : kBoneMatrixData;
                    for (const std::uint32_t f : floats) lf.structure.push_back(c == 0x2Bu ? (c << 24u) : (c << 24u) | (f >> 8u));
                    lf.seen[c >> 6u] |= std::uint64_t{1} << (c & 63u);
                    lf.seen[(c - 1u) >> 6u] |= std::uint64_t{1} << ((c - 1u) & 63u);
                }
                if (dump)
                    for (unsigned k = 0; k < 12u && steps + 1u + k < list_trace.words; ++k)
                        std::cerr << "[ge-list] " << psprecomp::hex32(pc + 4u * k) << " " << psprecomp::hex32(floats[k])
                                  << " (float)\n";
                pc += 48u;
                steps += 12u;
                ++matrix_blocks;
                matrix_block(memory, data, floats);
                continue;
            }
            registers_[kNop] = data;
            if ((data >> 16u) == kMarkerTag && marker_sink_) marker_sink_(data & 0xFFFFu);
            continue;
        }
        case kBase:
            registers_[kBase] = data;
            base_extended_ = (data & 0x000F0000u) << 8u;
            continue;
        case kWorldMatrixData: {
            ++matrix_words;
            registers_[kWorldMatrixData] = data;
            // A 3x4 matrix's 12 values, rows of three, into the column-major 4x4; the state version moves
            // only if one changes.
            static constexpr std::uint8_t kSlot[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
            if (world_write_index_ < 12u && store_matrix_word(world_, kSlot[world_write_index_], decode_float24(data)) &&
                version_by_change_)
                ++state_version_;
            if (!version_by_change_) ++state_version_;
            ++world_write_index_;
            continue;
        }
        case kBoneMatrixData:
            ++matrix_words;
            registers_[command] = data;
            if (bone_write_index_ < bone_matrices_.size()) bone_matrices_[bone_write_index_] = decode_float24(data);
            ++bone_write_index_;
            continue;
        default:
            handle_command(memory, command, data);
            continue;
        }
    }
    return pc;
}

} // namespace portablekit::gpu
