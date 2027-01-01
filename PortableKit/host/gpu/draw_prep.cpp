// See draw_prep.hpp.

#include "gpu/draw_prep.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace portablekit::gpu {
namespace {

using Mat = std::array<float, 16>;  // column-major, as the GE's matrices

Mat multiply(const Mat &a, const Mat &b) {
    Mat out{};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            out[col * 4 + row] = a[row] * b[col * 4] + a[4 + row] * b[col * 4 + 1] + a[8 + row] * b[col * 4 + 2] +
                                 a[12 + row] * b[col * 4 + 3];
    return out;
}

struct Vec3 {
    float x{}, y{}, z{};
};
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
// A unit vector, or for a zero one, as the shader takes it.
Vec3 unit(Vec3 v) {
    const float squared = dot(v, v);
    return squared > 0.0f ? v * (1.0f / std::sqrt(squared)) : Vec3{0.0f, 0.0f, 1.0f};
}
Vec3 rgb(std::uint32_t color) {
    return {static_cast<float>(color & 0xFFu) / 255.0f, static_cast<float>((color >> 8u) & 0xFFu) / 255.0f,
            static_cast<float>((color >> 16u) & 0xFFu) / 255.0f};
}
Vec3 transform_point(const Mat &m, Vec3 p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}
Vec3 transform_direction(const Mat &m, Vec3 d) {
    return {m[0] * d.x + m[4] * d.y + m[8] * d.z, m[1] * d.x + m[5] * d.y + m[9] * d.z,
            m[2] * d.x + m[6] * d.y + m[10] * d.z};
}
std::uint32_t pack_unit(float value) {
    // Rounds as lround does for these values, without the call.
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return 255u;
    return static_cast<std::uint32_t>(value * 255.0f + 0.5f);
}
// x to the power p for x in [0, 1]: whole powers, which is what games set, by squaring; std::pow is slow
// where there is no fast one.
float power_of(float x, float p) {
    if (x <= 0.0f) return p == 0.0f ? 1.0f : 0.0f;
    if (p >= 0.0f && p <= 1024.0f && p == static_cast<float>(static_cast<int>(p))) {
        float result = 1.0f;
        for (unsigned n = static_cast<unsigned>(p); n != 0u; n >>= 1u) {
            if (n & 1u) result *= x;
            x *= x;
        }
        return result;
    }
    return std::pow(x, p);
}
std::uint32_t pack_rgb(Vec3 c) { return pack_unit(c.x) | pack_unit(c.y) << 8u | pack_unit(c.z) << 16u; }

Factor resolve_factor(std::uint32_t factor, std::uint32_t fixed, bool source) {
    switch (factor) {
    // Factor 0 names the other pixel's colour.
    case 0u: return source ? Factor::DestinationColor : Factor::SourceColor;
    case 1u: return source ? Factor::InverseDestinationColor : Factor::InverseSourceColor;
    case 2u: case 6u: return Factor::SourceAlpha;  // 6, 7: doubled in the fragment program
    case 3u: case 7u: return Factor::InverseSourceAlpha;
    case 4u: case 8u: return Factor::DestinationAlpha;
    case 5u: case 9u: return Factor::InverseDestinationAlpha;
    default: {
        const std::uint32_t colour = fixed & 0x00FFFFFFu;
        if (colour == 0x00FFFFFFu) return Factor::One;
        if (colour == 0u) return Factor::Zero;
        return Factor::Constant;
    }
    }
}

// The channels a draw may write: a channel is kept when every one of its bits in the frame buffer's format is
// masked.
std::uint8_t write_mask(std::uint32_t format, std::uint32_t color_mask, std::uint32_t alpha_mask) {
    if (color_mask == 0u && alpha_mask == 0u) return 0xFu;
    const auto open = [](std::uint32_t mask, std::uint32_t bits) { return (mask & bits) != bits; };
    switch (format) {
    case 0u:
        return (open(color_mask, 0x001Fu) ? 1u : 0u) | (open(color_mask, 0x07E0u) ? 2u : 0u) |
               (open(color_mask, 0xF800u) ? 4u : 0u) | 8u;
    case 1u:
        return (open(color_mask, 0x001Fu) ? 1u : 0u) | (open(color_mask, 0x03E0u) ? 2u : 0u) |
               (open(color_mask, 0x7C00u) ? 4u : 0u) | (open(color_mask, 0x8000u) ? 8u : 0u);
    case 2u:
        return (open(color_mask, 0x000Fu) ? 1u : 0u) | (open(color_mask, 0x00F0u) ? 2u : 0u) |
               (open(color_mask, 0x0F00u) ? 4u : 0u) | (open(color_mask, 0xF000u) ? 8u : 0u);
    default:
        return (open(color_mask, 0x0000FFu) ? 1u : 0u) | (open(color_mask, 0x00FF00u) ? 2u : 0u) |
               (open(color_mask, 0xFF0000u) ? 4u : 0u) | (open(alpha_mask, 0xFFu) ? 8u : 0u);
    }
}

// What the draw's vertices are computed with.
struct Shading {
    const DrawCall &call;
    bool lit{}, env_map{}, fogged{}, use_material{};
    Mat world_view{}, transform{};
    // The GE's viewport as an affine map of clip space.
    float xs{1.0f}, xo{}, ys{1.0f}, yo{}, zs{1.0f}, zo{};
    float u_scale{1.0f}, v_scale{1.0f}, u_offset{}, v_offset{};
    bool any_specular{};
    // Lighting, worked out once a draw.
    struct Light {
        std::uint32_t type{}, kind{};
        Vec3 position{}, towards{}, axis{};  // `towards`: the unit vector to a directional light
        Vec3 ambient{}, diffuse{}, specular{};
        float attenuation[3]{};
        float spot_cutoff{}, spot_exponent{};
        Vec3 half_vector{};                  // of a directional light
    };
    Light lights[4]{};
    unsigned light_count{};
    Vec3 emissive{}, scene_ambient{}, material_ambient{}, material_diffuse{}, material_specular{};
    float material_alpha{1.0f}, scene_alpha{1.0f}, power{};
    bool ambient_from_vertex{}, diffuse_from_vertex{}, specular_from_vertex{};
    bool needs_world_position{};
};

void prepare_lighting(Shading &s) {
    const DrawCall &call = s.call;
    const LightingState &state = call.lighting;
    const std::uint32_t mask = state.material_update;
    s.ambient_from_vertex = call.has_vertex_color && (mask & 1u) != 0u;
    s.diffuse_from_vertex = call.has_vertex_color && (mask & 2u) != 0u;
    s.specular_from_vertex = call.has_vertex_color && (mask & 4u) != 0u;
    s.material_ambient = rgb(call.material_color);
    s.material_alpha = static_cast<float>(call.material_color >> 24u) / 255.0f;
    s.material_diffuse = rgb(state.material_diffuse);
    s.material_specular = rgb(state.material_specular);
    s.emissive = rgb(state.material_emissive);
    s.scene_ambient = rgb(state.ambient_color);
    s.scene_alpha = static_cast<float>(state.ambient_alpha & 0xFFu) / 255.0f;
    s.power = state.specular_power;
    s.light_count = 0u;
    for (const LightState &light : state.lights) {
        if (!light.enabled) continue;
        Shading::Light &l = s.lights[s.light_count++];
        l.type = light.type;
        l.kind = light.kind;
        l.position = {light.position[0], light.position[1], light.position[2]};
        l.towards = unit(l.position);
        l.half_vector = unit(l.towards + Vec3{0.0f, 0.0f, 1.0f});
        l.axis = unit({light.direction[0], light.direction[1], light.direction[2]});
        l.ambient = rgb(light.ambient);
        l.diffuse = rgb(light.diffuse);
        l.specular = rgb(light.specular);
        l.attenuation[0] = light.attenuation[0];
        l.attenuation[1] = light.attenuation[1];
        l.attenuation[2] = light.attenuation[2];
        l.spot_cutoff = light.spot_cutoff;
        l.spot_exponent = light.spot_exponent;
        if (l.type != 0u) s.needs_world_position = true;
    }
}

void light_vertex(const Shading &s, const Vertex &in, Vec3 normal, std::uint32_t &color,
                  std::uint32_t &specular_out) {
    const DrawCall &call = s.call;
    Vec3 vertex_rgb{};
    float vertex_alpha = 1.0f;
    if (s.ambient_from_vertex || s.diffuse_from_vertex || s.specular_from_vertex) {
        vertex_rgb = rgb(in.color);
        vertex_alpha = static_cast<float>(in.color >> 24u) / 255.0f;
    }
    const Vec3 ambient_material = s.ambient_from_vertex ? vertex_rgb : s.material_ambient;
    const float ambient_alpha = s.ambient_from_vertex ? vertex_alpha : s.material_alpha;
    const Vec3 diffuse_material = s.diffuse_from_vertex ? vertex_rgb : s.material_diffuse;
    const Vec3 specular_material = s.specular_from_vertex ? vertex_rgb : s.material_specular;
    const float power = s.power;

    Vec3 world_position{};
    if (s.needs_world_position)
        world_position = transform_point(call.world, {in.position[0], in.position[1], in.position[2]});

    Vec3 sum = s.emissive + s.scene_ambient * ambient_material;
    Vec3 specular{};
    for (unsigned i = 0; i < s.light_count; ++i) {
        const Shading::Light &light = s.lights[i];
        Vec3 to_light = light.towards;
        Vec3 half_vector = light.half_vector;
        float scale = 1.0f;
        if (light.type != 0u) {
            to_light = light.position - world_position;
            const float distance = std::sqrt(dot(to_light, to_light));
            const float k = light.attenuation[0] + light.attenuation[1] * distance +
                            light.attenuation[2] * distance * distance;
            scale = std::clamp(1.0f / std::max(k, 1e-20f), 0.0f, 1.0f);
            to_light = unit(to_light);
            if (light.type == 2u) {
                const float angle = dot(light.axis, to_light * -1.0f);
                scale *= angle >= light.spot_cutoff ? power_of(std::max(angle, 0.0f), light.spot_exponent) : 0.0f;
            }
        }
        const float n_dot_l = dot(normal, to_light);
        float diffuse = std::max(n_dot_l, 0.0f);
        if (light.kind == 2u) diffuse = power_of(diffuse, power);
        sum = sum + (light.ambient * ambient_material + light.diffuse * diffuse_material * diffuse) * scale;
        if (light.kind == 1u && n_dot_l >= 0.0f) {
            if (light.type != 0u) half_vector = unit(to_light + Vec3{0.0f, 0.0f, 1.0f});
            specular = specular + light.specular * specular_material *
                                      (power_of(std::max(dot(normal, half_vector), 0.0f), power) * scale);
        }
    }
    const float alpha = s.scene_alpha * ambient_alpha;
    if (call.lighting.mode == 1u) {
        specular_out = pack_rgb(specular);
    } else {
        sum = sum + specular;
        specular_out = 0u;
    }
    color = pack_rgb(sum) | pack_unit(alpha) << 24u;
}

PreparedVertex shade(Shading &s, const Vertex &in) {
    const DrawCall &call = s.call;
    PreparedVertex out{};
    std::uint32_t color = s.use_material ? call.material_color : in.color;
    std::uint32_t specular = 0u;
    float fog = 1.0f;
    float u = in.texcoord[0], v = in.texcoord[1];
    if (call.through) {
        out.x = in.position[0] / 240.0f - 1.0f;
        out.y = 1.0f - in.position[1] / 136.0f;
        out.z = std::clamp(in.position[2] / 65535.0f, 0.0f, 1.0f) * 2.0f - 1.0f;
        out.w = 1.0f;
    } else {
        const Vec3 position{in.position[0], in.position[1], in.position[2]};
        if (s.lit || s.env_map) {
            Vec3 normal = unit(transform_direction(call.world, {in.normal[0], in.normal[1], in.normal[2]}));
            if (dot(Vec3{in.normal[0], in.normal[1], in.normal[2]}, {in.normal[0], in.normal[1], in.normal[2]}) == 0.0f)
                normal = {0.0f, 0.0f, 1.0f};
            if (s.env_map) {
                Vec3 mapped = normal;
                if (call.lighting.reverse_normals) mapped = mapped * -1.0f;
                const LightState &lu = call.lighting.lights[call.texture_env_lights & 3u];
                const LightState &lv = call.lighting.lights[(call.texture_env_lights >> 8u) & 3u];
                u = 0.5f * (1.0f + dot(mapped, unit({lu.position[0], lu.position[1], lu.position[2]})));
                v = 0.5f * (1.0f + dot(mapped, unit({lv.position[0], lv.position[1], lv.position[2]})));
            }
            if (s.lit) {
                if (call.lighting.reverse_normals) normal = normal * -1.0f;
                light_vertex(s, in, normal, color, specular);
            }
        }
        if (s.fogged) {
            const Mat &m = s.world_view;
            const float view_z = m[2] * position.x + m[6] * position.y + m[10] * position.z + m[14];
            fog = (view_z + call.fog.end) * call.fog.scale;
        }
        const Mat &m = s.transform;
        const float cx = m[0] * position.x + m[4] * position.y + m[8] * position.z + m[12];
        const float cy = m[1] * position.x + m[5] * position.y + m[9] * position.z + m[13];
        const float cz = m[2] * position.x + m[6] * position.y + m[10] * position.z + m[14];
        const float cw = m[3] * position.x + m[7] * position.y + m[11] * position.z + m[15];
        out.x = cx * s.xs + cw * s.xo;
        out.y = cy * s.ys + cw * s.yo;
        out.z = cz * s.zs + cw * s.zo;
        out.w = cw;
    }
    out.u = u * s.u_scale + s.u_offset;
    out.v = v * s.v_scale + s.v_offset;
    out.color = color;
    out.extra = (specular & 0x00FFFFFFu) | pack_unit(fog) << 24u;
    if ((specular & 0x00FFFFFFu) != 0u) s.any_specular = true;
    return out;
}

// A line as a quad: as the PSP draws it, one of its pixels wide across the direction the line is less steep in, and
// at least one long.
void add_line(PreparedVertex a, PreparedVertex b, PreparedDraw &out) {
    constexpr float kNear = 1e-4f, kPixelX = 2.0f / 480.0f, kPixelY = 2.0f / 272.0f;
    if (!(a.w > kNear) && !(b.w > kNear)) return;
    if (!std::isfinite(a.x + a.y + a.z + a.w + b.x + b.y + b.z + b.w)) return;
    if (!(a.w > kNear) || !(b.w > kNear)) {   // one end is behind the camera: cut there
        PreparedVertex &behind = a.w > kNear ? b : a;
        const PreparedVertex &front = a.w > kNear ? a : b;
        const float t = (kNear - front.w) / (behind.w - front.w);
        const auto mix = [t](float from, float to) { return from + (to - from) * t; };
        behind.x = mix(front.x, behind.x), behind.y = mix(front.y, behind.y), behind.z = mix(front.z, behind.z);
        behind.u = mix(front.u, behind.u), behind.v = mix(front.v, behind.v), behind.w = kNear;
    }
    const float across = (b.x / b.w - a.x / a.w) / kPixelX, down = (b.y / b.w - a.y / a.w) / kPixelY;
    const bool flat = std::fabs(across) >= std::fabs(down);
    const float length = flat ? across : down;
    float &from = flat ? a.x : a.y, &to = flat ? b.x : b.y;
    const float pixel = flat ? kPixelX : kPixelY;
    if (std::fabs(length) < 1.0f) {
        const float more = (length < 0.0f ? -0.5f : 0.5f) * (1.0f - std::fabs(length)) * pixel;
        from -= more * a.w;
        to += more * b.w;
    }
    const auto base = static_cast<std::uint16_t>(out.vertices.size());
    const auto side = [&](PreparedVertex v, float half) {
        if (flat) v.y += half * kPixelY * v.w;
        else v.x += half * kPixelX * v.w;
        out.vertices.push_back(v);
    };
    side(a, -0.5f), side(b, -0.5f), side(b, 0.5f), side(a, 0.5f);
    for (const int k : {0, 1, 2, 0, 2, 3}) out.indices.push_back(static_cast<std::uint16_t>(base + k));
}

} // namespace

