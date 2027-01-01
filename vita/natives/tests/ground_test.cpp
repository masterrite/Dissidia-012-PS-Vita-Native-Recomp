// The ground queries written by hand (d012_native_ground.hpp) against the generated code, bit for bit: the
// probe 0x08896CBC and the ground height 0x088976E4. The generated function runs with what it calls (their
// generated units, registered with a small runtime of the test's own) on one copy of a state, the native on
// another. The states are random: probe meshes in each mode (the grid, the boxes, every face; off), faces of
// three vertex numbers over and under the point, degenerate and back-facing ones, solid and not; stages with
// 2D grids of 0-4 cells an axis, boxes around the cells or not, face lists (negative counts and face numbers),
// triangles and quads, materials (and their count), face masks, the three grids and bad ones, the stage's "no
// queries" states, points inside and outside, on vertices and edges, NaN and infinity; with and without a
// hit record.
// Compared: v0, pc, sp, the callee-saved registers (s0-s8, f20-f31), f0 (the height), the point in C430 and
// the probe's best height in S733, and the memory window (the meshes, the record, the caller's stack), except
// what lies below the caller's sp (the generated functions' frames, which the natives do not use).
// Usage: ground_test [cases] [seed] [which: 1 probe, 2 height; default 3]
// Built by ground_test.sh against the local generated code (made from the game: not in the source tree).
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <limits>
#include <map>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
#include "d012_hot_natives.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "ground_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
}

