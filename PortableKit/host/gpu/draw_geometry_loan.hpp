#pragma once
#include "ge_state.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace portablekit::gpu {
class DrawGeometryLoan {
public:
    DrawGeometryLoan(DrawCall &slot, DrawCall &draw)
        : slot_(slot), draw_(draw) {
        swap_geometry();
    }
    DrawGeometryLoan(const DrawGeometryLoan &) = delete;
    DrawGeometryLoan &operator=(const DrawGeometryLoan &) = delete;
    ~DrawGeometryLoan() { swap_geometry(); }
private:
    void swap_geometry() noexcept {
        slot_.vertices.swap(draw_.vertices);
        slot_.indices.swap(draw_.indices);
    }
    DrawCall &slot_;
    DrawCall &draw_;
};

// The drawer takes a full draw from its pipe slot: the state is copied, the vertices and indices change
// hands, and the slot gets the buffers `to` held, emptied, for the reader to fill again.
inline void take_draw(DrawCall &to, DrawCall &from) {
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    vertices.swap(from.vertices);
    indices.swap(from.indices);
    to = from;
    to.vertices.swap(vertices);
    to.indices.swap(indices);
    from.vertices.swap(vertices);
    from.indices.swap(indices);
}

// The state is DrawCall from `through` to its end, in 32-byte pieces.
struct StateDelta {
    static constexpr std::size_t kPiece = 32u;
    static std::size_t offset() {
        static const std::size_t at = [] {
            const DrawCall call{};
            return static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.through) -
                                            reinterpret_cast<const unsigned char *>(&call));
        }();
        return at;
    }
    static std::size_t size() { return sizeof(DrawCall) - offset(); }
    static constexpr std::size_t kMaxBytes = 64u * kPiece;  // a bit a piece, in 64 bits
};
// The state is part of a DrawCall, so it always fits the 64 pieces if the whole DrawCall does: checked here,
// at compile time.
static_assert(sizeof(DrawCall) <= StateDelta::kMaxBytes,
              "DrawCall outgrew StateDelta's 64 pieces: widen the piece mask or the pieces");
static_assert(std::is_trivially_copyable_v<TextureState> && std::is_trivially_copyable_v<RenderTarget> &&
              std::is_trivially_copyable_v<BlendState> && std::is_trivially_copyable_v<DepthState> &&
              std::is_trivially_copyable_v<AlphaTestState> && std::is_trivially_copyable_v<StencilState> &&
              std::is_trivially_copyable_v<ViewportState> && std::is_trivially_copyable_v<LightingState> &&
              std::is_trivially_copyable_v<FogState>,
              "DrawCall's state after its vectors must be plain data (StateDelta copies it as bytes)");

struct DeltaMirror {
    bool valid{};
    alignas(8) unsigned char bytes[StateDelta::kMaxBytes]{};
};

// The fields a draw always carries, slot to drawer.
inline void copy_draw_fields(DrawCall &to, const DrawCall &from) {
    to.primitive = from.primitive;
    to.vertex_address = from.vertex_address;
    to.index_address = from.index_address;
    to.primitive_count = from.primitive_count;
    to.raw_vertices = from.raw_vertices;
    to.raw_count = from.raw_count;
    to.raw_stride = from.raw_stride;
    to.bone_matrices = from.bone_matrices;
}

struct DrawFields {
    const std::uint8_t *raw_vertices{};
    const float *bone_matrices{};
    std::uint32_t vertex_address{}, index_address{}, primitive_count{}, raw_count{}, raw_stride{};
    PrimitiveType primitive{};
};
inline void take_draw_fields(DrawFields &to, const DrawCall &from) {
    to.raw_vertices = from.raw_vertices;
    to.bone_matrices = from.bone_matrices;
    to.vertex_address = from.vertex_address;
    to.index_address = from.index_address;
    to.primitive_count = from.primitive_count;
    to.raw_count = from.raw_count;
    to.raw_stride = from.raw_stride;
    to.primitive = from.primitive;
}
inline void give_draw_fields(DrawCall &to, const DrawFields &from) {
    to.raw_vertices = from.raw_vertices;
    to.bone_matrices = from.bone_matrices;
    to.vertex_address = from.vertex_address;
    to.index_address = from.index_address;
    to.primitive_count = from.primitive_count;
    to.raw_count = from.raw_count;
    to.raw_stride = from.raw_stride;
    to.primitive = from.primitive;
}

// Reader: `call`'s state into `slot`, the pieces that changed; returns their bits.
inline std::uint64_t send_state(const DrawCall &call, DrawCall &slot, DeltaMirror &mirror) {
    const std::size_t at0 = StateDelta::offset(), n = StateDelta::size();
    const auto *from = reinterpret_cast<const unsigned char *>(&call) + at0;
    auto *to = reinterpret_cast<unsigned char *>(&slot) + at0;
    std::uint64_t pieces = 0u;
    for (std::size_t piece = 0, at = 0; at < n; ++piece, at += StateDelta::kPiece) {
        const std::size_t length = std::min(StateDelta::kPiece, n - at);
        if (mirror.valid && std::memcmp(mirror.bytes + at, from + at, length) == 0) continue;
        std::memcpy(to + at, from + at, length);
        std::memcpy(mirror.bytes + at, from + at, length);
        pieces |= std::uint64_t{1} << piece;
    }
    mirror.valid = true;
    copy_draw_fields(slot, call);
    return pieces;
}

// Drawer: the pieces `pieces` says from `from` into `to`, with the fields every draw carries; the geometry
// changes hands as in take_draw.
inline void take_state(DrawCall &to, DrawCall &from, std::uint64_t pieces) {
    const std::size_t at0 = StateDelta::offset(), n = StateDelta::size();
    auto *into = reinterpret_cast<unsigned char *>(&to) + at0;
    const auto *src = reinterpret_cast<const unsigned char *>(&from) + at0;
    while (pieces != 0u) {
        const unsigned piece = static_cast<unsigned>(__builtin_ctzll(pieces));
        pieces &= pieces - 1u;
        const std::size_t at = piece * StateDelta::kPiece;
        if (at >= n) break;
        std::memcpy(into + at, src + at, std::min(StateDelta::kPiece, n - at));
    }
    copy_draw_fields(to, from);
    to.vertices.swap(from.vertices);
    to.indices.swap(from.indices);
}
}
