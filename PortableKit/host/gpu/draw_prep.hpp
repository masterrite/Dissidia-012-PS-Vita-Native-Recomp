// A GE draw call made ready for a simple GPU: triangles in clip space with every per-vertex computation the
// GE does already done on the CPU, and the fragment and output state reduced to a few fields.
//
// This is the part of a renderer that knows the PSP and nothing about the host's graphics API.
#pragma once

#include "gpu/ge_state.hpp"

#include <cstdint>
#include <vector>

namespace portablekit::gpu {

// Clip space as OpenGL has it: x and y in [-w, w] with y up, z in [-w, w] from near to far.
struct PreparedVertex {
    float x, y, z, w;
    float u, v;            // normalised texture coordinates
    std::uint32_t color;   // 0xAABBGGRR: the lit or vertex colour
    std::uint32_t extra;   // 0xFFBBGGRR: separate specular in rgb, fog factor (255 clear) in a
};

// Blend factors after resolving the GE's fixed colours.
enum class Factor : std::uint8_t {
    Zero, One, SourceColor, InverseSourceColor, DestinationColor, InverseDestinationColor,
    SourceAlpha, InverseSourceAlpha, DestinationAlpha, InverseDestinationAlpha,
    Constant, InverseConstant,
};

struct PreparedDraw {
    std::vector<PreparedVertex> vertices;
    std::vector<std::uint16_t> indices;  // a triangle list

    // Fragment program selection.
    bool textured{};
    std::uint8_t texture_function{};  // 0 modulate, 1 decal, 2 blend, 3 replace
    bool texture_rgb_only{};          // the texture gives no alpha
    bool color_double{};
    bool fog{};
    bool separate_specular{};         // extra.rgb is not black somewhere
    std::uint8_t alpha_function{};    // 0: no test (none, or "always"); 1 "never" (the draw is left out); 2-7 the GE's
    std::uint8_t alpha_reference{};
    bool double_alpha{};              // the blend reads twice the source alpha
    std::uint32_t fog_color{};        // 0x00BBGGRR

    // Sampler.
    bool clamp_u{}, clamp_v{}, linear{};

    // Output state.
    bool blend{};
    Factor source_factor{Factor::One}, destination_factor{Factor::Zero};
    std::uint8_t blend_equation{};    // 0 add, 1 subtract, 2 reverse subtract, 3 min, 4 max, 5 absolute difference
    std::uint32_t blend_constant{};   // 0x00BBGGRR, for Factor::Constant
    std::uint8_t color_mask{0xFu};    // bits: 1 r, 2 g, 4 b, 8 a
    bool depth_test{}, depth_write{};
    std::uint8_t depth_function{};    // the GE's: 0 never, 1 always, 2 ==, 3 !=, 4 <, 5 <=, 6 >, 7 >=
    bool cull{};
    bool front_clockwise{};           // the faces kept are clockwise on the screen (else counter-clockwise)
    std::uint32_t scissor_x1{}, scissor_y1{}, scissor_x2{479u}, scissor_y2{271u};  // inclusive, PSP pixels
};

// Fills `out` from `call`.
bool prepare_draw(const DrawCall &call, PreparedDraw &out);
// The fragment and output state alone, for a renderer that transforms the vertices itself: `fogged` and
// `specular` say whether its vertices carry a fog factor and a separate specular colour.
void prepare_draw_state(const DrawCall &call, PreparedDraw &out, bool fogged, bool specular);

// A 2D or clear-mode draw without vertex colours is drawn in the material colour even when the lighting
// enable is left on (graphics test 244; on by default). Off: such a draw takes the vertices' default white
// while lighting is on, as before test 244.
void set_unlit_material(bool on);
[[nodiscard]] bool unlit_material();

} // namespace portablekit::gpu
