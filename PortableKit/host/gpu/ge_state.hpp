#pragma once

#include <atomic>

#include "psprecomp/guest_memory.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <functional>
#include <vector>

// Graphics Engine state machine: turns a PSP display list into draw calls with decoded vertices, independent
// of any rendering backend.
namespace portablekit::gpu {

using psprecomp::GuestMemory;

enum class PrimitiveType : std::uint8_t {
    Points = 0,
    Lines = 1,
    LineStrip = 2,
    Triangles = 3,
    TriangleStrip = 4,
    TriangleFan = 5,
    Sprites = 6,
};

enum class TextureFormat : std::uint8_t {
    Rgba5650 = 0,
    Rgba5551 = 1,
    Rgba4444 = 2,
    Rgba8888 = 3,
    Clut4 = 4,
    Clut8 = 5,
    Clut16 = 6,
    Clut32 = 7,
    Dxt1 = 8,
    Dxt3 = 9,
    Dxt5 = 10,
};

// One decoded vertex in the format the backend consumes.
struct Vertex {
    std::array<float, 4> position{0.0f, 0.0f, 0.0f, 1.0f};  // object or screen space
    std::array<float, 3> normal{};
    std::array<float, 2> texcoord{};
    std::uint32_t color{0xFFFFFFFFu};
};

struct TextureState {
    bool enabled{};
    std::uint32_t address{};
    std::uint32_t buffer_width{};
    std::uint16_t width{};
    std::uint16_t height{};
    TextureFormat format{TextureFormat::Rgba5650};
    bool swizzled{};
    std::uint32_t clut_address{};
    std::uint32_t clut_format{};
    std::uint32_t clut_shift{};
    std::uint32_t clut_mask{};
    std::uint32_t clut_offset{};
    std::uint32_t clut_format_word{0xC5000000u};
    std::uint32_t clut_load_bytes{};
    std::uint32_t clut_max_bytes{};
    std::uint32_t function{};        // TFX: modulate/decal/blend/replace/add
    bool alpha_from_texture{};       // TCC
    bool color_double{};             // TFUNC bit 16: the textured colour times two
    std::uint32_t min_filter{};
    std::uint32_t mag_filter{};
    std::uint32_t wrap_s{};
    std::uint32_t wrap_t{};
    // Texture coordinate scale and offset.
    float scale_u{1.0f};
    float scale_v{1.0f};
    float offset_u{};
    float offset_v{};
};

struct RenderTarget {
    std::uint32_t color_address{};
    std::uint32_t color_stride{512u};
    std::uint32_t color_format{};  // 0:5650 1:5551 2:4444 3:8888
    std::uint32_t depth_address{};
    std::uint32_t depth_stride{512u};
};

struct BlendState {
    bool enabled{};
    std::uint32_t source_factor{};
    std::uint32_t destination_factor{};
    std::uint32_t equation{};
    std::uint32_t fixed_source{};
    std::uint32_t fixed_destination{};
};

struct DepthState {
    bool test_enabled{};
    bool write_enabled{true};
    std::uint32_t function{};
    std::uint16_t range_near{};
    std::uint16_t range_far{0xFFFFu};
};

struct AlphaTestState {
    bool enabled{};
    std::uint32_t function{};
    std::uint32_t reference{};
    std::uint32_t mask{0xFFu};
};

// The stencil test and its operations.
struct StencilState {
    bool test_enabled{};
    std::uint32_t function{1u};
    std::uint32_t reference{};
    std::uint32_t mask{0xFFu};
    std::uint32_t fail{};
    std::uint32_t depth_fail{};
    std::uint32_t pass{};
};

struct ViewportState {
    float x_scale{}, y_scale{}, z_scale{};
    float x_offset{}, y_offset{}, z_offset{};
    std::uint32_t scissor_x1{}, scissor_y1{}, scissor_x2{479u}, scissor_y2{271u};
    float offset_x{}, offset_y{};  // screen-space origin, 16 bits with 4 fractional
};

// One of the GE's four lights.
struct LightState {
    bool enabled{};
    std::uint32_t kind{};         // bits 0..1: diffuse, diffuse + specular, powered diffuse
    std::uint32_t type{};         // bits 8..9: directional, point, spot
    std::array<float, 3> position{};   // the direction towards the light, for a directional one
    std::array<float, 3> direction{};  // spot axis
    std::array<float, 3> attenuation{1.0f, 0.0f, 0.0f};  // constant, linear, quadratic
    float spot_exponent{};
    float spot_cutoff{};          // cosine of the cone's half angle
    std::uint32_t ambient{};      // 0x00BBGGRR, as every colour register
    std::uint32_t diffuse{};
    std::uint32_t specular{};
};

// Material and light registers a lit draw is evaluated with.
struct LightingState {
    std::uint32_t material_update{};     // 0x53: which terms the vertex colour replaces
    std::uint32_t material_emissive{};   // 0x54
    std::uint32_t material_diffuse{};    // 0x56
    std::uint32_t material_specular{};   // 0x57
    float specular_power{1.0f};          // 0x5B
    std::uint32_t ambient_color{};       // 0x5C: global ambient light
    std::uint32_t ambient_alpha{0xFFu};  // 0x5D
    std::uint32_t mode{};                // 0x5E: 1 keeps specular apart, added after texturing
    bool reverse_normals{};              // 0x51
    std::array<LightState, 4> lights{};
};

struct FogState {
    bool enabled{};
    float end{};    // 0xCD: fog is complete at this view distance
    float scale{};  // 0xCE: 1 / (end - start)
    std::uint32_t color{};
};

// A draw call: decoded vertices plus the state they are drawn with.
struct DrawCall {
    PrimitiveType primitive{};
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;  // empty when the draw is not indexed
    bool through{};                      // vertices are already in screen space
    TextureState texture;
    RenderTarget target;
    BlendState blend;
    DepthState depth;
    AlphaTestState alpha_test;
    StencilState stencil;
    ViewportState viewport;
    bool culling_enabled{};
    bool cull_clockwise{};
    bool clear_mode{};                   // CLEARMODE is active for this draw
    std::uint32_t clear_flags{};         // CLEARMODE bits 8..10: color, alpha/stencil, depth
    std::uint32_t pixel_mask_color{};    // 0xE8: frame-buffer bits not written (see pixel_write_mask)
    std::uint32_t pixel_mask_alpha{};    // 0xE9
    std::uint32_t vertex_type{};
    std::uint32_t vertex_address{};
    std::uint32_t index_address{};
    std::uint32_t primitive_count{};
    std::uint32_t material_color{0xFFFFFFFFu};
    bool lighting_enabled{};
    bool has_vertex_color{};             // the vertex type carries a colour
    LightingState lighting;
    FogState fog;
    // Change counters: environment_version moves whenever a register behind the lights, the global ambient
    // colour or the fog parameters is written, material_version whenever one behind the material is.
    std::uint64_t environment_version{};
    std::uint64_t material_version{};
    std::array<float, 16> world{};
    std::array<float, 16> view{};
    std::array<float, 16> projection{};
    std::array<float, 16> texture_matrix{};
    // Texture coordinate generation: 0xC0 and 0xC1, as the game wrote them.
    std::uint32_t texture_map{};
    std::uint32_t texture_env_lights{};
    std::uint64_t state_version{};
    // As state_version, but it does not move for the matrices or the lights' values, or for a command that
    // sets a register to what it already held: equal values mean the same programs, texture and blending.
    std::uint64_t program_version{};
    const std::uint8_t *raw_vertices{};
    std::uint32_t raw_count{};
    std::uint32_t raw_stride{};
    const float *bone_matrices{};
};

// Where each field of a vertex of `vertex_type` lies in its bytes, as decode_vertices reads them;
// kNoVertexField when the type has none.
inline constexpr std::uint32_t kNoVertexField = 0xFFFFFFFFu;
struct VertexFormat {
    std::uint32_t stride{};  // of one morph target
    std::uint32_t weight_offset{kNoVertexField};
    std::uint32_t texcoord_offset{kNoVertexField};
    std::uint32_t color_offset{kNoVertexField};
    std::uint32_t normal_offset{kNoVertexField};
    std::uint32_t position_offset{kNoVertexField};
};
[[nodiscard]] VertexFormat vertex_format(std::uint32_t vertex_type) noexcept;

// A GE block transfer: a rectangle of `width` x `height` pixels of `bytes_per_pixel` bytes copied from one
// buffer to another, each with its own row length in pixels.
struct BlockTransfer {
    std::uint32_t source{};
    std::uint32_t source_stride{};
    std::uint32_t source_x{};
    std::uint32_t source_y{};
    std::uint32_t destination{};
    std::uint32_t destination_stride{};
    std::uint32_t destination_x{};
    std::uint32_t destination_y{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t bytes_per_pixel{};
};

// Executes display lists and reports the draw calls they produce.
enum class ReaderStage : std::uint8_t { Commands, State, Indices, Vertices, Handoff, Waiting, Count };
extern std::atomic<std::uint8_t> g_reader_stage;
inline void reader_stage(ReaderStage stage) noexcept {
    g_reader_stage.store(static_cast<std::uint8_t>(stage), std::memory_order_relaxed);
}

class GeState {
public:
    using DrawSink = std::function<void(DrawCall &)>;  // (it may take the draw's vertex and index vectors)
    using SignalSink = std::function<void(std::uint32_t signal, std::uint32_t pc)>;
    using TransferSink = std::function<void(const BlockTransfer &)>;
    // A port marker: a NOP whose data has kMarkerTag in its top byte, which a profile writes into a display
    // list to tell the renderer something at that point of the list.
    using MarkerSink = std::function<void(std::uint32_t marker)>;
    static constexpr std::uint32_t kMarkerTag = 0xA5u;
    // A matrix block (D012's "Bypass: model matrices", vita/natives/d012_matrix_bypass.hpp): a NOP whose data
    // is (kMatrixTag << 16) | (kind << 15) | number, then 12 words that are the matrix's floats themselves,
    // already truncated to the GE's 24 bits, in place of a number command and 12 data commands: kind 0 the
    // bone matrices (BOFS = number, then 12 BONE), kind 1 the world matrix (WORLDN = number, then 12 WORLD).
    // Read exactly as those 13 commands would be.
    static constexpr std::uint32_t kMatrixTag = 0xA6u;

