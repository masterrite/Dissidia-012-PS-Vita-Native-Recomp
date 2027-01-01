#pragma once

#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/nid_registry.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace psprecomp {

#if defined(_MSC_VER)
#define PSPRECOMP_RUNTIME_FORCEINLINE __forceinline
#define PSPRECOMP_RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
#define PSPRECOMP_RUNTIME_FORCEINLINE inline __attribute__((always_inline))
#define PSPRECOMP_RESTRICT __restrict__
#else
#define PSPRECOMP_RUNTIME_FORCEINLINE inline
#define PSPRECOMP_RESTRICT
#endif

// No cross-unit register cache here: keeping GPRs and FPRs live in a second object inside the huge unit
// functions pushed MSVC's optimizer past convergence (units grew past 2 GB while compiling).
void set_runtime_thread_identity(std::int32_t uid, const std::string &name) noexcept;
[[nodiscard]] std::int32_t runtime_thread_uid() noexcept;
[[nodiscard]] const char *runtime_thread_name() noexcept;
[[nodiscard]] std::uint32_t runtime_dispatch_pc() noexcept;
[[nodiscard]] RuntimeExecutionContextToken capture_runtime_execution_context() noexcept;
[[nodiscard]] bool runtime_execution_context_matches(RuntimeExecutionContextToken token) noexcept;
// Hot direct-chain guard.  The generation increments on every PSP thread
// identity transition, including switch-away/switch-back, so one 64-bit value
// is sufficient to detect stale native caller frames.  Keep the richer token
// above for diagnostics and generic/indirect paths.
[[nodiscard]] std::uint64_t runtime_thread_switch_generation() noexcept;
[[nodiscard]] bool runtime_thread_switch_generation_matches(std::uint64_t generation) noexcept;

// The runtime. Recompiled code sees only its CorpusRuntime base
// (corpus_abi.hpp); everything else here is the host's.
class Runtime : public CorpusRuntime {
public:
    using RecompiledFunction = CorpusFunction;
    using RecompiledEntryFunction = CorpusEntryFunction;
    using HleFunction = std::function<void(Runtime &, AllegrexContext &)>;
    using NativeFastPath = void (*)(Runtime &, AllegrexContext &);

    explicit Runtime(std::uint32_t ram_size = 32u * 1024u * 1024u);

    GuestMemory &memory() noexcept { return memory_; }
    const GuestMemory &memory() const noexcept { return memory_; }
    NidRegistry &nids() noexcept;
    const NidRegistry &nids() const noexcept;

    // What the emulation thread is doing, for a watchdog on another thread: the HLE function it is in (null when
    // none), and running counts of HLE calls and of starvation boundaries. Written by the emulation thread only,
    // with relaxed atomics, so a reader may see values a moment old.
    struct Activity {
        const HleFunction *hle_function{};
        std::uint64_t hle_calls{};
        std::uint64_t starvation_boundaries{};
    };
    [[nodiscard]] static Activity activity() noexcept;
    // "library::name" of a registered HLE function (the NID in hex when its
    // name is not known); empty when it is none of them.
    [[nodiscard]] std::string hle_function_name(const HleFunction *function) const;

    void register_function(std::uint32_t address, RecompiledFunction function, std::string name);
    void register_hle(std::string library, std::uint32_t nid, HleFunction function);
    // Binds a PSP import stub's address, so a jump to it calls the HLE and returns. Recompiled code calls the
    // HLE directly; the interpreter jumps to stubs. Returns false when the address already has a function, so an
    // AOT build keeps its own wrapper.
    bool register_import_stub(std::uint32_t address, std::string library, std::uint32_t nid);
    [[nodiscard]] bool has_function(std::uint32_t address) const;
    // The function registered at `address` now, or null: a port that puts a
    // native replacement there can keep the recompiled function it replaces
    // and still call it (a replacement that changes the game only sometimes).
    [[nodiscard]] RecompiledFunction registered_function(std::uint32_t address) const noexcept;
    [[nodiscard]] std::size_t function_count() const noexcept;