namespace {
std::map<std::uint32_t, CorpusFunction> g_functions;
std::uint32_t g_unknown_pc = 0u;

bool chained_call(CorpusRuntime &rt, AllegrexContext &ctx, AotFastView *) {
    const auto found = g_functions.find(ctx.pc);
    if (found == g_functions.end()) {
        g_unknown_pc = ctx.pc;
        return false;
    }
    found->second(rt, ctx);
    return true;
}
bool chained_unit(CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t, AotFastView *view) {
    return chained_call(rt, ctx, view);
}
bool starvation_boundary(CorpusRuntime &, AllegrexContext &) { return true; }
[[noreturn]] void fail(const char *what) {
    std::fprintf(stderr, "ground_test: %s\n", what);
    std::exit(2);
}
void unsupported(CorpusRuntime &, std::uint32_t pc, std::uint32_t, const char *reason) {
    std::fprintf(stderr, "unsupported at %08X: %s\n", pc, reason);
    fail("unsupported instruction");
}
void arithmetic_overflow(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("arithmetic overflow"); }
bool stopped(const CorpusRuntime &) { return false; }
void invoke_import(CorpusRuntime &, std::uint32_t, const char *, std::uint32_t, AllegrexContext &) { fail("import"); }
RuntimeExecutionContextToken capture_context() { return {}; }
bool context_matches(RuntimeExecutionContextToken) { return true; }
void extra(CorpusRuntime &, AllegrexContext &, std::uint32_t, std::uint32_t) { fail("extra instruction"); }
std::uint32_t lwl(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("lwl"); }
void swl(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("swl"); }
void register_function(CorpusRuntime &, std::uint32_t address, CorpusFunction function, const char *) {
    g_functions[address] = function;
}
void register_unit(CorpusRuntime &, std::uint32_t, std::uint32_t, std::uint32_t, CorpusFunction, CorpusEntryFunction) {}
void unlabelled(CorpusRuntime &, AllegrexContext &) { fail("unlabelled entry"); }

const CorpusHostApi kApi{0u, chained_call, chained_unit, starvation_boundary, unsupported, arithmetic_overflow,
                         stopped, invoke_import, capture_context, context_matches, extra, lwl, lwl, swl, swl,
                         register_function, register_unit, unlabelled};
const CorpusProcessState kProcess{};

constexpr std::uint32_t kChainBase = 0x08800000u, kChainSlots = 0x00080000u;
std::vector<CorpusFunction> g_chain_table(kChainSlots, nullptr);

struct TestRuntime : CorpusRuntime {
    explicit TestRuntime(std::uint8_t *ram) : CorpusRuntime(&kApi, &kProcess) {
        fast_view_ = AotFastView(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
        generated_unit_layout_valid_ = false;
        chain_depth_limit_ = 256u;
        chain_table_ = g_chain_table.data();
        chain_table_base_ = kChainBase;
        chain_table_slots_ = kChainSlots;
    }
};

constexpr std::uint32_t kReturn = 0x08800010u;
// The probe mesh.
constexpr std::uint32_t kQuery = 0x09000000u, kCounts = 0x09000100u, kPMaterials = 0x09000200u,
                        kPFaces = 0x09001000u, kPVertices = 0x09003000u, kPBoxes = 0x09005000u, kGrid = 0x09006000u,
                        kGCounts = 0x09006100u, kGStarts = 0x09006200u, kGList = 0x09006300u;
// The stage.
constexpr std::uint32_t kStage = 0x09010000u, kSize = 0x09010400u, kInfo = 0x09010500u, kVertices = 0x09011000u,
                        kNormals = 0x09018000u, kFaces = 0x09020000u, kMaterials = 0x09028000u, kLists = 0x09030000u,
                        kCells = 0x09040000u, kBoxes = 0x09050000u;
constexpr std::uint32_t kPoint = 0x09070000u, kRecord = 0x09070100u, kStack = 0x09080000u, kGlobal = 0x09100000u;
constexpr std::uint32_t kWindow = 0x09000000u, kWindowSize = 0x00110000u;

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    void w16(std::uint32_t a, std::uint16_t v) { std::memcpy(at(a), &v, 2); }
    void wf(std::uint32_t a, float v) { std::memcpy(at(a), &v, 4); }
    float rf(std::uint32_t a) { float v; std::memcpy(&v, at(a), 4); return v; }
    AllegrexContext ctx{};
    static constexpr std::uint32_t kPages[][2]{{kWindow, kWindowSize}, {0x089CA000u, 0x1000u}, {0x089D6000u, 0x1000u}};
    void clear() {
        for (const auto &page : kPages) std::memset(at(page[0]), 0, page[1]);
    }
    void copy_from(State &other) {
        for (const auto &page : kPages) std::memcpy(at(page[0]), other.at(page[0]), page[1]);
        ctx = other.ctx;
    }
};

std::uint8_t *g_ram = nullptr;   // the state being run (the byte copy and fill below)

bool run(State &s, std::uint32_t entry) {
    g_ram = s.ram();
    TestRuntime rt(s.ram());
    s.ctx.pc = entry;
    for (int steps = 0; steps < 100000; ++steps) {
        if (s.ctx.pc == kReturn) return true;
        if (!chained_call(rt, s.ctx, nullptr)) return false;
    }
    return false;
}

struct Random {
    std::mt19937 engine;
    explicit Random(unsigned seed) : engine(seed) {}
    std::uint32_t bits() { return engine(); }
    int below(int n) { return static_cast<int>(engine() % static_cast<unsigned>(n)); }
    bool chance(int percent) { return below(100) < percent; }
    float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(engine); }
};

float odd_value(Random &r, float usual) {
    if (r.chance(1)) return std::numeric_limits<float>::quiet_NaN();
    if (r.chance(1)) return r.chance(50) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    if (r.chance(1)) return r.chance(50) ? 0.0f : -0.0f;
    return usual;
}