    void set_draw_sink(DrawSink sink) { draw_sink_ = std::move(sink); }
    void set_signal_sink(SignalSink sink) { signal_sink_ = std::move(sink); }
    // Block transfers are carried out by the sink, which can write guest memory.
    void set_transfer_sink(TransferSink sink) { transfer_sink_ = std::move(sink); }
    void set_marker_sink(MarkerSink sink) { marker_sink_ = std::move(sink); }
    // On, transformed triangles, strips and fans of one morph target whose vertices lie contiguously in host
    // memory reach the sink undecoded, for the renderer to decode on the GPU. `also_decode` decodes them as
    // well, for checking the GPU's decode.
    void set_fill_every_draw(bool on) noexcept { fill_every_draw_ = on; }
    void set_version_by_change(bool on) noexcept { version_by_change_ = on; }
    void set_raw_vertices(bool raw, bool also_decode = false) noexcept {
        raw_vertices_ = raw;
        raw_also_decoded_ = also_decode;
    }

    // Returns the address execution stopped at; `finished` reports whether the list ended.
    std::uint32_t execute(const GuestMemory &memory, std::uint32_t pc, std::uint32_t stall, bool &finished);

    [[nodiscard]] const RenderTarget &target() const noexcept { return target_; }
    [[nodiscard]] std::uint64_t draw_count() const noexcept { return draw_count_; }
    [[nodiscard]] std::uint32_t view_matrix_source() const noexcept { return view_matrix_source_; }
    [[nodiscard]] std::uint64_t vertex_count() const noexcept { return vertex_count_; }
    [[nodiscard]] std::uint64_t unhandled_command_count() const noexcept { return unhandled_commands_; }
    // Every GE command the state machine ignored, with how often and the first value seen, printed once at
    // the end of a run.
    static void report_ignored_commands();

private:
    // Resolves a display-list address operand against BASE and OFFSET_ADDR.
    [[nodiscard]] std::uint32_t relative_address(std::uint32_t data) const noexcept {
        return (offset_address_ + (base_extended_ | (data & 0x00FFFFFFu))) & 0x0FFFFFFFu;
    }