    void set_game_root(std::filesystem::path root);
    [[nodiscard]] const std::filesystem::path &game_root() const noexcept;
    [[nodiscard]] std::filesystem::path translate_path(const std::string &psp_path) const;

    void run(std::uint32_t entry, std::uint64_t max_dispatches = 10'000'000u);
    void stop(std::string reason);
    [[nodiscard]] bool stopped() const noexcept;
    [[nodiscard]] const std::string &stop_reason() const noexcept;

    void unsupported(std::uint32_t pc, std::uint32_t instruction, const std::string &reason);
    void arithmetic_overflow(std::uint32_t pc, std::uint32_t instruction);
    void invoke_import(std::string_view library, std::uint32_t nid, AllegrexContext &ctx);
    // Generated import wrappers have a stable numeric slot. Resolve the
    // library/NID hash maps only on the first call, then invoke the bound HLE
    // std::function directly on every subsequent frame.
    void invoke_import_cached(std::uint32_t slot, std::string_view library,
                              std::uint32_t nid, AllegrexContext &ctx);
    // Executes one registered AOT function in a caller-supplied context without
    // charging guest scheduler work. Used by host render integrations that must
    // call a pure guest math helper with an isolated stack/context.
    [[nodiscard]] bool invoke_isolated_aot(std::uint32_t address,
                                           AllegrexContext &ctx);
    // Native replacements of guest functions, registered by profiles. Removes every registration in
    // [start, end); a profile calls this before installing another overlay into the same window.
    void unregister_functions(std::uint32_t start, std::uint32_t end);
    // The same, but keeps the registrations under `key` (an overlay's identity) so restore_functions(key) can
    // put them back when that overlay returns. Each costs a hash-table move and no allocation; registering a
    // large overlay's 400,000 entries again took a quarter of a second. Parking a key again replaces what it held.
    void park_functions(std::uint64_t key, std::uint32_t start, std::uint32_t end);
    // True when `key` was parked: its registrations are back as they were.
    bool restore_functions(std::uint64_t key);
    // The tail call of jumps that leave their unit (CorpusProcessState::
    // tail_chain_off): on by default; a setting can switch it within a session.
    static bool tail_chain();
    static void set_tail_chain(bool on);
    // The PSP's own vector maths (psp_maths.hpp): off until set. PSPRECOMP_PSP_MATHS=1 or 0 decides it for good.
    static bool psp_maths();
    static void set_psp_maths(bool on);
    // Registrations recorded instead of made: while set (on the calling thread
    // only), register_function appends to *into and changes nothing; nullptr
    // turns it off. With adopt_parked, an overlay's registrations are prepared
    // as parked ones before its first install, so that install is a restore.
    struct CapturedRegistration {
        std::uint32_t address{};
        RecompiledFunction function{};
        bool chainable{};
    };
    static void capture_registrations(std::vector<CapturedRegistration> *into) noexcept;
    // Parks for `key` what installing `captured` over [start, end) would put in the direct tables (later
    // registrations win, as in index_function), as park_functions would have; the live tables are untouched.
    // False, with nothing parked, when the key is parked already or the window is not in the direct tables.
    bool adopt_parked(std::uint64_t key, std::uint32_t start, std::uint32_t end,
                      const std::vector<CapturedRegistration> &captured);
    // Room for `count` more registrations, so that registering a large
    // corpus rehashes the table once rather than every time it doubles.
    void reserve_functions(std::size_t count);
    void register_native_fast_path(std::uint32_t address, NativeFastPath function);
    void invoke_native_fast_path(std::uint32_t address, AllegrexContext &ctx);

