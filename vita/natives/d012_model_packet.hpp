// Model packets (vita/PLAN.md phase 1c): the model drawer's walk, run by the list reader.
//
// The game thread (DrawT::draw, for 0x089B46F8) writes a packet in place of a model's words:
//   +0 a NOP whose data is kTag << 16 (portablekit::gpu::GeState::kPacketTag), +4 its size in words,
//   +8 model, +12 flags, +16 chosen parts, +20 count, +24 stride (the drawer's arguments),
//   +28 the number of copies, then each copy: its address, its size in bytes, its words.
// The copies are what the walk reads that the game changes from frame to frame (ranges()): the model's own block
// (flags, masks, colour, scales, uv offsets, its world matrix), each drawn part's record (its first 48 bytes and
// its matrix at +128), the matrices of the parts its bones name, its morph weights, a chosen-part list (it is on
// the caller's stack), and the module's draw hook and environment block. The rest (meshes, materials,
// primitives, texture records) is the model file's and is read where it is, as the GE reads the vertices.
//
// The reader (d012_model_packet, called by the GE reader for a NOP with that tag) runs DrawT::parts on an
// ExpandMem: the copies are read from the packet, the context and the frames from a stack of its own, and the
// words go to a window outside guest memory (kWindow), which the GE reader then runs like any list.
// Test 357 made both and compared them on the Vita: 397,311 models, 0 different.
//
// A model whose draw hook would run (game code after each primitive) and a list with little room left get the
// game's words as before.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace d012::packet {

inline constexpr std::uint32_t kTag = 0xA8u;
inline constexpr std::uint32_t kHeaderWords = 8u;
inline constexpr std::uint32_t kWindow = 0x0E000000u;        // where the words stand (no guest memory there)
inline constexpr std::uint32_t kWindowSize = 1u << 20;
inline constexpr std::uint32_t kModuleBlock = 0x09AF71A0u;   // the draw hook, the environment mode, its matrix
inline constexpr std::uint32_t kModuleBlockSize = 0x50u;
inline constexpr std::uint32_t kModelBlockSize = 208u;       // the model's fields the walk reads, +0..+207

struct Range {
    std::uint32_t at, size;
};

// What the walk will read that the game changes from frame to frame, sorted and joined. The part list as
// DrawT::parts picks it.
template <class D>
void ranges(const D &d, std::uint32_t model, std::uint32_t flags, std::uint32_t chosen, std::uint32_t count,
            std::uint32_t stride, std::vector<Range> &out) {
    out.clear();
    out.push_back({model, kModelBlockSize});
    out.push_back({kModuleBlock, kModuleBlockSize});
    std::uint32_t at, n, step;
    if (chosen != 0u) {
        at = chosen;
        n = count;
        step = stride != 0u ? stride : 2u;
    } else {
        const std::uint32_t total = d.u16(model, 88);
        const std::uint32_t first = (flags & 0x100u) != 0u ? total : 0u;
        const std::uint32_t second = (flags & 0x200u) != 0u ? d.u16(model, 90) : 0u;
        at = d.u32(model, 84) + (total - first) * 2u;
        n = first + second;
        step = 2u;
    }
    if (chosen != 0u && static_cast<std::int32_t>(n) > 0) out.push_back({chosen, (n - 1u) * step + 2u});
    const std::uint32_t records = d.u32(model, 12);
    if (static_cast<std::int32_t>(n) > 0) {
        for (std::uint32_t i = 0; i != n; ++i, at += step) {
            const std::uint32_t record = records + (d.s16(at) << 8u);
            out.push_back({record, 48u});
            out.push_back({record + 128u, 64u});
            const std::uint32_t own = d.u32(record, 32);
            if ((own & 0x20000u) != 0u) {
                const std::uint32_t bones = d.u16(record, 28), names = d.u32(record, 16);
                for (std::uint32_t k = 0; k < bones; ++k) out.push_back({records + (d.s16(names + 2u * k) << 8u) + 128u, 64u});
            }
            if ((own & 0x40000u) != 0u) {
                const std::uint32_t weights = d.u16(record, 26);
                if (weights != 0u) out.push_back({d.u32(record, 12), 4u * weights});
            }
        }
    }
    for (Range &r : out) {   // whole words
        const std::uint32_t end = (r.at + r.size + 3u) & ~3u;
        r.at &= ~3u;
        r.size = end - r.at;
    }
    std::sort(out.begin(), out.end(), [](const Range &a, const Range &b) { return a.at < b.at; });
    std::size_t kept = 0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (kept != 0u && out[i].at <= out[kept - 1u].at + out[kept - 1u].size) {
            const std::uint32_t end = std::max(out[kept - 1u].at + out[kept - 1u].size, out[i].at + out[i].size);
            out[kept - 1u].size = end - out[kept - 1u].at;
        } else {
            out[kept++] = out[i];
        }
    }
    out.resize(kept);
}

