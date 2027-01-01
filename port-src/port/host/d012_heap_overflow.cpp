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
// The effect allocators are another kind: a pool of blocks handed out by
// number (main 0x08867310 set-up(allocator, base, size, alignment), 0x088673CC
// alloc, 0x088674AC free, 0x08867590 compaction, 0x088676B4 lock -> address,
// 0x08867338 tear-down). The allocator: +0 base, +4 size, +8 alignment, +12 the
// first block, +16 the next number. Each block starts with a header of 0x14
// bytes rounded up to the alignment: +0 number (0 free), +4 size after the
// header, +8 locked, +12 previous, +16 next. Alloc takes the first free block
// big enough and splits it; free joins a block with free neighbours by size;
// compaction moves an unlocked block down over a free one before it, and sizes
// the free block it leaves by the address of the next header. There are two:
// 0x09B4D420 over the "EFFECT_ALLOCATOR" memory block (3.86 MiB, made at
// start-up) and 0x09B4CF80 over 2.2 MiB. Heavy DLC mods run them out (Cloud's
// DLC 1 KH model against Lightning's DLC 6 2B model, both with assists: test
// 331's log, the game then stuck).
//
// Each keeps its own pool where the game put it, and kEffectExtra from the
// extra memory is joined on after it: the pool's last header-size bytes become
// a locked block of size 0 (number kDivider) whose next is a free block in the
// extra memory, closed by another such block. Alloc only reaches the extra
// memory when nothing in the pool fits, so everything the game puts in its pool
// stays at the address it has on the PSP (test 332 moved whole pools, and the
// look picker lost the select screen, which it reads at fixed addresses). A
// locked block is never moved and never joined, so no block or free block spans
// the gap. The extra memory goes back when the allocator is torn down or set up
// again.
#include "d012_heap_overflow.hpp"

#include "psprecomp/runtime.hpp"
#include "kernel/kernel.hpp"
#include "state/save_state.hpp"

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
#include <unordered_set>
#include <vector>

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
constexpr std::uint32_t kEffectSetUp = 0x08867310u;
constexpr std::uint32_t kEffectTearDown = 0x08867338u;
constexpr std::uint32_t kEffectExtra = 4u << 20;
constexpr std::uint32_t kDivider = 0x7FFFFFFFu;   // the number of the locked blocks around the extra memory

constexpr std::uint32_t kGameRamEnd = 0x0A000000u;
constexpr std::uint32_t kGuestRamEnd = 0x0C000000u;
constexpr std::uint32_t kHeader = 0x10u;
constexpr unsigned kMaxLogs = 64u;

struct Block {
    std::uint32_t base;   // start of the range taken (header included)
    std::uint32_t end;    // end of the range taken
    std::uint32_t size;   // what the game asked for
    std::uint32_t heap;   // the heap it stands in for
    std::uint32_t flag;   // its freed mark (see dress), 0 if none
};