    // Bounded cross-unit call chaining: runs a callee's unit inline instead of two outer dispatches, leaving
    // ctx.pc where the callee stopped; the caller resumes locally only when it matches its return address. A
    // unit never runs an import inline, so thread switches happen with the runtime in control, and a switched
    // context is caught by an execution-context token (the return PC alone cannot tell, since another thread
    // may resume at the same address). Depth is bounded. PSPRECOMP_NO_CHAIN=1 turns it off.
    [[nodiscard]] bool invoke_chained_call(AllegrexContext &ctx,
                                           GuestMemory::AotFastView *shared_aot_mem = nullptr);
    // Fast path for compile-time-known cross-unit targets.  Automatic AOT knows
    // the 16 KiB unit index and can avoid the large guest-PC dispatch table.
    // Units containing an import/HLE/host override fall back to the exact
    // per-PC chainability path at runtime.
    [[nodiscard]] bool invoke_chained_unit(AllegrexContext &ctx, std::uint32_t unit_index,
                                           GuestMemory::AotFastView *shared_aot_mem = nullptr);

    void register_generated_unit(std::uint32_t unit_index, std::uint32_t unit_address,
                                 std::uint32_t unit_span, RecompiledFunction function,
                                 RecompiledEntryFunction entry_function = nullptr);
    [[nodiscard]] std::uint64_t dispatch_work_count() const noexcept { return dispatch_work_count_; }

    AllegrexContext &cpu() noexcept;
    const AllegrexContext &cpu() const noexcept;

    // Ordered "library:nid -> call count" snapshot, empty unless
    // PSPRECOMP_HLE_HISTOGRAM is set.  Used to tell a synchronous compute phase
    // apart from a wait loop the host never satisfies.
    [[nodiscard]] std::vector<std::pair<std::string, std::uint64_t>> hle_histogram() const;
    void report_hle_histogram(std::size_t limit = 25u) const;

private:
    friend struct RuntimeCorpusHost;

    void note_first_hle_call(std::string_view library, std::uint32_t nid, const AllegrexContext &ctx);

    struct FunctionEntry {
        RecompiledFunction function{};
        std::string name;
    };

    struct TransparentStringHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view value) const noexcept {
            return std::hash<std::string_view>{}(value);
        }
    };
    using HleLibrary = std::unordered_map<std::uint32_t, HleFunction>;

    static std::string hle_key(std::string_view library, std::uint32_t nid);
    [[nodiscard]] RecompiledFunction lookup_function(std::uint32_t address) const noexcept;
    // Dense unit lookup for the production outer dispatcher.  Unlike
    // lookup_function(), this touches a 512-entry table rather than the
    // multi-megabyte per-PC table when the PC belongs to a clean generated
    // unit. Host/import-overlapped units are poisoned and return nullptr.
    [[nodiscard]] RecompiledFunction lookup_generated_unit(std::uint32_t address) const noexcept;
    [[nodiscard]] const FunctionEntry *lookup_entry(std::uint32_t address) const noexcept;
    // Returns false only when the starvation/preemption hook changed the PSP
    // execution context at this safe boundary.
    [[nodiscard]] bool account_dispatch_work(AllegrexContext &ctx, bool allow_preemption);
    // Called only once per configured scheduler interval by the header-inline
    // direct-chain fast path. Keeping hook/context-token work here leaves the
    // other ~4095 boundaries as a counter increment + predictable compare.
    [[nodiscard]] bool run_starvation_boundary(AllegrexContext &ctx);
    // Last resort when no function is registered at ctx.pc and the missing
    // function hook did not resolve it: interpret the guest code instead of
    // stopping. Returns false when the interpreter is disabled or the address
    // holds nothing executable, and the caller keeps its own diagnostic.
    [[nodiscard]] bool run_interpreter_fallback(AllegrexContext &ctx);

    GuestMemory memory_;
    NidRegistry nids_;
    AllegrexContext cpu_;
    std::unordered_map<std::uint32_t, FunctionEntry> functions_;
    // Registrations at addresses that are not a multiple of four; while there
    // are none, a range is cleared address by address instead of by a walk
    // over every registration.
    std::size_t unaligned_functions_{};
    // park_functions(): the registrations taken out, by key.
    std::unordered_map<std::uint64_t, std::vector<decltype(functions_)::node_type>> parked_functions_;
    // The same for a range the direct table covers whole: its slots copied out and back, the entries left in
    // functions_ (not consulted for an aligned address inside the table). Only slots holding an entry are kept,
    // `at` their offsets from the window's first slot (a 1.5 MiB overlay has about 390,000 slots and under
    // 90,000 entries).
    struct ParkedSlots {
        std::uint32_t start{};                  // 0: put back
        std::uint32_t window{};                 // the window's first address, kept when put back
        std::vector<std::uint32_t> at;
        std::vector<RecompiledFunction> functions, chainable;
        // direct_writes_ when it was put back: unchanged at the next park,
        // the slots in use are exactly `at` again, and only they are visited.
        std::uint64_t writes_when_restored{~std::uint64_t{0}};
    };
    // Slots of the direct tables that became used or empty through a
    // registration or a removal (not parking and restoring, which only move
    // entries out and back, and not a registration over a used slot).
    std::uint64_t direct_writes_{0u};
