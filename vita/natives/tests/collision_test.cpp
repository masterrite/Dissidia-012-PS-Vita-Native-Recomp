// The stage collision queries written by hand (d012_native_collision.hpp) against the generated code, bit for
// bit: the ray test 0x0889BEB0, the sphere test 0x0889C708 and the movement 0x0889CF04 (which calls both).
// The generated function runs with what it calls (the cell box test 0x088735E4, the face tests 0x0889DC30
// and 0x0889DDBC, the hit record 0x088972C4, the vector copy 0x089A34C0, the sphere test's wrapper
// 0x088978C4: their generated units, registered with a small runtime of the test's own) on one copy of a
// state; the native runs on another copy. The states are random stages: grids of
// 1-4 cells an axis (sometimes 0), boxes around the cells (sometimes not), random face lists, triangles and
// quads, materials, face masks, both-sided faces, rays from inside and outside the grid, axis-parallel and
// zero directions, limits at and below zero, the stage's "no queries" states, the three grids and bad grid
// numbers, with and without a hit record.
// Compared: v0, pc, sp, the callee-saved registers (s0-s8, f20-f31), the ray's VFPU columns (C410, C420),
// and the memory window (the stage, the record, the caller's stack), except what lies below the caller's sp
// (the frames of 0x0889BEB0 and its callees, which the native does not use).
// Usage: collision_test [cases] [seed] [which: 1 ray, 2 sphere, 4 movement; default 7] [bench]
// Built by collision_test.sh against the local generated code (which is made from the game and is not part
// of the source tree).
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <map>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
extern "C" int d012_fast_mask = 0;
extern "C" unsigned int d012_anim_counts[8] = {};
#include "d012_hot_natives.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "collision_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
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
    std::fprintf(stderr, "collision_test: %s\n", what);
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

// The exact per-PC chain table, as the port's runtime keeps it: a fixed call between generated functions
// goes straight to its target (invoke_function_direct's fast path), as on the Vita.
constexpr std::uint32_t kChainBase = 0x08800000u, kChainSlots = 0x00080000u;
std::vector<CorpusFunction> g_chain_table(kChainSlots, nullptr);

struct TestRuntime : CorpusRuntime {
    explicit TestRuntime(std::uint8_t *ram) : CorpusRuntime(&kApi, &kProcess) {
        fast_view_ = AotFastView(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
        generated_unit_layout_valid_ = false;   // (no unit table: those calls go through the test's map)
        chain_depth_limit_ = 256u;
        chain_table_ = g_chain_table.data();
        chain_table_base_ = kChainBase;
        chain_table_slots_ = kChainSlots;
    }
};

constexpr std::uint32_t kReturn = 0x08800010u;
constexpr std::uint32_t kStage = 0x09000000u, kSize = 0x09000400u, kVertices = 0x09010000u, kNormals = 0x09018000u,
                        kFaces = 0x09020000u, kMaterials = 0x09028000u, kLists = 0x09030000u, kCells = 0x09040000u,
                        kRay = 0x09070000u, kMove = 0x09070040u, kOut = 0x09070080u, kRecord = 0x09070100u, kStack = 0x09080000u, kGlobal = 0x09100000u;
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
    // Only these pages are ever written (a case clears and copies just them; RAM is 64 MiB).
    static constexpr std::uint32_t kPages[][2]{{kWindow, kWindowSize}, {0x089C9000u, 0x1000u}, {0x089D6000u, 0x1000u}};
    void clear() {
        for (const auto &page : kPages) std::memset(at(page[0]), 0, page[1]);
    }
    void copy_from(State &other) {
        for (const auto &page : kPages) std::memcpy(at(page[0]), other.at(page[0]), page[1]);
        ctx = other.ctx;
    }
    bool same_memory(State &other) {
        for (const auto &page : kPages)
            if (std::memcmp(at(page[0]), other.at(page[0]), page[1]) != 0) return false;
        return true;
    }
};

