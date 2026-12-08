#pragma once

#include "ge_state.hpp"

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

// Frame interpolation: the game simulates at 30 frames per second, and the renderer presents extra frames
// between two of them by drawing the older frame's draws with their transforms blended towards the newer
// frame's.
namespace portablekit::gpu::interpolation {

using Matrix = std::array<float, 16>;  // column-major, as in DrawCall

// What matching and blending need to know about one draw.
struct DrawSummary {
    // Identity: the same object drawn in two frames reads the same vertices and indices from the same
    // addresses with the same vertex type and texture.
    std::uint32_t vertex_address{};
    std::uint32_t index_address{};
    std::uint32_t vertex_type{};
    std::uint32_t texture_address{};
    std::uint32_t count{};
    PrimitiveType primitive{};
    std::uint32_t target{};  // framebuffer address drawn into
    // The picture of a split frame the draw belongs to: 0 the first view, or the only one; 1 the second; 2
    // what is drawn over both once they are side by side.
    std::uint8_t split_view{};
    bool prepared{};
    std::uint64_t key_hash{};
    std::array<float, 3> eye_translation{};
    // Transformed through a perspective projection, and not a clear.
    bool perspective{};
    // Transformed, and not a clear, whatever the projection.
    bool transformed{};
    // A perspective draw into the framebuffer the game showed.
    bool eligible{};
    bool skinned{};
    Matrix world{};
    Matrix view{};
    Matrix projection{};
};

// Fills the fields of a summary that come from the draw itself; `eligible` is decided once the frame's
// displayed framebuffer is known.
DrawSummary summarize(const DrawCall &call);
// Marks the perspective draws into `displayed` eligible.
void mark_eligible(std::vector<DrawSummary> &draws, std::uint32_t displayed, bool orthographic = false) noexcept;

// True for a projection without perspective division.
[[nodiscard]] bool is_orthographic(const Matrix &projection) noexcept;

inline constexpr std::size_t kViews = 3u;  // DrawSummary::split_view

// How two consecutive frames' draws correspond.
struct Matching {
    // For each draw of the older frame, the index of the same draw in the newer frame, kNoPartner, or
    // kFollowCamera for a pair whose own motion is not believable.
    std::vector<std::int32_t> newer_of;
    static constexpr std::int32_t kNoPartner = -1;
    static constexpr std::int32_t kFollowCamera = -2;
    std::uint32_t rejected{};
    std::uint32_t rejected_shared{};
    // Older draws whose partner is not their drawing-order one.
    std::uint32_t reordered{};
    float max_own_motion{};  // the largest own motion among the pairs kept
    float max_rejected_motion{};  // the largest among those given up
    std::uint32_t eligible_older{};
    std::uint32_t eligible_newer{};
    std::uint32_t matched{};
    // How the camera moved between the frames, as the motion of eye space: for scenery that stands still,
    // newer eye transform = camera * older.
    struct ViewCamera {
        bool found{};
        float angle_degrees{};
        float distance{};
        Matrix camera{};
    };
    std::array<ViewCamera, kViews> views{};  // by DrawSummary::split_view
    // Over every view found: the largest turn and the largest move, and the first view's motion.
    bool camera_found{};
    float camera_angle_degrees{};
    float camera_distance{};
    Matrix camera{};
    // The reason the two frames must not be blended, or null.
    const char *cut{};
    bool continued{};
};

// Thresholds for telling a camera cut or a scene change from motion.
struct CutThresholds {
    float min_matched_fraction{0.5f};   // of the newer frame's eligible draws
    float max_camera_angle_degrees{30.0f};
    float max_camera_distance{200.0f};  // world units the camera moves in one frame
    // Motion that continues the previous pair's is not a cut even past the limits above: the analog camera
    // turns up to 720 degrees a second, 24 degrees a game frame in yaw alone, and more on a diagonal, with
    // the eye orbiting its look-at point.
    float continuous_growth{1.5f};
    float continuous_angle_margin_degrees{6.0f};
    float continuous_distance_margin{60.0f};
    float max_continuous_angle_degrees{75.0f};
    float max_continuous_distance{800.0f};
    // A draw whose position in eye space moves more than this in one game frame beyond what the camera's
    // motion explains is not blended with its partner, which is most likely another object: instances of one
    // mesh pair up in drawing order, and that order can change. 0 turns the guard off.
    float max_own_motion{120.0f};
    // Instances of one mesh pair up by where they are, not only in drawing order: the camera is the motion
    // most pairs agree on, and an older instance whose drawing-order partner is not where that motion carries
    // it takes the newer one nearest to that place.
    bool nearest_instances{true};
    // Blend draws with an orthographic projection too.
    bool orthographic{false};
};

class Matcher {
public:
    // Pairs `older`'s eligible draws with `newer`'s and decides whether the frames may be blended.
    const Matching &match(const std::vector<DrawSummary> &older, const std::vector<DrawSummary> &newer,
                          const CutThresholds &thresholds);
    // Forgets the previous pair, when the next call does not follow it.
    void forget_motion() noexcept { previous_blended_ = false; }

private:
    struct Key {
        std::uint32_t vertex_address, index_address, vertex_type, texture_address, count;
        std::uint8_t primitive, split_view;
        bool operator==(const Key &) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key &key) const noexcept;
    };
    // One key of the newer frame: its first and last draw, chained through next_ in drawing order, and the
    // next one to hand out; first < 0 marks an empty slot.
    struct Slot {
        Key key{};
        std::int32_t first{-1};
        std::int32_t last{-1};
        std::int32_t cursor{-1};
    };
    static Key key_of(const DrawSummary &draw) noexcept;

public:
    // The identity's hash and eye-space translation of a draw, as summarize stores them.
    static std::uint64_t hash_of(const DrawSummary &draw) noexcept;
    static std::array<float, 3> eye_translation_of(const DrawSummary &draw) noexcept;

private:

