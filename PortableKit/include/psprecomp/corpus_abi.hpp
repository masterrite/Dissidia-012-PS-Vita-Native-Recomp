#pragma once

// Everything recompiled code sees of the runtime that runs it: the "corpus
// ABI". Generated units include this header and nothing else from the
// framework, reach the runtime only through CorpusRuntime (the base of
// psprecomp::Runtime) and the table of functions it points to, and so
// reference no symbol of the program that loads them.
//
// That makes a corpus independent of how the runtime is built. A library
// compiled on a player's machine keeps working with a newer build of the
// program as long as this header, AllegrexContext and the recompiler's output
// are unchanged, and it can be compiled by a different compiler than the
// program was (the types below are plain data and function pointers, laid out
// the same way by every x86_64 and arm64 compiler).
//
// Change this file with care: every change is a new ABI, and every corpus
// already compiled, by a port's build or on a player's machine, has to be
// compiled again. Bump kCorpusAbiVersion when the layout changes.

#include "psprecomp/allegrex_context.hpp"

#include <atomic>
#include <bit>
#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace psprecomp {

// The starvation interval and the dispatch count compared with it on every
// guest call. 32-bit by default: a 64-bit pair costs a 32-bit ARM core about
// eight more instructions per call. PSPRECOMP_STARVATION_COUNTER_64 keeps the
// old width (the generated code and the runtime must agree on it).
#if defined(PSPRECOMP_STARVATION_COUNTER_64)
using StarvationCount = std::uint64_t;
#else
using StarvationCount = std::uint32_t;
#endif


// 10: CorpusHostApi's capture_state and switch_on (test 297: an overlay function's state captured for the
// rewrites' harness, and a hand-written overlay function's switch, both through the runtime).
// 9: CorpusHostApi's measure_begin/measure_end (an overlay module imports nothing, so its measured
// functions reach the host's counters through the runtime).
// 4: the 32-bit starvation count (CorpusRuntime and the process block
// changed). The 64-bit build of it is its own ABI, so a runtime and a corpus
// built with different widths refuse each other instead of misreading.
#if defined(PSPRECOMP_STARVATION_COUNTER_64)
inline constexpr std::uint32_t kCorpusAbiVersion = 0x1000Au;
#else
inline constexpr std::uint32_t kCorpusAbiVersion = 10u;
#endif

#if defined(_MSC_VER)
#define PSPRECOMP_CORPUS_FORCEINLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define PSPRECOMP_CORPUS_FORCEINLINE inline __attribute__((always_inline))
#else
#define PSPRECOMP_CORPUS_FORCEINLINE inline
#endif

class CorpusRuntime;
class AotFastView;

using CorpusFunction = void (*)(CorpusRuntime &, AllegrexContext &);
using CorpusEntryFunction = void (*)(CorpusRuntime &, AllegrexContext &, std::uint16_t, AotFastView &);

// Identifies the PSP execution context that entered a host import wrapper.
// A kernel HLE call may schedule a different thread while the wrapper is still
// on the native stack.  Checking only ctx.pc is insufficient because the new
// thread can legitimately be waiting at the same import stub.  The switch
// generation makes return-address normalization conditional on still owning
// the original PSP thread context.
struct RuntimeExecutionContextToken {
    std::int32_t thread_uid{-1};
    std::uint64_t switch_generation{};
};

// Guest memory accesses the inline fast path below does not handle: EDRAM,
// out-of-range and write-watched addresses. `memory` is the GuestMemory the
// view was made from.
struct AotSlowPaths {
    std::uint8_t (*load8)(const void *memory, std::uint32_t address);
    std::uint16_t (*load16)(const void *memory, std::uint32_t address);
    std::uint32_t (*load32)(const void *memory, std::uint32_t address);
    void (*store8)(void *memory, std::uint32_t address, std::uint8_t value);
    void (*store16)(void *memory, std::uint32_t address, std::uint16_t value);
    void (*store32)(void *memory, std::uint32_t address, std::uint32_t value);
};

// Cached AOT memory view. Generated units contain hundreds to thousands of
// guest loads/stores each. Calling the inline GuestMemory accessors still asks
// the optimizer to rediscover the RAM pointer, three limits and the immutable
// write-watch flag at every static site. Materialize those values once when a
// unit is entered, then keep them as ordinary locals the optimizer can retain
// in registers across the unit's basic blocks.
//
// The RAM never moves after construction and the write-watch flag is fixed
// by the constructor, so a view stays valid across nested AOT/HLE calls.
// Generated code may define, before including this header:
//   PSPRECOMP_AOT_UNIFIED_LIMIT     one bound for every access size (the
//                                   32-bit one): one register instead of
//                                   three; the last 3 bytes of RAM take the
//                                   slow path for 8/16-bit accesses.
//   PSPRECOMP_AOT_NO_MIRROR_FASTPATH  only 0x08000000-based addresses take the
//                                   fast path; the cached/uncached mirrors
//                                   (0x48..., 0x88...) take the slow one.
#if defined(PSPRECOMP_AOT_UNIFIED_LIMIT)
#define PSPRECOMP_AOT_LIMIT(limit) ram_limit32_
#else
#define PSPRECOMP_AOT_LIMIT(limit) limit
#endif

