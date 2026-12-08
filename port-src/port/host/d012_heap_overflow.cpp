// More memory for the game's heaps. MIT licence; see port-src/LICENSE.
//
// The game keeps its memory in named heaps ("SYSTEM MEMORY", "FIELD::MEMORY",
// "EFFECT SYSTEM MEMORY", ...), each a fixed range of the PSP-1000's 24 MiB
// carved out at start-up or when a mode begins:
//
//   main 0x0885C40C create(base, size, name, alignment) -> heap
//   main 0x0885C6CC alloc(heap, size, alignment, flag, t0, t1) -> pointer or 0
//   main 0x0885C538 free(heap, pointer, alignment)
//   main 0x0885C648 usable_size(heap, pointer)
//
// A heap's header sits at the start of its range: +0 start, +4 end, +8 bytes
// in use, +0xC default alignment, +0x14 the first of the blocks, a list
// linked through each block's +0 and ended by the heap's end. Each block has
// a 16-byte header {next, previous, size, alignment} before its memory.
//
// Heavy DLC models (Terra with Lightning in DLC 6 as her assist, on busy
// stages) need more than the heap they load into holds: the game takes the
// 0 that alloc returns as a pointer and crashes on PPSSPP and the PSP alike.
// The port runs the game with 64 MiB of guest memory and gives the game only
// the first 32, as a PSP-1000 has; the other 32 MiB (0x0A000000 up) are
// here. When alloc finds no room, the block comes from there instead, with
// the same header, and free and usable_size take such blocks back. Every
// time a heap runs out it is logged ("[heap] ..."), with what was asked and
// what the heap had left.
//
// The blocks a heap took from here go back when the heap is made again (the
// game re-creates its mode heaps at the same address) and when the memory a
// heap lived in is freed, so nothing piles up from one battle to the next.
//
// The effect allocator (main 0x088673CC, "EFFECT_ALLOCATOR") is another kind
// and is only logged when it runs out.
#include "d012_heap_overflow.hpp"

#include "psprecomp/runtime.hpp"
#include "kernel/kernel.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