struct State {
    std::mutex mutex;
    Runtime *rt = nullptr;
    Runtime::RecompiledFunction create = nullptr, alloc = nullptr, free = nullptr, usable = nullptr,
                                effect_alloc = nullptr, effect_set_up = nullptr, effect_tear_down = nullptr;
    std::unordered_map<std::uint32_t, std::uint32_t> effect_pools;  // allocator -> its pool here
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
    char text[1024];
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

std::uint32_t take(State &s, std::uint32_t heap, std::uint32_t size, std::uint32_t alignment,
                   std::uint32_t lead = kHeader) {
    for (auto it = s.free_ranges.begin(); it != s.free_ranges.end(); ++it) {
        const std::uint32_t base = it->first, limit = it->first + it->second;
        const std::uint32_t pointer = align_up(base + lead, alignment);
        const std::uint32_t end = align_up(pointer + std::max<std::uint32_t>(size, 1u), 0x40u);
        if (end > limit || end < pointer) continue;
        s.free_ranges.erase(it);
        const std::uint32_t start = pointer - lead;
        if (base < start) s.free_ranges.emplace(base, start - base);
        if (end < limit) s.free_ranges.emplace(end, limit - end);
        // The header the game's own blocks have (dress puts others for a heap's block).
        const std::uint32_t header = pointer - kHeader;
        st32(header + 0u, 0u);
        st32(header + 4u, 0u);
        st32(header + 8u, end - header);
        st32(header + 12u, alignment & 0xFFu);
        s.blocks[pointer] = Block{start, end, size, heap, 0u};
        ++s.owners[heap];
        s.in_use += end - start;
        s.peak = std::max(s.peak, s.in_use);
        s.live.store(static_cast<std::uint32_t>(s.blocks.size()), std::memory_order_relaxed);
        return pointer;
    }
    return 0u;
}

// ---- Blocks the game frees with an inlined copy of its free ----------------
//
// The game's free (main 0x0885C538) is copied into its callers by the
// recompiler (140 places in the generated code), and those copies never reach
// run_free. For a block taken here, before test 337, such a free took the
// block's size off the heap's count of bytes in use (GRAPHICS::GRAPHICS then
// said 5133 KiB in use with no gap), wrote zeros to guest addresses 0 and 4
// (its unlink, through a header of zeros), and the block was never given back:
// the extra memory in use grew about 1 MiB a battle (test 336's second log).
// What the copy does with (heap, pointer, alignment): block = pointer -
// ((16 + a - 1) & ~(a - 1)), a = the alignment if above 0, else the heap's
// +12; if [heap + 16] == block, [heap + 16] = [block + 4]; [heap + 8] -=
// [block + 8]; next = [block], previous = [block + 4]; if next != [heap + 4],
// [next + 4] = previous; [previous] = next.
// So each block taken for a heap gets a header, at every distance from the
// pointer that free may use (16, the heap's alignment's, the block's own),
// whose next and previous are both its freed mark F, 8 bytes kept before them,
// and whose size is 0: the copy's unlink writes F to F and F + 4 and changes
// nothing else. A block whose F holds F was freed; sweep_freed gives those
// back, before the extra memory is used again.

constexpr std::uint32_t kMaxSpan = 256u;

std::uint32_t free_span(std::uint32_t a) {   // the copy's header distance for alignment a
    return (16u + a - 1u) & ~(a - 1u);
}

// The header distances a free of this block may use; 0 where none fits.
unsigned spans_for(std::uint32_t heap, std::uint32_t alignment, std::uint32_t (&spans)[3]) {
    const std::uint32_t candidates[3] = {kHeader, free_span(ld32(heap + 12u)), free_span(alignment)};
    unsigned n = 0;
    for (const std::uint32_t span : candidates) {
        if (span < kHeader || span > kMaxSpan || (span & 15u) != 0u) continue;
        bool seen = false;
        for (unsigned i = 0; i < n; ++i) seen = seen || spans[i] == span;
        if (!seen) spans[n++] = span;
    }
    return n;
}

void dress(State &s, std::uint32_t pointer, const std::uint32_t *spans, unsigned n, std::uint32_t lead) {
    const std::uint32_t flag = pointer - lead;
    st32(flag, 0u);
    st32(flag + 4u, 0u);
    for (unsigned i = 0; i < n; ++i) {
        const std::uint32_t header = pointer - spans[i];
        st32(header + 0u, flag);
        st32(header + 4u, flag);
        st32(header + 8u, 0u);
        st32(header + 12u, 0u);
    }
    s.blocks[pointer].flag = flag;
}

void release_heaps_in(State &s, std::uint32_t lo, std::uint32_t hi);

// Gives back the blocks the game freed with a copy of its free.
void sweep_freed(State &s) {
    std::vector<std::uint32_t> freed;
    std::uint32_t bytes = 0;
    for (const auto &[pointer, block] : s.blocks) {
        if (block.flag != 0u && ld32(block.flag) == block.flag && ld32(block.flag + 4u) == block.flag) {
            freed.push_back(pointer);
            bytes += block.end - block.base;
        }
    }
    if (freed.empty()) return;
    for (const std::uint32_t pointer : freed) {
        const auto found = s.blocks.find(pointer);
        if (found == s.blocks.end()) continue;
        const Block b = found->second;
        give_back(s, pointer);
        release_heaps_in(s, b.base, b.end);
    }
    // Logged when it gives back 64 KiB or more (once a battle, about): the small ones would fill the log.
    if (bytes >= (64u << 10))
        say("[heap] %u blocks the game freed by its inlined free given back, %u KiB (%u KiB extra in use)",
            static_cast<unsigned>(freed.size()), bytes >> 10, s.in_use >> 10);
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
    // Only heaps in main RAM (the game's or here). The video memory heap
    // (GRAPHICS::EDRAM) runs out in ordinary play and the game copes; a block
    // of main RAM handed to it would be taken for video memory.
    {
        const std::uint32_t start = ld32(heap) & 0x1FFFFFFFu;
        if (start < 0x08800000u || start >= kGuestRamEnd) return;
    }

    std::lock_guard<std::mutex> lock(s.mutex);
    std::uint32_t alignment =
        static_cast<std::int32_t>(asked_alignment) > 0 ? asked_alignment : (ld32(heap + 0xCu) & 0xFFu);
    if (alignment < 16u || (alignment & (alignment - 1u)) != 0u) alignment = 16u;
    sweep_freed(s);
    std::uint32_t spans[3];
    const unsigned span_count = spans_for(heap, alignment, spans);
    if (const std::uint32_t heap_span = free_span(ld32(heap + 12u)); heap_span > kMaxSpan || (heap_span & 15u) != 0u) {
        static std::unordered_set<std::uint32_t> said;
        if (said.insert(heap).second)
            say("[heap] %s: its alignment %08X puts a freed block's header %u bytes back; not covered", name_of(s, heap).c_str(),
                ld32(heap + 12u), heap_span);
    }
    std::uint32_t lead = kHeader;
    for (unsigned i = 0; i < span_count; ++i) lead = std::max(lead, spans[i]);
    lead += 8u;   // the freed mark
    const std::uint32_t pointer = take(s, heap, size, alignment, lead);
    if (pointer != 0u) dress(s, pointer, spans, span_count, lead);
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
        // A block taken here; anything else up here is a game heap's own block (a heap made inside a
        // block taken here, or in an effect allocator's pool) and goes on as any other.
        std::unique_lock<std::mutex> lock(s.mutex);
        const auto found = s.blocks.find(pointer);
        if (found != s.blocks.end()) {
            const Block b = found->second;
            release_heaps_in(s, b.base, b.end);
            give_back(s, pointer);
            ctx.pc = ctx.gpr[31];
            return;
        }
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
        std::unique_lock<std::mutex> lock(s.mutex);
        const auto found = s.blocks.find(pointer);
        if (found != s.blocks.end()) {
            ctx.gpr[2] = found->second.end - pointer;
            ctx.pc = ctx.gpr[31];
            return;
        }
    }
    s.usable(corpus, ctx);
}