// Calls counted at the entry of chosen functions (vita/natives: a hook that
// counts and lets the generated code run; the [calls] line every 5 s). One
// slot per function; the counts are read and reset by the report.
struct CountedCalls {
    static constexpr std::size_t kSlots = 8u;
    std::array<std::atomic<std::uint32_t>, kSlots> address{};
    std::array<std::atomic<std::uint64_t>, kSlots> calls{};
};
inline CountedCalls g_counted_calls;
inline void count_call(std::size_t slot, std::uint32_t address) noexcept {
    g_counted_calls.address[slot].store(address, std::memory_order_relaxed);
    g_counted_calls.calls[slot].fetch_add(1u, std::memory_order_relaxed);
}

class AotFastView {
public:
    AotFastView() = default;
    AotFastView(void *owner, const AotSlowPaths *slow, std::uint8_t *ram_data, std::uint32_t limit8,
                std::uint32_t limit16, std::uint32_t limit32, bool write_watch) noexcept
        : owner_(owner), slow_(slow), ram_data_(ram_data), ram_limit8_(limit8), ram_limit16_(limit16),
          ram_limit32_(limit32), write_watch_enabled_(write_watch) {}

    // The unaligned word operations (LWL, LWR, SWL, SWR) on this view, as
    // GuestMemory's aot_ versions do them (the same merge of the aligned
    // word): inline, so generated code keeps its registers in locals across
    // them. (They used to be calls into the host through rt.memory(), each
    // storing every register to ctx and reloading all of them after.)
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_load_word_left(std::uint32_t address,
                                                                                std::uint32_t existing) const {
        const std::uint32_t shift = (address & 3u) * 8u;
        return (existing & (0x00FFFFFFu >> shift)) | (aot_load32(address & ~3u) << (24u - shift));
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_load_word_right(std::uint32_t address,
                                                                                 std::uint32_t existing) const {
        const std::uint32_t shift = (address & 3u) * 8u;
        return (existing & (0xFFFFFF00u << (24u - shift))) | (aot_load32(address & ~3u) >> shift);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store_word_left(std::uint32_t address, std::uint32_t value) const {
        const std::uint32_t shift = (address & 3u) * 8u;
        const std::uint32_t aligned = address & ~3u;
        aot_store32(aligned, (value >> (24u - shift)) | (aot_load32(aligned) & (0xFFFFFF00u << shift)));
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store_word_right(std::uint32_t address, std::uint32_t value) const {
        const std::uint32_t shift = (address & 3u) * 8u;
        const std::uint32_t aligned = address & ~3u;
        aot_store32(aligned, (value << shift) | (aot_load32(aligned) & (0x00FFFFFFu >> (24u - shift))));
    }

#if defined(PSPRECOMP_AOT_RAM_MASK)
    // No range check: the address is masked into main RAM. The host keeps
    // video memory inside RAM to match (PSPRECOMP_VRAM_IN_RAM).
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t aot_load8(std::uint32_t address) const {
        return ram_data_[address & PSPRECOMP_AOT_RAM_MASK];
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint16_t aot_load16(std::uint32_t address) const {
        return read_le16(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK));
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_load32(std::uint32_t address) const {
        return read_le32(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK));
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store8(std::uint32_t address, std::uint8_t value) const {
        ram_data_[address & PSPRECOMP_AOT_RAM_MASK] = value;
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store16(std::uint32_t address, std::uint16_t value) const {
        write_le16(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK), value);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store32(std::uint32_t address, std::uint32_t value) const {
        write_le32(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK), value);
    }
    // Main RAM's host pointer (generated code keeps it in a local: see aot_host).
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t *ram_base() const noexcept { return ram_data_; }
    // A guest float (lwc1/swc1, the VFPU's lv/sv): the same word, moved
    // straight between memory and a float register (one vldr/vstr on the Vita,
    // where an integer load and a bit_cast took two).
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE float aot_loadf(std::uint32_t address) const {
        return read_lef(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK));
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_storef(std::uint32_t address, float value) const {
        write_lef(ram_data_ + (address & PSPRECOMP_AOT_RAM_MASK), value);
    }
#else
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t aot_load8(std::uint32_t address) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
        if (offset <= PSPRECOMP_AOT_LIMIT(ram_limit8_)) return ram_data_[offset];
        return slow_->load8(owner_, address);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint16_t aot_load16(std::uint32_t address) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
        if (offset <= PSPRECOMP_AOT_LIMIT(ram_limit16_)) return read_le16(ram_data_ + offset);
        return slow_->load16(owner_, address);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_load32(std::uint32_t address) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
        if (offset <= ram_limit32_) return read_le32(ram_data_ + offset);
        return slow_->load32(owner_, address);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store8(std::uint32_t address, std::uint8_t value) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
        if (offset <= PSPRECOMP_AOT_LIMIT(ram_limit8_)) {
#else
        if (!write_watch_enabled_ && offset <= PSPRECOMP_AOT_LIMIT(ram_limit8_)) {
#endif
            ram_data_[offset] = value;
            return;
        }
        slow_->store8(owner_, address, value);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store16(std::uint32_t address, std::uint16_t value) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
        if (offset <= PSPRECOMP_AOT_LIMIT(ram_limit16_)) {
#else
        if (!write_watch_enabled_ && offset <= PSPRECOMP_AOT_LIMIT(ram_limit16_)) {
#endif
            write_le16(ram_data_ + offset, value);
            return;
        }
        slow_->store16(owner_, address, value);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store32(std::uint32_t address, std::uint32_t value) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
        if (offset <= ram_limit32_) {
#else
        if (!write_watch_enabled_ && offset <= ram_limit32_) {
#endif
            write_le32(ram_data_ + offset, value);
            return;
        }
        slow_->store32(owner_, address, value);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE float aot_loadf(std::uint32_t address) const {
        const std::uint32_t offset = ram_offset_of_fast(address);
        if (offset <= ram_limit32_) return read_lef(ram_data_ + offset);
        return std::bit_cast<float>(slow_->load32(owner_, address));
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_storef(std::uint32_t address, float value) const {
        aot_store32(address, std::bit_cast<std::uint32_t>(value));
    }
#endif

    // Guest memory is little-endian, so on a little-endian host these are the
    // bytes in one access.
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE static std::uint16_t read_le16(const std::uint8_t *source) noexcept {
        std::uint16_t value{};
        std::memcpy(&value, source, sizeof(value));
        if constexpr (std::endian::native == std::endian::big)
            value = static_cast<std::uint16_t>((value >> 8u) | (value << 8u));
        return value;
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE static std::uint32_t read_le32(const std::uint8_t *source) noexcept {
        std::uint32_t value{};
        std::memcpy(&value, source, sizeof(value));
        if constexpr (std::endian::native == std::endian::big)
            value = ((value >> 24u) & 0x000000FFu) | ((value >> 8u) & 0x0000FF00u) |
                    ((value << 8u) & 0x00FF0000u) | ((value << 24u) & 0xFF000000u);
        return value;
    }
    // A guest float access is word-aligned (the PSP raises an address error
    // otherwise), so the compiler may use the float unit's own load and store.
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE static float read_lef(const std::uint8_t *source) noexcept {
        if constexpr (std::endian::native == std::endian::little) {
            float value;
#if defined(__GNUC__) || defined(__clang__)
            std::memcpy(&value, __builtin_assume_aligned(source, 4), sizeof(value));
#else
            std::memcpy(&value, source, sizeof(value));
#endif
            return value;
        } else {
            return std::bit_cast<float>(read_le32(source));
        }
    }
    PSPRECOMP_CORPUS_FORCEINLINE static void write_lef(std::uint8_t *destination, float value) noexcept {
        if constexpr (std::endian::native == std::endian::little) {
#if defined(__GNUC__) || defined(__clang__)
            std::memcpy(__builtin_assume_aligned(destination, 4), &value, sizeof(value));
#else
            std::memcpy(destination, &value, sizeof(value));
#endif
        } else {
            write_le32(destination, std::bit_cast<std::uint32_t>(value));
        }
    }
    PSPRECOMP_CORPUS_FORCEINLINE static void write_le16(std::uint8_t *destination, std::uint16_t value) noexcept {
        if constexpr (std::endian::native == std::endian::big)
            value = static_cast<std::uint16_t>((value >> 8u) | (value << 8u));
        std::memcpy(destination, &value, sizeof(value));
    }
    PSPRECOMP_CORPUS_FORCEINLINE static void write_le32(std::uint8_t *destination, std::uint32_t value) noexcept {
        if constexpr (std::endian::native == std::endian::big)
            value = ((value >> 24u) & 0x000000FFu) | ((value >> 8u) & 0x0000FF00u) |
                    ((value << 8u) & 0x00FF0000u) | ((value << 24u) & 0xFF000000u);
        std::memcpy(destination, &value, sizeof(value));
    }


private:
    // Canonicalize and rebase in one step. An address below the RAM base wraps
    // to a value far above any RAM size, so one unsigned compare rejects it
    // along with every out-of-range access.
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE static constexpr std::uint32_t ram_offset_of_fast(
        std::uint32_t address) noexcept {
#if defined(PSPRECOMP_AOT_NO_MIRROR_FASTPATH)
        return address - 0x08000000u;
#else
        return (address & 0x1FFFFFFFu) - 0x08000000u;
#endif
    }
    void *owner_{};
    const AotSlowPaths *slow_{};
    std::uint8_t *ram_data_{};
    std::uint32_t ram_limit8_{};
    std::uint32_t ram_limit16_{};
    std::uint32_t ram_limit32_{};
    bool write_watch_enabled_{};
};

#if defined(PSPRECOMP_AOT_RAM_MASK)
// Host addressing (the generator's PSPRECOMP_AOT_HOST_ADDRESSING, on by
// default with the masked view): a guest access through a base register and an
// offset is the register's host pointer -- masked once, shared by every access
// through the same register value -- plus the offset, which the load or store
// then takes as its own (one ldr/str [host, #offset] on the Vita, where masking
// base + offset each time took about four instructions more). It differs from
// masking base + offset only where base + offset crosses the edge of the
// masked window (within 32 KiB of it: kernel space on the PSP); GuestMemory
// keeps 64 KiB reserved on both sides of RAM, so such an access stays in
// memory of its own.
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t *aot_host(std::uint8_t *ram, std::uint32_t base) noexcept {
    return ram + (base & PSPRECOMP_AOT_RAM_MASK);
}
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t aot_at_load8(const std::uint8_t *host, std::int32_t offset) noexcept {
    return host[offset];
}
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint16_t aot_at_load16(const std::uint8_t *host, std::int32_t offset) noexcept {
    return AotFastView::read_le16(host + offset);
}
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_at_load32(const std::uint8_t *host, std::int32_t offset) noexcept {
    return AotFastView::read_le32(host + offset);
}
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE float aot_at_loadf(const std::uint8_t *host, std::int32_t offset) noexcept {
    return AotFastView::read_lef(host + offset);
}
PSPRECOMP_CORPUS_FORCEINLINE void aot_at_store8(std::uint8_t *host, std::int32_t offset, std::uint8_t value) noexcept {
    host[offset] = value;
}
PSPRECOMP_CORPUS_FORCEINLINE void aot_at_store16(std::uint8_t *host, std::int32_t offset, std::uint16_t value) noexcept {
    AotFastView::write_le16(host + offset, value);
}
PSPRECOMP_CORPUS_FORCEINLINE void aot_at_store32(std::uint8_t *host, std::int32_t offset, std::uint32_t value) noexcept {
    AotFastView::write_le32(host + offset, value);
}
PSPRECOMP_CORPUS_FORCEINLINE void aot_at_storef(std::uint8_t *host, std::int32_t offset, float value) noexcept {
    AotFastView::write_lef(host + offset, value);
}
#endif

// What the whole process shares: diagnostics and the scheduler's cadence,
// configured by the host before guest code runs.
struct CorpusProcessState {
    // Diagnostics flip this once for the process and the direct chain falls
    // back to the fully instrumented lookup. A plain byte keeps the common
    // branch one predictable load.
    bool chain_observers_active{};
    // How many dispatches a thread runs before the scheduler's safe point;
    // 0 when no starvation hook is installed.
    StarvationCount starvation_interval{};
    // A computed jump that leaves its unit (a jump table's case code elsewhere)
    // calls its target through the runtime's table as a tail call instead of
    // returning to the dispatcher (generated code, tail_chain_on(): only a jump
    // the generator recognised as a jump table's); true turns that off. The
    // runtime starts with it off (on with PSPRECOMP_TAIL_CHAIN or the setting).
    bool tail_chain_off{};
};

// The runtime's out-of-line services, one table per process. Every entry is
// called with the CorpusRuntime the generated code was given.
struct CorpusHostApi {
    std::uint32_t abi_version;
    // Cross-unit chaining (Runtime::invoke_chained_call and friends).
    bool (*chained_call)(CorpusRuntime &, AllegrexContext &, AotFastView *shared_view);
    bool (*chained_unit)(CorpusRuntime &, AllegrexContext &, std::uint32_t unit_index, AotFastView *shared_view);
    bool (*starvation_boundary)(CorpusRuntime &, AllegrexContext &);
    // Stopping, imports, instructions the recompiler lowers to a call.
    void (*unsupported)(CorpusRuntime &, std::uint32_t pc, std::uint32_t instruction, const char *reason);
    void (*arithmetic_overflow)(CorpusRuntime &, std::uint32_t pc, std::uint32_t instruction);
    bool (*stopped)(const CorpusRuntime &);
    void (*invoke_import)(CorpusRuntime &, std::uint32_t slot, const char *library, std::uint32_t nid,
                          AllegrexContext &);
    RuntimeExecutionContextToken (*capture_context)();
    bool (*context_matches)(RuntimeExecutionContextToken token);
    void (*execute_extra_instruction)(CorpusRuntime &, AllegrexContext &, std::uint32_t pc, std::uint32_t word);
    // Unaligned word loads and stores.
    std::uint32_t (*load_word_left)(CorpusRuntime &, std::uint32_t address, std::uint32_t existing);
    std::uint32_t (*load_word_right)(CorpusRuntime &, std::uint32_t address, std::uint32_t existing);
    void (*store_word_left)(CorpusRuntime &, std::uint32_t address, std::uint32_t value);
    void (*store_word_right)(CorpusRuntime &, std::uint32_t address, std::uint32_t value);
    // Registration, called once when the corpus is installed.
    void (*register_function)(CorpusRuntime &, std::uint32_t address, CorpusFunction function, const char *name);
    void (*register_unit)(CorpusRuntime &, std::uint32_t unit_index, std::uint32_t unit_address,
                          std::uint32_t unit_span, CorpusFunction function, CorpusEntryFunction entry_function);
    // A real-entry corpus (PSPRECOMP_REAL_ENTRIES) entered at a PC that has no
    // label: run guest code another way up to the next registered entry.
    void (*unlabelled_entry)(CorpusRuntime &, AllegrexContext &);
    // A measured function's start and end (vita/apply_pmu_bracket.py's brackets in overlay modules).
    void (*measure_begin)(std::uint32_t slot, std::uint32_t address);
    void (*measure_end)(std::uint32_t slot);
    // A function's state at its entry, for the rewrites' harness (the host decides which calls it writes).
    void (*capture_state)(CorpusRuntime &, const AllegrexContext &, std::uint32_t address);
    // A host switch by number (the port's settings), for hand-written code in an overlay module.
    bool (*switch_on)(std::uint32_t id);
};

// The part of psprecomp::Runtime that recompiled code sees. Runtime derives
// from it; generated functions take a CorpusRuntime & and never learn more.
// Plain data only, so its layout is the same under every compiler.
class CorpusRuntime {
public:
    // The host's counters around a measured function (overlay modules: they import nothing).
    void measure_begin(std::uint32_t slot, std::uint32_t address) const noexcept { api_->measure_begin(slot, address); }
    void measure_end(std::uint32_t slot) const noexcept { api_->measure_end(slot); }
    void capture_state(const AllegrexContext &ctx, std::uint32_t address) noexcept {
        api_->capture_state(*this, ctx, address);
    }
    [[nodiscard]] bool switch_on(std::uint32_t id) const noexcept { return api_->switch_on(id); }
    [[nodiscard]] std::uint32_t current_function() const noexcept { return current_function_; }
    // How many functions of the guest call chain the profiler keeps (see
    // profile_stack_).
    static constexpr std::uint32_t kProfileStackSize = 64u;
    // The call chain is kept only while a CPU profile records (the profiler
    // switches it, from its own thread): a call costs a load and a branch
    // otherwise. A mark entered while it was off leaves the chain alone when
    // it ends, so switching it on in the middle of a chain is safe; the
    // dispatcher's next entry starts the chain afresh.
    void set_profile_tracking(bool on) const noexcept { profile_on_.store(on, std::memory_order_relaxed); }
    // The counting build (vita/perf/count_blocks.py): one counter a block,
    // every block of the generated code (main and overlays) adding to its own
    // as it starts; nullptr in every other build, whose code has no counters.
    std::uint32_t *block_counts_{};
    // The block-sampling build (count_blocks.py --sample): the number of the
    // block that started last, stored by every block (volatile, so that no
    // store is merged away) and read every millisecond by the sampler on the
    // fourth core. ~0u in every other build, whose code never stores it.
    volatile std::uint32_t current_block_{~0u};
    // Generated loops keep their registers in locals across the jumps between
    // their blocks (PSPRECOMP_LOOP_LOCALS) while this is on; off, they store
    // and reload exactly as plain block mode does. The A/B test switches it;
    // on otherwise.
    //
    // Change it only inside a call from generated code: an HLE function, or
    // host code that one runs (bench::apply_game_thread_requests, at
    // sceGeListEnqueue). Every call is a sync point, so the generated code may
    // treat the setting as constant between two of them: with it off, its
    // slow jumps store only what the current block wrote, which is all that
    // is unstored if no fast jump ran since the last sync point. Changed
    // anywhere else (another thread, a hook in a loop's body), registers a
    // fast iteration left in locals are lost. tests/loop_locals checks a
    // change inside a call (toggle_hooks.txt).
    bool fast_loops_{true};
    // The profiler's copy of the guest call chain (see profile_stack_): its
    // depth (which may exceed `room`, or kProfileStackSize), outermost first
    // into `out`. Safe from another thread; a sample can be slightly off.
    std::uint32_t profile_snapshot(std::uint32_t *out, std::uint32_t room) const noexcept {
        const std::uint32_t depth = profile_depth_.load(std::memory_order_relaxed);
        const std::uint32_t n = depth < room ? depth : room;
        for (std::uint32_t i = 0; i < n && i < kProfileStackSize; ++i)
            out[i] = profile_stack_[i].load(std::memory_order_relaxed);
        return depth;
    }
    static constexpr std::uint32_t kGeneratedUnitFastCapacity = 512u;

    CorpusRuntime(const CorpusRuntime &) = delete;
    CorpusRuntime &operator=(const CorpusRuntime &) = delete;

    // Generated code writes rt.memory().aot_load32(...) and the like; to it,
    // the runtime's memory is this object. (Runtime::memory() hides this and
    // returns the GuestMemory, for the host.)
    [[nodiscard]] CorpusRuntime &memory() noexcept { return *this; }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE AotFastView aot_fast_view() const noexcept { return fast_view_; }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint8_t aot_load8(std::uint32_t address) const {
        return fast_view_.aot_load8(address);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint16_t aot_load16(std::uint32_t address) const {
        return fast_view_.aot_load16(address);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE std::uint32_t aot_load32(std::uint32_t address) const {
        return fast_view_.aot_load32(address);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store8(std::uint32_t address, std::uint8_t value) const {
        fast_view_.aot_store8(address, value);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store16(std::uint32_t address, std::uint16_t value) const {
        fast_view_.aot_store16(address, value);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_store32(std::uint32_t address, std::uint32_t value) const {
        fast_view_.aot_store32(address, value);
    }
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE float aot_loadf(std::uint32_t address) const {
        return fast_view_.aot_loadf(address);
    }
    PSPRECOMP_CORPUS_FORCEINLINE void aot_storef(std::uint32_t address, float value) const {
        fast_view_.aot_storef(address, value);
    }

    // Everything below forwards to the host, except the direct chain.
    [[nodiscard]] bool tail_chain_on() const noexcept { return !process_->tail_chain_off; }
    [[nodiscard]] bool invoke_chained_call(AllegrexContext &ctx, AotFastView *shared_view = nullptr) {
        return api_->chained_call(*this, ctx, shared_view);
    }
    [[nodiscard]] bool invoke_chained_unit(AllegrexContext &ctx, std::uint32_t unit_index,
                                           AotFastView *shared_view = nullptr) {
        return api_->chained_unit(*this, ctx, unit_index, shared_view);
    }
    void unsupported(std::uint32_t pc, std::uint32_t instruction, const char *reason) {
        api_->unsupported(*this, pc, instruction, reason);
    }
    void arithmetic_overflow(std::uint32_t pc, std::uint32_t instruction) {
        api_->arithmetic_overflow(*this, pc, instruction);
    }
    [[nodiscard]] bool stopped() const { return api_->stopped(*this); }
    void unlabelled_entry(AllegrexContext &ctx) { api_->unlabelled_entry(*this, ctx); }
    void invoke_import_cached(std::uint32_t slot, const char *library, std::uint32_t nid, AllegrexContext &ctx) {
        api_->invoke_import(*this, slot, library, nid, ctx);
    }
    [[nodiscard]] RuntimeExecutionContextToken capture_execution_context() const { return api_->capture_context(); }
    [[nodiscard]] bool execution_context_matches(RuntimeExecutionContextToken token) const {
        return api_->context_matches(token);
    }
    void execute_extra_instruction(AllegrexContext &ctx, std::uint32_t pc, std::uint32_t word) {
        api_->execute_extra_instruction(*this, ctx, pc, word);
    }
    [[nodiscard]] std::uint32_t aot_load_word_left(std::uint32_t address, std::uint32_t existing) {
        return api_->load_word_left(*this, address, existing);
    }
    [[nodiscard]] std::uint32_t aot_load_word_right(std::uint32_t address, std::uint32_t existing) {
        return api_->load_word_right(*this, address, existing);
    }
    void aot_store_word_left(std::uint32_t address, std::uint32_t value) {
        api_->store_word_left(*this, address, value);
    }
    void aot_store_word_right(std::uint32_t address, std::uint32_t value) {
        api_->store_word_right(*this, address, value);
    }
    void register_function(std::uint32_t address, CorpusFunction function, const char *name) {
        api_->register_function(*this, address, function, name);
    }
    void register_generated_unit(std::uint32_t unit_index, std::uint32_t unit_address, std::uint32_t unit_span,
                                 CorpusFunction function, CorpusEntryFunction entry_function = nullptr) {
        api_->register_unit(*this, unit_index, unit_address, unit_span, function, entry_function);
    }

    // Bounded cross-unit call chaining, for targets the recompiler knows.
    //
    // The hottest guest routines are five-instruction leaves in a different
    // generated unit than their caller, so a plain `jal` costs two full outer
    // dispatches: one to enter the leaf and one to return. This executes the
    // translated unit inline instead, leaving ctx.pc wherever the callee
    // stopped so the caller can resume locally only when it matches its own
    // return address. It stays safe because a generated unit never runs an
    // import inline, and a scheduler boundary that switches PSP threads raises
    // chain_context_invalidated_, which every live native caller checks. Depth
    // is bounded so guest recursion cannot exhaust the native stack.
    //
    // The target function, its unit and entry and its guest PC are template
    // constants, so the common path is a direct native call. If a host
    // replacement was later registered in that unit, registration poisoned it
    // and this falls back to the exact per-PC path.
    // A fixed call or jump into another function-sized unit (PSPRECOMP_UNITS=
    // functions). There is no dense unit table for those, so a host or import
    // replacement is detected per address: the runtime's exact chain table,
    // mirrored below, is null at any address something else took over.
    template <auto Function, std::uint16_t DirectEntryId, std::uint32_t TargetPc>
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool invoke_function_direct(AllegrexContext &ctx,
                                                                          AotFastView *shared_view) {
        // One test for the fast path; every rare case (an observer, a
        // replacement at the target, the depth limit) leaves through
        // direct_call_cold, out of line. No RAII guards: their destructors put
        // an exception landing pad around every call site (the guards' work is
        // the same plain increments and stores; an exception through generated
        // code is fatal either way).
        const std::uint32_t slot = (TargetPc - chain_table_base_) >> 2u;
        if (process_->chain_observers_active || slot >= chain_table_slots_ || chain_table_[slot] == nullptr ||
            chain_depth_ >= chain_depth_limit_) [[unlikely]]
            return direct_call_cold(ctx, shared_view, TargetPc, slot);
        ++chain_depth_;
        const std::uint32_t caller = current_function_;
        current_function_ = TargetPc;
        const bool profiled = profile_on_.load(std::memory_order_relaxed);
        if (profiled) [[unlikely]]
            profile_push(TargetPc);
        Function(*this, ctx, DirectEntryId, *shared_view);
        if (profiled) [[unlikely]]
            profile_pop();
        current_function_ = caller;
        --chain_depth_;
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
        if (track_dispatch_counters_) [[unlikely]] {
            ++chained_dispatches_;
            ++dispatch_work_count_;
        }
#endif
        const StarvationCount starvation_interval = process_->starvation_interval;
        if (chain_context_invalidated_) [[unlikely]] {
            if (starvation_interval != 0u) ++dispatches_since_import_;
            return false;
        }
        if (starvation_interval == 0u) return true;
        if (++dispatches_since_import_ < starvation_interval) [[likely]]
            return true;
        return api_->starvation_boundary(*this, ctx);
    }
    // invoke_function_direct's rare cases, as they were inline.
    [[nodiscard]] __attribute__((noinline, cold)) bool direct_call_cold(AllegrexContext &ctx, AotFastView *shared_view,
                                                                       std::uint32_t target, std::uint32_t slot) {
        ctx.pc = target;
        if (process_->chain_observers_active || slot >= chain_table_slots_ || chain_table_[slot] == nullptr)
            return invoke_chained_call(ctx, shared_view);
        return false;  // (the depth limit)
    }

    // A fixed call of a short guest function that calls nothing, whose body
    // tools/inline_leaves.py copied into the calling file as an always-inline
    // function: it runs in place. It cannot recurse, switch threads or reach
    // an import, so the depth guard and the starvation count are left out.
    // Something else registered at that address (a host replacement, a
    // watch) still takes the call, through the exact chain table as above.
    template <auto Function, std::uint32_t TargetPc>
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool invoke_leaf_inline(AllegrexContext &ctx,
                                                                      AotFastView *shared_view) {
        const std::uint32_t slot = (TargetPc - chain_table_base_) >> 2u;
        if (process_->chain_observers_active || slot >= chain_table_slots_ || chain_table_[slot] == nullptr)
            [[unlikely]] {
            ctx.pc = TargetPc;
            return invoke_chained_call(ctx, shared_view);
        }
        const ProfileMark leaf(*this, TargetPc);
        Function(*this, ctx, 1u, *shared_view);
        return true;
    }

    // A fixed call whose target the calling file cannot name (an overlay
    // calling into the main executable): as invoke_function_direct, but
    // through the exact chain table's own entry for that address instead of
    // the runtime's general path (a hop through the runtime's table, a unit
    // search and its dispatch accounting on every call).
    template <std::uint32_t TargetPc>
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool invoke_far_direct(AllegrexContext &ctx, AotFastView *shared_view) {
        const std::uint32_t slot = (TargetPc - chain_table_base_) >> 2u;
        ctx.pc = TargetPc;
        if (process_->chain_observers_active || slot >= chain_table_slots_) return invoke_chained_call(ctx, shared_view);
        const CorpusFunction function = chain_table_[slot];
        if (function == nullptr) return invoke_chained_call(ctx, shared_view);
        if (chain_depth_ >= chain_depth_limit_) return false;
        struct DepthGuard {
            std::uint32_t &depth;
            explicit DepthGuard(std::uint32_t &value) : depth(value) { ++depth; }
            ~DepthGuard() { --depth; }
        } guard(chain_depth_);
        const FunctionMark mark(*this, TargetPc);
        function(*this, ctx);
        if (chain_context_invalidated_) {
            if (process_->starvation_interval != 0u) ++dispatches_since_import_;
            return false;
        }
        const StarvationCount starvation_interval = process_->starvation_interval;
        if (starvation_interval == 0u) return true;
        if (++dispatches_since_import_ < starvation_interval) return true;
        return api_->starvation_boundary(*this, ctx);
    }

    template <auto Function, std::uint32_t UnitIndex, std::uint16_t DirectEntryId = 0u,
              std::uint32_t DirectTargetPc = 0u>
    [[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool invoke_chained_direct(AllegrexContext &ctx,
                                                                         AotFastView *shared_view = nullptr) {
#if defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
        if (UnitIndex >= kGeneratedUnitFastCapacity || !generated_unit_layout_valid_) {
#else
        if (process_->chain_observers_active || UnitIndex >= kGeneratedUnitFastCapacity ||
            !generated_unit_layout_valid_) {
#endif
            if constexpr (DirectTargetPc != 0u) ctx.pc = DirectTargetPc;
            return invoke_chained_unit(ctx, UnitIndex, shared_view);
        }
        if (generated_unit_disabled_[UnitIndex] != 0u) {
            // A unit can be poisoned because it contains PSP import stubs
            // while other entries in the same bucket remain ordinary AOT. Use
            // the exact per-PC chain table for the fixed target.
            if constexpr (DirectTargetPc != 0u) {
                ctx.pc = DirectTargetPc;
                return invoke_chained_call(ctx, shared_view);
            } else {
                return false;
            }
        }
        if (chain_depth_ >= chain_depth_limit_) {
            // Materialize the target PC only on the rare depth-limit unwind so
            // the outer dispatcher enters the exact guest destination.
            if constexpr (DirectTargetPc != 0u) ctx.pc = DirectTargetPc;
            return false;
        }
        struct DepthGuard {
            std::uint32_t &depth;
            explicit DepthGuard(std::uint32_t &value) : depth(value) { ++depth; }
            ~DepthGuard() { --depth; }
        } guard(chain_depth_);
        const FunctionMark mark(*this, DirectTargetPc != 0u ? DirectTargetPc : current_function_);
        if constexpr (DirectEntryId != 0u &&
                      std::is_invocable_v<decltype(Function), CorpusRuntime &, AllegrexContext &, std::uint16_t,
                                          AotFastView &>) {
            if (shared_view != nullptr) {
                Function(*this, ctx, DirectEntryId, *shared_view);
            } else {
                AotFastView local_view = fast_view_;
                Function(*this, ctx, DirectEntryId, local_view);
            }
        } else {
            Function(*this, ctx);
        }
#if !defined(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
        if (track_dispatch_counters_) {
            ++chained_dispatches_;
            ++dispatch_work_count_;
        }
#endif
        // A scheduler boundary in any descendant switched PSP ownership:
        // unwind every still-live native caller.
        if (chain_context_invalidated_) {
            if (process_->starvation_interval != 0u) ++dispatches_since_import_;
            return false;
        }
        const StarvationCount starvation_interval = process_->starvation_interval;
        if (starvation_interval == 0u) return true;
        if (++dispatches_since_import_ < starvation_interval) return true;
        return api_->starvation_boundary(*this, ctx);
    }

protected:
    CorpusRuntime(const CorpusHostApi *api, const CorpusProcessState *process) noexcept
        : api_(api), process_(process) {}
    ~CorpusRuntime() = default;

    const CorpusHostApi *api_;
    const CorpusProcessState *process_;
    AotFastView fast_view_{};
    // Dense chain state. An overlapping host/import entry poisons its whole
    // unit for the fast path; calls then unwind to exact PC dispatch.
    std::uint8_t generated_unit_disabled_[kGeneratedUnitFastCapacity]{};
    bool generated_unit_layout_valid_{true};
    // Set only when a scheduler safe-point actually changes PSP execution
    // ownership while native AOT frames may still be nested. Cleared at the
    // beginning of each outer dispatch.
    bool chain_context_invalidated_{};
    // High-frequency dispatch counters stay cold unless asked for.
    bool track_dispatch_counters_{};
    std::uint32_t chain_depth_{};
    std::uint32_t chain_depth_limit_{};
    // The guest function running now, for a profiler sampling from another
    // core: set for a direct call's length, and by the dispatcher.
    std::uint32_t current_function_{};

    // The guest call chain, for the CPU profiler (another core samples it):
    // [0] the function the dispatcher entered, then each one entered by a
    // direct, indirect or inlined-leaf call, innermost last. Pushed and popped
    // with no barrier (plain stores on ARM): a sample now and then may see a
    // half-made push, which costs a sample's accuracy, never correctness.
    // Deeper than the array, only the depth counts.
    mutable std::atomic<bool> profile_on_{false};
    std::atomic<std::uint32_t> profile_depth_{0u};
    std::atomic<std::uint32_t> profile_stack_[kProfileStackSize]{};
    void profile_push(std::uint32_t function) noexcept {
        const std::uint32_t depth = profile_depth_.load(std::memory_order_relaxed);
        if (depth < kProfileStackSize) profile_stack_[depth].store(function, std::memory_order_relaxed);
        profile_depth_.store(depth + 1u, std::memory_order_relaxed);
    }
    void profile_pop() noexcept {
        const std::uint32_t depth = profile_depth_.load(std::memory_order_relaxed);
        profile_depth_.store(depth != 0u ? depth - 1u : 0u, std::memory_order_relaxed);
    }
    // The dispatcher entering `function` with `base` entries below it (0 at
    // the outermost dispatch loop).
    void profile_enter(std::uint32_t base, std::uint32_t function) noexcept {
        if (!profile_on_.load(std::memory_order_relaxed)) return;
        if (base < kProfileStackSize) profile_stack_[base].store(function, std::memory_order_relaxed);
        profile_depth_.store(base + 1u, std::memory_order_relaxed);
    }
    struct FunctionMark {
        CorpusRuntime &runtime;
        std::uint32_t caller;
        bool pushed;
        FunctionMark(CorpusRuntime &owner, std::uint32_t function) noexcept
            : runtime(owner), caller(owner.current_function_),
              pushed(owner.profile_on_.load(std::memory_order_relaxed)) {
            runtime.current_function_ = function;
            if (pushed) runtime.profile_push(function);
        }
        ~FunctionMark() {
            runtime.current_function_ = caller;
            if (pushed) runtime.profile_pop();
        }
    };
    // An inlined leaf: on the profiler's chain, not the current function's
    // (which chaining reads).
    struct ProfileMark {
        CorpusRuntime &runtime;
        bool pushed;
        ProfileMark(CorpusRuntime &owner, std::uint32_t function) noexcept
            : runtime(owner), pushed(owner.profile_on_.load(std::memory_order_relaxed)) {
            if (pushed) runtime.profile_push(function);
        }
        ~ProfileMark() {
            if (pushed) runtime.profile_pop();
        }
    };
    // Mirror of the host's exact per-PC chain table (non-null: recompiled code
    // that may be chained into). Kept current by the host on every change.
    const CorpusFunction *chain_table_{};
    std::uint32_t chain_table_base_{};
    std::uint32_t chain_table_slots_{};
    StarvationCount dispatches_since_import_{};
    std::uint64_t chained_dispatches_{};
    std::uint64_t dispatch_work_count_{};
};

// The corpus's own entry point: registers every function it holds. A port
// links it into its executable; a program that loads corpora at run time (the
// desktop app, overlay libraries) calls it through the library.
void register_generated_functions(CorpusRuntime &runtime);

} // namespace psprecomp