namespace d012::heap_overflow {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::CorpusRuntime;
using psprecomp::Runtime;

constexpr std::uint32_t kCreate = 0x0885C40Cu;
constexpr std::uint32_t kAlloc = 0x0885C6CCu;
constexpr std::uint32_t kFree = 0x0885C538u;
constexpr std::uint32_t kUsableSize = 0x0885C648u;
constexpr std::uint32_t kEffectAlloc = 0x088673CCu;

constexpr std::uint32_t kGameRamEnd = 0x0A000000u;
constexpr std::uint32_t kGuestRamEnd = 0x0C000000u;
constexpr std::uint32_t kHeader = 0x10u;
constexpr unsigned kMaxLogs = 64u;

struct Block {
    std::uint32_t base;   // start of the range taken (header included)
    std::uint32_t end;    // end of the range taken
    std::uint32_t size;   // what the game asked for
    std::uint32_t heap;   // the heap it stands in for
};

struct State {
    std::mutex mutex;
    Runtime *rt = nullptr;
    Runtime::RecompiledFunction create = nullptr, alloc = nullptr, free = nullptr, usable = nullptr,
                                effect_alloc = nullptr;
    std::map<std::uint32_t, std::uint32_t> free_ranges;      // address -> size, in the reserve
    std::unordered_map<std::uint32_t, Block> blocks;          // pointer -> block
    std::unordered_map<std::uint32_t, std::string> names;     // heap -> name
    std::map<std::uint32_t, std::uint32_t> owners;            // heap -> blocks it took here
    std::atomic<std::uint32_t> live{0};
    std::uint32_t in_use = 0, peak = 0;
    unsigned logs = 0;
};

State &state() {
    static State s;
    return s;
}

// To the port's log (std::cout is what reaches it; printf does not).
void say(const char *format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    std::cout << text << std::endl;
}

std::uint32_t ld32(std::uint32_t a) { return state().rt->memory().load32(a); }
void st32(std::uint32_t a, std::uint32_t v) { state().rt->memory().store32(a, v); }

std::uint32_t align_up(std::uint32_t v, std::uint32_t a) { return (v + a - 1u) & ~(a - 1u); }

bool in_reserve(std::uint32_t a) { return (a & 0x1FFFFFFFu) >= kGameRamEnd && (a & 0x1FFFFFFFu) < kGuestRamEnd; }

std::string read_name(std::uint32_t a) {
    std::string out;
    if (a < 0x08800000u || a >= kGameRamEnd) return out;
    for (unsigned i = 0; i < 48u; ++i) {
        const char c = static_cast<char>(state().rt->memory().load8(a + i));
        if (c == '\0') break;
        out += (c >= 0x20 && c < 0x7F) ? c : '?';
    }
    return out;
}

std::string name_of(State &s, std::uint32_t heap) {
    const auto found = s.names.find(heap);
    if (found != s.names.end() && !found->second.empty()) return found->second;
    char text[32];
    std::snprintf(text, sizeof text, "heap %08X", heap);
    return text;
}

// The largest gap between the heap's blocks, as main 0x0885C5B8 counts it.
std::uint32_t largest_free(std::uint32_t heap) {
    const std::uint32_t end = ld32(heap + 4u);
    std::uint32_t block = heap + 0x14u, largest = 0;
    for (unsigned steps = 0; block != end && steps < 200000u; ++steps) {
        const std::uint32_t next = ld32(block);
        const std::uint32_t gap = next - (block + ld32(block + 8u));
        if (gap > largest && gap < 0x04000000u) largest = gap;
        if (next < 0x08000000u || next >= kGuestRamEnd) break;
        block = next;
    }
    return largest;
}

// ---- The reserve ------------------------------------------------------------------

void give_back(State &s, std::uint32_t pointer) {
    const auto found = s.blocks.find(pointer);
    if (found == s.blocks.end()) return;
    const Block b = found->second;
    s.blocks.erase(found);
    if (const auto owner = s.owners.find(b.heap); owner != s.owners.end() && --owner->second == 0u)
        s.owners.erase(owner);
    s.in_use -= b.end - b.base;
    s.live.store(static_cast<std::uint32_t>(s.blocks.size()), std::memory_order_relaxed);
    auto next = s.free_ranges.lower_bound(b.base);
    std::uint32_t base = b.base, size = b.end - b.base;
    if (next != s.free_ranges.end() && next->first == b.end) {
        size += next->second;
        next = s.free_ranges.erase(next);
    }
    if (next != s.free_ranges.begin()) {
        auto previous = std::prev(next);
        if (previous->first + previous->second == base) {
            previous->second += size;
            return;
        }
    }
    s.free_ranges.emplace(base, size);
}

std::uint32_t take(State &s, std::uint32_t heap, std::uint32_t size, std::uint32_t alignment) {
    for (auto it = s.free_ranges.begin(); it != s.free_ranges.end(); ++it) {
        const std::uint32_t base = it->first, limit = it->first + it->second;
        const std::uint32_t pointer = align_up(base + kHeader, alignment);
        const std::uint32_t end = align_up(pointer + std::max<std::uint32_t>(size, 1u), 0x40u);
        if (end > limit || end < pointer) continue;
        s.free_ranges.erase(it);
        if (base < pointer - kHeader) s.free_ranges.emplace(base, pointer - kHeader - base);
        if (end < limit) s.free_ranges.emplace(end, limit - end);
        const std::uint32_t header = pointer - kHeader;
        // The header the game's own blocks have.
        st32(header + 0u, 0u);
        st32(header + 4u, 0u);
        st32(header + 8u, end - header);
        st32(header + 12u, alignment & 0xFFu);
        s.blocks[pointer] = Block{header, end, size, heap};
        ++s.owners[heap];
        s.in_use += end - header;
        s.peak = std::max(s.peak, s.in_use);
        s.live.store(static_cast<std::uint32_t>(s.blocks.size()), std::memory_order_relaxed);
        return pointer;
    }
    return 0u;
}

// Gives back every block taken for a heap whose header is in [lo, hi).
void release_heaps_in(State &s, std::uint32_t lo, std::uint32_t hi) {
    if (s.blocks.empty()) return;
    std::uint32_t released = 0, bytes = 0;
    std::string first;
    for (auto it = s.blocks.begin(); it != s.blocks.end();) {
        if (it->second.heap >= lo && it->second.heap < hi) {
            const std::uint32_t pointer = it->first;
            if (first.empty()) first = name_of(s, it->second.heap);
            bytes += it->second.end - it->second.base;
            ++it;
            give_back(s, pointer);
            ++released;
            it = s.blocks.begin();  // give_back changed the map
            continue;
        }
        ++it;
    }
    if (released != 0u) {
        ++s.logs;
        say("[heap] %s went away: %u extra blocks (%u KiB) given back, %u KiB extra in use", first.c_str(),
                    released, bytes >> 10, s.in_use >> 10);
    }
}

// ---- The functions in the game -----------------------------------------------------

void run_create(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t base = ctx.gpr[4], size = ctx.gpr[5], name = ctx.gpr[6];
    std::uint32_t alignment = ctx.gpr[7];
    if (alignment == 0u || (alignment & (alignment - 1u)) != 0u) alignment = 1u;
    const std::uint32_t heap = (base + alignment - 1u) & ~(alignment - 1u);
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        // A heap made again over memory that held heaps: theirs go back.
        release_heaps_in(s, base, base + size);
        s.names[heap] = read_name(name);
    }
    s.create(corpus, ctx);
}

