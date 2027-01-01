// An object's points written by hand (d012_native_points.hpp) against the generated code, bit for bit:
// 0x08831994 with everything it calls. The generated function runs with what it calls (their generated units,
// registered with a small runtime of the test's own) on one copy of a state, the native on another. The states
// are random: the object as its own model and up to three others; record tables of 0-40 records, keys 0-12 and
// the "any" key 0x12, bits 0-80 (shifts past 32 and 64), the four masks of each model and the global mask;
// bones of the model's own matrix (0x4000), the identity (0x4000 with other bits), bone matrices below and past
// the count, no bone set; ten point lists of 0-255 records, some not allocated with nothing to point at; first
// records of key 1 and records 0 and 1 of key 10 there or not; floats with NaN, infinity and signed zeros.
// Compared: v0, v1, pc, sp, the callee-saved registers (s0-s8, f20-f31), every VFPU lane, and the memory window
// (the object, models, tables, lists, the caller's stack), except what lies below the caller's sp (the
// generated functions' frames, which the native does not use).
// Also: a list not allocated with records to point at (the generated code would allocate): the native must
// decline and leave everything as it was.
// Usage: points_test [cases] [seed]; points_test --state FILE... (captured states entered at 0x08831994, made
// local from the game's RAM: never distributed)
// Built by points_test.sh against the local generated code (made from the game: not in the source tree).
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
#include "d012_hot_natives.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "points_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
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
    std::fprintf(stderr, "points_test: %s\n", what);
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
    AotFastView &view() { return fast_view_; }
};

constexpr std::uint32_t kReturn = 0x08800010u;
constexpr std::uint32_t kObject = 0x09000000u;
constexpr std::uint32_t kModels = 0x09001000u;     // three more models, 0x800 apart
constexpr std::uint32_t kInfo = 0x09003000u;       // +912's target, 0x100 apart per model (four)
constexpr std::uint32_t kTables = 0x09004000u;     // record tables, 0x800 apart
constexpr std::uint32_t kChain = 0x09006000u;      // +916 -> +132 -> +8 -> the bone set, 0x400 apart
constexpr std::uint32_t kBones = 0x09008000u;      // bone matrices, 0x1000 apart
constexpr std::uint32_t kLists = 0x09010000u;      // ten point lists, 0x2000 apart
constexpr std::uint32_t kPointers = 0x09024000u;   // their record pointers, 0x400 apart
constexpr std::uint32_t kStack = 0x09030000u;
constexpr std::uint32_t kWindow = 0x09000000u, kWindowSize = 0x00030000u;

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    void w16(std::uint32_t a, std::uint16_t v) { std::memcpy(at(a), &v, 2); }
    void w8(std::uint32_t a, std::uint8_t v) { *at(a) = v; }
    void wf(std::uint32_t a, float v) { std::memcpy(at(a), &v, 4); }
    std::uint32_t r32(std::uint32_t a) { std::uint32_t v; std::memcpy(&v, at(a), 4); return v; }
    AllegrexContext ctx{};
    // (the window, the global mask's page, and address 0, which a missing bone set reads)
    static constexpr std::uint32_t kPages[][2]{{kWindow, kWindowSize + 0x1000u}, {0x089C7000u, 0x1000u}, {0u, 0x1000u}};
    void clear() {
        for (const auto &page : kPages) std::memset(at(page[0]), 0, page[1]);
    }
    void copy_from(State &other) {
        for (const auto &page : kPages) std::memcpy(at(page[0]), other.at(page[0]), page[1]);
        ctx = other.ctx;
    }
};

