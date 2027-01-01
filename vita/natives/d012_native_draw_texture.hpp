// 0x089BD8CC by hand: a material's texture, CLUT and material state words (d012_native_draw.hpp).
//
// texture(material, list_at, room_at, flags): the words go to [list_at], with [room_at] bytes of room
// (none checked when room_at is 0, none written when list_at is 0 or holds 0). Each block is only written
// when it fits, but the pointer moves past it either way. Returns the bytes used, or 0 when they didn't fit
// (then [list_at] is left alone).
//
// flags & 1: the texture. A material with a ready sub-list (+4) gets a CALL to it; one with lhu(+2) == 0 gets
// one level (0xC2 0xC3 0xA0 0xA8 0xB8 0xCB) from its first texture record (+12, tag 1) and the CLUT
// (0xC5 0xB0 0xB1 0xC4) from +16; an animated one picks the frame and CLUT row by its current key (+20, 48
// bytes per key, +24 keys, +25 the chosen one) and writes every mip level, or (+26 & 1) two levels blended.
// A null material CALLs a small list at 0x089DAF84 (made the first time).
// flags & 2: the material's switches at +26: alpha reference (0xC8), colours (0x4A 0x4B 0x48 0x49), blend
// (0xDF 0xE0 0xE1), fixes (0xC9, 0xC6, 0xC7).
#pragma once

namespace d012::draw {

// 0x089BCD70: the n+1-th record with this tag in a chain (+4 next, +8 tag), or 0.
template <class D>
[[gnu::always_inline]] inline std::uint32_t find_tagged(const D &d, std::uint32_t node, std::uint32_t tag) {
    for (; node != 0u; node = d.u32(node, 4))
        if (d.u16(node, 8) == tag) return node;
    return 0u;
}

template <class Mem>
inline std::uint32_t DrawT<Mem>::texture(std::uint32_t material, std::uint32_t list_at, std::uint32_t room_at, std::uint32_t flags) {
    const std::uint32_t s0 = material;
    std::uint32_t start = 0u, end = 0u;
    if (list_at != 0u) {
        start = u32(list_at);
        if (start != 0u) end = room_at != 0u ? (u32(room_at) & ~3u) + start : 0xFFFFFFFCu;
    }
    const auto fits = [&](std::uint32_t to) { return !(end < to); };
    // div/mult leave hi/lo like the game's.
    const auto rem = [&](std::uint32_t dividend, std::uint32_t divisor, std::uint32_t at) -> std::uint32_t {
        const std::int32_t a = static_cast<std::int32_t>(dividend), b = static_cast<std::int32_t>(divisor);
        if (b == 0) {   // the game's break
            ctx.lo = a >= 0 ? 0xFFFFFFFFu : 1u;
            ctx.hi = dividend;
            if (rt != nullptr) rt->unsupported(at, 0x000001CDu, "guest break trap");
            stopped = true;
            return 0u;
        }
        if (a == static_cast<std::int32_t>(0x80000000u) && b == -1) {
            ctx.lo = 0x80000000u;
            ctx.hi = 0u;
        } else {
            ctx.lo = static_cast<std::uint32_t>(a / b);
            ctx.hi = static_cast<std::uint32_t>(a % b);
        }
        std::uint32_t r = ctx.hi;
        if (static_cast<std::int32_t>(r) < 0) r += divisor;
        return r;
    };
    const auto mult = [&](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
        const std::int64_t p = static_cast<std::int64_t>(static_cast<std::int32_t>(a)) * static_cast<std::int32_t>(b);
        ctx.lo = static_cast<std::uint32_t>(p);
        ctx.hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(p) >> 32u);
        return ctx.lo;
    };
    // The key a material is on (+25, or the last of +24 when out of range): its record, or 0.
    const auto key = [&]() -> std::uint32_t {
        std::uint32_t k = s8(s0, 25);
        const std::uint32_t last = u8(s0, 24);
        if (static_cast<std::int32_t>(k) < 0 || static_cast<std::int32_t>(last) < static_cast<std::int32_t>(k)) k = last;
        return u32(s0, 20) + k * 48u;
    };
    // The CLUT mode word (0xC5).
    const auto clut_mode = [&](std::uint32_t format) {
        return (u8(s0, 31) << 16u) | (u8(s0, 30) << 8u) | (u8(s0, 29) << 2u) | format | 0xC5000000u;
    };
    const auto log2_up = [](std::uint32_t v) { return 32u - clz(v - 1u); };