void common(State &s, Random &r) {
    s.clear();
    for (std::uint32_t at = kStack - 0x1000u; at < kStack; at += 4u) s.wf(at, r.uniform(-100.0f, 100.0f));
    // The game's constants: FLT_MAX at 0x089CAAE8 (negated: "no ground"), the pointer at 0x089D6AC8, the
    // probe's table at 0x089D6AF8.
    s.w32(0x089CAAE8u, r.chance(95) ? 0x7F7FFFFFu : std::bit_cast<std::uint32_t>(r.uniform(0.0f, 50.0f)));
    s.w32(0x089D6AC8u, kGlobal);
    s.w32(kGlobal + 1232u, r.chance(85) ? 0xFFFFFFFFu : r.bits() & 7u);
    for (std::uint32_t i = 0; i < 256u; ++i) s.at(0x089D6AF8u + i)[0] = static_cast<std::uint8_t>(r.chance(50) ? 0u : (r.chance(80) ? 1u : r.bits()));
    for (std::uint32_t i = 0; i < 64u; i += 4u) s.w32(kRecord + i, 0xA5A50000u | i);
    AllegrexContext &ctx = s.ctx;
    for (int i = 1; i < 32; ++i) ctx.gpr[i] = r.bits();
    for (float &f : ctx.fpr) f = r.uniform(-100.0f, 100.0f);
    for (float &v : ctx.vfpu) v = r.uniform(-10.0f, 10.0f);
    ctx.vfpu_ctrl[0] = 0xE4u;
    ctx.vfpu_ctrl[1] = 0xE4u;
    ctx.vfpu_ctrl[2] = 0u;
    ctx.gpr[29] = kStack;
    ctx.gpr[31] = kReturn;
}

// A point among the vertices: on one, between some, or anywhere; its height around theirs.
void make_point(State &s, Random &r, std::uint32_t vertices, int stride, int count, const float (&lo)[3],
                const float (&hi)[3]) {
    float p[3];
    for (int i = 0; i < 3; ++i) p[i] = r.uniform(lo[i] - 0.2f * (hi[i] - lo[i]), hi[i] + 0.2f * (hi[i] - lo[i]));
    if (count > 0 && r.chance(30)) {
        const int v = r.below(count);
        for (int i = 0; i < 3; i += 2) p[i] = s.rf(vertices + static_cast<std::uint32_t>(stride * v + 4 * i));
        if (r.chance(50)) {   // on an edge: halfway to another vertex
            const int w = r.below(count);
            for (int i = 0; i < 3; i += 2)
                p[i] = (p[i] + s.rf(vertices + static_cast<std::uint32_t>(stride * w + 4 * i))) * 0.5f;
        }
    }
    for (float &v : p) v = odd_value(r, v);
    for (int i = 0; i < 3; ++i) s.wf(kPoint + 4u * i, p[i]);
}

// Most of the time, the point over a face: a random mix of its three corners in x and z, a little above
// (or below) its highest corner.
void aim_at_face(State &s, Random &r, std::uint32_t face, std::uint32_t vertices, int stride, int count) {
    std::uint16_t n[3];
    for (int k = 0; k < 3; ++k) std::memcpy(&n[k], s.at(face + 2u * k), 2);
    for (int k = 0; k < 3; ++k)
        if (n[k] >= count) return;
    float w[3]{r.uniform(0.0f, 1.0f), r.uniform(0.0f, 1.0f), r.uniform(0.0f, 1.0f)};
    const float sum = w[0] + w[1] + w[2];
    float p[3]{0.0f, -1e30f, 0.0f};
    for (int k = 0; k < 3; ++k) {
        const std::uint32_t at = vertices + static_cast<std::uint32_t>(stride) * n[k];
        p[0] += s.rf(at) * (w[k] / sum);
        p[2] += s.rf(at + 8u) * (w[k] / sum);
        p[1] = std::max(p[1], s.rf(at + 4u));
    }
    p[1] += r.uniform(-1.0f, 5.0f);
    // Exact ties now and then: the point's height a corner's, the point on a corner.
    const std::uint32_t corner = vertices + static_cast<std::uint32_t>(stride) * n[r.below(3)];
    if (r.chance(20)) p[1] = s.rf(corner + 4u);
    if (r.chance(10)) p[0] = s.rf(corner), p[2] = s.rf(corner + 8u);
    for (int i = 0; i < 3; ++i) s.wf(kPoint + 4u * i, p[i]);
}

