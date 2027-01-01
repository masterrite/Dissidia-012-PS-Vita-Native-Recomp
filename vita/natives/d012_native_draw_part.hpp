// 0x089B2DE8 by hand: one part of a model (d012_native_draw.hpp).
//
// The context (the 0x089B4480 frame) at c: +0 write pointer, +4 start, +8 end, +12 flags, +16 model, +20 the
// part's record (model+12 + part*256), +24 group, +28 mesh, +32 material table entry, +36 primitive, +40
// texture entry, +44 last primitive, +48 last texture, +52 last render state (-1: none yet), +56 the state
// mask, +60 last part flags, +64 last primitive flags, +68 last mesh flags, +72 forced state, +76 the bones'
// sub-lists (0: not built), +80 draw hook, +84 the world matrix written last, +88 colour scale (-1: none),
// +96 world matrix, +160 bone matrix, +224 a 256-byte buffer for state words that might not fit.
#pragma once

namespace d012::draw {

template <class Mem>
inline std::uint32_t DrawT<Mem>::part(std::uint32_t c, std::uint32_t model, std::uint32_t state, std::uint32_t number) {
    std::uint32_t s0 = state;
    if (u32(own32(c, 20), 36) == 0u) return s0;

    // The words a few model flags put in front.
    std::uint32_t flags = u32(model, 48);
    if ((flags & 0x1000u) != 0u) {
        put_data(c, number | 0x10000u);
        flags = u32(model, 48);
        std::uint32_t w = 0u;
        if ((flags & 0x4000u) != 0u) {
            w = 1u;
            if ((flags & 0x8000u) != 0u) w |= 4u << 8u;
        } else if ((flags & 0x8000u) != 0u) {
            w = 1u << 8u;
        }
        put_data(c, w);
        flags = u32(model, 48);
    }
    if ((flags & 0x4000u) != 0u) {
        put(c, 0u);
        put(c, 0u);
        put(c, 0u);
        if ((u32(model, 48) & 0x8000u) != 0u) {
            put(c, 0u);
            put(c, 0u);
        }
    } else if ((flags & 0x8000u) != 0u) {
        put(c, 0u);
        put(c, 0u);
    }

    std::uint32_t record = own32(c, 20);
    {
        const std::uint32_t own = u32(record, 32);
        s0 = own32(c, 72) | own | own32(c, 60) | s0;
        set_own(c, 60, own);
    }
    if ((s0 & 0x100000u) != 0u) {
        modulate(c + 88u, own32(c, 16) + 76u, record + 44u);
        record = own32(c, 20);
    }
    const std::uint32_t groups = u16(record, 24);
    std::uint32_t group_at = u32(record, 8);
    set_own(c, 76, 0u);
    for (std::uint32_t gi = 0; gi < groups; ++gi, group_at += 4u) {
        const std::uint32_t group = resolve(model, u32(group_at), 34, 16);
        const std::uint32_t meshes = u16(group, 8);
        set_own(c, 24, group);
        std::uint32_t mesh = u32(group, 4);
        set_own(c, 28, mesh);
        if (meshes == 0u) continue;
        const float one = f32(kOne);
        for (std::uint32_t mi = 0; mi < meshes; ++mi) {
            {
                const std::uint32_t own = u32(mesh, 40);
                const std::uint32_t last = own32(c, 68);
                set_own(c, 68, own);
                s0 = own | last | s0;
            }
            const std::uint32_t shown = u32(mesh, 44) & u32(model, 64);
            if ((shown & 0xFFFFu) != 0u && (shown & 0xFFFF0000u) != 0u) {
                const std::uint32_t material = resolve(model, u32(mesh, 32), 36, 20);
                set_own(c, 32, material);
                if (material != 0u) {
                    if ((u32(model, 48) & 0x2000u) != 0u) {
                        put_packed(c, 0xDCu, 1u, (u32(mesh, 48) & 0x100u) != 0u ? 128u : 0u, 128u);
                        mesh = own32(c, 28);
                    }
                    if (u8(mesh, 48) != 0u) put_packed(c, 0xDBu, 6u, u8(mesh, 48), 255u);
                    const std::uint32_t entry = own32(c, 32);
                    const std::uint32_t count = u16(entry, 12);
                    std::uint32_t primitive_at = u32(entry, 8);
                    set_own(c, 36, primitive_at);
                    for (std::uint32_t k = 0; k < count; ++k) {
                        s0 = primitive(c, model, s0, one);
                        if (stopped) return s0;
                        primitive_at = own32(c, 36) + 64u;
                        set_own(c, 36, primitive_at);
                    }
                    mesh = own32(c, 28);
                    if (u8(mesh, 48) != 0u) {
                        put_packed(c, 0xDBu, 6u, 0u, 255u);
                        mesh = own32(c, 28);
                    }
                }
            }
            mesh += 64u;
            set_own(c, 28, mesh);
        }
    }

    // The words a few model flags put behind.
    flags = u32(model, 48);
    bool tail = false;
    if ((flags & 0x8000u) != 0u) {
        put_data(c, 0x30000u);
        put(c, 0u);
        put(c, 0u);
        flags = u32(model, 48);
        if ((flags & 0x4000u) != 0u) {
            put(c, 0u);
            put(c, 0u);
            put(c, 0u);
            flags = u32(model, 48);
        }
        tail = (flags & 0x1000u) != 0u;
    } else if ((flags & 0x4000u) != 0u) {
        put(c, 0u);
        put(c, 0u);
        put(c, 0u);
        flags = u32(model, 48);
        tail = (flags & 0x1000u) != 0u;
    } else {
        tail = (flags & 0x1000u) != 0u;
    }
    if (tail) {
        std::uint32_t w = 0u, first = 0u;
        if ((flags & 0x4000u) != 0u) {
            w = 0xFDu;
            first = 0xFFFFFFFDu;
        }
        if ((flags & 0x8000u) != 0u) w |= ((first - 2u) & 0xFFu) << 8u;
        put_data(c, w);
        put_data(c, number | 0x20000u);
    }
    return s0;
}

// One primitive (the loop at 0x089B2FDC). Returns s0 for the next.
template <class Mem>
inline std::uint32_t DrawT<Mem>::primitive(std::uint32_t c, std::uint32_t model, std::uint32_t s0, float one) {
    const std::uint32_t f = c - 272u;   // 0x089B2DE8's frame
    const std::uint32_t at = own32(c, 36);
    if (own32(c, 44) != at) {
        const std::uint32_t own = u32(at, 32);
        const std::uint32_t last = own32(c, 64);
        set_own(c, 44, at);
        set_own(c, 64, own);
        s0 = own | last | s0;
        const std::uint32_t texture_entry = resolve(model, u32(at, 36), 38, 24);
        const std::uint32_t previous = own32(c, 48);
        set_own(c, 40, texture_entry);
        if (texture_entry != previous) {
            set_own(c, 48, texture_entry);
            s0 |= 0x80000000u;
        }
    }
    const std::uint32_t s3 = own32(c, 56) & s0;

    // The world matrix.
    if ((s3 & 0x10000u) != 0u) {
        const std::uint32_t list = own32(c, 0);
        if (own32(c, 8) < list + 52u) {
            set_own(c, 0, list + 52u);
        } else {
            const std::uint32_t owner = own32(c, 16);
            std::uint32_t m = (u32(owner, 48) & 1u) != 0u ? kIdentity : owner + 144u;
            const std::uint32_t record = own32(c, 20);
            if ((u32(record, 32) & 0x10000u) != 0u) {
                bone(c + 96u, m, record + 128u, owner + 112u);
                m = c + 96u;
            }
            const std::uint32_t p = own32(c, 0);
            set_own(c, 0, p + 52u);
            set_own(c, 84, m);
            std::uint32_t t2, t3, t4;
            if (!bypass::world(View{*this}, p, m, 0x3A000000u, t2, t3, t4)) {
                st32(p, 0, 0x3A000000u);
                matrix_words(p + 4u, m, 0x3Bu, t2, t3, t4);
            }
        }
    }
    // The bone matrices.
    if ((s3 & 0x20000u) != 0u && (u32(own32(c, 20), 32) & 0x20000u) != 0u) bones(c, s3);

    // The state words.
    if ((s3 & 0x7FFCFFFFu) != 0u) {
        std::uint32_t s6 = 0u;
        {
            const std::uint32_t p = own32(c, 0);
            if (own32(c, 8) < p + 256u) {
                set_own(c, 0, c + 224u);
                s6 = static_cast<std::uint32_t>(static_cast<std::int32_t>(p - (c + 224u)) >> 2);
            }
        }
        states(c, model, s3, one);
        if (s6 != 0u) {
            const std::uint32_t p = own32(c, 0);
            const std::uint32_t limit = own32(c, 8);
            const std::uint32_t end = p + (s6 << 2u);
            set_own(c, 0, end);
            if (limit < end) {
                set_own(c, 8, 0u);
            } else {   // 0x08935524: the buffer over to where it belongs
                const std::uint32_t to = (s6 << 2u) + (c + 224u), from = c + 224u;
                for (std::uint32_t k = 0; k != end - to; ++k) st8(to + k, u8(from + k));
            }
        }
    }

    // The texture (0x089BD8CC), when it changed.
    if (static_cast<std::int32_t>(s3) < 0) {
        put_data(c, 0x30000u);
        const std::uint32_t texture_entry = own32(c, 40);
        const std::uint32_t texture_record = texture_entry != 0u ? u32(texture_entry, 4) : 0u;
        const std::uint32_t list = own32(c, 0), limit = own32(c, 8);
        set_own(f, 12, list);
        set_own(f, 16, limit - list);
        const std::uint32_t used = texture(texture_record, limit != 0u ? f + 12u : 0u, f + 16u, 0xFFFFu);
        if (stopped) return s0;
        set_own(c, 0, own32(c, 0) + used);
        if (used == 0u) set_own(c, 8, 0u);
    }

    // The vertices and the draw.
    std::uint32_t pending = 0u;   // the frame's +0
    std::uint32_t mesh = own32(c, 28);
    const std::uint32_t mesh_flags = u32(mesh, 48);
    if ((mesh_flags & 0x3E00u) != 0u) {
        const std::uint32_t table = u32(model, 4);
        if (table != 0u) {
            const std::uint32_t k = (mesh_flags >> 9u) & 0x1Fu;
            const std::uint32_t call = table + 48u * k - 48u;
            const std::uint32_t p = own32(c, 0);
            st32(p, 0, base_word(call));
            st32(p, 4, low_word(0x0Au, call));
            set_own(c, 0, p + 8u);
            pending |= 0x800000u;   // 0x089B2C94
            mesh = own32(c, 28);
        }
    }
    const std::uint32_t draw_list = u32(mesh, 36);
    if (draw_list != 0u) {
        const std::uint32_t p = own32(c, 0), limit = own32(c, 8);
        if (limit < p + 8u) {
            set_own(c, 0, p + 8u);
        } else {
            st32(p, 4, low_word(0x0Au, draw_list));
            st32(p, 0, base_word(draw_list));
            set_own(c, 0, p + 8u);
        }
        const std::uint32_t hook = own32(c, 80);
        if (hook != 0u) {   // game code: through the runtime
            ctx.gpr[4] = own32(c, 0);
            ctx.gpr[5] = limit;
            ctx.gpr[6] = own32(c, 84);
            ctx.gpr[29] = f;
            ctx.gpr[31] = kBack;
            ctx.pc = hook;
            if constexpr (std::is_same_v<Mem, GuestMem>) {
                if (!(rt->invoke_chained_call(ctx, &io.mem) && ctx.pc == kBack)) {
                    stopped = true;
                    return s0;
                }
            } else {   // (a model packet: never made for a model whose hook would run)
                stopped = true;
                return s0;
            }
            set_own(c, 0, ctx.gpr[2]);
        }
    }
    return pending;
}

// The bone matrices (0x089B30A8): BOFS and twelve BONE words each, or sub-lists built once and called.
template <class Mem>
inline void DrawT<Mem>::bones(std::uint32_t c, std::uint32_t) {
    const std::uint32_t record = own32(c, 20);
    const std::uint32_t n = u16(record, 28);
    const std::uint32_t p = own32(c, 0), limit = own32(c, 8);
    const std::uint32_t mesh = own32(c, 28);
    const std::uint32_t whole = 13u * n + 19u;
    if (limit < p + 4u * whole) {
        const std::uint32_t own = (u32(mesh, 40) >> 17u) & 1u;
        std::uint32_t need;
        if (own == 0u) need = whole - 18u;
        else need = (own32(c, 76) == 0u ? whole + 1u - 18u : 0u) + 3u * u16(mesh, 20) + 1u;
        const std::uint32_t end = p + 4u * need;
        if (limit < end) {   // doesn't fit: the pointer moves on, nothing is written
            set_own(c, 76, end);
            set_own(c, 0, end);
            return;
        }
    }
    const bool own = ((u32(mesh, 40) >> 17u) & 1u) != 0u;
    if (!own || own32(c, 76) == 0u) {
        const std::uint32_t owner = own32(c, 16);
        const std::uint32_t scale_at = owner + 112u;
        const std::uint32_t matrices = u32(owner, 12);
        std::uint32_t t1 = p;
        if (own) {   // the sub-lists are built here, behind a JUMP over them
            const std::uint32_t over = t1 + 52u * n + 8u;
            st32(t1, 0, base_word(over));
            st32(t1, 4, low_word(0x08u, over));
            t1 += 8u;
        } else {
            st32(t1, 0, 0xFF000000u);
            t1 += 4u;
        }
        set_own(c, 0, t1);
        set_own(c, 76, t1);
        for (std::uint32_t i = 0, number = 0; i < n; ++i, number += 12u) {
            const std::uint32_t r = own32(c, 20);
            const std::uint32_t from = matrices + (s16(u32(r, 16) + 2u * i) << 8u) + 128u;
            const std::uint32_t local = (i << 6u) + u32(r, 20);
            if (!own) put(c, number | 0x2A000000u);
            bone(c + 160u, from, local, scale_at);
            const std::uint32_t list = own32(c, 0);
            set_own(c, 0, list + 48u);
            std::uint32_t t2, t3, t4;
            if (!bypass::bones(View{*this}, own ? 1u : 0u, list, c + 160u, number, t2, t3, t4))
                matrix_words(list, c + 160u, 0x2Bu, t2, t3, t4);
            if (own) {
                const std::uint32_t q = own32(c, 0);
                st32(q, 0, 0x0B000000u);
                set_own(c, 0, q + 4u);
            }
        }
        if (!own) return;
    }
    // CALL each bone's sub-list.
    std::uint32_t t1 = own32(c, 0);
    const std::uint32_t m = own32(c, 28);
    const std::uint32_t count = u16(m, 20);
    st32(t1, 0, 0xFF000000u);
    t1 += 4u;
    const std::uint32_t index_at = u32(m, 16);
    set_own(c, 0, t1);
    if (count != 0u) {
        const std::uint32_t lists = own32(c, 76);
        for (std::uint32_t k = 0; k < count; ++k) {
            const std::uint32_t at = lists + s16(index_at + 2u * k) * 52u;
            st32(t1, 0, (12u * k) | 0x2A000000u);
            st32(t1, 4, base_word(at));
            st32(t1, 8, low_word(0x0Au, at));
            t1 += 12u;
            set_own(c, 0, t1);
        }
    }
}

// The state words (0x089B3164-0x089B3938), in the order the game writes them.
template <class Mem>
inline void DrawT<Mem>::states(std::uint32_t c, std::uint32_t model, std::uint32_t s3, float one) {
    const std::uint32_t f = c - 272u;
    const std::uint32_t s2 = s3 & 0x7FFCFFFFu;

    // Morph weights.
    if ((s2 & 0x40000u) != 0u) {
        const std::uint32_t record = own32(c, 20);
        if ((u32(record, 32) & 0x40000u) != 0u) {
            std::uint32_t t1 = own32(c, 0);
            const std::uint32_t n = u16(record, 26);
            st32(t1, 0, 0xFF000000u);
            t1 += 4u;
            set_own(c, 0, t1);
            if (n != 0u) {
                const std::uint32_t weights = u32(record, 12);
                for (std::uint32_t k = 0; k < n; ++k) {
                    st32(t1, 0, (0x2C000000u + (k << 24u)) | (u32(weights + 4u * k) >> 8u));
                    t1 += 4u;
                }
                set_own(c, 0, t1);
            } else {   // weights from a position along the targets: 1 - |position - k|, at least 0
                const float position = f32(record, 40);
                for (std::uint32_t k = 0; k < 8u; ++k) {
                    float w = position - static_cast<float>(static_cast<std::int32_t>(k));
                    w = as_float(bits(w) & 0x7FFFFFFFu);
                    w = one - w;
                    const bool below = w < 0.0f;
                    ctx.set_fpu_condition(below);
                    if (below) w = as_float(0u);
                    st32(t1, 0, (0x2C000000u + (k << 24u)) | (bits(w) >> 8u));
                    t1 += 4u;
                    set_own(c, 0, t1);
                }
            }
        }
    }
    // Shading (0x36).
    if ((s2 & 0x80000u) != 0u) {
        const std::uint32_t mesh = own32(c, 28);
        const std::uint32_t owner = own32(c, 16);
        const float scale = f32(owner, 80);
        float x, y;
        if ((u32(mesh, 40) & 0x80000u) != 0u) {
            const std::uint32_t q = u32(mesh, 8);
            x = psprecomp::psprecomp_mul_s(scale, f32(q, 4));
            y = psprecomp::psprecomp_mul_s(scale, f32(q, 0));
        } else {
            x = psprecomp::psprecomp_mul_s(scale, f32(kShadeScale));
            y = x;
        }
        std::uint32_t a = ctx.fpu_float_to_word_ct<1u>(x);
        std::uint32_t b = ctx.fpu_float_to_word_ct<1u>(y);
        a = smax(a, 1u);
        b = smax(b, 1u);
        const std::uint32_t high = static_cast<std::int32_t>(a) < 65 ? a << 8u : 16384u;
        b = smin(b, 64u);
        emit(c, b | high | 0x36000000u);
    }
    // Colours (0x55-0x58, 0x5B).
    if ((s2 & 0x100000u) != 0u) {
        std::uint32_t m = own32(c, 36);
        const std::uint32_t scale = own32(c, 88);
        set_own(f, 4, u32(m, 44));
        set_own(f, 8, u32(m, 48));
        set_own(f, 16, u32(m, 56));
        if (scale != 0xFFFFFFFFu) {
            modulate(f + 4u, f + 4u, c + 88u);
            modulate(f + 8u, f + 8u, c + 88u);
            modulate(f + 16u, f + 16u, c + 88u);
            m = own32(c, 36);
        }
        const std::uint32_t list = own32(c, 0);
        st32(list, 0, low_word(0x56u, own32(f, 4)));
        const std::uint32_t second = own32(f, 8);
        const std::uint32_t fog = u32(m, 60);
        set_own(c, 0, list + 20u);
        st32(list, 4, low_word(0x57u, second));
        const std::uint32_t third = own32(f, 16);
        st32(list, 8, low_word(0x55u, third));
        st32(list, 12, 0x58000000u | (third >> 24u));
        st32(list, 16, 0x5B000000u | (fog >> 8u));
    }
    // Alpha test / colour test (0xDF-0xE1).
    if ((s2 & 0x200000u) != 0u) {
        const std::uint32_t m = own32(c, 36);
        const std::uint32_t a = u8(m, 17), b = u8(m, 18), kind = u8(m, 16);
        const std::uint32_t first = a != 0u ? 0x00FFFFFFu : 0u, second = b != 0u ? 0x00FFFFFFu : 0u;
        const std::uint32_t list = own32(c, 0);
        st32(list, 0, (kind << 8u) | (s8(kTestFunctions + b) << 4u) | s8(kTestFunctions + a) | 0xDF000000u);
        st32(list, 4, first | 0xE0000000u);
        st32(list, 8, second | 0xE1000000u);
        set_own(c, 0, list + 12u);
    }
    if ((s2 & 0x400000u) != 0u) {
        const std::uint32_t m = own32(c, 36);
        const std::uint32_t list = own32(c, 0);
        const std::uint32_t w = 0x5E000000u | ((u16(m, 8) ^ 0x83u) != 0u ? 1u : 0u);
        set_own(c, 0, list + 4u);
        st32(list, 0, w);
    }
    // Material colours (0x4A, 0x4B, 0x48, 0x49), with the texture's offset when it has one.
    if ((s2 & 0x800000u) != 0u) {
        const std::uint32_t m = own32(c, 36);
        std::uint32_t from = own32(c, 16) + 128u;
        if ((u32(m, 32) & 0x800000u) != 0u) {
            const std::uint32_t texture_entry = own32(c, 40);
            const std::uint32_t own = u32(m, 40);
            std::uint32_t t = texture_entry != 0u ? u32(texture_entry, 4) : 0u;   // 0x089B1828
            t = (t != 0u && (u16(t, 2) & 0x20u) != 0u) ? t + 32u : 0u;            // 0x089BCD18
            if (own != 0u) from = uv(f + 32u, own, from);
            if (t != 0u) from = uv(f + 32u, t, from);
        }
        const std::uint32_t list = own32(c, 0);
        st32(list, 0, 0x4A000000u | (u32(from, 0) >> 8u));
        st32(list, 4, 0x4B000000u | (u32(from, 4) >> 8u));
        st32(list, 8, 0x48000000u | (u32(from, 8) >> 8u));
        st32(list, 12, 0x49000000u | (u32(from, 12) >> 8u));
        set_own(c, 0, list + 16u);
    }
    // Shade mode (0xC0).
    if ((s2 & 0x1000000u) != 0u) {
        std::uint32_t mode = u32(kEnvironment);
        bool table;
        if (mode == 0u) {
            const std::uint32_t m = own32(c, 36);
            if ((u32(m, 32) & 0x1000000u) != 0u) mode = u16(m, 10);
        }
        if ((mode & 0xF00u) != 0u) {
            set_own(c, 72, 0x2000000u);
            table = true;
        } else {
            set_own(c, 72, 0u);
            table = mode != 0u;
        }
        std::uint32_t w;
        if (table) w = 1u | (s8(kShadeModes + (mode & 0xFu)) << 8u) | 0xC0000000u;
        else w = 256u | (u16(own32(c, 36), 8) == 134u ? 2u : 0u) | 0xC0000000u;
        emit(c, w);
    }
    // The texture matrix (0x40/0x41).
    if ((s2 & 0x2000000u) != 0u) {
        std::uint32_t mode = u32(kEnvironment);
        std::uint32_t first = 0u, second = 0u, extra = 0u;
        bool go = true;
        if (mode == 0u) {
            const std::uint32_t m = own32(c, 36);
            if ((u32(m, 32) & 0x1000000u) == 0u) {
                go = false;
            } else {
                const std::uint32_t texture_entry = own32(c, 40);
                second = u32(m, 40);
                mode = u16(m, 10);
                extra = u32(m, 12);
                std::uint32_t t = texture_entry != 0u ? u32(texture_entry, 4) : 0u;
                first = (t != 0u && (u16(t, 2) & 0x20u) != 0u) ? t + 32u : 0u;
            }
        } else {
            extra = (mode & 0x4000u) != 0u ? kEnvironmentMatrix : 0u;
        }
        if (go) {
            const std::uint32_t tm = f + 112u, view = f + 48u;
            for (std::uint32_t k = 0; k < 64u; k += 16u) {
                const std::uint32_t w0 = u32(kIdentity + k), w1 = u32(kIdentity + k + 4u), w2 = u32(kIdentity + k + 8u),
                                    w3 = u32(kIdentity + k + 12u);
                st32(tm + k, 0, w0);
                st32(tm + k, 4, w1);
                st32(tm + k, 8, w2);
                st32(tm + k, 12, w3);
            }
            if (first != 0u) scale_xy(tm, tm, first);
            if (second != 0u) scale_xy(tm, tm, second);
            if (extra != 0u) multiply(tm, tm, extra);
            if ((mode & 0xF00u) != 0u) {
                const std::uint32_t record = own32(c, 20), owner = own32(c, 16);
                const std::uint32_t a = ((mode & 0xF00u) ^ 0x100u) == 0u ? kIdentity : owner + 144u;
                const std::uint32_t b = u16(record, 28) != 0u ? kIdentity : record + 128u;
                multiply(view, a, b);
                if ((mode & 0x8000u) != 0u) normalize(view, view);
                multiply(tm, tm, view);
            }
            const std::uint32_t kind = mode & 0xFu;
            if (kind == 0u) scale_xy(tm, tm, own32(c, 16) + 128u);
            else if (kind == 2u && u16(own32(c, 20), 28) == 0u) scale_translate(tm, tm, own32(c, 16) + 112u);
            std::uint32_t t1 = own32(c, 0);
            st32(t1, 0, 0x40000000u);
            t1 += 4u;
            set_own(c, 0, t1);
            for (std::uint32_t row = 0; row < 4u; ++row) {
                const std::uint32_t r = tm + 16u * row;
                const std::uint32_t x = u32(r, 0), y = u32(r, 4), w = u32(r, 12);
                st32(t1, 0, (x >> 8u) | 0x41000000u);
                st32(t1, 4, (y >> 8u) | 0x41000000u);
                st32(t1, 8, (w >> 8u) | 0x41000000u);
                t1 += 12u;
            }
            set_own(c, 0, t1);
        }
    }
    // Render state switches, for the bits that changed (0x17, 0x1F, 0x1E, 0x1D, 0x23, 0xE7, 0x22, 0xE9, 0x9B,
    // 0x51 + 0x38, 0x20).
    if ((s3 & 0x0400FFFFu) != 0u) {
        const std::uint32_t owner = own32(c, 16), m = own32(c, 36), mesh = own32(c, 28);
        const std::uint32_t not_locked = ~u32(owner, 52);
        const std::uint32_t a = u16(m, 20) & not_locked;
        const std::uint32_t b = u32(owner, 56) & ~a;
        const std::uint32_t cc = not_locked & u16(mesh, 22);
        const std::uint32_t d = (((a & u16(m, 22)) | b) & ~cc);
        const std::uint32_t now = (cc & u16(mesh, 24)) | d;
        const std::uint32_t last = own32(c, 52);
        set_own(c, 52, now);
        const std::uint32_t changed = u32(owner, 60) & (last == 0xFFFFFFFFu ? 0xFFFFFFFFu : (now ^ last));
        if (changed != 0u) {
            const auto bit = [&](std::uint32_t k) { return (now >> k) & 1u; };
            if ((changed & 0x1u) != 0u) emit(c, 0x17000000u | bit(0));
            if ((changed & 0x2u) != 0u) emit(c, 0x1F000000u | bit(1));
            if ((changed & 0x4u) != 0u) emit(c, 0x1E000000u | bit(2));
            if ((changed & 0x8u) != 0u) emit(c, 0x1D000000u | bit(3));
            if ((changed & 0x10u) != 0u) emit(c, 0x23000000u | bit(4));
            if ((changed & 0x20u) != 0u) emit(c, 0xE7000000u | (bit(5) ^ 1u));
            if ((changed & 0x40u) != 0u) emit(c, 0x22000000u | bit(6));
            if ((changed & 0x80u) != 0u) emit(c, 0xE9000000u | ((now & 0x80u) != 0u ? 0u : 255u));
            if ((changed & 0x100u) != 0u) emit(c, 0x9B000000u | bit(8));
            if ((changed & 0x200u) != 0u) {
                const std::uint32_t p = own32(c, 0);
                st32(p, 0, 0x51000000u | bit(9));
                st32(p, 4, 0x38000000u | (bit(9) ^ 1u));
                set_own(c, 0, p + 8u);
            }
            if ((changed & 0x4000000u) != 0u) emit(c, 0x20000000u | bit(26));
        }
    }
}

}  // namespace d012::draw