void run_alloc(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t heap = ctx.gpr[4], size = ctx.gpr[5], asked_alignment = ctx.gpr[6];
    const std::uint32_t ra = ctx.gpr[31];
    s.alloc(corpus, ctx);  // a leaf: it returns to ra
#if defined(D012_HEAP_FORCE_TEST)
    // Test only: every 5th allocation of 64 KiB or more is given back and
    // taken from the extra memory instead, to exercise that path.
    static unsigned forced = 0;
    if (ctx.gpr[2] != 0u && size >= 0x10000u && ctx.pc == ra && ++forced % 5u == 0u) {
        AllegrexContext f = ctx;
        f.gpr[4] = heap;
        f.gpr[5] = ctx.gpr[2];
        f.gpr[6] = 0u;
        f.gpr[31] = ra;
        f.pc = kFree;
        s.free(corpus, f);
        ctx.gpr[2] = 0u;
    }
#endif
    if (ctx.gpr[2] != 0u || size == 0u || ctx.pc != ra) return;
    // Only heaps in main RAM. The video memory heap (GRAPHICS::EDRAM) runs
    // out in ordinary play and the game copes; a block of main RAM handed
    // to it would be taken for video memory.
    {
        const std::uint32_t start = ld32(heap) & 0x1FFFFFFFu;
        if (start < 0x08800000u || start >= kGameRamEnd) return;
    }

    std::lock_guard<std::mutex> lock(s.mutex);
    std::uint32_t alignment =
        static_cast<std::int32_t>(asked_alignment) > 0 ? asked_alignment : (ld32(heap + 0xCu) & 0xFFu);
    if (alignment < 16u || (alignment & (alignment - 1u)) != 0u) alignment = 16u;
    const std::uint32_t pointer = take(s, heap, size, alignment);
    // The first few for each heap in full, then a line each time the extra
    // memory in use passes another 256 KiB (a heavy model takes hundreds of
    // small blocks).
    static std::unordered_map<std::uint32_t, unsigned> per_heap;
    static std::uint32_t next_mark = 256u << 10;
    const bool mark = s.in_use >= next_mark;
    if (mark) next_mark = (s.in_use / (256u << 10) + 1u) * (256u << 10);
    if (pointer == 0u || ++per_heap[heap] <= 3u || mark) {
        ++s.logs;
        const std::uint32_t heap_size = ld32(heap + 4u) - ld32(heap);
        say("[heap] %s is out of room: %u bytes asked; it has %u KiB, %u KiB in use, largest gap %u KiB. "
                    "%s (%u KiB extra in use, most so far %u KiB)",
                    name_of(s, heap).c_str(), size, heap_size >> 10, ld32(heap + 8u) >> 10, largest_free(heap) >> 10,
                    pointer != 0u ? "Given from the extra memory" : "THE EXTRA MEMORY IS FULL TOO",
                    s.in_use >> 10, s.peak >> 10);
    }
    ctx.gpr[2] = pointer;
}