    std::uint32_t t0 = start;
    if ((flags & 1u) != 0u) {
        if (s0 == 0u) {
            constexpr std::uint32_t kSmall = 0x089DAF80u;
            if (u32(kSmall, 12) == 0u) {
                st32(kSmall, 12, low_word(0xA0u, kSmall));
                st32(kSmall, 16, 0xA8000008u | (((kSmall >> 24u) & 0xFu) << 16u));
            }
            t0 = start + 8u;
            if (fits(t0)) {
                st32(start, 0, base_word(kSmall + 4u));
                st32(start, 4, low_word(0x0Au, kSmall + 4u));
            }
        } else {
            const std::uint32_t ready = static_cast<std::int32_t>(flags) < 0 ? 0u : u32(s0, 4);
            if (ready != 0u) {
                t0 = start + 8u;
                if (fits(t0)) {
                    st32(start, 0, base_word(ready));
                    st32(start, 4, low_word(0x0Au, ready));
                }
            } else if (u16(s0, 2) == 0u) {
                // One level and the CLUT.
                std::uint32_t s4 = start;
                std::uint32_t level = find_tagged(*this, u32(s0, 12), 1u);
                if (level == 0u) level = u32(s0, 12);
                if (level != 0u) {
                    s4 = start + 24u;
                    if (fits(s4)) {
                        const std::uint32_t pixels = u32(u32(level, 32));
                        const std::uint32_t w = u16(level, 18), align = u8(level, 24);
                        st32(start, 4, u16(level, 16) | 0xC3000000u);
                        st32(start, 0, u8(level, 22) | 0xC2000000u);
                        st32(start, 8, low_word(0xA0u, pixels));
                        st32(start, 12, 0xA8000000u | (((pixels >> 24u) & 0xFu) << 16u) | ((w + align - 1u) & ~(align - 1u)));
                        st32(start, 16, 0xB8000000u | (log2_up(u16(level, 20)) << 8u) | log2_up(w));
                        st32(start, 20, 0xCB000000u);
                    }
                }
                std::uint32_t clut = find_tagged(*this, u32(s0, 16), 1u);
                if (clut == 0u) clut = u32(s0, 16);
                t0 = s4;
                if (clut != 0u) {
                    t0 = s4 + 16u;
                    if (fits(t0)) {
                        const std::uint32_t mode = clut_mode(u16(clut, 16));
                        const std::uint32_t colours = u32(u32(clut, 32));
                        st32(s4, 0, mode);
                        st32(s4, 12, u8(clut, 26) | 0xC4000000u);
                        st32(s4, 4, low_word(0xB0u, colours));
                        st32(s4, 8, 0xB1000000u | (((colours >> 24u) & 0xFu) << 16u));
                    }
                }
            } else {
                // Animated: the frame and its levels, then the CLUT row.
                std::uint32_t s4 = start;
                std::uint32_t level = find_tagged(*this, u32(s0, 12), 1u);
                if (level == 0u) level = u32(s0, 12);
                if (level != 0u) {
                    std::uint32_t w = u16(level, 18), h = u16(level, 20);
                    const std::uint32_t align_less = u8(level, 24) - 1u;
                    const std::uint32_t levels = u16(level, 36), frames = u16(level, 38);
                    std::uint32_t frame = 0u, other = 0u;
                    {
                        const std::uint32_t k = key();
                        if (k != 0u) {
                            other = rem(s16(k, 42), frames, 0x089BDDECu);
                            if (stopped) return 0u;
                            frame = rem(s16(k, 40), frames, 0x089BDDFCu);
                            if (stopped) return 0u;
                        }
                    }
                    if ((u16(s0, 26) & 1u) != 0u) {
                        s4 = start + 36u;
                        if (fits(s4)) {   // two levels, blended
                            const std::uint32_t table = u32(level, 32);
                            const std::uint32_t a = u32(table + mult(frame, levels) * 4u);
                            const std::uint32_t b = u32(table + mult(other, levels) * 4u);
                            const std::uint32_t size = (log2_up(h) << 8u) | log2_up(w);
                            const std::uint32_t width = (w + align_less) & ~align_less;
                            st32(start, 0, 0xC2000000u | (((u16(s0, 2) >> 3u) & 1u) << 8u) | 0x10000u | u8(level, 22));
                            st32(start, 4, u16(level, 16) | 0xC3000000u);
                            st32(start, 8, low_word(0xA0u, a));
                            st32(start, 12, 0xA8000000u | (((a >> 24u) & 0xFu) << 16u) | width);
                            st32(start, 16, 0xB8000000u | size);
                            st32(start, 20, low_word(0xA1u, b));
                            st32(start, 24, 0xA9000000u | (((b >> 24u) & 0xFu) << 16u) | width);
                            st32(start, 28, 0xB9000000u | size);
                            st32(start + 32u, 0, 0xCB000000u);
                            s4 = start + 36u;
                        }
                    } else {
                        s4 = start + (3u * levels + 3u) * 4u;
                        if (fits(s4)) {   // every level
                            const std::uint32_t mode = 0xC2000000u | ((levels - 1u) << 16u) |
                                                       (((u16(s0, 2) >> 2u) & 1u) << 8u) | u8(level, 22);
                            const std::uint32_t first = u32(level, 32) + (mult(frame, levels) << 2u);
                            st32(start, 0, mode);
                            st32(start, 4, u16(level, 16) | 0xC3000000u);
                            std::uint32_t at = start + 8u;
                            for (std::uint32_t n = 0; static_cast<std::int32_t>(n) < static_cast<std::int32_t>(levels); ++n) {
                                const std::uint32_t pixels = u32(first + 4u * n);
                                st32(at, 0, ((n + 160u) << 24u) | (pixels & 0x00FFFFFFu));
                                st32(at, 4, ((n + 168u) << 24u) | (((pixels >> 24u) & 0xFu) << 16u) | ((w + align_less) & ~align_less));
                                st32(at, 8, ((n + 184u) << 24u) | (log2_up(h) << 8u) | log2_up(w));
                                at += 12u;
                                if (u8(level, 40) == 1u) {   // each level half the size
                                    w = static_cast<std::uint32_t>(static_cast<std::int32_t>(w + 1u) / 2);
                                    h = static_cast<std::uint32_t>(static_cast<std::int32_t>(h + 1u) / 2);
                                }
                            }
                            st32(at, 0, 0xCB000000u);
                            s4 = at + 4u;
                        }
                    }
                }
                // The CLUT row.
                std::uint32_t clut = find_tagged(*this, u32(s0, 16), 1u);
                if (clut == 0u) clut = u32(s0, 16);
                t0 = s4;
                if (clut != 0u) {
                    const std::uint32_t entries = u16(clut, 36), rows = u16(clut, 38);
                    std::uint32_t row = 0u, other = 0u;
                    {
                        const std::uint32_t k = key();
                        if (k != 0u) {
                            other = rem(s16(k, 46), rows, 0x089BDEB8u);
                            if (stopped) return 0u;
                            row = rem(s16(k, 44), rows, 0x089BDEC8u);
                            if (stopped) return 0u;
                        }
                    }
                    const std::uint32_t format = u16(clut, 16);
                    if ((u16(s0, 26) & 1u) != 0u) {
                        t0 = s4 + 28u;
                        if (fits(t0)) {   // two rows
                            std::uint32_t blocks = u16(clut, 18) >> 4u;
                            if (format == 3u) blocks <<= 1u;
                            const std::uint32_t table = u32(clut, 32);
                            if (other == row + 1u && entries == 1u && static_cast<std::int32_t>(blocks) < 17) {
                                mult(other, entries);
                                const std::uint32_t colours = u32(table + 4u * row);
                                st32(s4, 0, low_word(0xB0u, colours));
                                st32(s4, 4, 0xB1000000u | (((colours >> 24u) & 0xFu) << 16u));
                                st32(s4, 8, (blocks << 1u) | 0xC4000000u);
                                st32(s4, 12, 0u);
                                st32(s4, 16, 0u);
                                st32(s4, 20, 0u);
                            } else {
                                const std::uint32_t a = u32(table + mult(other, entries) * 4u) - (blocks << 5u);
                                const std::uint32_t b = u32(table + mult(row, entries) * 4u);
                                st32(s4, 0, low_word(0xB0u, a));
                                st32(s4, 4, 0xB1000000u | (((a >> 24u) & 0xFu) << 16u));
                                st32(s4, 8, (blocks << 1u) | 0xC4000000u);
                                st32(s4, 12, low_word(0xB0u, b));
                                st32(s4, 16, 0xB1000000u | (((b >> 24u) & 0xFu) << 16u));
                                st32(s4, 20, blocks | 0xC4000000u);
                            }
                            t0 = s4 + 24u;
                            st32(t0, 0, clut_mode(format));
                            t0 += 4u;
                        }
                    } else {
                        t0 = s4 + 16u;
                        if (fits(t0)) {   // one row
                            const std::uint32_t colours = u32(u32(clut, 32) + mult(row, entries) * 4u);
                            st32(s4, 0, low_word(0xB0u, colours));
                            st32(s4, 4, 0xB1000000u | (((colours >> 24u) & 0xFu) << 16u));
                            st32(s4, 8, u8(clut, 26) | 0xC4000000u);
                            st32(s4 + 12u, 0, clut_mode(format));
                            t0 = s4 + 16u;
                        }
                    }
                }
            }
        }
    }