// The game thread, in DrawT::draw: the packet at the list's write pointer ([f+4]), which moves past it. Returns
// its bytes, or 0 for none (little room, or the draw hook would run).
template <class D>
std::uint32_t write(D &d, std::uint32_t f, std::uint32_t model, std::uint32_t flags, std::uint32_t chosen,
                    std::uint32_t count, std::uint32_t stride) {
    if (model == 0u) return 0u;
    if ((d.u32(model, 48) & 0x100u) != 0u && d.u32(kModuleBlock) != 0u) return 0u;
    const std::uint32_t p = d.u32(f, 4);
    if (p == 0u) return 0u;
    static thread_local std::vector<Range> copies;
    ranges(d, model, flags, chosen, count, stride, copies);
    std::uint32_t words = kHeaderWords;
    for (const Range &r : copies) words += 2u + r.size / 4u;
    const std::uint32_t bytes = 4u * words;
    const std::int32_t room = static_cast<std::int32_t>(d.u32(f, 0));
    if (words > kWindowSize || room < static_cast<std::int32_t>(bytes + 1024u)) return 0u;
    // The small list a null material calls, made by the game's code when it first needs it (0x089BD8CC): made
    // here, since the reader does not write guest memory.
    constexpr std::uint32_t kSmall = 0x089DAF80u;
    if (d.u32(kSmall, 12) == 0u) {
        d.st32(kSmall, 12, 0xA0000000u | (kSmall & 0x00FFFFFFu));
        d.st32(kSmall, 16, 0xA8000008u | (((kSmall >> 24u) & 0xFu) << 16u));
    }
    d.st32(p, 0, kTag << 16u);
    d.st32(p, 4, words);
    d.st32(p, 8, model);
    d.st32(p, 12, flags);
    d.st32(p, 16, chosen);
    d.st32(p, 20, count);
    d.st32(p, 24, stride);
    d.st32(p, 28, static_cast<std::uint32_t>(copies.size()));
    std::uint32_t q = p + 4u * kHeaderWords;
    for (const Range &r : copies) {
        d.st32(q, 0, r.at);
        d.st32(q, 4, r.size);
        q += 8u;
        for (std::uint32_t k = 0; k < r.size; k += 4u, q += 4u) d.st32(q, 0, d.u32(r.at, static_cast<std::int32_t>(k)));
    }
    d.st32(f, 4, p + bytes);
    return bytes;
}

// ---- the reader's side ----

// Where the expansion reads and writes (DrawT's Mem): the packet's copies, a stack and a list stand-in of its
// own, and guest memory (read only) for the rest.
struct ExpandMem {
    struct Copy {
        std::uint32_t at, size;
        const std::uint8_t *data;
    };
    const std::uint8_t *ram = nullptr;   // guest memory from 0x08000000
    std::uint32_t ram_size = 0u;
    const Copy *copies = nullptr;
    std::uint32_t copy_count = 0u;
    static constexpr std::uint32_t list_at = kWindow, list_size = kWindowSize;
    std::uint8_t *list = nullptr;
    static constexpr std::uint32_t stack_at = 0x0F008000u, stack_size = 0x8000u;   // (no guest memory there)
    std::uint8_t *stack = nullptr;
    // Which 64-byte blocks hold a copy, by the block number's low bits: most reads are of the model file and go
    // straight to guest memory. A set bit only means "look": two blocks can share one.
    static constexpr std::uint32_t kFilterBits = 4096u;
    std::uint64_t filter[kFilterBits / 64u]{};
    mutable const Copy *last = nullptr;   // the copy read last (reads come in runs)
    mutable std::uint32_t outside = 0u;   // reads outside guest memory (read as 0)
    std::uint32_t stray = 0u;             // writes anywhere but the list and the stack (dropped)
    std::uint32_t past = 0u;              // writes past the list stand-in (dropped)