bool run(State &s, std::uint32_t entry) {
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

float value(Random &r, float lo = -100.0f, float hi = 100.0f) {
    if (r.chance(1)) return std::numeric_limits<float>::quiet_NaN();
    if (r.chance(1)) return r.chance(50) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    if (r.chance(1)) return r.chance(50) ? 0.0f : -0.0f;
    return r.uniform(lo, hi);
}

std::uint32_t model_at(int i) { return i == 0 ? kObject : kModels + 0x800u * static_cast<std::uint32_t>(i - 1); }

int g_records[4];

void make_model(State &s, Random &r, int i) {
    const std::uint32_t m = model_at(i);
    for (std::uint32_t k = 0; k < 16u; ++k) s.wf(m + 4u * k, value(r, -2.0f, 2.0f));
    for (std::uint32_t k = 0; k < 16u; ++k) s.wf(m + 816u + 4u * k, value(r, -2.0f, 2.0f));
    for (std::uint32_t k = 0; k < 8u; ++k)
        s.w32(m + 1096u + 4u * k, r.chance(80) ? 0u : (r.chance(50) ? 1u << r.below(32) : r.bits()));
    const std::uint32_t info = kInfo + 0x100u * static_cast<std::uint32_t>(i);
    const std::uint32_t table = kTables + 0x800u * static_cast<std::uint32_t>(i);
    s.w32(m + 912u, info);
    s.w32(info + 24u, r.chance(3) ? 0u : table);
    const int count = r.chance(5) ? 0 : 1 + r.below(40);
    g_records[i] = count;
    s.w32(table + 0u, r.chance(70) ? 0xFFFFFFFFu : r.bits());
    s.w32(table + 4u, r.chance(70) ? 0xFFFFFFFFu : r.bits());
    s.w32(table + 8u, static_cast<std::uint32_t>(count));
    for (int k = 0; k < count; ++k) {
        const std::uint32_t rec = table + 16u + 32u * static_cast<std::uint32_t>(k);
        s.w8(rec + 0u, static_cast<std::uint8_t>(r.chance(85) ? r.below(64) : r.below(256)));
        s.w8(rec + 4u, static_cast<std::uint8_t>(r.chance(95) ? r.below(13) : r.below(256)));
        s.w8(rec + 5u, static_cast<std::uint8_t>(r.bits()));
        std::uint16_t bone;
        const int kind = r.below(100);
        if (kind < 15) bone = 0x4000u;
        else if (kind < 25) bone = static_cast<std::uint16_t>(0x4000u | (r.bits() & 0xBFFFu) | (r.chance(50) ? 1u : 0u));
        else if (kind < 90) bone = static_cast<std::uint16_t>(r.below(16));
        else if (kind < 98) bone = static_cast<std::uint16_t>(16 + r.below(100));
        else bone = static_cast<std::uint16_t>(r.bits() & 0xBFFFu);
        s.w16(rec + 6u, bone);
        for (std::uint32_t q = 8u; q < 32u; q += 4u) s.wf(rec + q, value(r));
        if (r.chance(5)) s.w32(rec + 24u, r.bits());
    }
    const std::uint32_t chain = kChain + 0x400u * static_cast<std::uint32_t>(i);
    s.w32(m + 916u, chain);
    s.w32(chain + 132u, chain + 0x100u);
    s.w32(chain + 0x100u + 8u, r.chance(3) ? 0u : chain + 0x200u);
    const std::uint32_t bones = kBones + 0x1000u * static_cast<std::uint32_t>(i);
    s.w32(chain + 0x200u + 12u, bones);
    s.w16(chain + 0x200u + 32u, static_cast<std::uint16_t>(r.chance(90) ? 16 : r.below(17)));
    for (std::uint32_t b = 0; b < 16u; ++b)
        for (std::uint32_t k = 0; k < 16u; ++k) s.wf(bones + 256u * b + 128u + 4u * k, value(r, -2.0f, 2.0f));
}

// A state; with allocating, one list not allocated whose key has records (the native must decline).
void make(State &s, Random &r, bool allocating) {
    s.clear();
    for (std::uint32_t at = kStack - 0x1000u; at < kStack + 0x1000u; at += 4u) s.wf(at, r.uniform(-100.0f, 100.0f));
    for (std::uint32_t at = 0u; at < 0x1000u; at += 4u) s.wf(at, r.uniform(-2.0f, 2.0f));
    s.w32(0x089C7EF8u, r.chance(80) ? 1u : r.bits());
    s.w32(0x089C7EFCu, r.chance(80) ? 0u : r.bits());
    const int models = 1 + r.below(4);
    for (int i = 0; i < 4; ++i) make_model(s, r, i);
    s.wf(kObject + 128u, value(r)), s.wf(kObject + 132u, value(r)), s.wf(kObject + 136u, value(r)), s.wf(kObject + 140u, value(r));
    s.w8(kObject + 406u, static_cast<std::uint8_t>(r.bits()));
    for (std::uint32_t q = 256u; q < 288u; q += 4u) s.w32(kObject + q, 0xA5A50000u | q);
    int forced = allocating ? r.below(10) : -1;
    for (int k = 0; k < 10; ++k) {
        const std::uint32_t slot = kObject + 1128u + 4u * static_cast<std::uint32_t>(k);
        if (k != forced && r.chance(40)) {
            s.w32(slot, 0u);
            continue;
        }
        const std::uint32_t list = kLists + 0x2000u * static_cast<std::uint32_t>(k);
        const std::uint32_t pointers = kPointers + 0x400u * static_cast<std::uint32_t>(k);
        s.w32(slot, list);
        const int mi = r.below(models);
        const std::uint32_t model = model_at(mi);
        s.w32(list + 0u, model);
        s.w16(list + 4u, static_cast<std::uint16_t>(r.bits()));
        const int records = g_records[mi];
        const std::uint32_t table = s.r32(s.r32(model + 912u) + 24u);
        if (k == forced) {
            // not allocated, with records of its key (the any key, or the first record's)
            if (records == 0 || table == 0u) { s.w32(s.r32(model + 912u) + 24u, kTables + 0x800u * mi); s.w32(kTables + 0x800u * mi + 8u, 1u); }
            s.w8(list + 6u, r.chance(50) ? 0x12u : *s.at(kTables + 0x800u * mi + 16u + 4u));
            s.w8(list + 7u, static_cast<std::uint8_t>(r.bits()));
            s.w32(list + 8u, 0u);
            continue;
        }
        s.w8(list + 6u, static_cast<std::uint8_t>(r.chance(10) ? 0x12u : r.below(13)));
        if (r.chance(10)) {
            // not allocated, with nothing to point at: a key no record has, or no table
            s.w8(list + 6u, 0xEEu);
            for (int q = 0; q < records; ++q) {
                const std::uint32_t rec = kTables + 0x800u * mi + 16u + 32u * static_cast<std::uint32_t>(q);
                if (*s.at(rec + 4u) == 0xEEu) s.w8(rec + 4u, 0u);
            }
            s.w8(list + 7u, static_cast<std::uint8_t>(r.bits()));
            s.w32(list + 8u, 0u);
            continue;
        }
        const int count = records == 0 ? 0 : (r.chance(3) ? r.below(256) : r.below(13));
        s.w8(list + 7u, static_cast<std::uint8_t>(count));
        s.w32(list + 8u, pointers);
        for (int q = 0; q < count; ++q)
            s.w32(pointers + 4u * static_cast<std::uint32_t>(q),
                  kTables + 0x800u * mi + 16u + 32u * static_cast<std::uint32_t>(r.below(records)));
    }
    AllegrexContext &ctx = s.ctx;
    for (int i = 1; i < 32; ++i) ctx.gpr[i] = r.bits();
    for (float &f : ctx.fpr) f = r.uniform(-100.0f, 100.0f);
    for (float &v : ctx.vfpu) v = r.uniform(-10.0f, 10.0f);
    ctx.vfpu_ctrl[0] = 0xE4u;
    ctx.vfpu_ctrl[1] = 0xE4u;
    ctx.vfpu_ctrl[2] = 0u;
    ctx.gpr[29] = kStack;
    ctx.gpr[31] = kReturn;
    ctx.gpr[4] = kObject;
}

std::uint32_t bits(float f) { return std::bit_cast<std::uint32_t>(f); }
bool nan_bits(std::uint32_t b) { return (b & 0x7F800000u) == 0x7F800000u && (b & 0x007FFFFFu) != 0u; }
// (POINTS_EXACT=1: NaNs compared bit for bit too)
bool same_bits(std::uint32_t a, std::uint32_t b) {
    static const bool exact = std::getenv("POINTS_EXACT") != nullptr;
    return a == b || (!exact && nan_bits(a) && nan_bits(b));
}

bool same(State &a, State &b, std::uint32_t &where) {
    const AllegrexContext &x = a.ctx, &y = b.ctx;
    if (x.gpr[2] != y.gpr[2]) return where = 2u, false;
    if (x.gpr[3] != y.gpr[3]) return where = 3u, false;
    if (x.pc != y.pc) return where = 100u, false;
    for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 29, 30, 31})
        if (x.gpr[i] != y.gpr[i]) return where = static_cast<std::uint32_t>(i), false;
    for (int i = 20; i < 32; ++i)
        if (!same_bits(bits(x.fpr[i]), bits(y.fpr[i]))) return where = 200u + i, false;
    for (int i = 0; i < 128; ++i)
        if (!same_bits(bits(x.vfpu[i]), bits(y.vfpu[i]))) return where = 400u + i, false;
    for (int i = 0; i < 3; ++i)
        if (x.vfpu_ctrl[i] != y.vfpu_ctrl[i]) return where = 300u + i, false;
    const std::uint32_t frame_low = kStack - 0x1000u;
    for (std::uint32_t at = kWindow; at < kWindow + kWindowSize + 0x1000u; at += 4u) {
        if (at >= frame_low && at < kStack) continue;
        if (!same_bits(a.r32(at), b.r32(at))) return where = at, false;
    }
    return true;
}
}  // namespace