    void handle_command(const GuestMemory &memory, std::uint32_t command, std::uint32_t data);
    // A matrix block's 12 floats (kMatrixTag), its marker's data first: what its 13 commands would do.
    void matrix_block(const GuestMemory &memory, std::uint32_t marker, const std::uint32_t (&floats)[12]);
    void trace_unhandled(std::uint32_t command, std::uint32_t data);
    void draw_primitive(const GuestMemory &memory, std::uint32_t data);
    // Copies the state every draw is made with into call_.
    void fill_draw_state(DrawCall &call) const;
    // BEZIER and SPLINE: tessellates the surface the control points describe and draws it as triangles.
    void draw_patch(const GuestMemory &memory, std::uint32_t command, std::uint32_t data);

    std::array<std::uint32_t, 256> registers_{};
    RenderTarget target_{};
    TextureState texture_{};
    BlendState blend_{};
    DepthState depth_{};
    AlphaTestState alpha_test_{};
    StencilState stencil_{};
    ViewportState viewport_{};
    bool culling_enabled_{};
    bool cull_clockwise_{};
    bool clear_mode_{};
    std::uint32_t clear_flags_{};
    std::uint32_t pixel_mask_color_{};
    std::uint32_t pixel_mask_alpha_{};
    std::uint32_t material_color_{0xFFFFFFFFu};
    bool lighting_enabled_{};
    LightingState lighting_{};
    FogState fog_{};
    std::uint64_t environment_version_{1u};
    std::uint64_t material_version_{1u};
    std::uint64_t state_version_{1u};  // see DrawCall::state_version
    std::uint64_t program_version_{1u};  // see DrawCall::program_version
    mutable std::uint64_t last_draw_program_version_{0u};  // diagnostics (program_change_report)
    std::uint32_t vertex_type_{};
    std::uint32_t vertex_address_{};
    std::uint32_t index_address_{};
    std::uint32_t base_extended_{};   // BASE: bits 16..19 become address bits 24..27
    std::uint32_t offset_address_{};  // OFFSET_ADDR: added to every relative address
    std::array<float, 16> world_{};
    std::array<float, 16> view_{};
    std::array<float, 16> projection_{};
    std::array<float, 16> texture_matrix_{};
    std::array<float, 96> bone_matrices_{};
    // The GE keeps one auto-incrementing write index per matrix; sharing a single counter lets interleaved
    // uploads scribble over each other.
    std::uint32_t world_write_index_{};
    std::uint32_t view_write_index_{};
    std::uint32_t view_matrix_source_{};
    std::uint32_t projection_write_index_{};
    std::uint32_t texture_write_index_{};
    std::uint32_t bone_write_index_{};