// Runs from 0x0889BEB0 until it returns to kReturn.
bool run(State &s, std::uint32_t entry) {
    TestRuntime rt(s.ram());
    s.ctx.pc = entry;
    for (int steps = 0; steps < 100000; ++steps) {
        static const bool trace = std::getenv("COLLISION_TRACE") != nullptr;   // each dispatch, for a stuck case
        if (trace) std::fprintf(stderr, "  dispatch %08X ra %08X sp %08X\n", s.ctx.pc, s.ctx.gpr[31], s.ctx.gpr[29]);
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

// One random case into `s`: kind 0 the ray test, 1 the sphere test.
void make_case(State &s, Random &r, int kind) {
    s.clear();
    for (std::uint32_t at = kStack - 0x1000u; at < kStack; at += 4u)   // a stale stack below the caller
        s.wf(at, r.uniform(-100.0f, 100.0f));
    // The game's constants: FLT_MAX at 0x089C9B48 (the box test's miss), the pointer at 0x089D6AC8.
    s.w32(0x089C9B48u, 0x7F7FFFFFu);
    s.w32(0x089D6AC8u, kGlobal);
    s.w32(kGlobal + 1232u, r.chance(85) ? 0xFFFFFFFFu : r.bits() & 7u);
    s.at(kStage + 260u)[0] = static_cast<std::uint8_t>(r.chance(90) ? 0u : (r.chance(50) ? 1u : r.bits()));

    const int nx = r.chance(3) ? 0 : 1 + r.below(4), ny = r.chance(3) ? 0 : 1 + r.below(4),
              nz = r.chance(3) ? 0 : 1 + r.below(4);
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
    s.w32(kStage + 52u, kLists);
    s.w32(kStage + 112u, kMaterials);
    for (int g = 0; g < 3; ++g) s.w32(kStage + 40u + 4u * g, kCells + 0x10000u * g);

    // Vertices around the grid, some shared, some on one plane.
    const int vertex_count = 4 + r.below(60);
    const float extent[3]{cell[0] * (nx ? nx : 1), cell[1] * (ny ? ny : 1), cell[2] * (nz ? nz : 1)};
    for (int v = 0; v < vertex_count; ++v) {
        for (int i = 0; i < 3; ++i) {
            float value = origin[i] + r.uniform(-0.2f, 1.2f) * extent[i];
            if (r.chance(10)) value = std::round(value);
            s.wf(kVertices + 16u * v + 4u * i, value);
        }
        s.wf(kVertices + 16u * v + 12u, r.uniform(-1.0f, 1.0f));
    }
    if (r.chance(20)) {   // a flat stage: every vertex on one height
        const float y = origin[1] + r.uniform(0.0f, extent[1]);
        for (int v = 0; v < vertex_count; ++v) s.wf(kVertices + 16u * v + 4u, y);
    }
    for (int n = 0; n < 128; ++n)
        for (int i = 0; i < 4; ++i) s.wf(kNormals + 16u * n + 4u * i, r.uniform(-1.0f, 1.0f));
    // Materials: bit 0 of +36 lets a face be hit.
    for (int m = 0; m < 8; ++m)
        s.w16(kMaterials + 76u * m + 36u, static_cast<std::uint16_t>((r.bits() & 0xFFFEu) | (r.chance(80) ? 1u : 0u)));
    // Faces.
    const int face_count = 1 + r.below(100);
    for (int f = -4; f < face_count; ++f) {   // (-4..-1: what a negative face number reads)
        const std::uint32_t at = kFaces + static_cast<std::uint32_t>(24 * f);
        s.w32(at, (r.bits() & 0xFFFFFF00u & (r.chance(50) ? 0x0000FF00u : 0xFFFFFFFFu)) | static_cast<std::uint32_t>(r.below(8)));
        s.w16(at + 4u, static_cast<std::uint16_t>(r.bits()));
        const int normal = f < 0 ? r.below(128) : (r.chance(90) ? f : r.below(128));
        s.w16(at + 6u, static_cast<std::uint16_t>(r.chance(97) ? normal : 0xFFFF));
        for (int k = 0; k < 3; ++k) s.w16(at + 8u + 2u * k, static_cast<std::uint16_t>(r.below(vertex_count)));
        s.w16(at + 14u, static_cast<std::uint16_t>(r.chance(50) ? 0xFFFFu : r.below(vertex_count)));
        if (r.chance(5)) s.w16(at + 8u + 2u * r.below(3), static_cast<std::uint16_t>(0xFFFFu));
        // The face's plane (its first three vertices) in its normal's slot, most of the time; a flipped one
        // now and then.
        if (f >= 0 && r.chance(85)) {
            float p[3][3];
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t index = s.at(at + 8u + 2u * k)[0] | (s.at(at + 9u + 2u * k)[0] << 8u);
                for (int i = 0; i < 3; ++i) p[k][i] = s.rf(kVertices + 16u * (index & 0xFFFFu) + 4u * i);
            }
            const float e1[3]{p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
            const float e2[3]{p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
            float n[3]{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length > 0.0f) {
                const float flipped = r.chance(20) ? -1.0f : 1.0f;
                for (float &v : n) v = v / length * flipped;
                const std::uint32_t slot = kNormals + 16u * static_cast<std::uint32_t>(normal);
                for (int i = 0; i < 3; ++i) s.wf(slot + 4u * i, n[i]);
                s.wf(slot + 12u, n[0] * p[0][0] + n[1] * p[0][1] + n[2] * p[0][2]);
            }
        }
        s.w32(at + 16u, r.bits());
        s.w32(at + 20u, r.bits());
    }
    // Face lists.
    const int list_length = 1 + r.below(400);
    for (int i = 0; i < list_length; ++i)
        s.w16(kLists + 2u * i, static_cast<std::uint16_t>(r.chance(2) ? -1 - r.below(4) : r.below(face_count)));
    // Cells: a box around the cell (sometimes wider, smaller, empty or random) and six lists.
    for (int g = 0; g < 3; ++g) {
        const int total = (nx ? nx : 1) * (ny ? ny : 1) * (nz ? nz : 1);
        for (int c = 0; c < total; ++c) {
            const std::uint32_t at = kCells + 0x10000u * g + 72u * c;
            const int z = c % (nz ? nz : 1), x = (c / (nz ? nz : 1)) % (nx ? nx : 1), y = c / ((nz ? nz : 1) * (nx ? nx : 1));
            const int index[3]{x, y, z};
            for (int i = 0; i < 3; ++i) {
                float low = origin[i] + cell[i] * index[i], high = low + cell[i];
                if (r.chance(30)) low -= r.uniform(0.0f, cell[i]), high += r.uniform(0.0f, cell[i]);
                if (r.chance(5)) std::swap(low, high);
                if (r.chance(3)) low = high;
                s.wf(at + 4u * i, low);
                s.wf(at + 12u + 4u * i, high);
            }
            for (int l = 0; l < 6; ++l) {
                const int count = r.chance(25) ? 0 : (r.chance(2) ? -1 - r.below(3) : 1 + r.below(12));
                const int first = r.below(list_length);
                s.w32(at + 24u + 8u * l, static_cast<std::uint32_t>(first));
                s.w32(at + 28u + 8u * l, static_cast<std::uint32_t>(count > 0 && first + count > list_length ? list_length - first : count));
            }
        }
    }
    // The ray.
    float start[3], direction[3];
    for (int i = 0; i < 3; ++i) {
        start[i] = origin[i] + r.uniform(-0.3f, 1.3f) * extent[i];
        direction[i] = r.uniform(-1.0f, 1.0f);
    }
    if (r.chance(25)) {   // along one axis
        const int axis = r.below(3);
        for (int i = 0; i < 3; ++i) direction[i] = i == axis ? (r.chance(50) ? 1.0f : -1.0f) : (r.chance(50) ? 0.0f : -0.0f);
    } else if (r.chance(10)) {
        direction[r.below(3)] = 0.0f;
    } else if (r.chance(30)) {   // aimed at a vertex
        const int v = r.below(vertex_count);
        for (int i = 0; i < 3; ++i) direction[i] = s.rf(kVertices + 16u * v + 4u * i) - start[i];
        const float length = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
        if (length > 0.0f && r.chance(70))
            for (float &d : direction) d /= length;
    }
    if (kind >= 1) {   // the sphere: near a vertex or anywhere in the grid
        if (r.chance(60)) {
            const int v = r.below(vertex_count);
            for (int i = 0; i < 3; ++i) start[i] = s.rf(kVertices + 16u * v + 4u * i) + r.uniform(-1.0f, 1.0f) * cell[i] * 0.5f;
        }
        float radius = r.uniform(0.05f, 1.0f) * (r.chance(80) ? cell[0] : extent[0]);
        if (r.chance(3)) radius = 0.0f;
        if (r.chance(2)) radius = -radius;
        if (r.chance(1)) radius = std::numeric_limits<float>::quiet_NaN();
        if (r.chance(1)) radius = std::numeric_limits<float>::infinity();
        if (r.chance(1)) radius = std::numeric_limits<float>::max();
        direction[0] = radius;
    }
    if (kind == 0 && r.chance(1)) direction[r.below(3)] = std::numeric_limits<float>::quiet_NaN();
    if (r.chance(1)) start[r.below(3)] = std::numeric_limits<float>::infinity();
    for (int i = 0; i < 3; ++i) {
        s.wf(kRay + 4u * i, start[i]);
        s.wf(kRay + 12u + 4u * i, direction[i]);
    }
    // The record: a pattern, to see every byte written.
    for (std::uint32_t i = 0; i < 64u; i += 4u) s.w32(kRecord + i, 0xA5A50000u | i);

    // The registers: random, then the arguments.
    AllegrexContext &ctx = s.ctx;
    for (int i = 1; i < 32; ++i) ctx.gpr[i] = r.bits();
    for (float &f : ctx.fpr) f = r.uniform(-100.0f, 100.0f);
    for (float &v : ctx.vfpu) v = r.uniform(-10.0f, 10.0f);
    // The VFPU prefixes at their defaults, as the game has them between its functions (the natives decline
    // otherwise; a case that started with them cleared would compare the generated code with itself).
    ctx.vfpu_ctrl[0] = 0xE4u;
    ctx.vfpu_ctrl[1] = 0xE4u;
    ctx.vfpu_ctrl[2] = 0u;
    ctx.gpr[4] = kStage;
    ctx.gpr[5] = r.chance(30) ? 0u : kRecord;
    ctx.gpr[6] = kRay;
    const std::uint32_t lists = r.chance(60) ? 0x3Fu : (r.bits() & (r.chance(90) ? 0x3Fu : 0xFFFFFFFFu));
    const std::uint32_t grid = r.chance(95) ? static_cast<std::uint32_t>(r.below(3)) : (r.chance(50) ? 3u + r.below(3) : r.bits());
    if (kind == 0) {
        ctx.gpr[7] = lists;
        ctx.gpr[8] = grid;
        ctx.gpr[9] = r.chance(40) ? 0u : (r.chance(50) ? 1u : r.bits());
    } else if (kind == 2) {
        // a3 the movement, t0 the new center's place, t1 the lists, t2 the grid, t3 no callback.
        const float radius = s.rf(kRay + 12u);
        float move[3];
        for (float &v : move) v = r.uniform(-1.0f, 1.0f);
        float scale = r.uniform(0.0f, 4.0f) * (radius > 0.0f && radius < 1e30f ? radius : 1.0f);
        if (radius > 0.0f && radius < 1e30f && scale / radius > 40.0f) scale = 40.0f * radius;
        if (r.chance(40)) {   // toward a vertex
            const int v = r.below(vertex_count);
            for (int i = 0; i < 3; ++i) move[i] = s.rf(kVertices + 16u * v + 4u * i) - start[i];
            const float length = std::sqrt(move[0] * move[0] + move[1] * move[1] + move[2] * move[2]);
            if (length > 0.0f) for (float &d : move) d = d / length;
        }
        for (float &v : move) v *= scale;
        if (r.chance(3)) move[0] = move[1] = move[2] = 0.0f;
        if (r.chance(1)) move[r.below(3)] = std::numeric_limits<float>::quiet_NaN();
        for (int i = 0; i < 3; ++i) s.wf(kMove + 4u * i, move[i]);
        for (std::uint32_t i = 0; i < 16u; i += 4u) s.w32(kOut + i, 0xC3C30000u | i);
        ctx.gpr[6] = kRay;
        ctx.gpr[7] = kMove;
        ctx.gpr[8] = r.chance(5) ? kRay : kOut;
        ctx.gpr[9] = lists;
        ctx.gpr[10] = grid;
    } else {
        // a3 a mask, t0 the value under it (its bits 8-9 the grid), t1 the lists.
        std::uint32_t mask = r.chance(50) ? 0x300u : (r.chance(50) ? 0xFF00u : r.bits());
        std::uint32_t value = (grid & 3u) << 8u;
        if (r.chance(30)) value |= r.bits() & mask & ~0x300u;
        if (r.chance(10)) mask = r.bits(), value = r.bits();
        ctx.gpr[7] = mask;
        ctx.gpr[8] = value;
        ctx.gpr[9] = lists;
        // The faces of the chosen grid carry its bits.
        for (int f = 0; f < face_count; ++f)
            if (r.chance(85)) {
                const std::uint32_t at = kFaces + static_cast<std::uint32_t>(24 * f);
                std::uint32_t word;
                std::memcpy(&word, s.at(at), 4);
                s.w32(at, (word & ~0x300u) | (value & 0x300u));
            }
    }
    if (kind != 2) ctx.gpr[10] = 0u;
    ctx.gpr[11] = kind == 2 ? 0u : r.bits();   // (the movement's t3: the sphere test's callback)
    ctx.gpr[29] = kStack;
    ctx.gpr[31] = kReturn;
    std::uint32_t mask = 0u, value = 0u;
    if (kind == 0 && r.chance(30)) {
        mask = r.chance(50) ? 0x0000FF00u : r.bits();
        value = r.chance(70) ? (r.bits() & mask & 0x0000FF00u) : r.bits() & mask;
    }
    s.w32(kStack, mask);
    s.w32(kStack + 4u, value);
    float limit = r.chance(85) ? r.uniform(0.0f, 2.0f) * (extent[0] + extent[1] + extent[2]) : r.uniform(-10.0f, 1000.0f);
    if (r.chance(3)) limit = 0.0f;
    if (r.chance(2)) limit = std::numeric_limits<float>::max();
    if (r.chance(1)) limit = std::numeric_limits<float>::quiet_NaN();
    ctx.fpr[12] = limit;
}

std::uint32_t bits(float f) { return std::bit_cast<std::uint32_t>(f); }
// Two NaNs count as the same value: C++ leaves which operand's NaN an operation passes on to the compiler
// (it may swap the operands of an addition), so the generated code's own NaN signs change with the build.
// Every other bit is compared.
bool nan_bits(std::uint32_t b) { return (b & 0x7F800000u) == 0x7F800000u && (b & 0x007FFFFFu) != 0u; }
bool same_bits(std::uint32_t a, std::uint32_t b) { return a == b || (nan_bits(a) && nan_bits(b)); }

bool same(State &a, State &b, std::uint32_t &where) {
    const AllegrexContext &x = a.ctx, &y = b.ctx;
    if (x.gpr[2] != y.gpr[2]) return where = 2u, false;
    if (x.pc != y.pc) return where = 100u, false;
    for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 29, 30, 31})
        if (x.gpr[i] != y.gpr[i]) return where = static_cast<std::uint32_t>(i), false;
    for (int i = 20; i < 32; ++i)
        if (!same_bits(bits(x.fpr[i]), bits(y.fpr[i]))) return where = 200u + i, false;
    for (std::uint32_t lane : {16u, 48u, 80u, 112u})
        if (!same_bits(bits(x.vfpu[AllegrexContext::vfpu_scalar_index(lane)]), bits(y.vfpu[AllegrexContext::vfpu_scalar_index(lane)])))
            return where = 400u + lane, false;
    const d012::hot::V3 xs = d012::hot::column<17u>(x), ys = d012::hot::column<17u>(y);
    const d012::hot::V3 xd = d012::hot::column<18u>(x), yd = d012::hot::column<18u>(y);
    if (!same_bits(bits(xs.x), bits(ys.x)) || !same_bits(bits(xs.y), bits(ys.y)) || !same_bits(bits(xs.z), bits(ys.z)) ||
        !same_bits(bits(xd.x), bits(yd.x)) || !same_bits(bits(xd.y), bits(yd.y)) || !same_bits(bits(xd.z), bits(yd.z)))
        return where = 300u, false;
    const std::uint32_t frame_low = kStack - 0x1000u;   // below the caller's sp: the callees' frames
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

// The time of a call: the generated code (the hand-written functions off) against the native, on the same
// cases, each the fastest of five runs from the same state. A host's timing, not the Vita's.
int bench(int cases, unsigned seed, int kinds) {
    static State start, work;
    const char *names[]{"ray test 0x0889BEB0", "sphere test 0x0889C708", "movement 0x0889CF04"};
    const std::uint32_t entries[]{0x0889BEB0u, 0x0889C708u, 0x0889CF04u};
    for (int kind = 0; kind < 3; ++kind) {
        if (!(kinds & (1 << kind))) continue;
        Random r(seed);
        double generated = 0.0, native = 0.0;
        for (int n = 0; n < cases; ++n) {
            make_case(start, r, kind);
            // (COLLISION_BENCH_PASS=0 or 1: only the generated code or only the native, 2: neither, for counting
            // instructions under callgrind against the same cases)
            static const char *only = std::getenv("COLLISION_BENCH_PASS");
            for (int pass = 0; pass < 2; ++pass) {
                if (only != nullptr && std::atoi(only) != pass) continue;
                d012::g_natives_on.store(pass == 1);
                // (the ray and sphere tests write only their record: the same call can be made again on the
                // state it leaves; the movement starts again from a copy each time, outside the timing)
                double best = 1e30;
                for (int repeat = 0; repeat < 5; ++repeat) {
                    if (kind == 2 || repeat == 0) work.copy_from(start);
                    const AllegrexContext entry_state = work.ctx;
                    if (!run(work, entries[kind])) fail("a run stopped");   // (warm: caches, branch history)
                    if (kind == 2) work.copy_from(start);
                    work.ctx = entry_state;
                    // (the call alone: the function itself, entered as the runtime enters it)
                    TestRuntime rt(work.ram());
                    const CorpusFunction function = g_functions[entries[kind]];
                    work.ctx.pc = entries[kind];
                    const auto t0 = std::chrono::steady_clock::now();
                    function(rt, work.ctx);
                    const auto t1 = std::chrono::steady_clock::now();
                    const bool ok = work.ctx.pc == kReturn;
                    work.ctx = entry_state;
                    if (!ok) fail("a run stopped");
                    best = std::min(best, std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
                (pass == 0 ? generated : native) += best;
            }
        }
        std::printf("collision_test bench: %s: %d calls, generated %.2f us a call, native %.2f us a call (%.1fx)\n",
                    names[kind], cases, generated / cases, native / cases, generated / native);
    }
    return 0;
}

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    const int kinds = argc > 3 ? std::atoi(argv[3]) : 7;   // 1 the ray test, 2 the sphere test, 4 the movement
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "collision_units_register.inc"   // register_recomp_unit_N(registrar);
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    if (argc > 4 && std::strcmp(argv[4], "bench") == 0) return bench(cases, seed, kinds);
    for (std::uint32_t address : {0x0889BEB0u, 0x0889C708u, 0x0889CF04u, 0x088978C4u, 0x088735E4u, 0x0889DC30u,
                                  0x0889DDBCu, 0x088972C4u})
        if (!g_functions.count(address)) fail("a function the test needs is not linked");

    struct Query {
        const char *name;
        std::uint32_t entry;
        bool (*native)(AllegrexContext &, AotFastView &);
        int compared, differ, declined, hits, recorded, misses;
    } queries[]{{"ray test 0x0889BEB0", 0x0889BEB0u, d012::native_0889BEB0, 0, 0, 0, 0, 0, 0},
                {"sphere test 0x0889C708", 0x0889C708u, d012::native_0889C708, 0, 0, 0, 0, 0, 0},
                {"movement 0x0889CF04", 0x0889CF04u, d012::native_0889CF04, 0, 0, 0, 0, 0, 0}};
    Random r(seed);
    static State reference, native;
    int differ = 0;
    for (int n = 0; n < cases; ++n) {
        int enabled[3], count = 0;
        for (int k = 0; k < 3; ++k)
            if (kinds & (1 << k)) enabled[count++] = k;
        const int kind = enabled[n % count];
        Query &q = queries[kind];
        make_case(reference, r, kind);
        native.copy_from(reference);
        static const int only = std::getenv("COLLISION_ONLY") ? std::atoi(std::getenv("COLLISION_ONLY")) : -1;
        if (only >= 0 && n != only) { (void)r.chance(3); continue; }
        // A query with a callback: the native must decline, before writing anything.
        if (r.chance(3)) {
            static State check;
            check.copy_from(reference);
            check.ctx.gpr[q.entry == 0x0889CF04u ? 11 : 10] = 0x08900000u;
            d012::g_natives_on.store(true);
            AotFastView view(nullptr, nullptr, check.ram(), 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
            const AllegrexContext before = check.ctx;
            if (q.native(check.ctx, view) || std::memcmp(&before, &check.ctx, sizeof before) != 0 ||
                !check.same_memory(reference))
                fail("the native took a query with a callback");
            ++q.declined;
        }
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
        if (!same(reference, native, where)) {
            ++q.differ;
            if (std::getenv("COLLISION_SHOW") != nullptr) {
                for (std::uint32_t lane : {16u, 48u, 80u, 112u})
                    std::fprintf(stderr, "  C400 lane %u: %08X / %08X\n", lane,
                                 bits(reference.ctx.vfpu[AllegrexContext::vfpu_scalar_index(lane)]),
                                 bits(native.ctx.vfpu[AllegrexContext::vfpu_scalar_index(lane)]));
                std::fprintf(stderr, "  sphere %08X %08X %08X r %08X, move %08X %08X %08X, out %08X\n", bits(reference.rf(kRay)),
                             bits(reference.rf(kRay + 4u)), bits(reference.rf(kRay + 8u)), bits(reference.rf(kRay + 12u)),
                             bits(reference.rf(kMove)), bits(reference.rf(kMove + 4u)), bits(reference.rf(kMove + 8u)),
                             reference.ctx.gpr[8]);
            }
            if (++differ <= 10)
                std::fprintf(stderr, "case %d (%s) differs at %08X (v0 %u / %u; record distance %08X / %08X)\n", n, q.name,
                             where, reference.ctx.gpr[2], native.ctx.gpr[2], bits(reference.rf(kRecord + 4u)),
                             bits(native.rf(kRecord + 4u)));
        }
        if (reference.ctx.gpr[2] == 0u) {
            ++q.misses;
        } else {
            ++q.hits;
            if (bits(reference.rf(kRecord + 4u)) != 0xA5A50004u) ++q.recorded;
        }
    }
    for (const Query &q : queries)
        if (q.compared)
            std::printf("collision_test: %s: %d compared, %d differ; v0=1 %d (record written %d), v0=0 %d; "
                        "%d callback queries declined\n",
                        q.name, q.compared, q.differ, q.hits, q.recorded, q.misses, q.declined);
    return differ == 0 ? 0 : 1;
}