void prepare_draw_state(const DrawCall &call, PreparedDraw &out, bool fogged, bool specular) {
    // Fragment program.
    out.textured = call.texture.enabled && !call.clear_mode;
    out.texture_function = static_cast<std::uint8_t>(std::min(call.texture.function, 3u));
    out.texture_rgb_only = !call.texture.alpha_from_texture;
    out.color_double = call.texture.color_double;
    out.fog = fogged;
    out.fog_color = call.fog.color;
    out.separate_specular = specular;
    // The GE's functions: 0 never, 1 always, 2 equal, 3 not equal, 4 less, 5 less or equal, 6 greater, 7
    // greater or equal.
    const bool tested = !call.clear_mode && call.alpha_test.enabled;
    const std::uint32_t function = call.alpha_test.function & 7u;
    out.alpha_function = !tested || function == 1u ? std::uint8_t{0} : function == 0u ? std::uint8_t{1} : static_cast<std::uint8_t>(function);
    out.alpha_reference = static_cast<std::uint8_t>(call.alpha_test.reference & 0xFFu);
    out.clamp_u = call.texture.wrap_s != 0u;
    out.clamp_v = call.texture.wrap_t != 0u;
    out.linear = (call.texture.mag_filter & 1u) != 0u;

    // Output state.
    out.scissor_x1 = call.viewport.scissor_x1;
    out.scissor_y1 = call.viewport.scissor_y1;
    out.scissor_x2 = call.viewport.scissor_x2;
    out.scissor_y2 = call.viewport.scissor_y2;
    if (call.clear_mode) {
        out.blend = false;
        out.depth_test = true;
        out.depth_function = 1u;
        out.depth_write = (call.clear_flags & 4u) != 0u;
        out.cull = false;
        out.color_mask = static_cast<std::uint8_t>(((call.clear_flags & 1u) ? 7u : 0u) | ((call.clear_flags & 2u) ? 8u : 0u));
        out.double_alpha = false;
    } else {
        out.blend = call.blend.enabled;
        out.source_factor = resolve_factor(call.blend.source_factor, call.blend.fixed_source, true);
        out.destination_factor = resolve_factor(call.blend.destination_factor, call.blend.fixed_destination, false);
        out.blend_constant = call.blend.fixed_source & 0x00FFFFFFu;
        if (out.source_factor == Factor::Constant && out.destination_factor == Factor::Constant) {
            if (((call.blend.fixed_source + call.blend.fixed_destination) & 0x00FFFFFFu) == 0x00FFFFFFu)
                out.destination_factor = Factor::InverseConstant;
        } else if (out.destination_factor == Factor::Constant) {
            out.blend_constant = call.blend.fixed_destination & 0x00FFFFFFu;
        }
        out.blend_equation = static_cast<std::uint8_t>(call.blend.equation);
        out.double_alpha = out.blend && (call.blend.source_factor == 6u || call.blend.source_factor == 7u ||
                                         call.blend.destination_factor == 6u || call.blend.destination_factor == 7u);
        out.depth_test = call.depth.test_enabled;
        out.depth_write = call.depth.write_enabled;
        out.depth_function = static_cast<std::uint8_t>(call.depth.function);
        out.cull = call.culling_enabled && !call.through && call.primitive != PrimitiveType::Sprites &&
                   call.primitive != PrimitiveType::Lines && call.primitive != PrimitiveType::LineStrip;
        out.front_clockwise = call.cull_clockwise;
        out.color_mask = 0xFu;
    }
    out.color_mask &= write_mask(call.target.color_format, call.pixel_mask_color, call.pixel_mask_alpha);
    // The stencil lives in the frame buffer's alpha: a draw that tests it leaves the alpha channel alone.
    if (!call.clear_mode && call.stencil.test_enabled && call.target.color_format != 0u) out.color_mask &= 7u;
}