    // The material's switches.
    std::uint32_t switches;
    if ((flags & 2u) != 0u && s0 != 0u && (switches = u16(s0, 26)) != 0u) {
        std::uint32_t t2 = t0;
        if ((switches & 2u) != 0u) {
            t2 = t0 + 4u;
            if (fits(t2)) {
                if ((switches & 1u) == 0u) {
                    st32(t0, 0, 0xC8000000u);
                } else {
                    const std::uint32_t k = key();
                    float alpha = 0.0f;
                    if (k != 0u) alpha = psprecomp::psprecomp_mul_s(f32(k, 36), f32(0x089D2780u));
                    const std::uint32_t whole = ctx.fpu_float_to_word_ct<1u>(alpha);
                    std::uint32_t ref;
                    if (static_cast<std::int32_t>(whole) >= 128) ref = 127u;
                    else if (static_cast<std::int32_t>(whole) < -128) ref = 128u;
                    else ref = whole & 0xFFu;
                    st32(t0, 0, (ref << 16u) | 0xC8000001u);
                }
            }
        }
        std::uint32_t t3 = t2;
        if ((switches & 4u) != 0u) {
            t3 = t2 + 16u;
            if (fits(t3)) {
                const std::uint32_t from = (u16(s0, 2) & 0x20u) != 0u ? s0 + 32u : 0x089D2770u;
                const std::uint32_t r = u32(from, 0), g = u32(from, 4), b = u32(from, 8), a = u32(from, 12);
                st32(t2, 4, (g >> 8u) | 0x4B000000u);
                st32(t2, 12, (a >> 8u) | 0x49000000u);
                st32(t2, 0, (r >> 8u) | 0x4A000000u);
                st32(t2, 8, (b >> 8u) | 0x48000000u);
            }
        }
        std::uint32_t t4 = t3;
        if ((switches & 0x100u) != 0u) {
            t4 = t3 + 12u;
            if (fits(t4)) {
                const std::uint32_t e = 0x089D2748u + (u8(s0, 48) << 2u);
                const std::uint32_t w0 = (s8(e, 0) << 8u) | (s8(e, 2) << 4u) | s8(e, 1) | 0xDF000000u;
                st32(t3, 8, (s8(e, 3) & 0x00FFFFFFu) | 0xE1000000u);
                st32(t3, 0, w0);
                st32(t3, 4, 0xE0FFFFFFu);
            }
        }
        std::uint32_t t5 = t4;
        if ((switches & 0x200u) != 0u) {
            t5 = t4 + 4u;
            if (fits(t5)) st32(t4, 0, (u8(s0, 51) << 8u) | u8(s0, 50) | 0xC9000000u);
        }
        std::uint32_t t6 = t5;
        if ((switches & 0x400u) != 0u) {
            t6 = t5 + 4u;
            if (fits(t6)) st32(t5, 0, (u8(s0, 52) << 8u) | u8(s0, 53) | 0xC6000000u);
        }
        t0 = t6;
        if ((switches & 0x800u) != 0u) {
            t0 = t6 + 4u;
            if (fits(t0)) st32(t6, 0, (u8(s0, 55) << 8u) | u8(s0, 54) | 0xC7000000u);
        }
    }

    if (list_at != 0u) {
        if (end < t0) return 0u;
        st32(list_at, 0, t0);
    }
    if (room_at != 0u) st32(room_at, 0, end - t0);
    return t0 - start;
}

}  // namespace d012::draw