    std::vector<Slot> slots_;
    std::vector<std::int32_t> next_;  // for each newer draw, the next with its key
    std::vector<std::uint8_t> taken_;  // for each newer draw: an older draw has it
    // Pairing instances again: the older draws to pair with their drawing-order partners, and every pair of
    // one of them with a free newer instance of its mesh, by distance.
    struct Candidate {
        float distance;
        std::int32_t older;
        std::int32_t newer;
    };
    std::vector<std::pair<std::int32_t, std::int32_t>> unsettled_;
    std::vector<Candidate> candidates_;
    std::vector<std::uint8_t> shared_;  // for each older draw: its key had several newer draws
    Matching result_;
    bool previous_blended_{};
    std::array<float, kViews> previous_angle_degrees_{};
    std::array<float, kViews> previous_distance_{};
};

// Blends two affine transforms: each basis vector keeps a length between the two lengths while its direction
// turns, and the translation moves linearly. `t` = 0 gives `a`, 1 gives `b`.
[[nodiscard]] Matrix blend_affine(const Matrix &a, const Matrix &b, float t) noexcept;
// a * b for column-major matrices.
[[nodiscard]] Matrix multiply(const Matrix &a, const Matrix &b) noexcept;
// Element-wise linear blend, for projections.
[[nodiscard]] Matrix blend_linear(const Matrix &a, const Matrix &b, float t) noexcept;

// The angle between the rotations of two transforms.
[[nodiscard]] float rotation_angle_degrees(const Matrix &a, const Matrix &b) noexcept;

// A texture offset between two frames.
inline constexpr float kMaxScrollStep = 0.1f;
[[nodiscard]] float blend_offset(float from, float to, float t, float max_scroll = kMaxScrollStep) noexcept;
[[nodiscard]] inline bool scrolls(float from, float to, float max_scroll = kMaxScrollStep) noexcept {
    const float step = to > from ? to - from : from - to;
    return step < max_scroll;
}

// The inverse of an affine transform; false when it has none.
[[nodiscard]] bool affine_inverse(const Matrix &m, Matrix &out) noexcept;

// A camera orbiting its target is a turn about the target, and following it a fraction of the way keeps every
// point on its arc, where blending matrices would cut across the arc and pull distant scenery in.
struct RigidMotion {
    bool valid{};
    float angle{};                      // radians
    std::array<float, 3> axis{0.0f, 1.0f, 0.0f};
    std::array<float, 3> centre{};      // on the axis, nearest the origin
    std::array<float, 3> slide{};       // along the axis
    std::array<float, 3> translation{};
    Matrix inverse{};                   // of the whole motion
};
[[nodiscard]] RigidMotion rigid_motion(const Matrix &m) noexcept;
// The motion a fraction `t` of the way: 0 is the identity, 1 the motion.
[[nodiscard]] Matrix rigid_at(const RigidMotion &motion, float t) noexcept;

// Where a draw is between two frames, in eye space, when the camera moved by `camera`: its own motion is
// blended in the older frame's eye space and the camera's motion is followed along its arcs.
[[nodiscard]] Matrix blend_eye(const Matrix &older, const Matrix &newer, const RigidMotion &camera,
                               float t) noexcept;

} // namespace portablekit::gpu::interpolation