    std::vector<std::uint32_t> call_stack_;
    // Each list entered by a CALL, for the display-list compiler's shadow run: one call in g_shadow_sample is
    // checked; its state at entry, its structure, the commands seen so far at each of its draws, and each
    // draw's state and own fields as decoded.
    struct ListFrame {
        std::uint32_t target{};
        bool shadow{}, blocked{};  // (blocked: a command a replay cannot stand for)
        std::vector<unsigned char> entry;
        std::vector<std::uint32_t> structure;
        std::array<std::uint64_t, 4> seen{};  // (the commands seen so far, a bit each)
        std::vector<std::array<std::uint64_t, 4>> draw_seen;
        std::vector<std::vector<unsigned char>> draw_states;
        std::vector<std::array<std::uint32_t, 4>> draw_fields;  // primitive, count, vertex and index address
        std::uint32_t entry_vertex{}, entry_index{}, entry_base{}, entry_offset{};
        std::uint32_t vertex_how{}, index_how{};
        std::vector<std::uint32_t> draw_how;  // (vertex_how | index_how << 3)
    };
    std::vector<ListFrame> list_frames_;
    const GuestMemory *shadow_memory_ = nullptr;  // (execute's, for building the command table)
    bool shadow_now_ = false;                     // (the shadow run on for this execute)
    void list_enter(std::uint32_t target);
    void list_leave();
    DrawCall pending_{};
    bool pending_active_ = false, pending_listed_ = false, merge_now_ = false;
    std::size_t pending_depth_ = 0u;
    const std::uint8_t *pending_end_ = nullptr;
    void merge_sink(DrawCall &call, std::uint32_t index_type);
    void flush_pending();
    // execute's body: execute hands on a merged draw waiting when it returns normally, and drops it when it
    // throws, never from a destructor.
    std::uint32_t execute_list(const GuestMemory &memory, std::uint32_t pc, std::uint32_t stall, bool &finished);
    void build_command_bytes(const GuestMemory &memory);
    std::vector<unsigned char> shadow_state_bytes() const;
    DrawCall call_;  // reused by draw_primitive for every draw
    // call_ holds the state of this state_version_.
    DrawSink draw_sink_;
    SignalSink signal_sink_;
    TransferSink transfer_sink_;
    MarkerSink marker_sink_;
    std::uint64_t draw_count_{};
    std::uint64_t vertex_count_{};
    std::uint64_t unhandled_commands_{};
    bool raw_vertices_{};
    bool fill_every_draw_ = false;
    bool version_by_change_ = true;
    bool raw_also_decoded_{};
};

// Copies the game makes out of VRAM with the DMA controller, remembered for <prefix>_TRACE_FB_TEXTURES so a
// texture read from a copy can be traced back to the framebuffer it came from.
void note_vram_copy(std::uint32_t destination, std::uint32_t source, std::uint32_t size);

std::string program_change_report(unsigned top = 6u);
// The most recent such copy whose destination holds `address`: its source and destination, or false.
bool find_vram_copy(std::uint32_t address, std::uint32_t &source, std::uint32_t &destination);

// Decodes `count` vertices of the given vertex type starting at `address`.
std::uint32_t decode_vertices(const GuestMemory &memory, std::uint32_t address, std::uint32_t vertex_type,
                              std::uint32_t count, std::vector<Vertex> &out,
                              const float *bone_matrices = nullptr);

// Changes nothing drawn.
struct ShadowCensus {
    std::uint64_t calls{}, with_record{}, replayed_exactly{}, mismatched_calls{}, mismatched_draws{}, draws_checked{};
    std::uint64_t not_compilable{};
    std::uint64_t blocked_by[256]{};
    static constexpr int kFields = 32;
    std::uint64_t by_field[kFields]{};
};
struct ShadowField {
    const char *name;
    std::uint32_t at, size;
};
[[nodiscard]] const std::vector<ShadowField> &shadow_fields();
void set_compiler_shadow(bool on);
[[nodiscard]] bool compiler_shadow_on();
void set_compiler_shadow_sample(std::uint32_t one_in);
[[nodiscard]] ShadowCensus compiler_shadow_take();
void set_merge_draws(bool on);
[[nodiscard]] bool merge_draws_on();
// Words the list reader has read since the last call (for the [reader] line).
[[nodiscard]] std::uint64_t reader_words_take();
// Matrix data the list reader has read since the last call: words read as BONE or WORLD commands, and
// matrix blocks (GeState::kMatrixTag) read as floats.
struct MatrixReads {
    std::uint64_t command_words{}, blocks{};
};
[[nodiscard]] MatrixReads reader_matrix_take();
// A merged run's most bytes of vertices: the resident vertices' limit, so a merged run of static geometry is
// still kept in GPU memory, not copied every frame.
inline constexpr std::size_t kMergedRunMaxBytes = std::size_t{64u} << 10u;
struct MergeCounts {
    std::uint64_t draws_in{}, draws_out{};
};
[[nodiscard]] MergeCounts merge_counts_take();

} // namespace portablekit::gpu
