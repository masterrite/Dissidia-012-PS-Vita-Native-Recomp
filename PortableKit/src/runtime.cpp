#include "psprecomp/runtime.hpp"
#include <cstdio>
#include <fstream>
#if defined(_WIN32)
#define PSPRECOMP_BLOCK_COUNTS_EXPORT __declspec(dllexport)
#else
#define PSPRECOMP_BLOCK_COUNTS_EXPORT __attribute__((visibility("default")))
#endif
#include "psprecomp/common.hpp"
#include "psprecomp/extra_instructions.hpp"
#include "psprecomp/interpreter.hpp"

#include <algorithm>
#include <map>
#include <limits>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <unordered_map>
#include <vector>

// The PS Vita build's counters (PortableKit/host/bench/pmu.cpp), absent elsewhere.
extern "C" [[gnu::weak]] void d012_pmu_begin(unsigned int slot, unsigned int address);
extern "C" [[gnu::weak]] void d012_pmu_end(unsigned int slot);
// (test 297) The port's state capture and switches, for overlay modules (stall_watchdog.cpp, d012_camera.cpp).
extern "C" [[gnu::weak]] void d012_capture_context(const psprecomp::AllegrexContext *ctx, unsigned int address);
extern "C" [[gnu::weak]] bool d012_switch_on(unsigned int id);

namespace psprecomp {

// See Runtime::invoke_chained_direct(). Diagnostics deliberately make this
// sticky: once instrumentation has been requested, correctness matters more
// than returning to the production fast path later in the process.
// Every Runtime's CorpusRuntime base points here (process_), so the inline
// direct chain in generated code reads these without a symbol of its own.
CorpusProcessState g_corpus_process{};
std::uint64_t g_runtime_thread_switch_generation_fast = 0u;

namespace {
using RuntimePostImportHook = void (*)(Runtime &, AllegrexContext &);
RuntimePostImportHook g_post_import_hook = nullptr;
std::int32_t g_runtime_thread_uid = -1;
std::array<char, 64> g_runtime_thread_name{};
std::uint32_t g_runtime_dispatch_pc = 0u;
// Runtime::activity(). The emulation thread is the only writer, so a count
// goes up by a relaxed load and store, a plain one on the usual hosts.
std::atomic<const Runtime::HleFunction *> g_activity_hle_function{nullptr};
std::atomic<std::uint64_t> g_activity_hle_calls{0u};
std::atomic<std::uint64_t> g_activity_starvation_boundaries{0u};

void count_activity(std::atomic<std::uint64_t> &count) noexcept {
    count.store(count.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
}

// Marks an HLE call in progress for Runtime::activity(), until it returns or
// throws.
// PSPRECOMP_HLE_TIMES: the time spent inside each HLE function, by function
// (emulation thread only), for Runtime::take_hle_times().
bool g_hle_times = false;
std::unordered_map<const Runtime::HleFunction *, std::pair<std::uint64_t, std::uint64_t>> g_hle_time;

struct HleActivity {
    explicit HleActivity(const Runtime::HleFunction *function) noexcept : function_(function) {
        count_activity(g_activity_hle_calls);
        g_activity_hle_function.store(function, std::memory_order_relaxed);
        if (g_hle_times) started_ = std::chrono::steady_clock::now();
    }
    ~HleActivity() {
        g_activity_hle_function.store(nullptr, std::memory_order_relaxed);
        if (g_hle_times) {
            auto &entry = g_hle_time[function_];
            entry.first += static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started_).count());
            ++entry.second;
        }
    }
    const Runtime::HleFunction *function_;
    std::chrono::steady_clock::time_point started_{};
    HleActivity(const HleActivity &) = delete;
    HleActivity &operator=(const HleActivity &) = delete;
};
RuntimeHeartbeatHook g_heartbeat_hook = nullptr;
std::uint64_t g_heartbeat_interval = 0u;
RuntimeStarvationHook g_starvation_hook = nullptr;
RuntimeMissingFunctionHook g_missing_function_hook = nullptr;
RuntimeUnsupportedHook g_unsupported_hook = nullptr;
std::uint64_t g_starvation_interval = 0u;
RuntimePreDispatchHook g_pre_dispatch_hook = nullptr;
RuntimePostDispatchHook g_post_dispatch_hook = nullptr;
RuntimePreChainedCallHook g_pre_chained_call_hook = nullptr;
RuntimePostChainedCallHook g_post_chained_call_hook = nullptr;
}

// Execution counter for a handful of guest addresses, armed by
// PSPRECOMP_COUNT_PC as a comma-separated list.
//
// Answering "is this routine ever reached?" needed an instrument that costs
// nothing: the existing chain tracer pushes a frame on every chained call and
// perturbed the run enough that it died before reaching the window under
// investigation.  This is a linear scan over at most eight addresses, and it
// covers both entry paths -- the outer dispatch loop and invoke_chained_call --
// because a routine reached only through chaining never appears in the outer
// dispatch profile.
namespace {
constexpr std::size_t kMaxCountedPcs = 8u;
std::array<std::uint32_t, kMaxCountedPcs> g_counted_pcs{};
std::array<std::uint64_t, kMaxCountedPcs> g_counted_pc_hits{};
std::size_t g_counted_pc_size = 0u;
bool g_counted_pcs_loaded = false;

void load_counted_pcs() {
    if (g_counted_pcs_loaded) return;
    g_counted_pcs_loaded = true;
    const char *text = std::getenv("PSPRECOMP_COUNT_PC");
    if (text == nullptr || *text == '\0') return;
    const std::string list(text);
    std::size_t begin = 0u;
    while (begin < list.size() && g_counted_pc_size < kMaxCountedPcs) {
        const std::size_t comma = list.find(',', begin);
        const std::string item = list.substr(begin, comma == std::string::npos ? std::string::npos : comma - begin);
        char *end = nullptr;
        const unsigned long value = std::strtoul(item.c_str(), &end, 0);
        if (end != item.c_str() && *end == '\0') g_counted_pcs[g_counted_pc_size++] = static_cast<std::uint32_t>(value);
        if (comma == std::string::npos) break;
        begin = comma + 1u;
    }
    if (g_counted_pc_size != 0u) g_corpus_process.chain_observers_active = true;
}

inline void count_pc(std::uint32_t pc) noexcept {
    for (std::size_t index = 0u; index < g_counted_pc_size; ++index)
        if (g_counted_pcs[index] == pc) { ++g_counted_pc_hits[index]; return; }
}
}

void report_counted_pcs() {
    for (std::size_t index = 0u; index < g_counted_pc_size; ++index)
        std::cerr << "[count-pc] pc=" << hex32(g_counted_pcs[index])
                  << " hits=" << g_counted_pc_hits[index] << "\n";
}

void set_runtime_heartbeat_hook(RuntimeHeartbeatHook hook, std::uint64_t interval) noexcept {
    g_heartbeat_hook = interval != 0u ? hook : nullptr;
    g_heartbeat_interval = interval;
}

void set_runtime_unsupported_hook(RuntimeUnsupportedHook hook) noexcept { g_unsupported_hook = hook; }

void set_runtime_missing_function_hook(RuntimeMissingFunctionHook hook) noexcept {
    g_missing_function_hook = hook;
}

void set_runtime_starvation_hook(RuntimeStarvationHook hook, std::uint64_t interval) noexcept {
    g_starvation_hook = interval != 0u ? hook : nullptr;
    g_starvation_interval = interval;
    g_corpus_process.starvation_interval =
        g_starvation_hook != nullptr
            ? static_cast<StarvationCount>(std::min<std::uint64_t>(interval, std::numeric_limits<StarvationCount>::max() / 2u))
            : StarvationCount{0u};
}

void set_runtime_pre_dispatch_hook(RuntimePreDispatchHook hook) noexcept {
    g_pre_dispatch_hook = hook;
}
void set_runtime_post_dispatch_hook(RuntimePostDispatchHook hook) noexcept {
    g_post_dispatch_hook = hook;
}
void set_runtime_pre_chained_call_hook(RuntimePreChainedCallHook hook) noexcept {
    g_pre_chained_call_hook = hook;
    if (hook != nullptr) g_corpus_process.chain_observers_active = true;
}
void set_runtime_post_chained_call_hook(RuntimePostChainedCallHook hook) noexcept {
    g_post_chained_call_hook = hook;
    if (hook != nullptr) g_corpus_process.chain_observers_active = true;
}

void set_runtime_post_import_hook(RuntimePostImportHook hook) noexcept { g_post_import_hook = hook; }
void set_runtime_thread_identity(std::int32_t uid, const std::string &name) noexcept {
    if (uid != g_runtime_thread_uid) ++g_runtime_thread_switch_generation_fast;
    g_runtime_thread_uid = uid;
    g_runtime_thread_name.fill('\0');
    const std::size_t count = std::min(name.size(), g_runtime_thread_name.size() - 1u);
    std::memcpy(g_runtime_thread_name.data(), name.data(), count);
}
std::int32_t runtime_thread_uid() noexcept { return g_runtime_thread_uid; }
const char *runtime_thread_name() noexcept { return g_runtime_thread_name.data(); }
std::uint32_t runtime_dispatch_pc() noexcept { return g_runtime_dispatch_pc; }
RuntimeExecutionContextToken capture_runtime_execution_context() noexcept {
    return RuntimeExecutionContextToken{g_runtime_thread_uid, g_runtime_thread_switch_generation_fast};
}
bool runtime_execution_context_matches(RuntimeExecutionContextToken token) noexcept {
    return token.thread_uid == g_runtime_thread_uid &&
           token.switch_generation == g_runtime_thread_switch_generation_fast;
}
std::uint64_t runtime_thread_switch_generation() noexcept {
    return g_runtime_thread_switch_generation_fast;
}
bool runtime_thread_switch_generation_matches(std::uint64_t generation) noexcept {
    return generation == g_runtime_thread_switch_generation_fast;
}

Runtime::Runtime(std::uint32_t ram_size)
    : CorpusRuntime(&corpus_host_api(), &g_corpus_process), memory_(ram_size) {
    // RAM never moves after construction, so one view serves every unit.
    fast_view_ = memory_.aot_fast_view();
    // On since the difftest over every unit with a jump table passed (test
    // 202); PSPRECOMP_NO_TAIL_CHAIN, or the setting, turns it off.
    g_corpus_process.tail_chain_off = std::getenv("PSPRECOMP_NO_TAIL_CHAIN") != nullptr;
    // Most commercial PSP titles use a few hundred import stubs. Seed a small
    // binding table so first use of a late-numbered import does not reallocate
    // in the middle of guest execution; larger profiles can still grow it.
    import_bindings_.resize(256u, nullptr);
    hle_histogram_enabled_ = std::getenv("PSPRECOMP_HLE_HISTOGRAM") != nullptr;
    g_hle_times = std::getenv("PSPRECOMP_HLE_TIMES") != nullptr;
    // PSPRECOMP_HLE_FIRST_CALLS: one line the first time each HLE function is
    // called, with the caller, so a run shows which system calls a game
    // reached and in what order.
    hle_first_calls_ = std::getenv("PSPRECOMP_HLE_FIRST_CALLS") != nullptr;
    if (hle_first_calls_) hle_histogram_enabled_ = true;
#if defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    track_dispatch_counters_ = false;
#else
    track_dispatch_counters_ =
        std::getenv("PSPRECOMP_REPORT_DISPATCH_COUNT") != nullptr ||
        std::getenv("PSPRECOMP_PROFILE_DISPATCH") != nullptr ||
        std::getenv("PSPRECOMP_COUNT_PC") != nullptr;
#endif
    // PSPRECOMP_NO_CHAIN disables cross-unit chaining outright;
    // PSPRECOMP_CHAIN_DEPTH tunes how deep it may nest without a rebuild.
    chain_depth_limit_ = 48u;
    if (const char *depth = std::getenv("PSPRECOMP_CHAIN_DEPTH")) {
        char *end = nullptr;
        const unsigned long value = std::strtoul(depth, &end, 0);
        if (end != depth && *end == '\0' && value <= 4096u)
            chain_depth_limit_ = static_cast<std::uint32_t>(value);
    }
    if (std::getenv("PSPRECOMP_NO_CHAIN") != nullptr) chain_depth_limit_ = 0u;
}