    // (b is always the context or a frame: DrawT::own32)
    [[nodiscard, gnu::always_inline]] std::uint32_t own32(std::uint32_t b, std::int32_t o) const {
        std::uint32_t v;
        std::memcpy(&v, stack + ((b + static_cast<std::uint32_t>(o) - stack_at) & (stack_size - 4u)), 4u);
        return v;
    }
    [[gnu::always_inline]] void set_own(std::uint32_t b, std::int32_t o, std::uint32_t v) {
        std::memcpy(stack + ((b + static_cast<std::uint32_t>(o) - stack_at) & (stack_size - 4u)), &v, 4u);
    }
    void index_copies() {
        for (std::uint32_t i = 0; i < copy_count; ++i)
            for (std::uint32_t b = copies[i].at >> 6u; b <= (copies[i].at + copies[i].size - 1u) >> 6u; ++b)
                filter[(b % kFilterBits) >> 6u] |= std::uint64_t{1} << (b & 63u);
        last = copies;
    }
    [[nodiscard, gnu::always_inline]] const std::uint8_t *where(std::uint32_t a, std::uint32_t n) const {
        if (a - stack_at <= stack_size - n) return stack + (a - stack_at);
        const std::uint32_t b = a >> 6u;
        if (((filter[(b % kFilterBits) >> 6u] >> (b & 63u)) & 1u) != 0u) [[unlikely]] {
            if (a - last->at < last->size && a - last->at + n <= last->size) return last->data + (a - last->at);
            if (const std::uint8_t *p = search(a, n)) return p;
        }
        if (a - list_at < list_size) [[unlikely]] return a - list_at + n <= list_size ? list + (a - list_at) : nullptr;
        const std::uint32_t phys = (a & 0x1FFFFFFFu) - 0x08000000u;
        if (phys < ram_size && phys + n <= ram_size) [[likely]] return ram + phys;
        ++outside;
        return nullptr;
    }
    [[nodiscard, gnu::noinline]] const std::uint8_t *search(std::uint32_t a, std::uint32_t n) const {
        const Copy *c = std::upper_bound(copies, copies + copy_count, a, [](std::uint32_t x, const Copy &y) { return x < y.at; });
        if (c == copies) return nullptr;
        --c;
        if (a - c->at >= c->size || a - c->at + n > c->size) return nullptr;
        last = c;
        return c->data + (a - c->at);
    }
    template <class T>
    [[nodiscard, gnu::always_inline]] T load(std::uint32_t a) const {
        T v{};
        if (const std::uint8_t *p = where(a, sizeof(T))) std::memcpy(&v, p, sizeof(T));
        return v;
    }
    [[nodiscard, gnu::always_inline]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return load<std::uint32_t>(b + static_cast<std::uint32_t>(o)); }
    [[nodiscard, gnu::always_inline]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return load<std::uint16_t>(b + static_cast<std::uint32_t>(o)); }
    [[nodiscard, gnu::always_inline]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return load<std::uint8_t>(b + static_cast<std::uint32_t>(o)); }
    [[nodiscard, gnu::always_inline]] float f32(std::uint32_t b, std::int32_t o) const { return load<float>(b + static_cast<std::uint32_t>(o)); }
    [[nodiscard, gnu::always_inline]] std::uint32_t load32(std::uint32_t a) const { return load<std::uint32_t>(a); }
    [[nodiscard, gnu::always_inline]] std::uint32_t lwr(std::uint32_t a, std::uint32_t reg) const {   // as GuestMemory's
        const std::uint32_t shift = (a & 3u) * 8u;
        return (reg & (0xFFFFFF00u << (24u - shift))) | (load<std::uint32_t>(a & ~3u) >> shift);
    }
    [[gnu::always_inline]] std::uint8_t *writable(std::uint32_t a, std::uint32_t n) {
        if (a - stack_at <= stack_size - n) return stack + (a - stack_at);
        if (a - list_at < list_size) {
            if (a - list_at + n <= list_size) return list + (a - list_at);
            ++past;
            return nullptr;
        }
        if (a - list_at >= list_size && a >= list_at && a < list_at + 0x01000000u) ++past;   // beyond the stand-in
        else ++stray;
        return nullptr;
    }
    [[gnu::always_inline]] void st32(std::uint32_t b, std::int32_t o, std::uint32_t v) {
        if (std::uint8_t *p = writable(b + static_cast<std::uint32_t>(o), 4u)) std::memcpy(p, &v, 4u);
    }
    [[gnu::always_inline]] void st8(std::uint32_t a, std::uint32_t v) {
        if (std::uint8_t *p = writable(a, 1u)) *p = static_cast<std::uint8_t>(v);
    }
};

