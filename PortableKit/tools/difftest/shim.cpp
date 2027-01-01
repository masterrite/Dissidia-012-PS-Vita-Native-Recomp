// The part of a difftest library that is compiled with the generation's own
// headers: CorpusRuntime's layout can differ between two generations (build 59
// narrowed the starvation counter), so each library makes its own runtime
// object and the harness only ever holds it as a pointer. Everything the
// harness and the library share is plain data whose layout has not changed:
// AllegrexContext and CorpusHostApi.
//
// The runtime made here never chains inline: every call out of a function goes
// to the harness through CorpusHostApi::chained_call, where it is logged and
// answered the same way for both generations.

#include "psprecomp/corpus_abi.hpp"

#include <cstdint>
#include <exception>

#define DT_EXPORT extern "C" __attribute__((visibility("default")))

namespace psprecomp {
// Written by build.sh: calls every register_*_unit_N the library holds.
void difftest_register_all(CorpusRuntime &runtime);
} // namespace psprecomp

namespace {

using namespace psprecomp;

CorpusProcessState g_process;
std::uint8_t *g_ram = nullptr;
std::uint32_t g_ram_mask = 0u;

// Addresses the inline fast path does not take (a generation built without
// PSPRECOMP_AOT_RAM_MASK): folded into RAM the same way the mask does.
std::uint8_t slow_load8(const void *, std::uint32_t a) { return g_ram[a & g_ram_mask]; }
std::uint16_t slow_load16(const void *, std::uint32_t a) {
    return AotFastView::read_le16(g_ram + ((a & g_ram_mask) & ~1u));
}
std::uint32_t slow_load32(const void *, std::uint32_t a) {
    return AotFastView::read_le32(g_ram + ((a & g_ram_mask) & ~3u));
}
void slow_store8(void *, std::uint32_t a, std::uint8_t v) { g_ram[a & g_ram_mask] = v; }
void slow_store16(void *, std::uint32_t a, std::uint16_t v) {
    AotFastView::write_le16(g_ram + ((a & g_ram_mask) & ~1u), v);
}
void slow_store32(void *, std::uint32_t a, std::uint32_t v) {
    AotFastView::write_le32(g_ram + ((a & g_ram_mask) & ~3u), v);
}
const AotSlowPaths g_slow{slow_load8, slow_load16, slow_load32, slow_store8, slow_store16, slow_store32};

struct ShimRuntime final : CorpusRuntime {
    ShimRuntime(const CorpusHostApi *api, std::uint8_t *ram, std::uint32_t size) : CorpusRuntime(api, &g_process) {
        fast_view_ = AotFastView(this, &g_slow, ram, size - 1u, size - 2u, size - 4u, false);
        chain_depth_limit_ = 0u;
        generated_unit_layout_valid_ = false;
    }
};

} // namespace

// The port's native forms of the game's byte copy and fill (runtime.cpp, psprecomp_native_copy_bytes and
// _fill_bytes; the generated code calls them in place of the byte loops): the same here, on the harness's RAM,
// a byte at a time from the start, leaving the registers as the loops do.
extern "C" __attribute__((visibility("hidden"))) void psprecomp_native_copy_bytes(AllegrexContext &ctx, CorpusRuntime &) {
    const std::uint32_t destination = ctx.gpr[4], source = ctx.gpr[5], count = ctx.gpr[6];
    for (std::uint32_t i = 0; i < count; ++i) g_ram[(destination + i) & g_ram_mask] = g_ram[(source + i) & g_ram_mask];
    ctx.gpr[2] = destination;
    ctx.gpr[4] = 0xFFFFFFFFu;
    ctx.gpr[5] = source + count;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = destination + count;
    ctx.gpr[8] = 0u;
}
extern "C" __attribute__((visibility("hidden"))) void psprecomp_native_fill_bytes(AllegrexContext &ctx, CorpusRuntime &) {
    const std::uint32_t destination = ctx.gpr[4], count = ctx.gpr[6];
    for (std::uint32_t i = 0; i < count; ++i) g_ram[(destination + i) & g_ram_mask] = static_cast<std::uint8_t>(ctx.gpr[5]);
    ctx.gpr[2] = destination;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = 0xFFFFFFFFu;
    ctx.gpr[8] = destination + count;
    ctx.gpr[9] = 0u;
}

DT_EXPORT std::uint32_t difftest_abi_version() { return kCorpusAbiVersion; }

DT_EXPORT void *difftest_new(const CorpusHostApi *api, std::uint8_t *ram, std::uint32_t size) {
    g_process.chain_observers_active = true;  // every call goes through the harness
    g_process.starvation_interval = 0u;
    g_ram = ram;
    g_ram_mask = size - 1u;
    return static_cast<CorpusRuntime *>(new ShimRuntime(api, ram, size));
}

DT_EXPORT void difftest_register(void *runtime) {
    difftest_register_all(*static_cast<CorpusRuntime *>(runtime));
}

// Calls into functions the harness lists (non-null in `table`, one slot per
// word from `base`) run for real, inline as the port runs them, up to `depth`
// nested; every other call still goes to the harness. This is what makes the
// inlined leaf copies (inline_leaves.py) run at all: with every call routed to
// the harness they never would.
DT_EXPORT void difftest_chain(void *runtime, const void *const *table, std::uint32_t base, std::uint32_t slots,
                              std::uint32_t depth) {
    struct Access : CorpusRuntime {
        static void set(CorpusRuntime &rt, const void *const *table, std::uint32_t base, std::uint32_t slots,
                        std::uint32_t depth) {
            Access &a = static_cast<Access &>(rt);
            a.chain_table_ = static_cast<const CorpusFunction *>(static_cast<const void *>(table));
            a.chain_table_base_ = base;
            a.chain_table_slots_ = slots;
            a.chain_depth_limit_ = depth;
        }
    };
    Access::set(*static_cast<CorpusRuntime *>(runtime), table, base, slots, depth);
    g_process.chain_observers_active = false;
}

// Before every run: a run the harness cut short (a timeout, too many calls)
// jumped out past the guards that undo the nesting depth and the current
// function, so they are put back here.
DT_EXPORT void difftest_reset(void *runtime) {
    struct Access : CorpusRuntime {
        static void reset(CorpusRuntime &rt) {
            Access &a = static_cast<Access &>(rt);
            a.chain_depth_ = 0u;
            a.current_function_ = 0u;
            a.chain_context_invalidated_ = false;
            a.dispatches_since_import_ = 0u;
            a.profile_depth_.store(0u);  // (a cut-off run leaves its chain on the profiler's stack)
        }
    };
    Access::reset(*static_cast<CorpusRuntime *>(runtime));
}

// How deep in real calls the code is, and the guest address of the innermost
// function entered by one (0 at the top: the function under test).
DT_EXPORT void difftest_where(void *runtime, std::uint32_t *depth, std::uint32_t *function) {
    struct Access : CorpusRuntime {
        static void get(CorpusRuntime &rt, std::uint32_t *d, std::uint32_t *f) {
            Access &a = static_cast<Access &>(rt);
            *d = a.chain_depth_;
            *f = a.current_function_;
        }
    };
    Access::get(*static_cast<CorpusRuntime *>(runtime), depth, function);
}

// 0: returned; 1: a C++ exception left the generated code.
DT_EXPORT int difftest_call(void *runtime, void *function, AllegrexContext *ctx) {
    try {
        reinterpret_cast<CorpusFunction>(function)(*static_cast<CorpusRuntime *>(runtime), *ctx);
        return 0;
    } catch (...) {
        return 1;
    }
}