// The effect allocator's set-up: the game's own, then the extra memory joined on after its pool.
void run_effect_set_up(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t allocator = ctx.gpr[4], own = ctx.gpr[5], size = ctx.gpr[6], ra = ctx.gpr[31];
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (const auto old = s.effect_pools.find(allocator); old != s.effect_pools.end()) {
            give_back(s, old->second);
            s.effect_pools.erase(old);
        }
    }
    s.effect_set_up(corpus, ctx);
    if (ctx.pc != ra) return;
    // Just set up: one free block over the whole pool.
    const std::uint32_t alignment = ld32(allocator + 8u), first = ld32(allocator + 12u);
    const bool power_of_two = alignment != 0u && (alignment & (alignment - 1u)) == 0u && alignment <= 0x1000u;
    const std::uint32_t header = power_of_two ? align_up(0x14u, alignment) : 0u;
    const std::uint32_t end = own + size;
    std::lock_guard<std::mutex> lock(s.mutex);
    ++s.logs;
    if (!power_of_two || end % alignment != 0u || first < own || first >= end || ld32(first) != 0u ||
        ld32(first + 16u) != 0u || ld32(first + 4u) < 2u * header) {
        say("[heap] the effect allocator at %08X: its own %u KiB at %08X, not as expected (alignment %u, first "
            "block %08X): nothing joined on", allocator, size >> 10, own, alignment, first);
        return;
    }
    const std::uint32_t extra = take(s, 0u, kEffectExtra, std::max(alignment, 0x40u));
    if (extra == 0u) {
        say("[heap] the effect allocator at %08X: its own %u KiB at %08X (THE EXTRA MEMORY IS FULL)", allocator,
            size >> 10, own);
        return;
    }
    s.effect_pools[allocator] = extra;
    const std::uint32_t divider = end - header, free_block = extra, closer = extra + kEffectExtra - header;
    const auto block = [](std::uint32_t at, std::uint32_t number, std::uint32_t bytes, std::uint32_t locked,
                          std::uint32_t previous, std::uint32_t next) {
        st32(at, number);
        st32(at + 4u, bytes);
        st32(at + 8u, locked);
        st32(at + 12u, previous);
        st32(at + 16u, next);
    };
    st32(first + 4u, ld32(first + 4u) - header);   // the pool's free block, short of the divider
    st32(first + 16u, divider);
    block(divider, kDivider, 0u, 1u, first, free_block);
    block(free_block, 0u, closer - (free_block + header), 0u, divider, closer);
    block(closer, kDivider, 0u, 1u, free_block, 0u);
    say("[heap] the effect allocator at %08X: its own %u KiB at %08X, and %u KiB more joined on after it from the "
        "extra memory at %08X (%u KiB extra in use)",
        allocator, size >> 10, own, kEffectExtra >> 10, extra, s.in_use >> 10);
}