public:
    // How the last park_functions went, for the log: whether it had to look
    // at every slot of the window, and the entries it took.
    bool last_park_scanned() const noexcept { return last_park_scanned_; }
    std::size_t last_park_entries() const noexcept { return last_park_entries_; }
private:
    bool last_park_scanned_{};
    std::size_t last_park_entries_{};
    std::unordered_map<std::uint64_t, ParkedSlots> parked_slots_;
    // Takes the registrations in [start, end) out of the table and the direct
    // tables; `keep` receives them, or they are dropped.
    void take_functions(std::uint32_t start, std::uint32_t end,
                        std::vector<decltype(functions_)::node_type> *keep);
    // The direct-table part of register_function().
    void index_function(std::uint32_t address, RecompiledFunction function, bool chainable);
    // Direct PC table, covering only the registered code window rather than all
    // of guest RAM.  direct_base_ is its 1 MiB-aligned first canonical address.
    std::vector<RecompiledFunction> direct_functions_;
    // Same indexing, but null for import wrappers and every other non-unit
    // entry, so chaining can reject them with one array probe.
    std::vector<RecompiledFunction> direct_chainable_;
    std::array<RecompiledFunction, kGeneratedUnitFastCapacity> generated_units_{};
    // Entry-form companion used by dynamic JR/JALR chains so they can share the
    // caller's AotFastView instead of rebuilding RAM pointers/limits each unit.
    std::array<RecompiledEntryFunction, kGeneratedUnitFastCapacity> generated_unit_entries_{};
    std::uint32_t generated_unit_base_{};
    std::uint32_t generated_unit_span_{};
    std::uint32_t direct_base_{};
    void sync_chain_table() noexcept {
        chain_table_ = direct_chainable_.data();
        chain_table_base_ = direct_base_;
        chain_table_slots_ = static_cast<std::uint32_t>(direct_chainable_.size());
    }
    std::unordered_map<std::string, HleLibrary,
                       TransparentStringHash, std::equal_to<>> hle_;
    std::unordered_map<std::uint32_t, NativeFastPath> native_fast_paths_;
    std::vector<const HleFunction *> import_bindings_;
    std::filesystem::path game_root_;
    bool stopped_{};
    std::string stop_reason_;
    bool hle_histogram_enabled_{};
    bool hle_first_calls_{};
    std::uint64_t hle_first_call_count_{};
    std::unordered_map<std::string, std::uint64_t> hle_histogram_;
};

// Identifies the PSP execution context that entered a host import wrapper. A kernel HLE call may switch
// threads while the wrapper is on the native stack, and the new thread may wait at the same stub, so ctx.pc
// alone cannot tell. Return-address normalization only happens while the original context owns the thread.