bool prepare_draw(const DrawCall &call, PreparedDraw &out) {
    out.vertices.clear();
    out.indices.clear();
    if (call.vertices.empty()) return false;
    if (call.primitive == PrimitiveType::Points) return false;

    Shading s{call};
    s.lit = call.lighting_enabled && !call.through && !call.clear_mode;
    s.env_map = (call.texture_map & 3u) == 2u && call.texture.enabled && !call.through && !call.clear_mode;
    s.fogged = call.fog.enabled && !call.through && !call.clear_mode;
    // Without vertex colours an unlit draw is in the material's colour. A 2D or clear-mode draw is never lit,
    // whatever the lighting enable says (the EX Burst flash is 2D with lighting left on by the 3D scene).
    s.use_material = !call.has_vertex_color && !s.lit;
    if (s.lit) prepare_lighting(s);
    if (!call.through) {
        s.world_view = multiply(call.view, call.world);
        s.transform = multiply(call.projection, s.world_view);
        const ViewportState &vp = call.viewport;
        if (vp.x_scale != 0.0f && vp.y_scale != 0.0f) {
            // screen = ndc * scale + offset - region origin, then to [-1, 1] with y up and depth over the
            // 16-bit range.
            s.xs = vp.x_scale / 240.0f;
            s.xo = (vp.x_offset - vp.offset_x) / 240.0f - 1.0f;
            s.ys = -vp.y_scale / 136.0f;
            s.yo = 1.0f - (vp.y_offset - vp.offset_y) / 136.0f;
            if (vp.z_scale != 0.0f) {
                s.zs = 2.0f * vp.z_scale / 65535.0f;
                s.zo = 2.0f * vp.z_offset / 65535.0f - 1.0f;
            }
        }
    }
    if (call.through && call.texture.width != 0u) {
        s.u_scale = 1.0f / static_cast<float>(call.texture.width);
        s.v_scale = 1.0f / static_cast<float>(call.texture.height);
    } else if (!call.through) {
        s.u_scale = call.texture.scale_u;
        s.v_scale = call.texture.scale_v;
        if (!s.env_map) {
            s.u_offset = call.texture.offset_u;
            s.v_offset = call.texture.offset_v;
        }
    }

    const std::size_t count = call.indices.empty() ? call.vertices.size() : call.indices.size();
    const auto source = [&](std::size_t i) -> const Vertex & {
        return call.indices.empty() ? call.vertices[i] : call.vertices[std::min<std::size_t>(call.indices[i], call.vertices.size() - 1u)];
    };

    if (call.primitive == PrimitiveType::Sprites) {
        // Two vertices are opposite corners; the second one's colour, depth and normal cover the rectangle.
        for (std::size_t i = 0; i + 1u < count; i += 2u) {
            if (out.vertices.size() + 4u > 0xFFFFu) break;
            Vertex a = source(i);
            const Vertex &b = source(i + 1u);
            a.color = b.color;
            a.normal = b.normal;
            if (call.through) a.position[2] = b.position[2];
            PreparedVertex pa = shade(s, a), pb = shade(s, b);
            if (!call.through) {
                if (!(pa.w > 1e-6f) || !(pb.w > 1e-6f)) continue;
                pa.x /= pa.w; pa.y /= pa.w;
                pb.x /= pb.w; pb.y /= pb.w; pb.z /= pb.w;
                pa.z = pb.z;
                pa.w = pb.w = 1.0f;
                pa.extra = pb.extra;
            }
            PreparedVertex top_right = pb, bottom_left = pa;
            top_right.y = pa.y; top_right.v = pa.v;
            bottom_left.y = pb.y; bottom_left.v = pb.v;
            const auto base = static_cast<std::uint16_t>(out.vertices.size());
            out.vertices.insert(out.vertices.end(), {pa, top_right, pb, bottom_left});
            for (const int k : {0, 1, 2, 0, 2, 3}) out.indices.push_back(static_cast<std::uint16_t>(base + k));
        }
    } else if (call.primitive == PrimitiveType::Lines || call.primitive == PrimitiveType::LineStrip) {
        const std::size_t step = call.primitive == PrimitiveType::Lines ? 2u : 1u;
        for (std::size_t i = 0; i + 1u < count; i += step) {
            if (out.vertices.size() + 4u > 0xFFFFu) break;
            add_line(shade(s, source(i)), shade(s, source(i + 1u)), out);
        }
    } else {
        if (call.vertices.size() > 0xFFFFu) return false;
        out.vertices.reserve(call.vertices.size());
        for (const Vertex &vertex : call.vertices) out.vertices.push_back(shade(s, vertex));
        const auto index = [&](std::size_t i) {
            return static_cast<std::uint16_t>(
                call.indices.empty() ? i : std::min<std::size_t>(call.indices[i], call.vertices.size() - 1u));
        };
        switch (call.primitive) {
        case PrimitiveType::Triangles:
            for (std::size_t i = 0; i + 2u < count; i += 3u)
                for (std::size_t k = 0; k < 3u; ++k) out.indices.push_back(index(i + k));
            break;
        case PrimitiveType::TriangleStrip:
            for (std::size_t i = 0; i + 2u < count; ++i) {
                const bool odd = (i & 1u) != 0u;
                out.indices.push_back(index(i));
                out.indices.push_back(index(odd ? i + 2u : i + 1u));
                out.indices.push_back(index(odd ? i + 1u : i + 2u));
            }
            break;
        case PrimitiveType::TriangleFan:
            for (std::size_t i = 1u; i + 1u < count; ++i) {
                out.indices.push_back(index(0u));
                out.indices.push_back(index(i));
                out.indices.push_back(index(i + 1u));
            }
            break;
        default:
            break;
        }
    }
    if (out.indices.empty()) return false;

    prepare_draw_state(call, out, s.fogged, s.any_specular);
    return true;
}

} // namespace portablekit::gpu