void make_probe(State &s, Random &r) {
    common(s, r);
    const int vertex_count = 3 + r.below(40), face_count = 1 + r.below(60), box_count = 1 + r.below(r.chance(5) ? 256 : 20);   // (more than 256: the native declines, the game's code overwrites its own frame)
    const float lo[3]{r.uniform(-50.0f, 0.0f), r.uniform(-20.0f, 0.0f), r.uniform(-50.0f, 0.0f)};
    const float hi[3]{lo[0] + r.uniform(1.0f, 60.0f), lo[1] + r.uniform(0.5f, 20.0f), lo[2] + r.uniform(1.0f, 60.0f)};
    for (int v = 0; v < vertex_count; ++v)
        for (int i = 0; i < 3; ++i) {
            float value = r.uniform(lo[i], hi[i]);
            if (r.chance(10)) value = std::round(value);
            s.wf(kPVertices + 12u * v + 4u * i, odd_value(r, value));
        }
    for (int m = 0; m < 300; ++m) s.w16(kPMaterials + 36u * m + 32u, static_cast<std::uint16_t>(r.chance(75) ? 1 + r.below(5) : 0));
    for (int f = -2; f < face_count; ++f) {
        const std::uint32_t at = kPFaces + static_cast<std::uint32_t>(16 * f);
        for (int k = 0; k < 3; ++k) s.w16(at + 2u * k, static_cast<std::uint16_t>(r.chance(1) ? r.bits() & 0xFFFFu : r.below(vertex_count)));
        if (r.chance(20)) s.w16(at + 2u, s.at(at)[0] | (s.at(at + 1u)[0] << 8u));   // degenerate
        s.at(at + 12u)[0] = static_cast<std::uint8_t>(r.chance(90) ? r.below(box_count) : r.bits());
    }
    s.w32(kCounts, static_cast<std::uint32_t>(r.chance(3) ? -r.below(3) : box_count));
    s.w32(kCounts + 4u, static_cast<std::uint32_t>(r.chance(3) ? -r.below(3) : face_count));
    for (int b = 0; b < (box_count > 256 ? 256 : box_count); ++b) {
        float x0 = r.uniform(lo[0], hi[0]), z0 = r.uniform(lo[2], hi[2]);
        float x1 = x0 + r.uniform(0.0f, hi[0] - lo[0]), z1 = z0 + r.uniform(0.0f, hi[2] - lo[2]);
        if (r.chance(5)) std::swap(x0, x1);
        const std::uint32_t at = kPBoxes + 16u * static_cast<std::uint32_t>(b);
        s.wf(at, x0), s.wf(at + 4u, z0), s.wf(at + 8u, x1), s.wf(at + 12u, z1);
    }
    // The grid: up to 4 x 4 cells over the mesh, each a list of faces.
    const int columns = 1 + r.below(4), rows = 1 + r.below(4);
    s.wf(kGrid + 0u, lo[0]), s.wf(kGrid + 4u, lo[2]), s.wf(kGrid + 8u, hi[0]), s.wf(kGrid + 12u, hi[2]);
    s.wf(kGrid + 16u, (hi[0] - lo[0]) / static_cast<float>(columns));
    s.wf(kGrid + 20u, (hi[2] - lo[2]) / static_cast<float>(rows));
    s.w32(kGrid + 28u, static_cast<std::uint32_t>(rows));
    s.w32(kGrid + 36u, kGCounts), s.w32(kGrid + 40u, kGStarts), s.w32(kGrid + 44u, kGList);
    const int list_length = 1 + r.below(120);
    for (int i = 0; i < list_length; ++i)
        s.w16(kGList + 2u * i, static_cast<std::uint16_t>(r.chance(2) ? -1 - r.below(2) : r.below(face_count)));
    for (int c = 0; c < columns * rows + 4; ++c) {
        const int first = r.below(list_length);
        s.w16(kGStarts + 2u * c, static_cast<std::uint16_t>(first));
        s.w16(kGCounts + 2u * c, static_cast<std::uint16_t>(r.chance(15) ? 0 : std::min(1 + r.below(30), list_length - first)));
    }
    s.w32(kQuery + 0u, kCounts), s.w32(kQuery + 4u, kPMaterials), s.w32(kQuery + 8u, kPFaces);
    s.w32(kQuery + 12u, kPVertices), s.w32(kQuery + 16u, r.chance(50) ? kGrid : kPBoxes);
    const int mode = r.below(10);
    s.w32(kQuery + 16u, mode < 4 ? kGrid : kPBoxes);
    s.at(kQuery + 20u)[0] = static_cast<std::uint8_t>(r.chance(95) ? 1 + r.below(3) : 0);
    s.w32(kQuery + 24u, mode < 4 ? 2u : mode < 7 ? 1u : (r.chance(50) ? 0u : r.bits()));
    make_point(s, r, kPVertices, 12, vertex_count, lo, hi);
    if (r.chance(60)) aim_at_face(s, r, kPFaces + 16u * static_cast<std::uint32_t>(r.below(face_count)), kPVertices, 12, vertex_count);
    s.ctx.gpr[4] = kQuery;
    s.ctx.gpr[5] = kPoint;
}