// A captured state (state_*.bin) entered at 0x08831994: both ways, the whole RAM compared.
int run_state(const char *path) {
    std::FILE *in = std::fopen(path, "rb");
    if (in == nullptr) fail("cannot open the state");
    std::vector<std::uint8_t> file;
    for (int c; (c = std::fgetc(in)) != EOF;) file.push_back(static_cast<std::uint8_t>(c));
    std::fclose(in);
    const auto word = [&](std::size_t at) {
        std::uint32_t v = 0;
        if (at + 4u <= file.size()) std::memcpy(&v, file.data() + at, 4u);
        return v;
    };
    if (file.size() < 20u || std::memcmp(file.data(), "D012STAT", 8u) != 0 || word(16) != 212u) fail("not a captured state");
    static State reference, native;
    AllegrexContext &c = reference.ctx;
    std::size_t at = 20u;
    for (auto &g : c.gpr) { g = word(at); at += 4u; }
    c.hi = word(at), c.lo = word(at + 4u), at += 12u;
    for (auto &f : c.fpr) { f = std::bit_cast<float>(word(at)); at += 4u; }
    c.fcr31 = word(at), at += 4u;
    for (auto &v : c.vfpu) { v = std::bit_cast<float>(word(at)); at += 4u; }
    for (auto &v : c.vfpu_ctrl) { v = word(at); at += 4u; }
    const std::uint32_t ram_at = word(at), ram_length = word(at + 4u);
    at += 8u;
    if (ram_at != 0x08000000u || ram_length != (64u << 20u) || at + ram_length > file.size()) fail("unexpected RAM");
    std::memcpy(reference.at(0x08000000u), file.data() + at, ram_length);
    std::memcpy(native.at(0x08000000u), file.data() + at, ram_length);
    c.gpr[3] = 0x4335DAABu;   // (v1 not 0 at the entry, so that leaving it unchanged shows)
    c.gpr[31] = kReturn;
    // What the call writes overwritten first (the states come from frames where it has already run: the same
    // values again would show nothing); counted afterwards: how many of those words the call wrote.
    const std::uint32_t object = c.gpr[4];
    std::vector<std::uint32_t> filled;
    for (State *st : {&reference, &native}) {
        filled.clear();
        const auto fill = [&](std::uint32_t a, std::uint32_t v) { st->w32(a, v), filled.push_back(a); };
        for (std::uint32_t q = 256u; q < 288u; q += 4u) fill(object + q, 0xA5A50000u | q);
        for (std::uint32_t k = 0; k < 10u; ++k) {
            const std::uint32_t list = st->r32(object + 1128u + 4u * k);
            if (list == 0u) continue;
            st->w16(list + 4u, 0x7777u);
            for (std::uint32_t i = 0; i < *st->at(list + 7u); ++i)
                for (std::uint32_t q = 0; q < 28u; q += 4u) fill(list + 12u + 28u * i + q, 0xA5A50000u | q);
        }
    }
    native.ctx = c;
    d012::g_natives_on.store(false);
    if (!run(reference, 0x08831994u)) fail("the generated code stopped");
    d012::g_natives_on.store(true);
    if (!run(native, 0x08831994u)) fail("the native's run stopped");
    const AllegrexContext &x = reference.ctx, &y = native.ctx;
    int differ = 0;
    const auto report = [&](const char *what, unsigned i, std::uint32_t u, std::uint32_t v) {
        if (++differ <= 20) std::printf("  %s %u: %08X / %08X\n", what, i, u, v);
    };
    for (unsigned i : {2u, 3u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 29u, 30u, 31u})
        if (x.gpr[i] != y.gpr[i]) report("gpr", i, x.gpr[i], y.gpr[i]);
    for (unsigned i = 20; i < 32; ++i)
        if (!same_bits(bits(x.fpr[i]), bits(y.fpr[i]))) report("fpr", i, bits(x.fpr[i]), bits(y.fpr[i]));
    for (unsigned i = 0; i < 128; ++i)
        if (!same_bits(bits(x.vfpu[i]), bits(y.vfpu[i]))) report("vfpu", i, bits(x.vfpu[i]), bits(y.vfpu[i]));
    const std::uint32_t sp = c.gpr[29];
    unsigned written = 0;
    for (std::uint32_t a : filled)
        if ((reference.r32(a) & 0xFFFF0000u) != 0xA5A50000u) ++written;
    for (std::uint32_t a = 0x08000000u; a < 0x0C000000u; a += 4u) {
        if (a >= sp - 0x1000u && a < sp) continue;
        if (!same_bits(reference.r32(a), native.r32(a))) report("word at", a, reference.r32(a), native.r32(a));
    }
    std::printf("points_test: %s: object %08X, %u of %zu words written, %d differences (v0 %08X, v1 %08X / %08X)\n", path,
                object, written, filled.size(), differ, x.gpr[2], x.gpr[3], y.gpr[3]);
    return differ == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    bool states = false;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--state") == 0) states = true;
    const int cases = argc > 1 && !states ? std::atoi(argv[1]) : 20000;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "points_units_register.inc"
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    if (!g_functions.count(0x08831994u)) fail("0x08831994 is not linked");
    if (states) {
        int failed = 0;
        for (int i = 1; i < argc; ++i)
            if (std::strcmp(argv[i], "--state") != 0) failed |= run_state(argv[i]);
        return failed;
    }

    Random r(seed);
    static State reference, native;
    int differ = 0, compared = 0, declined = 0, decline_wrong = 0, placed = 0, first = 0, second = 0;
    for (int n = 0; n < cases; ++n) {
        const bool allocating = r.chance(5);
        make(reference, r, allocating);
        native.copy_from(reference);
        if (allocating) {
            // The native alone: it must decline, everything as it was.
            d012::g_natives_on.store(true);
            TestRuntime rt(native.ram());
            if (d012::native_08831994(native.ctx, rt.view())) ++decline_wrong;
            std::uint32_t where = 0u;
            if (!same(reference, native, where)) ++decline_wrong;
            ++declined;
            continue;
        }
        d012::g_natives_on.store(false);
        g_unknown_pc = 0u;
        if (!run(reference, 0x08831994u)) {
            std::fprintf(stderr, "case %d: the generated code stopped at %08X\n", n, g_unknown_pc ? g_unknown_pc : reference.ctx.pc);
            return 2;
        }
        d012::g_natives_on.store(true);
        if (!run(native, 0x08831994u)) {
            std::fprintf(stderr, "case %d: the native's run stopped at %08X\n", n, native.ctx.pc);
            return 2;
        }
        ++compared;
        std::uint32_t where = 0u;
        if (!same(reference, native, where)) {
            if (++differ <= 10)
                std::fprintf(stderr, "case %d differs at %08X (v0 %08X / %08X)\n", n, where, reference.ctx.gpr[2], native.ctx.gpr[2]);
        }
        for (int k = 0; k < 10; ++k) {
            const std::uint32_t list = reference.r32(kObject + 1128u + 4u * static_cast<std::uint32_t>(k));
            if (list != 0u) placed += static_cast<std::int16_t>(reference.r32(list + 4u) & 0xFFFFu);
        }
        if (reference.r32(kObject + 256u) != 0xA5A50100u && reference.r32(kObject + 268u) == 0x3F800000u) ++first;
        if (reference.r32(kObject + 284u) == 0x3F800000u && reference.r32(kObject + 272u) != reference.r32(kObject + 256u)) ++second;
    }
    std::printf("points_test: %d compared, %d differ; %d points placed, key 1 found %d, key 10 placed %d; "
                "%d declined (allocating), %d wrong\n",
                compared, differ, placed, first, second, declined, decline_wrong);
    return differ == 0 && decline_wrong == 0 ? 0 : 1;
}
