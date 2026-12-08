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

// The cross-unit hot-register cache (AotHotRegisterCache) was removed here.  It
// kept seven GPRs and six scalar FPRs live in a second object alongside
// AllegrexContext for the whole duration of a generated unit.  Inside the
// ~10,000-line single functions this corpus emits, that pushed MSVC's optimizer
// past the point where it converges: affected units never finished compiling and
// grew past 2 GB each, which exhausted system memory during a normal build.  The
// last configuration observed booting on hardware (Stage 45.7) does not have it.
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

    // What the emulation thread is doing, for a watchdog on another thread:
    // the HLE function it is inside (null when none), and running counts of
    // HLE calls and of starvation boundaries (a guest thread preempted after a
    // stretch with no import). Written by the emulation thread only, with
    // relaxed atomics; read elsewhere they can be a moment old.
    struct Activity {
        const HleFunction *hle_function{};
        std::uint64_t hle_calls{};
        std::uint64_t starvation_boundaries{};
    };
    [[nodiscard]] static Activity activity() noexcept;
    // Time inside each HLE function since the last call, most first (emulation
    // thread only; PSPRECOMP_HLE_TIMES turns the counting on).
    struct HleTime {
        std::string name;
        std::uint64_t microseconds{};
        std::uint64_t calls{};
    };
    [[nodiscard]] std::vector<HleTime> take_hle_times() const;
    // "library::name" of a registered HLE function (the NID in hex when its
    // name is not known); empty when it is none of them.
    [[nodiscard]] std::string hle_function_name(const HleFunction *function) const;

    void register_function(std::uint32_t address, RecompiledFunction function, std::string name);
    void register_hle(std::string library, std::uint32_t nid, HleFunction function);
    // Binds a PSP import stub's address, so a jump to it calls the HLE and
    // returns. Recompiled code never jumps to a stub -- the recompiler turns
    // each call into a direct HLE call and registers its own wrapper there --
    // but the interpreter does, and a game with no corpus yet is all
    // interpreter. Returns false when the address already has a function, so
    // an AOT build keeps the wrapper its own code registered.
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
    // Profiles may register native replacements for selected guest functions.
    // Generated profile code can call this API without putting game-specific
    // addresses or implementations in the reusable runtime.
    // Removes every registration in [start, end). A profile calls this before
    // installing a different overlay into the same guest address window.
    void unregister_functions(std::uint32_t start, std::uint32_t end);
    // The same, keeping the registrations under `key` (an overlay's identity)
    // instead of dropping them, so that restore_functions(key) can put them
    // back when that overlay is loaded into the window again. Moving them out
    // and back costs a hash-table operation each and no allocation; dropping
    // and registering a large overlay's 400,000 entries again took a quarter
    // of a second, a visible stall at every overlay swap. A key parked again
    // replaces what it held.
    void park_functions(std::uint64_t key, std::uint32_t start, std::uint32_t end);
    // True when `key` was parked: its registrations are back as they were.
    bool restore_functions(std::uint64_t key);
    // What the dispatcher entered since the last call (the [dispatch] line,
    // every 5 s): every function entry that did not come straight from a
    // generated caller, split into returns (the address entered was the one in
    // $ra: a function went back through the dispatcher instead of straight to
    // its caller) and the rest (calls through a register, jumps, thread and
    // interrupt entries), and the addresses entered most.
    struct DispatchCounts {
        std::uint64_t entries{};
        std::uint64_t returns{};
        std::vector<std::pair<std::uint32_t, std::uint64_t>> top;  // (address, entries), most first
    };
    static DispatchCounts take_dispatch_counts();
    // The tail call of jumps that leave their unit (CorpusProcessState::
    // tail_chain_off): on by default; a setting can switch it within a session.
    static bool tail_chain();
    static void set_tail_chain(bool on);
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
    // Parks for key what installing `captured` over [start, end) puts in the
    // direct tables (later registrations of an address winning, as in
    // index_function), as park_functions would have; nothing changes in the
    // live tables. False (and nothing parked) when key is parked already or
    // the window is not one the direct tables hold.
    bool adopt_parked(std::uint64_t key, std::uint32_t start, std::uint32_t end,
                      const std::vector<CapturedRegistration> &captured);
    // Room for `count` more registrations, so that registering a large
    // corpus rehashes the table once rather than every time it doubles.
    void reserve_functions(std::size_t count);
    void register_native_fast_path(std::uint32_t address, NativeFastPath function);
    void invoke_native_fast_path(std::uint32_t address, AllegrexContext &ctx);

    // Bounded cross-unit call chaining.
    //
    // The hottest guest routines are five-instruction leaves in a different
    // generated unit than their caller, so a plain `jal` costs two full outer
    // dispatches: one to enter the leaf and one to return.  This executes an
    // ordinary translated unit inline instead, leaving ctx.pc wherever the
    // callee stopped so the caller can resume locally only when it matches its
    // own return address.
    //
    // It stays safe because a generated unit never runs an import inline: any
    // `jal` to an import wrapper leaves the unit through the outer loop.  Every
    // thread switch therefore still happens with the runtime in control, and a
    // switched context is rejected by an execution-context token before the
    // generated caller is allowed to resume its local native frame.  Checking
    // only the return PC is insufficient because another PSP thread can resume
    // at the same address.  Depth is bounded so guest recursion cannot exhaust
    // the native stack.  PSPRECOMP_NO_CHAIN=1 disables it for A/B checks.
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
    // The same for a range the direct table covers whole: its slots copied
    // out and back, the entries left in functions_ (which is not consulted
    // for an aligned address inside the table).
    // Only the slots that hold an entry are kept: `at` their offsets from
    // the window's first slot (a 1.5 MiB overlay has about 390,000 slots and
    // fewer than 90,000 entries; copying and walking every slot on each
    // switch took 20 ms to park and 50 to restore on the Vita).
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