void make_height(State &s, Random &r) {
    common(s, r);
    s.at(kStage + 260u)[0] = static_cast<std::uint8_t>(r.chance(90) ? 0u : (r.chance(50) ? 1u : r.bits()));
    const int nx = r.chance(3) ? 0 : 1 + r.below(4), ny = 1 + r.below(2), nz = r.chance(3) ? 0 : 1 + r.below(4);
    s.w32(kStage + 4u, r.chance(2) ? 0u : kSize);
    s.w32(kSize + 4u, static_cast<std::uint32_t>(nx));
    s.w32(kSize + 8u, static_cast<std::uint32_t>(ny));
    s.w32(kSize + 12u, static_cast<std::uint32_t>(nz));
    const float origin[3]{r.uniform(-50.0f, 50.0f), r.uniform(-50.0f, 50.0f), r.uniform(-50.0f, 50.0f)};
    float cell[3];
    for (float &c : cell) c = r.chance(90) ? r.uniform(1.0f, 20.0f) : static_cast<float>(1 + r.below(8));
    for (int i = 0; i < 3; ++i) {
        s.wf(kStage + 216u + 4u * i, origin[i]);
        s.wf(kStage + 228u + 4u * i, cell[i]);
    }
    s.w32(kStage + 8u, kVertices);
    s.w32(kStage + 12u, kNormals);
    s.w32(kStage + 20u, kFaces);
    s.w32(kStage + 36u, kLists);
    s.w32(kStage + 88u, kInfo);
    s.w32(kStage + 112u, r.chance(2) ? 0u : kMaterials);
    for (int g = 0; g < 2; ++g) s.w32(kStage + 24u + 4u * g, kCells + 0x4000u * g);
    s.w32(kStage + 32u, kBoxes);   // (grid 2's cells are the boxes: the game's layout)
    const int vertex_count = 4 + r.below(60);
    const float extent[3]{cell[0] * (nx ? nx : 1), cell[1] * ny, cell[2] * (nz ? nz : 1)};
    for (int v = 0; v < vertex_count; ++v) {
        for (int i = 0; i < 3; ++i) {
            float value = origin[i] + r.uniform(-0.2f, 1.2f) * extent[i];
            if (r.chance(10)) value = std::round(value);
            s.wf(kVertices + 16u * v + 4u * i, odd_value(r, value));
        }
        s.wf(kVertices + 16u * v + 12u, r.uniform(-1.0f, 1.0f));
    }
    if (r.chance(20)) {
        const float y = origin[1] + r.uniform(0.0f, extent[1]);
        for (int v = 0; v < vertex_count; ++v) s.wf(kVertices + 16u * v + 4u, y);
    }
    const int material_count = 1 + r.below(10);
    s.w32(kInfo + 20u, static_cast<std::uint32_t>(r.chance(5) ? r.below(3) : material_count));
    for (int m = 0; m < 12; ++m)
        s.w16(kMaterials + 76u * m + 36u, static_cast<std::uint16_t>((r.bits() & 0xFFFEu) | (r.chance(80) ? 1u : 0u)));
    const int face_count = 1 + r.below(100);
    for (int f = -4; f < face_count; ++f) {
        const std::uint32_t at = kFaces + static_cast<std::uint32_t>(24 * f);
        s.w32(at, (r.bits() & 0xFFFFFF00u & (r.chance(50) ? 0x0000FF00u : 0xFFFFFFFFu)) |
                      static_cast<std::uint32_t>(r.chance(95) ? r.below(material_count + 1) : r.bits() & 0xFFu));
        s.w16(at + 4u, static_cast<std::uint16_t>(r.bits()));
        s.w16(at + 6u, static_cast<std::uint16_t>(r.below(128)));
        for (int k = 0; k < 3; ++k) s.w16(at + 8u + 2u * k, static_cast<std::uint16_t>(r.below(vertex_count)));
        s.w16(at + 14u, static_cast<std::uint16_t>(r.chance(50) ? 0xFFFFu : r.below(vertex_count)));
        if (r.chance(10)) s.w16(at + 10u, s.at(at + 8u)[0] | (s.at(at + 9u)[0] << 8u));   // degenerate
        if (r.chance(3)) s.w16(at + 8u + 2u * r.below(4), static_cast<std::uint16_t>(0x8000u | r.bits()));
        s.w32(at + 16u, r.bits());
        s.w32(at + 20u, r.bits());
    }
    const int list_length = 1 + r.below(400);
    for (int i = 0; i < list_length; ++i)
        s.w16(kLists + 2u * i, static_cast<std::uint16_t>(r.chance(2) ? -1 - r.below(4) : r.below(face_count)));
    const int total = (nx ? nx : 1) * (nz ? nz : 1) + 2;
    for (int c = 0; c < total; ++c) {
        const int x = c / (nz ? nz : 1), z = c % (nz ? nz : 1);
        // The box (x and z at +0/+8 and +12/+20), sometimes wider, empty or swapped.
        float bx0 = origin[0] + cell[0] * x, bz0 = origin[2] + cell[2] * z;
        float bx1 = bx0 + cell[0], bz1 = bz0 + cell[2];
        if (r.chance(30)) bx0 -= r.uniform(0.0f, cell[0]), bz1 += r.uniform(0.0f, cell[2]);
        if (r.chance(5)) std::swap(bx0, bx1);
        const std::uint32_t box = kBoxes + 72u * static_cast<std::uint32_t>(c);
        s.wf(box + 0u, bx0), s.wf(box + 8u, bz0), s.wf(box + 12u, bx1), s.wf(box + 20u, bz1);
        s.wf(box + 4u, origin[1]), s.wf(box + 16u, origin[1] + extent[1]);
        for (int g = 0; g < 3; ++g) {
            const std::uint32_t at = (g < 2 ? kCells + 0x4000u * g : kBoxes) + 72u * static_cast<std::uint32_t>(c);
            for (int l = 0; l < 6; ++l) {
                const int count = r.chance(25) ? 0 : (r.chance(2) ? -1 - r.below(3) : 1 + r.below(12));
                const int first = r.below(list_length);
                s.w32(at + 24u + 8u * l, static_cast<std::uint32_t>(first));
                s.w32(at + 28u + 8u * l,
                      static_cast<std::uint32_t>(count > 0 && first + count > list_length ? list_length - first : count));
            }
        }
    }
    const float lo[3]{origin[0], origin[1], origin[2]};
    const float hi[3]{origin[0] + extent[0], origin[1] + extent[1] * 1.5f, origin[2] + extent[2]};
    make_point(s, r, kVertices, 16, vertex_count, lo, hi);
    if (r.chance(60)) aim_at_face(s, r, kFaces + 24u * static_cast<std::uint32_t>(r.below(face_count)) + 8u, kVertices, 16, vertex_count);
    AllegrexContext &ctx = s.ctx;
    ctx.gpr[4] = kStage;
    ctx.gpr[5] = r.chance(30) ? 0u : kRecord;
    ctx.gpr[6] = kPoint;
    ctx.gpr[7] = r.chance(60) ? 0x3Fu : (r.bits() & (r.chance(90) ? 0x3Fu : 0xFFFFFFFFu));
    ctx.gpr[8] = r.chance(95) ? static_cast<std::uint32_t>(r.below(3)) : (r.chance(50) ? 3u + r.below(3) : r.bits());
    std::uint32_t mask = r.chance(70) ? 0u : (r.chance(50) ? 0x0000FF00u : r.bits());
    std::uint32_t value = r.chance(80) ? 0u : r.bits() & mask;
    if (r.chance(5)) value = r.bits();
    ctx.gpr[9] = mask;
    ctx.gpr[10] = value;
}