namespace {
// The six registers the dispatch error messages print are rarely enough to tell
// which operand produced a bad guest address.  Note that the hot-register cache
// (r2/r4-r7/r29/r31) is only materialized back into AllegrexContext by the
// generated outer wrapper on a normal return -- an exception unwinds past that
// flush, so exactly those six read stale here.  Every other register, including
// the callee-saved ones, is current.
void append_gpr_dump(std::ostringstream &message, const AllegrexContext &ctx) {
    static const char *const kGprNames[32] = {
        "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
        "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
    message << "\n  gpr:";
    for (std::size_t index = 0u; index < 32u; ++index) {
        if (index % 8u == 0u) message << "\n   ";
        message << ' ' << kGprNames[index] << '=' << hex32(ctx.gpr[index]);
    }
    message << "\n  (r2/r4-r7/r29/r31 may be stale: hot-register cache not flushed on unwind)";
}
}

bool Runtime::run_starvation_boundary(AllegrexContext &ctx) {
    const StarvationCount interval = g_corpus_process.starvation_interval;
    if (g_starvation_hook == nullptr || interval == 0u) return true;
    // Preserve excess work if a context switch deferred several boundaries.
    dispatches_since_import_ -= std::min(dispatches_since_import_, interval);
    count_activity(g_activity_starvation_boundaries);
    const RuntimeExecutionContextToken before = capture_runtime_execution_context();
    g_starvation_hook(*this, ctx);
    const bool same_context = runtime_execution_context_matches(before);
    if (!same_context) chain_context_invalidated_ = true;
    return same_context;
}

bool Runtime::run_interpreter_fallback(AllegrexContext &ctx) {
    if (!interpreter_fallback_enabled()) return false;
    // Each entry is bounded, so a long interpreted stretch still returns to the
    // dispatcher often enough for the starvation hook to preempt the thread.
    const std::uint32_t entry = ctx.pc;
    try {
        return interpret_allegrex(*this, ctx) != InterpreterExit::Unreachable;
    } catch (const Error &e) {
        // Name the guest code, as a fault in generated code is named.
        std::ostringstream message;
        message << e.what() << " while interpreting from " << hex32(entry) << " guest_pc=" << hex32(ctx.pc)
                << " (a0=" << hex32(ctx.gpr[4]) << ", a1=" << hex32(ctx.gpr[5]) << ", sp=" << hex32(ctx.gpr[29])
                << ", ra=" << hex32(ctx.gpr[31]) << ")";
        append_gpr_dump(message, ctx);
        throw Error(message.str());
    }
}

bool Runtime::account_dispatch_work(AllegrexContext &ctx, bool allow_preemption) {
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    if (track_dispatch_counters_) ++dispatch_work_count_;
#endif
    const StarvationCount interval = g_corpus_process.starvation_interval;
    if (interval == 0u) return true;
    ++dispatches_since_import_;
    if (!allow_preemption || dispatches_since_import_ < interval) return true;
    return run_starvation_boundary(ctx);
}

namespace {
// The dispatcher's entries (Runtime::take_dispatch_counts): relaxed counters,
// a few cycles each, and a direct-mapped table of the addresses entered.
struct DispatchTally {
    static constexpr std::size_t kSlots = 1024u;
    std::atomic<std::uint64_t> entries{0u};
    std::atomic<std::uint64_t> returns{0u};
    std::array<std::atomic<std::uint32_t>, kSlots> pc{};
    std::array<std::atomic<std::uint32_t>, kSlots> count{};
};
DispatchTally &dispatch_tally() {
    static DispatchTally tally;
    return tally;
}
inline void tally_dispatch(std::uint32_t pc, bool is_return) {
    DispatchTally &t = dispatch_tally();
    t.entries.fetch_add(1u, std::memory_order_relaxed);
    if (is_return) t.returns.fetch_add(1u, std::memory_order_relaxed);
    const std::size_t slot = (pc >> 2u) & (DispatchTally::kSlots - 1u);
    if (t.pc[slot].load(std::memory_order_relaxed) == pc) {
        t.count[slot].fetch_add(1u, std::memory_order_relaxed);
    } else if (t.count[slot].load(std::memory_order_relaxed) == 0u) {
        t.pc[slot].store(pc, std::memory_order_relaxed);
        t.count[slot].store(1u, std::memory_order_relaxed);
    }
    // (a slot taken by another address keeps it until the next report)
}
} // namespace

bool Runtime::tail_chain() { return !g_corpus_process.tail_chain_off; }
void Runtime::set_tail_chain(bool on) { g_corpus_process.tail_chain_off = !on; }

Runtime::DispatchCounts Runtime::take_dispatch_counts() {
    DispatchTally &t = dispatch_tally();
    DispatchCounts counts;
    counts.entries = t.entries.exchange(0u, std::memory_order_relaxed);
    counts.returns = t.returns.exchange(0u, std::memory_order_relaxed);
    for (std::size_t slot = 0; slot < DispatchTally::kSlots; ++slot) {
        const std::uint32_t n = t.count[slot].exchange(0u, std::memory_order_relaxed);
        if (n != 0u) counts.top.emplace_back(t.pc[slot].load(std::memory_order_relaxed), n);
    }
    std::sort(counts.top.begin(), counts.top.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    if (counts.top.size() > 12u) counts.top.resize(12u);
    return counts;
}

bool Runtime::invoke_chained_call(AllegrexContext &ctx, GuestMemory::AotFastView *shared_aot_mem) {
    // (an entry not made straight from a generated caller: counted with the
    // dispatch loop's in [dispatch])
    tally_dispatch(ctx.pc, ctx.pc == ctx.gpr[31]);
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    count_pc(ctx.pc);
#endif
    if (chain_depth_ >= chain_depth_limit_) return false;

    // Indirect jalr/vcall targets usually land in ordinary generated code too.
    // Prefer the tiny dense unit table. Units overlapped by a host/import
    // replacement are poisoned and fall back to exact PC lookup. Ownership is
    // still guarded on every native chain frame because a nested descendant
    // can cross the scheduler boundary even when this immediate unit is clean.
    // dynamic JR/JALR chains used to canonicalize the same target
    // twice: once in lookup_generated_unit() and again to locate the compact
    // direct-entry function. Do the dense generated-unit probe once and reuse
    // its unit index for both function and entry lookup.
    RecompiledFunction function = nullptr;
    RecompiledEntryFunction entry_function = nullptr;
    if (generated_unit_layout_valid_ && generated_unit_span_ != 0u) {
        const std::uint32_t canonical_pc = memory_.canonical(ctx.pc);
        if (canonical_pc >= generated_unit_base_) {
            const std::uint32_t unit_delta = canonical_pc - generated_unit_base_;
            const std::uint32_t unit_index = generated_unit_span_ == 16384u
                ? (unit_delta >> 14u) : (unit_delta / generated_unit_span_);
            if (unit_index < kGeneratedUnitFastCapacity) {
                function = generated_units_[unit_index];
                if (function != nullptr && shared_aot_mem != nullptr &&
                    generated_unit_disabled_[unit_index] == 0u)
                    entry_function = generated_unit_entries_[unit_index];
            }
        }
    }
    if (function == nullptr) {
        const std::uint32_t delta = memory_.canonical(ctx.pc) - direct_base_;
        if ((delta & 3u) != 0u) return false;
        const std::size_t index = static_cast<std::size_t>(delta) / 4u;
        if (index >= direct_chainable_.size()) return false;
        function = direct_chainable_[index];
        if (function == nullptr) return false;
    }

    const std::uint32_t target_pc = ctx.pc;
    const std::uint32_t native_depth = chain_depth_;
    // Always guard execution-context ownership. Even a clean generated unit can
    // reach a nested direct chain whose scheduler boundary switches PSP thread.
    // guarded every native chain frame; accidentally weakened
    // that invariant for the dense generated-unit path.
    // Generation alone is sufficient: it increments on every PSP thread
    // ownership change. Avoid constructing/checking a two-field token on every
    // dynamic native chain boundary in the city hot path.
    const std::uint64_t caller_generation = g_runtime_thread_switch_generation_fast;
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    if (g_pre_chained_call_hook != nullptr)
        g_pre_chained_call_hook(*this, ctx, target_pc, native_depth);
#endif
    struct DepthGuard {
        std::uint32_t &depth;
        explicit DepthGuard(std::uint32_t &value) : depth(value) { ++depth; }
        ~DepthGuard() { --depth; }
    } guard(chain_depth_);
    {
        // (As the direct chain does: the hot-function sampler reads it.)
        const FunctionMark mark(*this, target_pc);
        if (entry_function != nullptr && shared_aot_mem != nullptr) {
            entry_function(*this, ctx, 0u, *shared_aot_mem);
        } else {
            function(*this, ctx);
        }
    }
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    if (g_post_chained_call_hook != nullptr)
        g_post_chained_call_hook(*this, ctx, target_pc, native_depth);
    if (track_dispatch_counters_) ++chained_dispatches_;
#endif

    // Dynamic targets may enter a profile/native function which switches PSP
    // ownership without passing through run_starvation_boundary(). Keep the
    // generation guard here even in production; compile-time direct chains use
    // chain_context_invalidated_ and retain their cheaper hot path.
    if (caller_generation != g_runtime_thread_switch_generation_fast) {
        (void)account_dispatch_work(ctx, false);
        return false;
    }
    return account_dispatch_work(ctx, true);
}

bool Runtime::invoke_chained_unit(AllegrexContext &ctx, std::uint32_t unit_index,
                                  GuestMemory::AotFastView *shared_aot_mem) {
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    count_pc(ctx.pc);
#endif
    if (chain_depth_ >= chain_depth_limit_) return false;
    if (unit_index >= kGeneratedUnitFastCapacity || !generated_unit_layout_valid_) return false;
    RecompiledFunction function = generated_units_[unit_index];
    if (function == nullptr) return false;

    const std::uint32_t target_pc = ctx.pc;
    const std::uint32_t native_depth = chain_depth_;
    const std::uint64_t caller_generation = g_runtime_thread_switch_generation_fast;
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    if (g_pre_chained_call_hook != nullptr)
        g_pre_chained_call_hook(*this, ctx, target_pc, native_depth);
#endif
    struct DepthGuard {
        std::uint32_t &depth;
        explicit DepthGuard(std::uint32_t &value) : depth(value) { ++depth; }
        ~DepthGuard() { --depth; }
    } guard(chain_depth_);
    if (shared_aot_mem != nullptr && generated_unit_entries_[unit_index] != nullptr) {
        generated_unit_entries_[unit_index](*this, ctx, 0u, *shared_aot_mem);
    } else {
        function(*this, ctx);
    }
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    if (g_post_chained_call_hook != nullptr)
        g_post_chained_call_hook(*this, ctx, target_pc, native_depth);
    if (track_dispatch_counters_) ++chained_dispatches_;
#endif

    // A descendant scheduler boundary may have switched the PSP context while
    // this frame was active. Never let a stale native caller resume it.
    if (caller_generation != g_runtime_thread_switch_generation_fast) {
        (void)account_dispatch_work(ctx, false);
        return false;
    }
    return account_dispatch_work(ctx, true);
}

void Runtime::register_generated_unit(std::uint32_t unit_index,
                                      std::uint32_t unit_address,
                                      std::uint32_t unit_span,
                                      RecompiledFunction function,
                                      RecompiledEntryFunction entry_function) {
    if (function == nullptr || unit_span == 0u || !generated_unit_layout_valid_) return;
    if (unit_index >= kGeneratedUnitFastCapacity) return;
    const std::uint32_t canonical_address = memory_.canonical(unit_address);
    const std::uint64_t offset = static_cast<std::uint64_t>(unit_index) * unit_span;
    if (canonical_address < offset) return;
    const std::uint32_t base = canonical_address - static_cast<std::uint32_t>(offset);
    if (generated_unit_span_ == 0u) {
        generated_unit_base_ = base;
        generated_unit_span_ = unit_span;
    } else if (generated_unit_base_ != base || generated_unit_span_ != unit_span) {
        // Mixed automatic-codegen layouts are unsupported. Permanently disable
        // the optional dense path for this Runtime; exact PC dispatch remains.
        generated_units_.fill(nullptr);
        std::fill(std::begin(generated_unit_disabled_), std::end(generated_unit_disabled_), std::uint8_t{0});
        generated_unit_base_ = 0u;
        generated_unit_span_ = 0u;
        generated_unit_layout_valid_ = false;
        return;
    }
    if (generated_unit_disabled_[unit_index] == 0u)
        generated_units_[unit_index] = function;
    generated_unit_entries_[unit_index] = entry_function;
}

bool Runtime::invoke_isolated_aot(std::uint32_t address, AllegrexContext &ctx) {
    const RecompiledFunction function = lookup_function(address);
    if (function == nullptr) {
        // A real-entry corpus labels fewer addresses; run up to the next one.
        ctx.pc = address;
        return run_interpreter_fallback(ctx);
    }
    ctx.pc = address;
    function(*this, ctx);
    ctx.gpr[0] = 0u;
    return true;
}

std::vector<std::pair<std::string, std::uint64_t>> Runtime::hle_histogram() const {
    std::vector<std::pair<std::string, std::uint64_t>> entries(hle_histogram_.begin(), hle_histogram_.end());
    std::sort(entries.begin(), entries.end(), [](const auto &left, const auto &right) {
        if (left.second != right.second) return left.second > right.second;
        return left.first < right.first;
    });
    return entries;
}

void Runtime::report_hle_histogram(std::size_t limit) const {
    if (!hle_histogram_enabled_) return;
    const auto entries = hle_histogram();
    std::uint64_t total = 0u;
    for (const auto &entry : entries) total += entry.second;
    std::cerr << "[hle-histogram] unique=" << entries.size() << " calls=" << total << "\n";
    for (std::size_t index = 0; index < std::min(limit, entries.size()); ++index) {
        const auto &entry = entries[index];
        std::cerr << "[hle-histogram] " << entry.first << " count=" << entry.second
                  << " name=" << nids_.resolve(entry.first.substr(0, entry.first.find(':')),
                                               static_cast<std::uint32_t>(
                                                   std::strtoul(entry.first.substr(entry.first.find(':') + 1u).c_str(),
                                                                nullptr, 16)))
                                        .value_or("unknown")
                  << "\n";
    }
}
NidRegistry &Runtime::nids() noexcept { return nids_; }
const NidRegistry &Runtime::nids() const noexcept { return nids_; }

namespace {
// Runtime::capture_registrations: where this thread's registrations go instead.
thread_local std::vector<Runtime::CapturedRegistration> *t_captured_registrations = nullptr;
} // namespace

void Runtime::capture_registrations(std::vector<CapturedRegistration> *into) noexcept { t_captured_registrations = into; }

void Runtime::register_function(std::uint32_t address, RecompiledFunction function, std::string name) {
    if (!function) throw Error("Attempted to register a null recompiled function");
    const bool chainable = name.starts_with("recomp_unit_");
    if (t_captured_registrations != nullptr) {
        t_captured_registrations->push_back(CapturedRegistration{address, function, chainable});
        return;
    }
    const auto [entry, inserted] = functions_.insert_or_assign(address, FunctionEntry{function, std::move(name)});
    (void)entry;
    if (inserted && (address & 3u) != 0u) ++unaligned_functions_;
    index_function(address, function, chainable);
}

void Runtime::index_function(std::uint32_t address, RecompiledFunction function, bool chainable) {
    const std::uint32_t c = memory_.canonical(address);
    if ((c & 3u) != 0u || c < GuestMemory::kPhysicalBase) return;

    // The direct table covers only the window that actually holds registered
    // code.  Spanning the whole 32 MiB of guest RAM made it a 64 MiB array that
    // every outer dispatch probed at an effectively random offset, so the hot
    // path took a cache/TLB miss per dispatch.  Growing on demand keeps it at
    // the size of the executable image instead.
    constexpr std::size_t chunk = 1024u * 1024u / 4u;
    const auto shift_forward = [](std::vector<RecompiledFunction> &table, std::size_t slots) {
        std::vector<RecompiledFunction> grown(table.size() + slots, nullptr);
        std::copy(table.begin(), table.end(), grown.begin() + static_cast<std::ptrdiff_t>(slots));
        table = std::move(grown);
    };
    if (direct_functions_.empty()) {
        direct_base_ = c & ~0xFFFFFu;  // 1 MiB-aligned window start
        direct_functions_.assign(chunk, nullptr);
        direct_chainable_.assign(chunk, nullptr);
    } else if (c < direct_base_) {
        const std::size_t slots = static_cast<std::size_t>(direct_base_ - (c & ~0xFFFFFu)) / 4u;
        shift_forward(direct_functions_, slots);
        shift_forward(direct_chainable_, slots);
        direct_base_ = c & ~0xFFFFFu;
    }
    const std::size_t index = static_cast<std::size_t>(c - direct_base_) / 4u;
    // Code far past the table (a module loaded high, like scesupPreAcc at
    // 0x09B81000) stays in functions_ only: stretching the two tables to it
    // cost some 33 MiB of the port's heap for 17 KiB of code.
    constexpr std::size_t kFarSlots = 1024u * 1024u;  // 4 MiB of addresses
    if (index >= direct_functions_.size() && index - direct_functions_.size() > kFarSlots) return;
    if (index >= direct_functions_.size()) {
        const std::size_t grown = ((index / chunk) + 1u) * chunk;
        direct_functions_.resize(grown, nullptr);
        direct_chainable_.resize(grown, nullptr);
    }
    // (Only a slot that was empty changes which slots are in use: a function
    // registered over another, as the battle overlay's overrides are after
    // each install, does not.)
    if (direct_functions_[index] == nullptr && direct_chainable_[index] == nullptr) ++direct_writes_;
    direct_functions_[index] = function;
    // Import wrappers and HLE entries are deliberately excluded: chaining must
    // never run one inline, because they are where thread switches happen.
    // Assign unconditionally -- an import stub can also be covered by a unit,
    // and a later import registration has to clear the earlier unit pointer or
    // chaining would keep running the raw code instead of the wrapper.
    direct_chainable_[index] = chainable ? function : nullptr;
    sync_chain_table();

    if (!chainable && generated_unit_span_ != 0u && c >= generated_unit_base_) {
        const std::uint32_t unit_delta = c - generated_unit_base_;
        const std::size_t unit_index = static_cast<std::size_t>(unit_delta / generated_unit_span_);
        if (unit_index < kGeneratedUnitFastCapacity) {
            generated_unit_disabled_[unit_index] = 1u;
            generated_units_[unit_index] = nullptr;
        }
    }
}

Runtime::RecompiledFunction Runtime::lookup_function(std::uint32_t address) const noexcept {
    const std::uint32_t c = memory_.canonical(address);
    const std::uint32_t delta = c - direct_base_;
    if ((delta & 3u) == 0u) {
        const std::size_t index = static_cast<std::size_t>(delta) / 4u;
        if (index < direct_functions_.size()) return direct_functions_[index];
    }
    const auto found = functions_.find(address);
    return found != functions_.end() ? found->second.function : nullptr;
}

Runtime::RecompiledFunction Runtime::lookup_generated_unit(std::uint32_t address) const noexcept {
    if (!generated_unit_layout_valid_ || generated_unit_span_ == 0u) return nullptr;
    const std::uint32_t c = memory_.canonical(address);
    if (c < generated_unit_base_) return nullptr;
    const std::uint32_t delta = c - generated_unit_base_;
    const std::size_t unit_index = generated_unit_span_ == 16384u
        ? static_cast<std::size_t>(delta >> 14u)
        : static_cast<std::size_t>(delta / generated_unit_span_);
    if (unit_index >= kGeneratedUnitFastCapacity) return nullptr;
    return generated_units_[unit_index];
}

const Runtime::FunctionEntry *Runtime::lookup_entry(std::uint32_t address) const noexcept {
    const auto found = functions_.find(address);
    return found != functions_.end() ? &found->second : nullptr;
}

std::string Runtime::hle_key(std::string_view library, std::uint32_t nid) {
    std::string key;
    key.reserve(library.size() + 11u);
    key.append(library);
    key.push_back(':');
    key.append(hex32(nid));
    return key;
}

void Runtime::register_hle(std::string library, std::uint32_t nid, HleFunction function) {
    hle_[std::move(library)][nid] = std::move(function);
}

namespace {

struct ImportStub {
    std::string library;
    std::uint32_t nid{};
};

// Addresses are the executable's, so one table per process is enough, and a
// plain function pointer is all Runtime::register_function takes.
std::unordered_map<std::uint32_t, ImportStub> &import_stubs() {
    static std::unordered_map<std::uint32_t, ImportStub> table;
    return table;
}

void call_import_stub(CorpusRuntime &corpus, AllegrexContext &ctx) {
    Runtime &rt = static_cast<Runtime &>(corpus);
    const auto found = import_stubs().find(ctx.pc);
    if (found == import_stubs().end()) {
        rt.stop("No import bound at " + hex32(ctx.pc));
        return;
    }
    const auto caller = capture_runtime_execution_context();
    const std::uint32_t stub_pc = ctx.pc;
    const std::uint32_t return_address = ctx.gpr[31];
    rt.invoke_import(found->second.library, found->second.nid, ctx);
    // The call may have switched threads or taken an interrupt, in which case
    // it has already decided where execution goes next.
    if (!rt.stopped() && runtime_execution_context_matches(caller) && ctx.pc == stub_pc)
        ctx.pc = return_address;
}

} // namespace

bool Runtime::register_import_stub(std::uint32_t address, std::string library, std::uint32_t nid) {
    if (address == 0u || has_function(address)) return false;
    import_stubs()[address] = ImportStub{library, nid};
    register_function(address, &call_import_stub, library + "::" + hex32(nid));
    return true;
}

bool Runtime::has_function(std::uint32_t address) const { return lookup_function(address) != nullptr; }

Runtime::RecompiledFunction Runtime::registered_function(std::uint32_t address) const noexcept {
    return lookup_function(address);
}
std::size_t Runtime::function_count() const noexcept { return functions_.size(); }

void Runtime::set_game_root(std::filesystem::path root) { game_root_ = std::filesystem::weakly_canonical(std::move(root)); }
const std::filesystem::path &Runtime::game_root() const noexcept { return game_root_; }

std::filesystem::path Runtime::translate_path(const std::string &psp_path) const {
    std::string relative = psp_path;
    const auto colon = relative.find(':');
    if (colon != std::string::npos) relative.erase(0, colon + 1u);
    while (!relative.empty() && (relative.front() == '/' || relative.front() == '\\')) relative.erase(relative.begin());
    std::replace(relative.begin(), relative.end(), '\\', '/');
    std::filesystem::path clean;
    for (const auto &part : std::filesystem::path(relative)) {
        if (part == "..") throw Error("Rejected PSP path traversal: " + psp_path);
        if (part != ".") clean /= part;
    }
    return game_root_ / clean;
}


void Runtime::run(std::uint32_t entry, std::uint64_t max_dispatches) {
    stopped_ = false;
    stop_reason_.clear();
    cpu_.pc = entry;
    // The profiler's chain below this loop (0 unless the loop is ever nested);
    // put back when it ends.
    const std::uint32_t profile_base = profile_depth_.load(std::memory_order_relaxed);
    struct ProfileBase {
        Runtime &runtime;
        std::uint32_t base;
        ~ProfileBase() { runtime.profile_depth_.store(base, std::memory_order_relaxed); }
    } const restore_profile_base{*this, profile_base};
    load_counted_pcs();
    const bool profile_dispatch = std::getenv("PSPRECOMP_PROFILE_DISPATCH") != nullptr;
    const auto parse_environment_u64 = [](const char *name, std::uint64_t fallback = 0u) {
        const char *text = std::getenv(name);
        if (text == nullptr || *text == '\0') return fallback;
        char *end = nullptr;
        const unsigned long long value = std::strtoull(text, &end, 0);
        return end != text && *end == '\0' ? static_cast<std::uint64_t>(value) : fallback;
    };
    const std::uint64_t profile_dispatch_start =
        parse_environment_u64("PSPRECOMP_PROFILE_DISPATCH_START");
    const std::uint64_t profile_dispatch_count =
        parse_environment_u64("PSPRECOMP_PROFILE_DISPATCH_COUNT");
    std::unordered_map<std::uint32_t, std::uint64_t> dispatch_counts;
    if (profile_dispatch) dispatch_counts.reserve(4096u);
    struct DispatchSnapshot {
        std::uint32_t pc{};
        std::uint32_t a0{};
        std::uint32_t a1{};
        std::uint32_t a2{};
        std::uint32_t a3{};
        std::uint32_t sp{};
        std::uint32_t ra{};
        std::int32_t thread_uid{-1};
        std::array<char, 64> thread_name{};
    };
    std::array<DispatchSnapshot, 64> recent_dispatches{};
    std::size_t recent_count = 0u;
    std::size_t recent_next = 0u;
    const bool trace_on_error = std::getenv("PSPRECOMP_TRACE_ON_ERROR") != nullptr;
    const bool world_stream_diag = std::getenv("PSPRECOMP_WORLD_STREAM_DIAG") != nullptr;
    const bool request_alloc_diag = std::getenv("PSPRECOMP_REQUEST_ALLOC_DIAG") != nullptr;
    const bool world_stream_stop_at_callback = std::getenv("PSPRECOMP_WORLD_STREAM_STOP_AT_CALLBACK") != nullptr;
    const std::uint32_t world_stream_manager = static_cast<std::uint32_t>(
        parse_environment_u64("PSPRECOMP_WORLD_STREAM_MANAGER", 0x08E91200u));
    bool world_stream_active_known = false;
    std::uint32_t world_stream_previous_active = 0u;
    const bool heap_diag = std::getenv("PSPRECOMP_HEAP_DIAG") != nullptr;
    const bool file_object_diag = std::getenv("PSPRECOMP_FILE_OBJECT_DIAG") != nullptr;
    const bool file_object_stop_on_null = std::getenv("PSPRECOMP_FILE_OBJECT_STOP_ON_NULL") != nullptr;
    std::uint32_t trace_pc = 0u;
    bool trace_pc_enabled = false;
    if (const char *trace_pc_text = std::getenv("PSPRECOMP_TRACE_PC")) {
        char *end = nullptr;
        trace_pc = static_cast<std::uint32_t>(std::strtoul(trace_pc_text, &end, 0));
        trace_pc_enabled = end != trace_pc_text && *end == '\0';
    }
    const bool trace_dispatch = std::getenv("PSPRECOMP_TRACE") != nullptr;
    const bool strict_pc_progress = std::getenv("PSPRECOMP_STRICT_PC_PROGRESS") != nullptr;
    const bool diagnostic_dispatch = profile_dispatch || trace_on_error || world_stream_diag ||
        request_alloc_diag || world_stream_stop_at_callback || heap_diag || file_object_diag || file_object_stop_on_null ||
        trace_pc_enabled || trace_dispatch;
    const bool deferred_profile_only = profile_dispatch && profile_dispatch_start != 0u &&
        !trace_on_error && !world_stream_diag && !request_alloc_diag && !world_stream_stop_at_callback && !heap_diag &&
        !file_object_diag && !file_object_stop_on_null && !trace_pc_enabled && !trace_dispatch;
    if (deferred_profile_only) {
        const std::uint64_t profile_end = profile_dispatch_count == 0u ||
            profile_dispatch_start > std::numeric_limits<std::uint64_t>::max() - profile_dispatch_count
            ? max_dispatches
            : std::min(max_dispatches, profile_dispatch_start + profile_dispatch_count);
        std::uint64_t dispatch = 0u;
        auto execute_once = [&]() {
            const std::uint32_t before = cpu_.pc;
            chain_context_invalidated_ = false;
            const std::int32_t dispatch_thread_uid = g_runtime_thread_uid;
            RecompiledFunction function = lookup_function(before);
            if (function == nullptr && g_missing_function_hook != nullptr &&
                g_missing_function_hook(*this, cpu_, before)) {
                function = lookup_function(before);
            }
            if (function == nullptr) {
                if (!run_interpreter_fallback(cpu_)) {
                    stop("No recompiled function registered at " + hex32(before) + " (ra " + hex32(cpu_.gpr[31]) + ", t9 " + hex32(cpu_.gpr[25]) + ", v0 " + hex32(cpu_.gpr[2]) + ", sp " + hex32(cpu_.gpr[29]) + ")");
                    return;
                }
            } else {
                g_runtime_dispatch_pc = before;
            current_function_ = before;
            profile_enter(profile_base, before);
                count_pc(before);
                tally_dispatch(before, before == cpu_.gpr[31]);
                if (g_pre_dispatch_hook != nullptr)
                    g_pre_dispatch_hook(*this, cpu_, before, dispatch_thread_uid);
                try {
                    function(*this, cpu_);
                } catch (const Error &e) {
                    const FunctionEntry *function_entry = lookup_entry(before);
                    const std::string name = function_entry != nullptr ? function_entry->name : "unknown";
                    std::ostringstream message;
                    message << e.what() << " while executing " << name
                            << " dispatch=" << hex32(before) << " guest_pc=" << hex32(cpu_.pc)
                            << " (a0=" << hex32(cpu_.gpr[4]) << ", a1=" << hex32(cpu_.gpr[5])
                            << ", a2=" << hex32(cpu_.gpr[6]) << ", a3=" << hex32(cpu_.gpr[7])
                            << ", sp=" << hex32(cpu_.gpr[29]) << ", ra=" << hex32(cpu_.gpr[31]) << ")";
                    append_gpr_dump(message, cpu_);
                    throw Error(message.str());
                }
                cpu_.gpr[0] = 0u;
                if (!stopped_ && g_post_dispatch_hook != nullptr)
                    g_post_dispatch_hook(*this, cpu_, before, dispatch_thread_uid);
            }
            if (!stopped_) (void)account_dispatch_work(cpu_, true);
            if (!stopped_ && strict_pc_progress && cpu_.pc == before) {
                const FunctionEntry *function_entry = lookup_entry(before);
                const std::string name = function_entry != nullptr ? function_entry->name : "unknown";
                stop("Recompiled function returned without changing PC: " + name + " at " + hex32(before));
            }
        };
        for (; dispatch < std::min(profile_dispatch_start, max_dispatches) && !stopped_; ++dispatch)
            execute_once();
        for (; dispatch < profile_end && !stopped_; ++dispatch) {
            ++dispatch_counts[cpu_.pc];
            execute_once();
        }
        std::vector<std::pair<std::uint32_t, std::uint64_t>> hot(dispatch_counts.begin(), dispatch_counts.end());
        std::sort(hot.begin(), hot.end(), [](const auto &left, const auto &right) {
            return left.second > right.second;
        });
        std::cerr << "[profile-window] start=" << profile_dispatch_start
                  << " executed=" << dispatch
                  << " sampled=" << (dispatch >= profile_dispatch_start ? dispatch - profile_dispatch_start : 0u)
                  << " pc=" << hex32(cpu_.pc) << " unique=" << hot.size() << "\n";
        const std::size_t count = std::min<std::size_t>(30u, hot.size());
        for (std::size_t index = 0; index < count; ++index) {
            const FunctionEntry *profile_entry = lookup_entry(hot[index].first);
            std::cerr << "[profile-window] " << hex32(hot[index].first)
                      << " count=" << hot[index].second
                      << " name=" << (profile_entry != nullptr ? profile_entry->name : "unknown") << "\n";
        }
        // Says which guest addresses ran without a recompiled function, so a
        // profile can see what is worth adding to its corpus.
        report_interpreter_stats();
        if (!stopped_) stop("Dispatch profile window complete at " + hex32(cpu_.pc));
        return;
    }
    if (!diagnostic_dispatch) {
        const std::uint64_t progress_every = parse_environment_u64("PSPRECOMP_PROGRESS_EVERY");
        std::uint64_t next_progress = progress_every;
        const RuntimeHeartbeatHook heartbeat = g_heartbeat_hook;
        const std::uint64_t heartbeat_every = heartbeat != nullptr ? g_heartbeat_interval : 0u;
        std::uint64_t next_heartbeat = heartbeat_every;
        const RuntimeStarvationHook starvation = g_starvation_hook;
        const std::uint64_t starvation_every = starvation != nullptr ? g_starvation_interval : 0u;
        std::uint64_t executed_dispatches = 0u;
        for (; executed_dispatches < max_dispatches && !stopped_; ++executed_dispatches) {
            const std::uint32_t before = cpu_.pc;
            chain_context_invalidated_ = false;
            const std::int32_t dispatch_thread_uid = g_runtime_thread_uid;
            // Most outer dispatches are ordinary AOT PCs.  Resolve those
            // through the tiny generated-unit table first; the old per-PC
            // table spans several MiB and an effectively random probe here can
            // cost a cache/TLB miss at every outer return.  Any unit containing
            // a host/import override is poisoned at registration and falls
            // back to exact per-PC dispatch automatically.
            RecompiledFunction function = lookup_generated_unit(before);
            if (function == nullptr) function = lookup_function(before);
            if (function == nullptr && g_missing_function_hook != nullptr &&
                g_missing_function_hook(*this, cpu_, before)) {
                function = lookup_function(before);
            }
            if (function == nullptr) {
                if (!run_interpreter_fallback(cpu_)) {
                    stop("No recompiled function registered at " + hex32(before) + " (ra " + hex32(cpu_.gpr[31]) + ", t9 " + hex32(cpu_.gpr[25]) + ", v0 " + hex32(cpu_.gpr[2]) + ", sp " + hex32(cpu_.gpr[29]) + ")");
                    break;
                }
            } else {
                g_runtime_dispatch_pc = before;
            current_function_ = before;
            profile_enter(profile_base, before);
                count_pc(before);
                tally_dispatch(before, before == cpu_.gpr[31]);
                if (g_pre_dispatch_hook != nullptr)
                    g_pre_dispatch_hook(*this, cpu_, before, dispatch_thread_uid);
                try {
                    function(*this, cpu_);
                } catch (const Error &e) {
                    const FunctionEntry *function_entry = lookup_entry(before);
                    const std::string name = function_entry != nullptr ? function_entry->name : "unknown";
                    std::ostringstream message;
                    message << e.what() << " while executing " << name
                            << " dispatch=" << hex32(before) << " guest_pc=" << hex32(cpu_.pc)
                            << " (a0=" << hex32(cpu_.gpr[4]) << ", a1=" << hex32(cpu_.gpr[5])
                            << ", a2=" << hex32(cpu_.gpr[6]) << ", a3=" << hex32(cpu_.gpr[7])
                            << ", sp=" << hex32(cpu_.gpr[29]) << ", ra=" << hex32(cpu_.gpr[31]) << ")";
                    append_gpr_dump(message, cpu_);
                    throw Error(message.str());
                }
                // `$zero` is now enforced at every generated/HLE write site. Do not
                // dirty the context register cache line after every outer dispatch.
                if (!stopped_ && g_post_dispatch_hook != nullptr)
                    g_post_dispatch_hook(*this, cpu_, before, dispatch_thread_uid);
            }
            if (progress_every != 0u && executed_dispatches + 1u >= next_progress) {
                std::cerr << "[progress] dispatch=" << (executed_dispatches + 1u)
                          << " pc=" << hex32(cpu_.pc) << "\n";
                next_progress += progress_every;
            }
            if (heartbeat_every != 0u && executed_dispatches + 1u >= next_heartbeat) {
                heartbeat(executed_dispatches + 1u, cpu_.pc);
                next_heartbeat += heartbeat_every;
            }
            if (starvation_every != 0u && starvation != nullptr)
                (void)account_dispatch_work(cpu_, true);
            if (!stopped_ && strict_pc_progress && cpu_.pc == before) {
                const FunctionEntry *function_entry = lookup_entry(before);
                const std::string name = function_entry != nullptr ? function_entry->name : "unknown";
                stop("Recompiled function returned without changing PC: " + name + " at " + hex32(before));
            }
        }
        if (std::getenv("PSPRECOMP_REPORT_DISPATCH_COUNT") != nullptr) {
            std::cerr << "[dispatch-count] executed=" << executed_dispatches
                      << " chained=" << chained_dispatches_
                      << " total=" << (executed_dispatches + chained_dispatches_)
                      << " pc=" << hex32(cpu_.pc) << "\n";
        }
        // Says which guest addresses ran without a recompiled function, so a
        // profile can see what is worth adding to its corpus.
        report_interpreter_stats();
        if (!stopped_ && max_dispatches != 0u)
            stop("Dispatch limit reached at " + hex32(cpu_.pc));
        return;
    }
    for (std::uint64_t dispatch = 0; dispatch < max_dispatches && !stopped_; ++dispatch) {
        if (profile_dispatch) ++dispatch_counts[cpu_.pc];
        const std::uint32_t before = cpu_.pc;
        tally_dispatch(before, before == cpu_.gpr[31]);
        chain_context_invalidated_ = false;
        RecompiledFunction function = lookup_function(before);
        if (function == nullptr && g_missing_function_hook != nullptr &&
            g_missing_function_hook(*this, cpu_, before)) {
            function = lookup_function(before);
        }
        const FunctionEntry *function_entry = lookup_entry(before);
        if (function == nullptr) {
            if (!run_interpreter_fallback(cpu_)) {
                stop("No recompiled function registered at " + hex32(before) + " (ra " + hex32(cpu_.gpr[31]) + ", t9 " + hex32(cpu_.gpr[25]) + ", v0 " + hex32(cpu_.gpr[2]) + ", sp " + hex32(cpu_.gpr[29]) + ")");
                break;
            }
        } else {
            g_runtime_dispatch_pc = before;
            current_function_ = before;
            profile_enter(profile_base, before);
            count_pc(before);
            DispatchSnapshot current_snapshot{};
            current_snapshot.pc = before;
            current_snapshot.a0 = cpu_.gpr[4];
            current_snapshot.a1 = cpu_.gpr[5];
            current_snapshot.a2 = cpu_.gpr[6];
            current_snapshot.a3 = cpu_.gpr[7];
            current_snapshot.sp = cpu_.gpr[29];
            current_snapshot.ra = cpu_.gpr[31];
            current_snapshot.thread_uid = g_runtime_thread_uid;
            current_snapshot.thread_name = g_runtime_thread_name;
            recent_dispatches[recent_next] = current_snapshot;
            recent_next = (recent_next + 1u) % recent_dispatches.size();
            recent_count = std::min(recent_count + 1u, recent_dispatches.size());
            if (before == 0x089345B0u && heap_diag) {
                constexpr std::uint32_t manager = 0x08BC6500u;
                std::cerr << "[heapdiag] callback entered manager=" << hex32(manager)
                          << " global=" << hex32(memory_.load32(0x08BADEF8u)) << "\n";
                for (std::uint32_t offset = 0; offset < 0x140u; offset += 16u) {
                    std::cerr << "[heapdiag] " << hex32(manager + offset);
                    for (std::uint32_t word = 0; word < 16u; word += 4u)
                        std::cerr << " " << hex32(memory_.load32(manager + offset + word));
                    std::cerr << "\n";
                }
                std::uint32_t block = memory_.load32(manager + 8u);
                for (std::uint32_t index = 0u; block != 0u && index < 64u; ++index) {
                    if (!memory_.contains(block, 16u)) {
                        std::cerr << "[heapdiag-free] invalid=" << hex32(block) << "\n";
                        break;
                    }
                    const std::uint32_t size = memory_.load32(block + 0u);
                    const std::uint32_t prev = memory_.load32(block + 8u);
                    const std::uint32_t next = memory_.load32(block + 12u);
                    std::cerr << "[heapdiag-free] index=" << index << " block=" << hex32(block)
                              << " size=" << hex32(size) << " prev=" << hex32(prev)
                              << " next=" << hex32(next) << " end=" << hex32(block + size) << "\n";
                    block = next;
                }
            }
            if (request_alloc_diag &&
                (before == 0x089390ACu || before == 0x08939114u ||
                 before == 0x08939590u || before == 0x089395D4u ||
                 before == 0x0893961Cu || before == 0x089396D8u ||
                 before == 0x089397CCu || before == 0x08956258u)) {
                const RuntimeExecutionContextToken token = capture_runtime_execution_context();
                std::uint32_t manager = 0u;
                if (before == 0x08939590u) manager = cpu_.gpr[4];
                else if (before == 0x089395D4u || before == 0x0893961Cu ||
                         before == 0x089396D8u) manager = cpu_.gpr[16];
                else if ((before == 0x089390ACu || before == 0x08939114u) &&
                         memory_.contains(cpu_.gpr[28] + 5908u, 4u))
                    manager = memory_.load32(cpu_.gpr[28] + 5908u);
                else if (before == 0x089397CCu) manager = cpu_.gpr[4];
                std::cerr << "[reqalloc] pc=" << hex32(before)
                          << " uid=" << token.thread_uid
                          << " gen=" << token.switch_generation
                          << " v0=" << hex32(cpu_.gpr[2])
                          << " a0=" << hex32(cpu_.gpr[4])
                          << " a1=" << hex32(cpu_.gpr[5])
                          << " a2=" << hex32(cpu_.gpr[6])
                          << " a3=" << hex32(cpu_.gpr[7])
                          << " t0=" << hex32(cpu_.gpr[8])
                          << " t1=" << hex32(cpu_.gpr[9])
                          << " s0=" << hex32(cpu_.gpr[16])
                          << " s1=" << hex32(cpu_.gpr[17])
                          << " s2=" << hex32(cpu_.gpr[18])
                          << " sp=" << hex32(cpu_.gpr[29])
                          << " ra=" << hex32(cpu_.gpr[31]);
                if (manager != 0u && memory_.contains(manager + 6912u, 4u)) {
                    const std::uint32_t free_head = memory_.load32(manager + 6900u);
                    const std::uint32_t active_head = memory_.load32(manager + 6908u);
                    std::cerr << " manager=" << hex32(manager)
                              << " free_head=" << hex32(free_head)
                              << " active_head=" << hex32(active_head);
                }
                std::uint32_t request = 0u;
                if (before == 0x089397CCu) request = cpu_.gpr[5];
                else if (before == 0x089396D8u) request = cpu_.gpr[18];
                else if (before == 0x08956258u || before == 0x08939114u) request = cpu_.gpr[2];
                if (request != 0u && memory_.contains(request, 52u)) {
                    std::cerr << " req=" << hex32(request)
                              << " prev=" << hex32(memory_.load32(request + 0u))
                              << " next=" << hex32(memory_.load32(request + 4u))
                              << " size=" << memory_.load32(request + 8u)
                              << " source=" << hex32(memory_.load32(request + 16u))
                              << " offset=" << memory_.load32(request + 20u)
                              << " remaining=" << memory_.load32(request + 24u)
                              << " progressed=" << memory_.load32(request + 28u)
                              << " callback=" << hex32(memory_.load32(request + 48u));
                }
                std::cerr << "\n";
            }
            if (world_stream_diag &&
                (before == 0x08953990u || before == 0x08955134u ||
                 before == 0x08955E7Cu || before == 0x08956258u ||
                 before == 0x089563C0u || before == 0x08956408u ||
                 before == 0x089569C0u || before == 0x089569E0u)) {
                std::cerr << "[worlddiag] pc=" << hex32(before)
                          << " uid=" << g_runtime_thread_uid
                          << " a0=" << hex32(cpu_.gpr[4])
                          << " a1=" << hex32(cpu_.gpr[5])
                          << " ra=" << hex32(cpu_.gpr[31]);
                if (before == 0x089563C0u && memory_.contains(cpu_.gpr[4], 1040u)) {
                    const std::uint32_t manager = cpu_.gpr[4];
                    std::cerr << " req=" << hex32(cpu_.gpr[5])
                              << " f596=" << hex32(memory_.load32(manager + 596u))
                              << " f600=" << hex32(memory_.load32(manager + 600u))
                              << " event=" << memory_.load32(manager + 616u)
                              << " active=" << hex32(memory_.load32(manager + 628u))
                              << " mode=" << memory_.load32(manager + 636u)
                              << " work=" << hex32(memory_.load32(manager + 640u))
                              << " limit=" << memory_.load32(manager + 648u)
                              << " stack=" << memory_.load32(manager + 1036u);
                }
                std::uint32_t manager = world_stream_manager;
                if (before == 0x08955E7Cu || before == 0x08956258u) manager = cpu_.gpr[17];
                else if (before == 0x08956408u) manager = cpu_.gpr[16];
                else if (before == 0x089563C0u) manager = cpu_.gpr[4];
                if (manager != 0u && memory_.contains(manager + 628u, 4u)) {
                    std::cerr << " manager=" << hex32(manager)
                              << " active_before=" << hex32(memory_.load32(manager + 628u))
                              << " pending_v0=" << hex32(cpu_.gpr[2]);
                }
                std::cerr << "\n";
                if (world_stream_stop_at_callback && before == 0x089563C0u) {
                    stop("World-stream diagnostic stop at callback " + hex32(before));
                    break;
                }
            }
            if (file_object_diag &&
                (before == 0x08938F04u || before == 0x08938F7Cu || before == 0x089394A4u ||
                 before == 0x08955DCCu || before == 0x08955DFCu || before == 0x08955E58u ||
                 before == 0x08955E7Cu)) {
                const std::uint32_t manager =
                    before == 0x08955DCCu ? cpu_.gpr[4] :
                    ((before == 0x08955DFCu || before == 0x08955E58u || before == 0x08955E7Cu) ? cpu_.gpr[17] : 0u);
                const std::uint32_t object = before == 0x08938F7Cu ? cpu_.gpr[4] :
                    (before == 0x089394A4u ? cpu_.gpr[5] : 0u);
                const bool seek_pc = before == 0x08938F7Cu || before == 0x089394A4u;
                bool manager_changed = false;
                static std::uint32_t previous_manager = 0u;
                static std::uint32_t previous_file_object = 0xFFFFFFFFu;
                static std::uint32_t previous_active = 0xFFFFFFFFu;
                static std::uint32_t previous_mode = 0xFFFFFFFFu;
                std::uint32_t manager_file_object = 0u;
                std::uint32_t manager_active = 0u;
                std::uint32_t manager_mode = 0u;
                if (manager != 0u && memory_.contains(manager, 652u)) {
                    manager_file_object = memory_.load32(manager + 624u);
                    manager_active = memory_.load32(manager + 628u);
                    manager_mode = memory_.load32(manager + 636u);
                    manager_changed = manager != previous_manager ||
                        manager_file_object != previous_file_object ||
                        manager_active != previous_active || manager_mode != previous_mode;
                    previous_manager = manager;
                    previous_file_object = manager_file_object;
                    previous_active = manager_active;
                    previous_mode = manager_mode;
                }
                const bool should_log = before == 0x08938F04u ||
                    (seek_pc && object == 0u) || manager_changed;
                if (should_log) {
                    std::cerr << "[fileobj] pc=" << hex32(before)
                              << " uid=" << g_runtime_thread_uid
                              << " name=" << g_runtime_thread_name.data()
                              << " v0=" << hex32(cpu_.gpr[2])
                              << " a0=" << hex32(cpu_.gpr[4])
                              << " a1=" << hex32(cpu_.gpr[5])
                              << " a2=" << hex32(cpu_.gpr[6])
                              << " a3=" << hex32(cpu_.gpr[7])
                              << " s0=" << hex32(cpu_.gpr[16])
                              << " s1=" << hex32(cpu_.gpr[17])
                              << " sp=" << hex32(cpu_.gpr[29])
                              << " ra=" << hex32(cpu_.gpr[31]);
                    if (before == 0x08938F04u && memory_.contains(cpu_.gpr[4])) {
                        try { std::cerr << " path=\"" << memory_.read_c_string(cpu_.gpr[4], 512u) << "\""; } catch (...) {}
                    }
                    if (manager != 0u && memory_.contains(manager, 652u)) {
                        std::cerr << " manager=" << hex32(manager)
                                  << " f596=" << hex32(memory_.load32(manager + 596u))
                                  << " f600=" << hex32(memory_.load32(manager + 600u))
                                  << " event=" << memory_.load32(manager + 616u)
                                  << " fileobj=" << hex32(manager_file_object)
                                  << " active=" << hex32(manager_active)
                                  << " mode=" << manager_mode
                                  << " work=" << hex32(memory_.load32(manager + 640u))
                                  << " offset=" << memory_.load32(manager + 644u)
                                  << " length=" << memory_.load32(manager + 648u);
                    }
                    if (object != 0u && memory_.contains(object, 16u)) {
                        std::cerr << " object=" << hex32(object)
                                  << " words=" << hex32(memory_.load32(object + 0u))
                                  << "," << hex32(memory_.load32(object + 4u))
                                  << "," << hex32(memory_.load32(object + 8u))
                                  << "," << hex32(memory_.load32(object + 12u));
                    }
                    std::cerr << "\n";
                }
                if (file_object_stop_on_null && seek_pc && object == 0u) {
                    stop("File-object diagnostic stop before null seek at " + hex32(before));
                    break;
                }
            }
            if (trace_pc_enabled && before == trace_pc) {
                std::cerr << "[trace-pc] " << hex32(before) << " " << (function_entry != nullptr ? function_entry->name : std::string("unknown"))
                          << " v0=" << hex32(cpu_.gpr[2])
                          << " a0=" << hex32(cpu_.gpr[4])
                          << " a1=" << hex32(cpu_.gpr[5])
                          << " a2=" << hex32(cpu_.gpr[6])
                          << " a3=" << hex32(cpu_.gpr[7])
                          << " s0=" << hex32(cpu_.gpr[16])
                          << " s1=" << hex32(cpu_.gpr[17])
                          << " s2=" << hex32(cpu_.gpr[18])
                          << " s3=" << hex32(cpu_.gpr[19])
                          << " sp=" << hex32(cpu_.gpr[29])
                          << " ra=" << hex32(cpu_.gpr[31]);
                if (memory_.contains(cpu_.gpr[4])) {
                    try { std::cerr << " a0str=\"" << memory_.read_c_string(cpu_.gpr[4], 256u) << "\""; } catch (...) {}
                }
                if (memory_.contains(cpu_.gpr[5])) {
                    try { std::cerr << " a1str=\"" << memory_.read_c_string(cpu_.gpr[5], 256u) << "\""; } catch (...) {}
                }
                if (std::getenv("PSPRECOMP_TRACE_MEM") != nullptr) {
                    for (const auto &[label, address] : std::array<std::pair<const char *, std::uint32_t>, 2>{{{"a0mem", cpu_.gpr[4]}, {"a1mem", cpu_.gpr[5]}}}) {
                        if (!memory_.contains(address, 32u)) continue;
                        std::cerr << " " << label << "=";
                        for (std::uint32_t offset = 0; offset < 32u; offset += 4u)
                            std::cerr << (offset == 0u ? "" : ",") << hex32(memory_.load32(address + offset));
                    }
                }
                std::cerr << "\n";
            }
            if (std::getenv("PSPRECOMP_TRACE") != nullptr) {
                std::cerr << "[dispatch] " << hex32(before) << " " << (function_entry != nullptr ? function_entry->name : std::string("unknown"))
                          << " a0=" << hex32(cpu_.gpr[4])
                          << " a1=" << hex32(cpu_.gpr[5])
                          << " a2=" << hex32(cpu_.gpr[6])
                          << " a3=" << hex32(cpu_.gpr[7])
                          << " sp=" << hex32(cpu_.gpr[29])
                          << " ra=" << hex32(cpu_.gpr[31]) << "\n";
            }
            try {
                function(*this, cpu_);
            } catch (const Error &e) {
                if (trace_on_error) {
                    std::cerr << "[recent-dispatches] oldest-to-newest count=" << recent_count << "\n";
                    const std::size_t first = (recent_next + recent_dispatches.size() - recent_count) % recent_dispatches.size();
                    for (std::size_t index = 0; index < recent_count; ++index) {
                        const DispatchSnapshot &snapshot = recent_dispatches[(first + index) % recent_dispatches.size()];
                        std::cerr << "[recent] uid=" << snapshot.thread_uid
                                  << " name=" << snapshot.thread_name.data()
                                  << " pc=" << hex32(snapshot.pc)
                                  << " a0=" << hex32(snapshot.a0)
                                  << " a1=" << hex32(snapshot.a1)
                                  << " a2=" << hex32(snapshot.a2)
                                  << " a3=" << hex32(snapshot.a3)
                                  << " sp=" << hex32(snapshot.sp)
                                  << " ra=" << hex32(snapshot.ra) << "\n";
                    }
                }
                std::ostringstream message;
                message << e.what() << " while executing " << (function_entry != nullptr ? function_entry->name : std::string("unknown")) << " dispatch=" << hex32(before) << " guest_pc=" << hex32(cpu_.pc)
                        << " (a0=" << hex32(cpu_.gpr[4]) << ", a1=" << hex32(cpu_.gpr[5])
                        << ", a2=" << hex32(cpu_.gpr[6]) << ", a3=" << hex32(cpu_.gpr[7])
                        << ", sp=" << hex32(cpu_.gpr[29]) << ", ra=" << hex32(cpu_.gpr[31]) << ")";
                append_gpr_dump(message, cpu_);
                throw Error(message.str());
            }
            cpu_.gpr[0] = 0u;
            if (world_stream_diag && world_stream_manager != 0u &&
                memory_.contains(world_stream_manager + 628u, 4u)) {
                const std::uint32_t active = memory_.load32(world_stream_manager + 628u);
                if (!world_stream_active_known) {
                    world_stream_previous_active = active;
                    world_stream_active_known = true;
                } else if (active != world_stream_previous_active) {
                    std::cerr << "[worlddiag-transition] dispatch_pc=" << hex32(before)
                              << " uid_before=" << current_snapshot.thread_uid
                              << " uid_after=" << g_runtime_thread_uid
                              << " manager=" << hex32(world_stream_manager)
                              << " active=" << hex32(world_stream_previous_active)
                              << "->" << hex32(active)
                              << " next_pc=" << hex32(cpu_.pc);
                    if (active != 0u && memory_.contains(active, 52u)) {
                        std::cerr << " source=" << hex32(memory_.load32(active + 16u))
                                  << " offset=" << memory_.load32(active + 20u)
                                  << " remaining=" << memory_.load32(active + 24u)
                                  << " progressed=" << memory_.load32(active + 28u)
                                  << " callback=" << hex32(memory_.load32(active + 48u));
                    }
                    std::cerr << "\n";
                    world_stream_previous_active = active;
                }
                if (before == 0x08955E7Cu || before == 0x08956258u ||
                    before == 0x08956408u || before == 0x089563C0u) {
                    std::cerr << "[worlddiag-after] dispatch_pc=" << hex32(before)
                              << " uid_before=" << current_snapshot.thread_uid
                              << " uid_after=" << g_runtime_thread_uid
                              << " manager=" << hex32(world_stream_manager)
                              << " active_after=" << hex32(active)
                              << " next_pc=" << hex32(cpu_.pc) << "\n";
                }
            }
            if (!stopped_ && g_post_dispatch_hook != nullptr)
                g_post_dispatch_hook(*this, cpu_, before, current_snapshot.thread_uid);
        }
        // Starvation preemption must behave identically under diagnostics, or a
        // traced run would stall where a production run makes progress.
        if (g_starvation_hook != nullptr && g_starvation_interval != 0u)
            (void)account_dispatch_work(cpu_, true);
        // A recompiled unit may explicitly redispatch to its own entry through
        // a guest jump table or self-loop.  This is legal PSP control flow and
        // must not be confused with a missing PC write.  The dispatch cap still
        // bounds genuine infinite loops.  Keep the old assertion available as
        // an opt-in diagnostic when investigating generated-code fallthrough.
        if (!stopped_ && cpu_.pc == before && strict_pc_progress) {
            if (trace_on_error) {
                std::cerr << "[unchanged-pc] pc=" << hex32(before)
                          << " function=" << (function_entry != nullptr ? function_entry->name : std::string("unknown"))
                          << " v0=" << hex32(cpu_.gpr[2])
                          << " a0=" << hex32(cpu_.gpr[4])
                          << " a1=" << hex32(cpu_.gpr[5])
                          << " a2=" << hex32(cpu_.gpr[6])
                          << " a3=" << hex32(cpu_.gpr[7])
                          << " t0=" << hex32(cpu_.gpr[8])
                          << " t1=" << hex32(cpu_.gpr[9])
                          << " t2=" << hex32(cpu_.gpr[10])
                          << " t3=" << hex32(cpu_.gpr[11])
                          << " sp=" << hex32(cpu_.gpr[29])
                          << " ra=" << hex32(cpu_.gpr[31]) << "\n";
            }
            stop("Recompiled function returned without changing PC: " + (function_entry != nullptr ? function_entry->name : std::string("unknown")) + " at " + hex32(before));
        }
    }
    if (!stopped_ && max_dispatches != 0u) {
        if (trace_on_error) {
            std::cerr << "[recent-dispatches] dispatch-limit oldest-to-newest count=" << recent_count << "\n";
            const std::size_t first = (recent_next + recent_dispatches.size() - recent_count) % recent_dispatches.size();
            for (std::size_t index = 0; index < recent_count; ++index) {
                const DispatchSnapshot &snapshot = recent_dispatches[(first + index) % recent_dispatches.size()];
                std::cerr << "[recent] uid=" << snapshot.thread_uid
                          << " name=" << snapshot.thread_name.data()
                          << " pc=" << hex32(snapshot.pc)
                          << " a0=" << hex32(snapshot.a0)
                          << " a1=" << hex32(snapshot.a1)
                          << " a2=" << hex32(snapshot.a2)
                          << " a3=" << hex32(snapshot.a3)
                          << " sp=" << hex32(snapshot.sp)
                          << " ra=" << hex32(snapshot.ra) << "\n";
            }
        }
        if (profile_dispatch) {
            std::vector<std::pair<std::uint32_t, std::uint64_t>> hot(dispatch_counts.begin(), dispatch_counts.end());
            std::sort(hot.begin(), hot.end(), [](const auto &left, const auto &right) {
                return left.second > right.second;
            });
            std::cerr << "[profile] dispatch limit pc=" << hex32(cpu_.pc)
                      << " unique=" << hot.size() << "\n";
            const std::size_t count = std::min<std::size_t>(20u, hot.size());
            for (std::size_t index = 0; index < count; ++index) {
                const auto function = functions_.find(hot[index].first);
                std::cerr << "[profile] " << hex32(hot[index].first)
                          << " count=" << hot[index].second
                          << " name=" << (function != functions_.end() ? function->second.name : "unknown")
                          << "\n";
            }
        }
        stop("Dispatch limit reached at " + hex32(cpu_.pc));
    }
    // Says which guest addresses ran without a recompiled function, so a
    // profile can see what is worth adding to its corpus.
    report_interpreter_stats();
}

void Runtime::stop(std::string reason) { stopped_ = true; stop_reason_ = std::move(reason); }
bool Runtime::stopped() const noexcept { return stopped_; }
const std::string &Runtime::stop_reason() const noexcept { return stop_reason_; }

void Runtime::unsupported(std::uint32_t pc, std::uint32_t instruction, const std::string &reason) {
    // Overlaid code can make a previously generated address invalid. Give the
    // profile a chance to replace it and resume at the same guest PC.
    if (g_unsupported_hook != nullptr && g_unsupported_hook(*this, cpu_, pc, instruction)) {
        cpu_.pc = pc;
        return;
    }
    stop("Unsupported Allegrex instruction " + hex32(instruction) + " at " + hex32(pc) + ": " + reason);
}

void Runtime::arithmetic_overflow(std::uint32_t pc, std::uint32_t instruction) {
    stop("Allegrex arithmetic overflow for " + hex32(instruction) + " at " + hex32(pc));
}

void Runtime::unregister_functions(std::uint32_t start, std::uint32_t end) { take_functions(start, end, nullptr); }

void Runtime::take_functions(std::uint32_t start, std::uint32_t end,
                             std::vector<decltype(functions_)::node_type> *keep) {
    const auto clear_direct = [this](std::uint32_t address) {
        const std::uint32_t c = memory_.canonical(address);
        if (c >= direct_base_) {
            const std::size_t index = static_cast<std::size_t>(c - direct_base_) / 4u;
            if (index < direct_functions_.size()) {
                if (direct_functions_[index] != nullptr || direct_chainable_[index] != nullptr) ++direct_writes_;
                direct_functions_[index] = nullptr;
                direct_chainable_[index] = nullptr;
                sync_chain_table();
            }
        }
    };
    const auto take = [&](decltype(functions_)::const_iterator it) {
        clear_direct(it->first);
        if ((it->first & 3u) != 0u) --unaligned_functions_;
        if (keep != nullptr) keep->push_back(functions_.extract(it));
        else functions_.erase(it);
    };
    if (end <= start) return;
    const std::uint64_t words = (static_cast<std::uint64_t>(end) - start + 3u) / 4u;
    const std::uint32_t aligned_start = (start + 3u) & ~3u;
    if (unaligned_functions_ == 0u && memory_.canonical(aligned_start) == aligned_start &&
        aligned_start >= direct_base_ && aligned_start >= GuestMemory::kPhysicalBase &&
        memory_.canonical(end - 1u) == end - 1u) {
        // Every registration at an aligned address of the range is in the
        // direct table too: look up only the ones it has.
        const std::size_t first = static_cast<std::size_t>(aligned_start - direct_base_) / 4u;
        // (In 64 bits, then narrowed: no larger than the table's size.)
        const std::size_t last = static_cast<std::size_t>(std::min<std::uint64_t>(
            direct_functions_.size(), (static_cast<std::uint64_t>(end) - direct_base_ + 3u) / 4u));
        for (std::size_t index = first; index < last; ++index) {
            if (direct_functions_[index] == nullptr) continue;
            const auto found = functions_.find(direct_base_ + static_cast<std::uint32_t>(index) * 4u);
            if (found != functions_.end()) take(found);
        }
        return;
    }
    if (unaligned_functions_ == 0u && words < functions_.size()) {
        // Every registration is at a multiple of four: look up each such
        // address of the range rather than walk the whole table.
        for (std::uint64_t address = (start + 3ull) & ~3ull; address < end; address += 4u) {
            const auto found = functions_.find(static_cast<std::uint32_t>(address));
            if (found != functions_.end()) take(found);
        }
        return;
    }
    for (auto it = functions_.begin(); it != functions_.end();) {
        if (it->first < start || it->first >= end) {
            ++it;
            continue;
        }
        const auto next = std::next(it);
        take(it);
        it = next;
    }
}

void Runtime::park_functions(std::uint64_t key, std::uint32_t start, std::uint32_t end) {
    const std::uint32_t aligned = (start + 3u) & ~3u;
    if (unaligned_functions_ == 0u && end > aligned && memory_.canonical(aligned) == aligned &&
        memory_.canonical(end - 1u) == end - 1u && aligned >= direct_base_ && aligned >= GuestMemory::kPhysicalBase) {
        const std::size_t first = static_cast<std::size_t>(aligned - direct_base_) / 4u;
        const std::size_t last = static_cast<std::size_t>(std::min<std::uint64_t>(
            direct_functions_.size(), (static_cast<std::uint64_t>(end) - direct_base_ + 3u) / 4u));
        // The key's copy is filled in place, keeping its memory from the last
        // switch: a fresh 3 MiB pair on every overlay switch broke the heap up
        // until a large allocation failed (start 0 marks a copy put back).
        ParkedSlots &slots = parked_slots_[key];
        const bool same_slots = slots.window == aligned && slots.writes_when_restored == direct_writes_ &&
                                !slots.at.empty() && first + slots.at.back() < last;
        slots.start = aligned;
        slots.window = aligned;
        last_park_scanned_ = !same_slots;
        last_park_entries_ = same_slots ? slots.at.size() : 0u;
        if (same_slots) {
            // Nothing registered or removed since it was put back: the slots
            // in use are the ones it had.
            for (std::size_t k = 0; k < slots.at.size(); ++k) {
                const std::size_t i = first + slots.at[k];
                slots.functions[k] = direct_functions_[i];
                slots.chainable[k] = direct_chainable_[i];
                direct_functions_[i] = nullptr;
                direct_chainable_[i] = nullptr;
            }
            return;
        }
        slots.at.clear();
        slots.functions.clear();
        slots.chainable.clear();
        for (std::size_t i = first; i < last; ++i) {
            if (direct_functions_[i] == nullptr && direct_chainable_[i] == nullptr) continue;
            slots.at.push_back(static_cast<std::uint32_t>(i - first));
            slots.functions.push_back(direct_functions_[i]);
            slots.chainable.push_back(direct_chainable_[i]);
            direct_functions_[i] = nullptr;
            direct_chainable_[i] = nullptr;
        }
        last_park_entries_ = slots.at.size();
        return;
    }
    last_park_scanned_ = true;
    std::vector<decltype(functions_)::node_type> kept;
    take_functions(start, end, &kept);
    parked_functions_[key] = std::move(kept);
}

void Runtime::reserve_functions(std::size_t count) { functions_.reserve(functions_.size() + count); }

bool Runtime::adopt_parked(std::uint64_t key, std::uint32_t start, std::uint32_t end,
                           const std::vector<CapturedRegistration> &captured) {
    if (const auto parked = parked_slots_.find(key); parked != parked_slots_.end() && parked->second.start != 0u)
        return false;
    if (parked_functions_.contains(key)) return false;
    const std::uint32_t aligned = (start + 3u) & ~3u;
    if (end <= aligned || aligned < direct_base_ || aligned < GuestMemory::kPhysicalBase ||
        memory_.canonical(aligned) != aligned || memory_.canonical(end - 1u) != end - 1u)
        return false;
    // Slot by slot, as index_function would fill the direct tables: aligned
    // addresses in the window, the last registration of each winning.
    std::map<std::uint32_t, std::pair<RecompiledFunction, RecompiledFunction>> at;
    for (const CapturedRegistration &r : captured) {
        const std::uint32_t c = memory_.canonical(r.address);
        if ((c & 3u) != 0u || c < aligned || c >= end) continue;
        at[(c - aligned) / 4u] = {r.function, r.chainable ? r.function : nullptr};
    }
    if (at.empty()) return false;
    ParkedSlots &slots = parked_slots_[key];
    slots.start = aligned;
    slots.window = aligned;
    slots.at.clear();
    slots.functions.clear();
    slots.chainable.clear();
    slots.at.reserve(at.size());
    slots.functions.reserve(at.size());
    slots.chainable.reserve(at.size());
    for (const auto &[offset, entry] : at) {
        slots.at.push_back(offset);
        slots.functions.push_back(entry.first);
        slots.chainable.push_back(entry.second);
    }
    slots.writes_when_restored = ~std::uint64_t{0};  // (the next park looks at every slot)
    return true;
}

bool Runtime::restore_functions(std::uint64_t key) {
    if (const auto slots = parked_slots_.find(key); slots != parked_slots_.end() && slots->second.start != 0u) {
        ParkedSlots &parked = slots->second;
        const std::uint32_t parked_start = parked.start;
        parked.start = 0u;  // put back: the memory stays for the next switch
        if (parked_start < direct_base_) return false;
        const std::size_t first = static_cast<std::size_t>(parked_start - direct_base_) / 4u;
        if (!parked.at.empty() && first + parked.at.back() >= direct_functions_.size()) return false;
        for (std::size_t k = 0; k < parked.at.size(); ++k) {
            const std::size_t i = first + parked.at[k];
            // A registration made since keeps the slot.
            if (direct_functions_[i] != nullptr) continue;
            direct_functions_[i] = parked.functions[k];
            direct_chainable_[i] = parked.chainable[k];
        }
        parked.writes_when_restored = direct_writes_;
        sync_chain_table();
        return true;
    }
    const auto parked = parked_functions_.find(key);
    if (parked == parked_functions_.end()) return false;
    std::vector<decltype(functions_)::node_type> nodes = std::move(parked->second);
    parked_functions_.erase(parked);
    for (auto &node : nodes) {
        const std::uint32_t address = node.key();
        const RecompiledFunction function = node.mapped().function;
        const bool chainable = node.mapped().name.starts_with("recomp_unit_");
        // Anything registered at the address since takes the parked entry's
        // place, as a later registration always does.
        if (functions_.contains(address)) continue;
        functions_.insert(std::move(node));
        if ((address & 3u) != 0u) ++unaligned_functions_;
        index_function(address, function, chainable);
    }
    return true;
}

void Runtime::register_native_fast_path(std::uint32_t address, NativeFastPath function) {
    const std::uint32_t canonical_address = memory_.canonical(address);
    if (!function) {
        native_fast_paths_.erase(canonical_address);
        return;
    }
    native_fast_paths_[canonical_address] = std::move(function);
}

void Runtime::invoke_native_fast_path(std::uint32_t address, AllegrexContext &ctx) {
    const std::uint32_t canonical_address = memory_.canonical(address);
    const std::uint32_t current_pc = memory_.canonical(ctx.pc);

    // A profile may use this entry at an indirect call site whose target varies.
    // If the current target is not the registered native leaf, preserve the old
    // low-overhead direct-chainable fallback without exposing profile details.
    if (current_pc != canonical_address) {
        if (current_pc < direct_base_) return;
        const std::uint32_t delta = current_pc - direct_base_;
        if ((delta & 3u) != 0u) return;
        const std::size_t index = static_cast<std::size_t>(delta) / 4u;
        if (index >= direct_chainable_.size()) return;
        const RecompiledFunction target_function = direct_chainable_[index];
        if (target_function == nullptr) return;
        target_function(*this, ctx);
        ctx.gpr[0] = 0u;
        return;
    }

    const auto fast = native_fast_paths_.find(canonical_address);
    if (fast != native_fast_paths_.end()) {
        fast->second(*this, ctx);
        ctx.gpr[0] = 0u;
        return;
    }

    // Missing profile registration is safe: execute the generated AOT body.
    const RecompiledFunction original = lookup_function(canonical_address);
    if (original == nullptr)
        throw Error("Missing AOT function for native fast path " + hex32(canonical_address));
    original(*this, ctx);
    ctx.gpr[0] = 0u;
}

// Called after the histogram has counted the call: its first time.
void Runtime::note_first_hle_call(std::string_view library, std::uint32_t nid, const AllegrexContext &ctx) {
    const auto found = hle_histogram_.find(hle_key(library, nid));
    if (found == hle_histogram_.end() || found->second != 1u) return;
    const std::string library_name(library);
    std::cerr << "[hle-first] " << ++hle_first_call_count_ << " " << library_name << "::"
              << nids_.resolve(library_name, nid).value_or(hex32(nid)) << " ra=" << hex32(ctx.gpr[31]) << std::endl;
}

void Runtime::invoke_import_cached(std::uint32_t slot, std::string_view library,
                                   std::uint32_t nid, AllegrexContext &ctx) {
    // Slots number the executable's imports. A corpus loaded at run time (an
    // overlay or module library with imports of its own) numbers its imports
    // from 0 as well, so psp_recomp gives its wrappers this slot instead
    // (tools/codegen_main.cpp, kUncachedImportSlot), and they are looked up by
    // name on every call rather than reusing the executable's binding.
    constexpr std::uint32_t kUncachedImportSlot = 0xFFFFFFFFu;
    if (slot == kUncachedImportSlot) {
        invoke_import(library, nid, ctx);
        return;
    }
    if (hle_histogram_enabled_) ++hle_histogram_[hle_key(library, nid)];

    const HleFunction *bound = slot < import_bindings_.size() ? import_bindings_[slot] : nullptr;
    if (bound == nullptr) {
        const auto library_it = hle_.find(library);
        const auto function_it = library_it != hle_.end()
            ? library_it->second.find(nid) : HleLibrary::const_iterator{};
        if (library_it == hle_.end() || function_it == library_it->second.end()) {
            const std::string library_name(library);
            const auto name = nids_.resolve(library_name, nid).value_or(hex32(nid));
            stop("Missing HLE import " + library_name + "::" + name);
            return;
        }
        if (slot >= import_bindings_.size()) import_bindings_.resize(static_cast<std::size_t>(slot) + 1u, nullptr);
        bound = &function_it->second;
        import_bindings_[slot] = bound;
    }

    if (hle_first_calls_) note_first_hle_call(library, nid, ctx);
    {
        const HleActivity activity(bound);
        (*bound)(*this, ctx);
    }
    if (!stopped_ && g_post_import_hook != nullptr) g_post_import_hook(*this, ctx);
}

void Runtime::invoke_import(std::string_view library, std::uint32_t nid, AllegrexContext &ctx) {
    // PSPRECOMP_HLE_HISTOGRAM distinguishes a genuine synchronous workload from
    // a kernel-wait livelock: real translated work barely calls into the HLE,
    // while a thread spinning on an operation the host never completes shows up
    // as a huge count on one or two wait imports.
    if (hle_histogram_enabled_) ++hle_histogram_[hle_key(library, nid)];
    const auto library_it = hle_.find(library);
    const auto function_it = library_it != hle_.end()
        ? library_it->second.find(nid) : HleLibrary::const_iterator{};
    if (library_it == hle_.end() || function_it == library_it->second.end()) {
        const std::string library_name(library);
        const auto name = nids_.resolve(library_name, nid).value_or(hex32(nid));
        stop("Missing HLE import " + library_name + "::" + name);
        return;
    }
    if (hle_first_calls_) note_first_hle_call(library, nid, ctx);
    {
        const HleActivity activity(&function_it->second);
        function_it->second(*this, ctx);
    }
    if (!stopped_ && g_post_import_hook != nullptr) g_post_import_hook(*this, ctx);
}

std::vector<Runtime::HleTime> Runtime::take_hle_times() const {
    std::vector<HleTime> out;
    for (const auto &[function, spent] : g_hle_time) out.push_back(HleTime{hle_function_name(function), spent.first, spent.second});
    g_hle_time.clear();
    std::sort(out.begin(), out.end(), [](const HleTime &a, const HleTime &b) { return a.microseconds > b.microseconds; });
    return out;
}

Runtime::Activity Runtime::activity() noexcept {
    return Activity{g_activity_hle_function.load(std::memory_order_relaxed),
                    g_activity_hle_calls.load(std::memory_order_relaxed),
                    g_activity_starvation_boundaries.load(std::memory_order_relaxed)};
}

// Only the emulation thread changes the HLE table (at start, and when a
// module's imports are bound), so another thread can walk it while that one
// is stalled.
std::string Runtime::hle_function_name(const HleFunction *function) const {
    if (function == nullptr) return {};
    for (const auto &[library, functions] : hle_) {
        for (const auto &[nid, registered] : functions) {
            if (&registered != function) continue;
            return library + "::" + nids_.resolve(library, nid).value_or(hex32(nid));
        }
    }
    return {};
}

AllegrexContext &Runtime::cpu() noexcept { return cpu_; }
const AllegrexContext &Runtime::cpu() const noexcept { return cpu_; }

// The table generated code calls the runtime through (corpus_abi.hpp). Each
// entry turns the CorpusRuntime it is given back into the Runtime it is.
struct RuntimeCorpusHost {
    static Runtime &host(CorpusRuntime &corpus) { return static_cast<Runtime &>(corpus); }
    static const Runtime &host(const CorpusRuntime &corpus) { return static_cast<const Runtime &>(corpus); }

    static const CorpusHostApi &table() {
        static const CorpusHostApi api{
            kCorpusAbiVersion,
            [](CorpusRuntime &rt, AllegrexContext &ctx, AotFastView *view) {
                return host(rt).invoke_chained_call(ctx, view);
            },
            [](CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t unit, AotFastView *view) {
                return host(rt).invoke_chained_unit(ctx, unit, view);
            },
            [](CorpusRuntime &rt, AllegrexContext &ctx) { return host(rt).run_starvation_boundary(ctx); },
            [](CorpusRuntime &rt, std::uint32_t pc, std::uint32_t instruction, const char *reason) {
                host(rt).unsupported(pc, instruction, reason);
            },
            [](CorpusRuntime &rt, std::uint32_t pc, std::uint32_t instruction) {
                host(rt).arithmetic_overflow(pc, instruction);
            },
            [](const CorpusRuntime &rt) { return host(rt).stopped(); },
            [](CorpusRuntime &rt, std::uint32_t slot, const char *library, std::uint32_t nid, AllegrexContext &ctx) {
                host(rt).invoke_import_cached(slot, library, nid, ctx);
            },
            []() { return capture_runtime_execution_context(); },
            [](RuntimeExecutionContextToken token) { return runtime_execution_context_matches(token); },
            [](CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t word) {
                execute_extra_instruction(host(rt), ctx, pc, word);
            },
            [](CorpusRuntime &rt, std::uint32_t address, std::uint32_t existing) {
                return host(rt).memory().aot_load_word_left(address, existing);
            },
            [](CorpusRuntime &rt, std::uint32_t address, std::uint32_t existing) {
                return host(rt).memory().aot_load_word_right(address, existing);
            },
            [](CorpusRuntime &rt, std::uint32_t address, std::uint32_t value) {
                host(rt).memory().aot_store_word_left(address, value);
            },
            [](CorpusRuntime &rt, std::uint32_t address, std::uint32_t value) {
                host(rt).memory().aot_store_word_right(address, value);
            },
            [](CorpusRuntime &rt, std::uint32_t address, CorpusFunction function, const char *name) {
                host(rt).register_function(address, function, name);
            },
            [](CorpusRuntime &rt, std::uint32_t unit_index, std::uint32_t unit_address, std::uint32_t unit_span,
               CorpusFunction function, CorpusEntryFunction entry_function) {
                host(rt).register_generated_unit(unit_index, unit_address, unit_span, function, entry_function);
            },
            [](CorpusRuntime &rt, AllegrexContext &ctx) {
                Runtime &runtime = host(rt);
                const std::uint32_t pc = ctx.pc;
                if (!runtime.run_interpreter_fallback(ctx))
                    runtime.stop("No recompiled entry at " + hex32(pc) +
                                 ": this corpus labels real entry points only, and the interpreter is off");
            },
            [](std::uint32_t slot, std::uint32_t address) {
                if (d012_pmu_begin != nullptr) d012_pmu_begin(slot, address);
            },
            [](std::uint32_t slot) {
                if (d012_pmu_end != nullptr) d012_pmu_end(slot);
            },
            [](CorpusRuntime &, const AllegrexContext &ctx, std::uint32_t address) {
                if (d012_capture_context != nullptr) d012_capture_context(&ctx, address);
            },
            [](std::uint32_t id) { return d012_switch_on != nullptr && d012_switch_on(id); },
        };
        return api;
    }
};

const CorpusHostApi &corpus_host_api() { return RuntimeCorpusHost::table(); }

} // namespace psprecomp

#if !defined(__vita__)
// Block execution counts of a PSPRECOMP_BLOCK_COUNTS corpus, one per guest
// word from 0x08800000 to the end of RAM, in eight corpus slots.
extern "C" {
PSPRECOMP_BLOCK_COUNTS_EXPORT std::uint32_t psprecomp_block_counts[8u * 0x600000u];
}
namespace psprecomp {
void write_block_counts(const char *path) {
    std::ofstream out(std::string(path) + ".tmp", std::ios::trunc);
    for (std::size_t i = 0; i < std::size(psprecomp_block_counts); ++i)
        if (psprecomp_block_counts[i] != 0u)
            out << std::hex << (0x08800000u + (i % 0x600000u) * 4u + static_cast<std::uint32_t>(i / 0x600000u) * 0x10000000u) << ' ' << std::dec << psprecomp_block_counts[i] << '\n';
    out.close();
    std::rename((std::string(path) + ".tmp").c_str(), path);
}
} // namespace psprecomp
#endif

// Native versions of small library routines in the game's code, named in a
// PSPRECOMP_NATIVE_FUNCTIONS file. Each leaves memory and registers as the
// original leaves them.
namespace {
psprecomp::GuestMemory &native_memory(psprecomp::CorpusRuntime &rt) {
    return static_cast<psprecomp::Runtime &>(rt).memory();
}
} // namespace

extern "C" {
// A byte at a time from the start: (a0 destination, a1 source, a2 count),
// returning the destination. An overlap with the destination ahead of the
// source repeats the source's first bytes, as the byte loop does.
PSPRECOMP_BLOCK_COUNTS_EXPORT void psprecomp_native_copy_bytes(psprecomp::AllegrexContext &ctx, psprecomp::CorpusRuntime &rt) {
    psprecomp::GuestMemory &memory = native_memory(rt);
    const std::uint32_t destination = ctx.gpr[4], source = ctx.gpr[5], count = ctx.gpr[6];
    std::uint8_t *to = count != 0u ? memory.raw_pointer(destination, count) : nullptr;
    const std::uint8_t *from = count != 0u ? static_cast<const psprecomp::GuestMemory &>(memory).raw_pointer(source, count) : nullptr;
    if (to != nullptr && from != nullptr && (to >= from + count || from >= to)) {
        std::memmove(to, from, count);
    } else {
        for (std::uint32_t i = 0; i < count; ++i) memory.store8(destination + i, memory.load8(source + i));
    }
    ctx.gpr[2] = destination;
    ctx.gpr[4] = 0xFFFFFFFFu;
    ctx.gpr[5] = source + count;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = destination + count;
    ctx.gpr[8] = 0u;
}

// (a0 destination, a1 byte, a2 count), returning the destination.
PSPRECOMP_BLOCK_COUNTS_EXPORT void psprecomp_native_fill_bytes(psprecomp::AllegrexContext &ctx, psprecomp::CorpusRuntime &rt) {
    psprecomp::GuestMemory &memory = native_memory(rt);
    const std::uint32_t destination = ctx.gpr[4], count = ctx.gpr[6];
    const auto value = static_cast<std::uint8_t>(ctx.gpr[5]);
    if (std::uint8_t *to = count != 0u ? memory.raw_pointer(destination, count) : nullptr) std::memset(to, value, count);
    else for (std::uint32_t i = 0; i < count; ++i) memory.store8(destination + i, value);
    ctx.gpr[2] = destination;
    ctx.gpr[6] = 0xFFFFFFFFu;
    ctx.gpr[7] = 0xFFFFFFFFu;
    ctx.gpr[8] = destination + count;
    ctx.gpr[9] = 0u;
}
}