// The words the game's walk would write for this packet (`words` long), into `list` (kWindowSize bytes, standing
// at kWindow). Returns their bytes; 0 for a packet that isn't one.
inline std::uint32_t expand(const std::uint8_t *ram, std::uint32_t ram_size, const std::uint8_t *packet,
                            std::uint32_t words, std::uint8_t *list, ExpandMem &m) {
    const auto word = [&](std::uint32_t k) {
        std::uint32_t v;
        std::memcpy(&v, packet + 4u * k, 4u);
        return v;
    };
    static thread_local std::vector<ExpandMem::Copy> copies;
    copies.clear();
    if (words < kHeaderWords) return 0u;
    const std::uint32_t count = word(7);
    std::uint32_t k = kHeaderWords;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (k + 2u > words) return 0u;
        const std::uint32_t at = word(k), size = word(k + 1u);
        k += 2u;
        if (size == 0u || (size & 3u) != 0u || size / 4u > words - k) return 0u;
        copies.push_back({at, size, packet + 4u * k});
        k += size / 4u;
    }
    // (not cleared: DrawT::parts writes every slot of its context and frames before it reads it)
    static thread_local std::vector<std::uint8_t> stack(ExpandMem::stack_size);
#if defined(D012_PACKET_POISON)   // (packet_test: a slot read before it is written shows)
    static std::uint32_t poison = 0u;
    std::memset(stack.data(), static_cast<int>(++poison * 37u), stack.size());
#endif
    m.ram = ram;
    m.ram_size = ram_size;
    m.copies = copies.data();
    m.copy_count = static_cast<std::uint32_t>(copies.size());
    m.list = list;
    m.stack = stack.data();
    if (m.copy_count != 0u) m.index_copies();
    // As DrawT::draw sets up for parts: its frame f, [f+4] the write pointer, [f] the room.
    const std::uint32_t f = 0x0F00F000u;
    m.st32(f, 0, kWindowSize - 4u);
    m.st32(f, 4, kWindow);
    static thread_local psprecomp::AllegrexContext ctx{};
    d012::draw::DrawT<ExpandMem> d{nullptr, ctx, m};
    return d.parts(f, word(2), f + 4u, f, word(3), word(4), word(5), word(6));
}

}  // namespace d012::packet

// Called by the GE reader (PortableKit/host/gpu/ge_state.cpp) for a packet of `words` words: its words as a list
// standing at kWindow (kPacketWindow there), and their bytes; null when it can't be read (logged; the model is
// left out).
extern "C" [[gnu::weak]] const std::uint8_t *d012_model_packet(const std::uint8_t *ram, std::uint32_t ram_size,
                                                               const std::uint8_t *packet, std::uint32_t words,
                                                               std::uint32_t *bytes) {
    using namespace d012::packet;
    static std::vector<std::uint8_t> window(kWindowSize);
    ExpandMem m;
    *bytes = expand(ram, ram_size, packet, words, window.data(), m);
    if (*bytes == 0u || m.outside != 0u || m.stray != 0u || m.past != 0u) {
        static unsigned logged = 0;
        if (logged < 8u) {
            ++logged;
            std::uint32_t model = 0u, flags = 0u;
            if (words >= kHeaderWords) {
                std::memcpy(&model, packet + 8u, 4u);
                std::memcpy(&flags, packet + 12u, 4u);
            }
            ::portablekit::log_printf("[packets] model 0x%08X flags 0x%X left out: %u bytes, reads outside memory %u, "
                                      "writes past the window %u, elsewhere %u\n",
                                      model, flags, *bytes, m.outside, m.past, m.stray);
        }
        return nullptr;
    }
    return window.data();
}