std::uint32_t bits(float f) { return std::bit_cast<std::uint32_t>(f); }
bool nan_bits(std::uint32_t b) { return (b & 0x7F800000u) == 0x7F800000u && (b & 0x007FFFFFu) != 0u; }
// (GROUND_EXACT=1: NaNs compared bit for bit too, as the on-device check compares them)
bool same_bits(std::uint32_t a, std::uint32_t b) {
    static const bool exact = std::getenv("GROUND_EXACT") != nullptr;
    return a == b || (!exact && nan_bits(a) && nan_bits(b));
}

bool same(State &a, State &b, bool height, std::uint32_t &where) {
    const AllegrexContext &x = a.ctx, &y = b.ctx;
    if (x.gpr[2] != y.gpr[2]) return where = 2u, false;
    if (x.pc != y.pc) return where = 100u, false;
    for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 29, 30, 31})
        if (x.gpr[i] != y.gpr[i]) return where = static_cast<std::uint32_t>(i), false;
    for (int i = 20; i < 32; ++i)
        if (!same_bits(bits(x.fpr[i]), bits(y.fpr[i]))) return where = 200u + i, false;
    if (height && !same_bits(bits(x.fpr[0]), bits(y.fpr[0]))) return where = 200u, false;
    for (std::uint32_t lane : {19u, 51u, 83u, 115u}) {
        if (height && lane == 115u) continue;
        if (!same_bits(bits(x.vfpu[AllegrexContext::vfpu_scalar_index(lane)]), bits(y.vfpu[AllegrexContext::vfpu_scalar_index(lane)])))
            return where = 400u + lane, false;
    }
    const std::uint32_t frame_low = kStack - 0x1000u;
    for (std::uint32_t at = kWindow; at < kWindow + kWindowSize; at += 4u) {
        if (at >= frame_low && at < kStack) continue;
        std::uint32_t u, v;
        std::memcpy(&u, a.at(at), 4);
        std::memcpy(&v, b.at(at), 4);
        if (!same_bits(u, v)) return where = at, false;
    }
    return true;
}
}  // namespace