void run_effect_tear_down(CorpusRuntime &corpus, AllegrexContext &ctx) {
    State &s = state();
    const std::uint32_t allocator = ctx.gpr[4], ra = ctx.gpr[31];
    s.effect_tear_down(corpus, ctx);
    if (ctx.pc != ra) return;
    std::lock_guard<std::mutex> lock(s.mutex);
    if (const auto pool = s.effect_pools.find(allocator); pool != s.effect_pools.end()) {
        give_back(s, pool->second);
        s.effect_pools.erase(pool);
        ++s.logs;
        say("[heap] the effect allocator at %08X torn down: its extra memory given back (%u KiB extra in use)", allocator,
            s.in_use >> 10);
    }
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

// ---- A stall ---------------------------------------------------------------------

// Where a list linked through +`link` from `first` stops being a list: a link out of guest memory, a loop,
// or too many steps before `end` (0 for a list ended by 0). Returns 0 if it reaches `end`, else the block
// whose link is wrong, with what it links to in `next`.
std::uint32_t broken_link(std::uint32_t first, std::uint32_t end, unsigned link, std::uint32_t &next) {
    const auto ok = [](std::uint32_t a) { return a >= 0x08000000u && a < kGuestRamEnd; };
    std::uint32_t slow = first, fast = first, block = first;
    for (unsigned steps = 0; steps < 400000u; ++steps) {
        if (block == end) return 0u;
        if (!ok(block)) return block;
        next = ld32(block + link);
        if (next != end && !ok(next)) return block;
        if ((steps & 1u) != 0u) slow = ld32(slow + link);   // Floyd: half speed
        block = next;
        fast = block;
        if (fast == slow && block != end) return block;    // a loop
    }
    return block;
}

void report_list(const std::string &what, std::uint32_t at, std::uint32_t block, std::uint32_t next) {
    char words[160] = "";
    if (block >= 0x08000000u && block + 32u <= kGuestRamEnd) {
        std::snprintf(words, sizeof words, "%08X %08X %08X %08X %08X %08X %08X %08X", ld32(block), ld32(block + 4u),
                      ld32(block + 8u), ld32(block + 12u), ld32(block + 16u), ld32(block + 20u), ld32(block + 24u),
                      ld32(block + 28u));
    }
    say("[heap] at the stall: %s at %08X: its block list breaks at block %08X (links to %08X); the block's "
        "words: %s",
        what.c_str(), at, block, next, words);
}

} // namespace