// Identifies the PSP execution context that entered a host import wrapper.
// A kernel HLE call may schedule a different thread while the wrapper is still
// on the native stack.  Checking only ctx.pc is insufficient because the new
// thread can legitimately be waiting at the same import stub.  The switch
// generation makes return-address normalization conditional on still owning
// the original PSP thread context.

// Prints one "[count-pc] pc=... hits=..." line per address armed through
// PSPRECOMP_COUNT_PC (comma-separated, up to eight).  Counts both entry paths,
// the outer dispatch loop and invoke_chained_call, so a routine reached only
// through cross-unit chaining is still seen.  Answers "does this guest routine
// ever run?" without the overhead that makes the chain tracer alter the run.
void report_counted_pcs();

// register_generated_functions(CorpusRuntime &) is declared in corpus_abi.hpp.

// The table every Runtime hands its generated code (CorpusRuntime::api_). A
// program that loads a corpus at run time needs nothing else from the runtime.
[[nodiscard]] const CorpusHostApi &corpus_host_api();

// Optional liveness callback for the host.  It is invoked from the production
// dispatch loop roughly every `interval` outer dispatches so a presentation
// layer can stay informative during long synchronous guest phases.  Passing a
// null hook or a zero interval disables it and restores the previous loop.
// Called when outer dispatch finds no function at `pc`. A profile can use it to
// install code that only exists at run time (a loaded overlay) and return true
// to have the dispatch retried; returning false stops the runtime as before.
using RuntimeMissingFunctionHook = bool (*)(Runtime &, AllegrexContext &, std::uint32_t pc);
void set_runtime_missing_function_hook(RuntimeMissingFunctionHook hook) noexcept;

// Called when generated code reaches an instruction it cannot execute. A profile
// that can make the address valid again - for instance because the code at that
// guest address was replaced by an overlay - returns true and execution retries
// there; returning false stops the runtime with the usual diagnostics.
using RuntimeUnsupportedHook = bool (*)(Runtime &, AllegrexContext &, std::uint32_t pc, std::uint32_t instruction);
void set_runtime_unsupported_hook(RuntimeUnsupportedHook hook) noexcept;

using RuntimeHeartbeatHook = void (*)(std::uint64_t dispatch, std::uint32_t pc);
void set_runtime_heartbeat_hook(RuntimeHeartbeatHook hook, std::uint64_t interval) noexcept;

// Execution-driven time and preemption.
//
// On real hardware the PSP clock advances with executed cycles and the kernel
// preempts from a timer interrupt.  A cooperative runtime that only advances
// virtual time when a thread sleeps deadlocks against guest busy-waits: the
// world loader polls sceKernelGetSystemTime / sceKernelPollEventFlag /
// sceUmdGetDriveStat without ever blocking, so the clock froze and the UMD
// stream thread it was waiting on never came due.
//
// The hook fires from the outer dispatch loop every `interval` dispatches,
// regardless of how often the guest enters the kernel, and never from inside a
// chained call.  A dispatch boundary is a safe preemption point because ctx.pc
// is precisely the next instruction to run.
using RuntimeStarvationHook = void (*)(Runtime &, AllegrexContext &);
void set_runtime_starvation_hook(RuntimeStarvationHook hook, std::uint64_t interval) noexcept;

// One-shot scheduling barriers and other host services occasionally need to
// observe a completed *outer* dispatch.  This fires after a translated unit or
// import wrapper returns to Runtime::run, never from inside a chained call.
// `dispatch_pc` and `dispatch_thread_uid` identify the unit and PSP thread
// that started the dispatch, even if an HLE call switched `ctx` to another
// thread before the translated wrapper returned.
using RuntimePreDispatchHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t dispatch_pc,
                                        std::int32_t dispatch_thread_uid);
void set_runtime_pre_dispatch_hook(RuntimePreDispatchHook hook) noexcept;
using RuntimePostDispatchHook = void (*)(Runtime &, AllegrexContext &, std::uint32_t dispatch_pc,
                                         std::int32_t dispatch_thread_uid);
void set_runtime_post_dispatch_hook(RuntimePostDispatchHook hook) noexcept;

// Optional diagnostics around native cross-unit calls.  Unlike the outer
// dispatch hooks these fire for calls performed through invoke_chained_call(),
// so a host profile can inspect a nested guest routine without disabling the
// fast chaining path or changing guest timing.  `target_pc` is captured before
// the callee runs and `native_depth` is the zero-based chained-call depth.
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