void run_free(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t pointer = ctx.gpr[5];
    if (in_reserve(pointer)) {
        std::lock_guard<std::mutex> lock(s.mutex);
        const auto found = s.blocks.find(pointer);
        if (found != s.blocks.end()) {
            const Block b = found->second;
            release_heaps_in(s, b.base, b.end);
            give_back(s, pointer);
        }
        ctx.pc = ctx.gpr[31];
        return;
    }
    if (s.live.load(std::memory_order_relaxed) != 0u && pointer != 0u) {
        // Memory that may hold a heap that took extra blocks: find the
        // block's size as main 0x0885C648 does, and give theirs back.
        const std::uint32_t heap = ctx.gpr[4];
        bool holds_owner = false;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            const auto owner = s.owners.lower_bound(pointer);
            holds_owner = owner != s.owners.end() && owner->first < ld32(heap + 4u);
        }
        if (!holds_owner) {
            s.free(corpus, ctx);
            return;
        }
        const std::uint32_t end = ld32(heap + 4u);
        std::uint32_t block = heap + 0x14u;
        for (unsigned steps = 0; block != end && steps < 200000u; ++steps) {
            if (block < 0x08000000u || block >= kGuestRamEnd) break;
            const std::uint32_t alignment = std::max<std::uint32_t>(ld32(block + 12u) & 0xFFu, 1u);
            const std::uint32_t header = align_up(kHeader, alignment);
            if (block + header == pointer) {
                std::lock_guard<std::mutex> lock(s.mutex);
                release_heaps_in(s, pointer, block + ld32(block + 8u));
                break;
            }
            block = ld32(block);
        }
    }
    s.free(corpus, ctx);
}

void run_usable_size(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t pointer = ctx.gpr[5];
    if (in_reserve(pointer)) {
        std::lock_guard<std::mutex> lock(s.mutex);
        const auto found = s.blocks.find(pointer);
        ctx.gpr[2] = found != s.blocks.end() ? found->second.end - pointer : 0u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    s.usable(corpus, ctx);
}

void run_effect_alloc(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t allocator = ctx.gpr[4], size = ctx.gpr[5], ra = ctx.gpr[31];
    const std::uint32_t taken_before = size != 0u ? ld32(allocator + 0x10u) : 0u;
    s.effect_alloc(corpus, ctx);
    if (size == 0u || ctx.pc != ra) return;
    if (ld32(allocator + 0x10u) != taken_before) return;  // each success counts one up
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.logs < kMaxLogs) {
        ++s.logs;
        say("[heap] the effect allocator at %08X is out of room: %u bytes asked", allocator, size);
    }
}

} // namespace

void install(Runtime &runtime) {
    State &s = state();
    if (runtime.memory().size() < kGuestRamEnd - 0x08000000u) {
        say("[heap] guest memory is %u MiB: no extra memory for the game's heaps",
                    runtime.memory().size() >> 20);
        return;
    }
    s.rt = &runtime;
    s.create = runtime.registered_function(kCreate);
    s.alloc = runtime.registered_function(kAlloc);
    s.free = runtime.registered_function(kFree);
    s.usable = runtime.registered_function(kUsableSize);
    s.effect_alloc = runtime.registered_function(kEffectAlloc);
    if (s.create == nullptr || s.alloc == nullptr || s.free == nullptr || s.usable == nullptr) {
        say("[heap] the heap functions are not where they should be: left alone");
        return;
    }
    // The game keeps to the first 32 MiB, as on a PSP-1000.
    portablekit::kernel().reserve_user_memory_from(kGameRamEnd);
    s.free_ranges.emplace(kGameRamEnd, kGuestRamEnd - kGameRamEnd);
    runtime.register_function(kCreate, &run_create, "d012_heap_create");
    runtime.register_function(kAlloc, &run_alloc, "d012_heap_alloc");
    runtime.register_function(kFree, &run_free, "d012_heap_free");
    runtime.register_function(kUsableSize, &run_usable_size, "d012_heap_usable_size");
    if (s.effect_alloc != nullptr) runtime.register_function(kEffectAlloc, &run_effect_alloc, "d012_effect_alloc");
    say("[heap] %u MiB of extra memory for heaps that run out (from %08X)",
                (kGuestRamEnd - kGameRamEnd) >> 20, kGameRamEnd);
}

} // namespace d012::heap_overflow