// The stall watchdog's call (PortableKit/host/kernel/stall_watchdog.cpp), once a stall: every heap the game
// made and both effect allocators, their block lists walked. A heap allocator looping forever (test 331's
// log: stuck in 0x0885C6CC) is a list that never reaches its end.
extern "C" void d012_stall_report(unsigned dispatched_pc) {
    State &s = state();
    if (s.rt == nullptr) return;
    std::vector<std::pair<std::uint32_t, std::string>> heaps;
    {
        std::unique_lock<std::mutex> lock(s.mutex, std::try_to_lock);
        if (!lock.owns_lock()) {
            say("[heap] at the stall (in %08X): the heap records are busy; not walked", dispatched_pc);
            return;
        }
        for (const auto &[heap, name] : s.names) heaps.emplace_back(heap, name.empty() ? std::string("a heap") : name);
    }
    unsigned broken = 0;
    for (const auto &[heap, name] : heaps) {
        const std::uint32_t start = ld32(heap) & 0x1FFFFFFFu;
        if (start < 0x08000000u || start >= kGuestRamEnd) continue;   // gone, or video memory
        const std::uint32_t end = ld32(heap + 4u);
        std::uint32_t next = 0u;
        if (const std::uint32_t at = broken_link(heap + 0x14u, end, 0u, next); at != 0u) {
            report_list(name, heap, at, next);
            ++broken;
        }
        if (const std::uint32_t hint = ld32(heap + 16u); hint != 0u) {   // where alloc starts its search
            if (const std::uint32_t at = broken_link(hint, end, 0u, next); at != 0u) {
                report_list(name + " (from its search start)", heap, at, next);
                ++broken;
            }
        }
    }
    for (const std::uint32_t allocator : {0x09B4D420u, 0x09B4CF80u}) {
        const std::uint32_t first = ld32(allocator + 12u);
        if (first == 0u) continue;
        std::uint32_t next = 0u;
        if (const std::uint32_t at = broken_link(first, 0u, 16u, next); at != 0u) {
            report_list("the effect allocator", allocator, at, next);
            ++broken;
        }
    }
    if (broken == 0u)
        say("[heap] at the stall (in %08X): every heap's block list (%u heaps) and both effect allocators' end "
            "where they should",
            dispatched_pc, static_cast<unsigned>(heaps.size()));
}

void install(Runtime &runtime) {
    State &s = state();
    // Save states: what is taken from the extra memory, and for which heap.
    portablekit::save_state::add({"extra heap memory", static_cast<std::uint32_t>(sizeof(Block)), [&s](portablekit::save_state::Archive &a) {
        const std::lock_guard lock(s.mutex);
        std::uint32_t live = s.live.load();
        a.map(s.effect_pools, [&a](std::uint32_t &pool) { a(pool); });
        a.map(s.blocks, [&a](Block &block) { a(block); });
        a.map(s.names, [&a](std::string &name) { a(name); });
        a(s.free_ranges, s.owners, live, s.in_use, s.peak);
        s.live.store(live);
    }});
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
    s.effect_set_up = runtime.registered_function(kEffectSetUp);
    s.effect_tear_down = runtime.registered_function(kEffectTearDown);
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
    if (s.effect_set_up != nullptr && s.effect_tear_down != nullptr) {
        runtime.register_function(kEffectSetUp, &run_effect_set_up, "d012_effect_set_up");
        runtime.register_function(kEffectTearDown, &run_effect_tear_down, "d012_effect_tear_down");
    }
    say("[heap] %u MiB of extra memory for heaps that run out (from %08X)",
                (kGuestRamEnd - kGameRamEnd) >> 20, kGameRamEnd);
}

} // namespace d012::heap_overflow