// Prints one "[count-pc] pc=... hits=..." line per address armed through PSPRECOMP_COUNT_PC (comma-separated,
// up to eight). Counts both entry paths, the outer loop and invoke_chained_call.
void report_counted_pcs();

// register_generated_functions(CorpusRuntime &) is declared in corpus_abi.hpp.

// The table every Runtime hands its generated code (CorpusRuntime::api_). A
// program that loads a corpus at run time needs nothing else from the runtime.
[[nodiscard]] const CorpusHostApi &corpus_host_api();

// Optional liveness callback, called from the dispatch loop about every `interval` outer dispatches so a
// front end can stay responsive during long guest phases. A null hook or zero interval turns it off.
// Called when outer dispatch finds no function at `pc`. A profile may install code that only exists at run
// time (a loaded overlay) and return true to retry; false stops the runtime.
using RuntimeMissingFunctionHook = bool (*)(Runtime &, AllegrexContext &, std::uint32_t pc);
void set_runtime_missing_function_hook(RuntimeMissingFunctionHook hook) noexcept;

// Called when generated code reaches an instruction it cannot execute. A profile that can make the address
// valid again (an overlay replaced the code there) returns true and execution retries; false stops the
// runtime with the usual diagnostics.
using RuntimeUnsupportedHook = bool (*)(Runtime &, AllegrexContext &, std::uint32_t pc, std::uint32_t instruction);
void set_runtime_unsupported_hook(RuntimeUnsupportedHook hook) noexcept;

using RuntimeHeartbeatHook = void (*)(std::uint64_t dispatch, std::uint32_t pc);
void set_runtime_heartbeat_hook(RuntimeHeartbeatHook hook, std::uint64_t interval) noexcept;

// Execution-driven time and preemption. The PSP clock advances with executed cycles and the kernel preempts
// from a timer; a runtime that only advances time when a thread sleeps deadlocks against busy-waits (the world
// loader polls sceKernelGetSystemTime, sceKernelPollEventFlag and sceUmdGetDriveStat without blocking). The
// hook fires from the outer dispatch loop every `interval` dispatches, never inside a chained call: a
// dispatch boundary is a safe preemption point because ctx.pc is exactly the next instruction.
using RuntimeStarvationHook = void (*)(Runtime &, AllegrexContext &);
void set_runtime_starvation_hook(RuntimeStarvationHook hook, std::uint64_t interval) noexcept;

// Fires after a translated unit or import wrapper returns to Runtime::run, never inside a chained call, for
// one-shot scheduling barriers. `dispatch_pc` and `dispatch_thread_uid` name the unit and thread that started
// the dispatch, even if an HLE call switched `ctx` to another thread since.
using RuntimePreDispatchHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t dispatch_pc,
                                        std::int32_t dispatch_thread_uid);
void set_runtime_pre_dispatch_hook(RuntimePreDispatchHook hook) noexcept;
using RuntimePostDispatchHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t dispatch_pc,
                                         std::int32_t dispatch_thread_uid);
void set_runtime_post_dispatch_hook(RuntimePostDispatchHook hook) noexcept;

// Optional diagnostics around native cross-unit calls (invoke_chained_call), so a profile can inspect a nested
// routine without turning chaining off or changing timing. `target_pc` is read before the callee runs;
// `native_depth` is the zero-based chained-call depth.
using RuntimePreChainedCallHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t target_pc,
                                           std::uint32_t native_depth);
using RuntimePostChainedCallHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t target_pc,
                                            std::uint32_t native_depth);
void set_runtime_pre_chained_call_hook(RuntimePreChainedCallHook hook) noexcept;
void set_runtime_post_chained_call_hook(RuntimePostChainedCallHook hook) noexcept;

#undef PSPRECOMP_RUNTIME_FORCEINLINE

// Writes the "address count" lines PSPRECOMP_HOT_BLOCKS reads (not on the Vita).
void write_block_counts(const char *path);
} // namespace psprecomp