// The port's native byte copy and fill (PortableKit/src/runtime.cpp), which the generated memcpy (0x08935524)
// and memset (0x08935828) call: the same on the test's RAM.
extern "C" void psprecomp_native_copy_bytes(AllegrexContext &ctx, CorpusRuntime &) {
    const std::uint32_t destination = ctx.gpr[4], source = ctx.gpr[5], count = ctx.gpr[6];
    for (std::uint32_t i = 0; i < count; ++i) g_ram[(destination + i) & 0x03FFFFFFu] = g_ram[(source + i) & 0x03FFFFFFu];
    ctx.gpr[2] = destination;
    ctx.gpr[4] = 0xFFFFFFFFu;
    ctx.gpr[5] = source + count;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = destination + count;
    ctx.gpr[8] = 0u;
}
extern "C" void psprecomp_native_fill_bytes(AllegrexContext &ctx, CorpusRuntime &) {
    const std::uint32_t destination = ctx.gpr[4], count = ctx.gpr[6];
    for (std::uint32_t i = 0; i < count; ++i) g_ram[(destination + i) & 0x03FFFFFFu] = static_cast<std::uint8_t>(ctx.gpr[5]);
    ctx.gpr[2] = destination;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = 0xFFFFFFFFu;
    ctx.gpr[8] = destination + count;
    ctx.gpr[9] = 0u;
}

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    const int kinds = argc > 3 ? std::atoi(argv[3]) : 3;
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "ground_units_register.inc"
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    for (std::uint32_t address : {0x08896CBCu, 0x088976E4u, 0x08899D14u, 0x08899968u, 0x0889D994u, 0x0889DAD8u,
                                  0x0889D96Cu, 0x0889D980u, 0x08935524u, 0x08935828u, 0x089A34C0u, 0x089A34F4u,
                                  0x089A3528u, 0x089A3590u, 0x0885BE40u, 0x0889877Cu, 0x0889740Cu, 0x088972C4u})
        if (!g_functions.count(address)) {
            std::fprintf(stderr, "missing %08X\n", address);
            fail("a function the test needs is not linked");
        }

    struct Query {
        const char *name;
        std::uint32_t entry;
        int compared, differ, found, recorded, none;
    } queries[]{{"probe 0x08896CBC", 0x08896CBCu, 0, 0, 0, 0, 0}, {"ground height 0x088976E4", 0x088976E4u, 0, 0, 0, 0, 0}};
    Random r(seed);
    static State reference, native;
    int differ = 0;
    for (int n = 0; n < cases; ++n) {
        int enabled[2], count = 0;
        for (int k = 0; k < 2; ++k)
            if (kinds & (1 << k)) enabled[count++] = k;
        const int kind = enabled[n % count];
        Query &q = queries[kind];
        if (kind == 0) make_probe(reference, r); else make_height(reference, r);
        native.copy_from(reference);
        d012::g_natives_on.store(false);
        g_unknown_pc = 0u;
        if (!run(reference, q.entry)) {
            std::fprintf(stderr, "case %d: the generated code stopped at %08X\n", n, g_unknown_pc ? g_unknown_pc : reference.ctx.pc);
            return 2;
        }
        d012::g_natives_on.store(true);
        if (!run(native, q.entry)) {
            std::fprintf(stderr, "case %d: the native's run stopped at %08X\n", n, native.ctx.pc);
            return 2;
        }
        ++q.compared;
        std::uint32_t where = 0u;
        if (!same(reference, native, kind == 1, where)) {
            ++q.differ;
            if (++differ <= 10)
                std::fprintf(stderr, "case %d (%s) differs at %08X (v0 %08X / %08X; f0 %08X / %08X)\n", n, q.name, where,
                             reference.ctx.gpr[2], native.ctx.gpr[2], bits(reference.ctx.fpr[0]), bits(native.ctx.fpr[0]));
        }
        if (kind == 0) {
            if (reference.ctx.gpr[2] != 0xFFFFFFFFu) ++q.found; else ++q.none;
        } else {
            if (bits(reference.ctx.fpr[0]) != 0xFF7FFFFFu && bits(reference.ctx.fpr[0]) != 0xC2C80000u) ++q.found; else ++q.none;
            if (bits(reference.rf(kRecord + 4u)) != 0xA5A50004u) ++q.recorded;
        }
    }
    for (const Query &q : queries)
        if (q.compared)
            std::printf("ground_test: %s: %d compared, %d differ; found %d (record written %d), none %d\n", q.name,
                        q.compared, q.differ, q.found, q.recorded, q.none);
    return differ == 0 ? 0 : 1;
}
