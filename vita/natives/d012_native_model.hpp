// The model module (0x089B0000-0x089BFFFF) by hand, test 279 on. Batch 1, the animation path the map's
// profile shows (0x089B296C > 0x089B263C > 0x089B1994): 0x089B263C here.
//
// 0x089B263C(object a0, flags a1, time f12): an object's animation for the frame. With bit 0x400 of
// object[2], first each attachment's (object[38] of them, 16-byte entries at object[24], the attachment at
// +4) through 0x089BD534(attachment, flags & 3, time). Then its motions: object[40] of them, 48-byte records
// at object[28], the weight at +32, object[42] the chosen one (clamped to the count when negative or past
// it), object[44] the fade time left. When the chosen motion's weight is at least the constant at
// 0x089D21B4 (1.0): 0x089B1994(object, the chosen record, flags | 0x1000, 0, time, 1.0), then, as a tail
// call, 0x089B1994(object, record[count], flags & ~0x1000, 1, time, 0). Otherwise (a blend): unless the fade
// is negative, the fade goes down by |time| (to 0 at least), each weight moves toward 1.0 (the chosen) or 0
// (the others) by (fade left / fade) of the way, or all the way when the fade was 0; then each motion
// through 0x089B1994 with its weight over the running sum (the weight itself while the sum is 0), flags with
// 0x1000 for the chosen one only, and last, as a tail call, record[count] with 1.0 - the sum.
// Everything as the generated code does it: the fields read again where it reads them again (after each
// call), the stack frame and the callee-saved registers as it keeps them for its callees, v0 as it leaves it.
#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

#include "psprecomp/corpus_abi.hpp"

namespace d012 {
extern std::atomic<bool> g_natives_on;
// (weak, off: the difftest and the tests link no port; d012_camera.cpp holds the real one)
[[gnu::weak]] std::atomic<bool> g_model_anim_on{false};
[[gnu::weak]] std::atomic<bool> g_model_draw_on{false};
}

namespace d012::model {

struct Mem {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load8(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::int32_t s16(std::uint32_t b, std::int32_t o) const { return static_cast<std::int16_t>(u16(b, o)); }
    void w16(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store16(psprecomp::aot_host(ram, b), o, static_cast<std::uint16_t>(v)); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load16(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load32(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_loadf(psprecomp::aot_host(ram, b), o); }
    void w32(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store32(psprecomp::aot_host(ram, b), o, v); }
    void wf(std::uint32_t b, std::int32_t o, float v) const { psprecomp::aot_at_storef(psprecomp::aot_host(ram, b), o, v); }
};

constexpr std::uint32_t kAnimate = 0x089B1994u, kAttachment = 0x089BD534u, kConstants = 0x089D0000u,
                        kAttachmentValue = 0x089BD344u;
constexpr std::int32_t kOne = 8628;   // 0x089D21B4: 1.0

}  // namespace d012::model

namespace d012 {

inline bool native_089B263C(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 48u;
    const std::uint32_t object = ctx.gpr[4];
    std::uint32_t flags = ctx.gpr[5];
    const float time = ctx.fpr[12];
    // The caller's callee-saved registers, kept in the frame as the generated code keeps them.
    const std::uint32_t saved_s0 = ctx.gpr[16], saved_s1 = ctx.gpr[17], saved_s2 = ctx.gpr[18], saved_s3 = ctx.gpr[19],
                        saved_s4 = ctx.gpr[20];
    const float saved_f20 = ctx.fpr[20], saved_f21 = ctx.fpr[21];
    m.w32(frame, 8, saved_s2);
    m.w32(frame, 4, saved_s1);
    m.wf(frame, 36, saved_f21);
    m.w32(frame, 20, ra);
    m.w32(frame, 16, saved_s4);
    m.w32(frame, 12, saved_s3);
    m.w32(frame, 0, saved_s0);
    m.wf(frame, 32, saved_f20);
    const auto restore = [&] {
        ctx.gpr[16] = saved_s0, ctx.gpr[17] = saved_s1, ctx.gpr[18] = saved_s2, ctx.gpr[19] = saved_s3;
        ctx.gpr[20] = saved_s4;
        ctx.fpr[20] = saved_f20, ctx.fpr[21] = saved_f21;
        ctx.gpr[29] = sp;
        ctx.gpr[31] = ra;
    };
    if (object == 0u) {   // (v0 as it was)
        restore();
        ctx.pc = ra;
        return true;
    }
    // The registers the generated code holds for its callees: s1 the object, s2 the flags, f21 the time.
    ctx.gpr[17] = object, ctx.gpr[18] = flags, ctx.fpr[21] = time, ctx.gpr[29] = frame;
    const auto call = [&](std::uint32_t target, std::uint32_t back) {
        ctx.gpr[29] = frame;
        ctx.gpr[31] = back;
        ctx.pc = target;
        return rt.invoke_chained_call(ctx, &memory) && ctx.pc == back;
    };
    const auto tail = [&](std::uint32_t record, std::uint32_t tail_flags, float weight) {
        restore();
        ctx.gpr[4] = object, ctx.gpr[5] = record, ctx.gpr[6] = tail_flags & ~0x1000u, ctx.gpr[7] = 1u;
        ctx.fpr[12] = time, ctx.fpr[13] = weight;
        ctx.pc = kAnimate;
        (void)rt.invoke_chained_call(ctx, &memory);   // (it returns to the caller)
        return true;
    };

    // The attachments (bit 0x400).
    if ((m.u16(object, 2) & 0x400u) != 0u && static_cast<std::int32_t>(m.u16(object, 38)) > 0) {
        const std::uint32_t attachment_flags = flags & 3u;
        ctx.gpr[19] = attachment_flags;
        std::uint32_t list = m.u32(object, 24);
        for (std::uint32_t i = 0;;) {
            ctx.gpr[4] = m.u32(list + (i << 4u), 4);
            ctx.gpr[5] = attachment_flags;
            ctx.fpr[12] = time;
            ++i;
            ctx.gpr[16] = i;
            if (!call(kAttachment, 0x089B2774u)) return true;
            if (!(static_cast<std::int32_t>(i) < static_cast<std::int32_t>(m.u16(object, 38)))) break;
            list = m.u32(object, 24);
        }
    }
    std::uint32_t count = m.u16(object, 40);
    if (count == 0u) {
        restore();
        ctx.gpr[2] = 0u;
        ctx.pc = ra;
        return true;
    }
    std::uint32_t chosen_raw = m.u16(object, 42);
    std::uint32_t chosen = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(chosen_raw)));
    if (static_cast<std::int32_t>(chosen) < 0 || static_cast<std::int32_t>(count) < static_cast<std::int32_t>(chosen))
        chosen = count;
    const std::uint32_t records = m.u32(object, 28);
    const std::uint32_t chosen_record = records + chosen * 48u;
    ctx.gpr[20] = kConstants;
    const float one = m.f32(kConstants, kOne);
    if (!(m.f32(chosen_record, 32) < one)) {   // the chosen motion alone, then record[count]
        const std::uint32_t with = flags | 0x1000u;
        ctx.gpr[16] = with;
        ctx.gpr[4] = object, ctx.gpr[5] = chosen_record, ctx.gpr[6] = with, ctx.gpr[7] = 0u;
        ctx.fpr[12] = time, ctx.fpr[13] = one;
        if (!call(kAnimate, 0x089B26F0u)) return true;
        const std::uint32_t n = m.u16(object, 40);
        return tail(m.u32(object, 28) + n * 48u, with, 0.0f);
    }

    // A blend: the fade, then the weights.
    const float fade = m.f32(object, 44);
    ctx.gpr[16] = records;
    if (!(fade < 0.0f)) {
        const float elapsed = time < 0.0f ? -time : time;
        float left = fade - elapsed;
        if (left <= 0.0f) left = 0.0f;
        float rate = 0.0f;
        m.wf(object, 44, left);
        if (!(fade == 0.0f)) rate = left / fade;
        const float toward = m.f32(kConstants, kOne);
        for (std::uint32_t i = 0, at = records; i < count; ++i, at += 48u) {
            const float target = at == chosen_record ? toward : 0.0f;
            const float weight = m.f32(at, 32);
            m.wf(at, 32, target + psprecomp::psprecomp_mul_s(rate, weight - target));
        }
    }
    // Each motion by its share of the running sum; record[count] with the rest.
    float sum = 0.0f;
    std::uint32_t at = records;
    std::uint32_t i = 0;
    ctx.fpr[20] = 0.0f;
    do {
        const float weight = m.f32(at, 32);
        sum = sum + weight;
        const std::uint32_t chosen_now =
            static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(chosen_raw)));
        flags = i == chosen_now ? flags | 0x1000u : flags & ~0x1000u;
        const float share = sum == 0.0f ? weight : weight / sum;
        ++i;
        ctx.gpr[16] = at + 48u, ctx.gpr[18] = flags, ctx.gpr[19] = i, ctx.fpr[20] = sum;
        ctx.gpr[4] = object, ctx.gpr[5] = at, ctx.gpr[6] = flags, ctx.gpr[7] = 0u;
        ctx.fpr[12] = time, ctx.fpr[13] = share;
        if (!call(kAnimate, 0x089B2938u)) return true;
        at += 48u;
        count = m.u16(object, 40);
        if (!(static_cast<std::int32_t>(i) < static_cast<std::int32_t>(count))) break;
        chosen_raw = m.u16(object, 42);
    } while (true);
    return tail(at, flags, m.f32(kConstants, kOne) - sum);
}

// 0x089B296C: 0x089B263C with the flags 0xFFF (j 0x089B263C; li a1, 0xFFF).
inline bool native_089B296C(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    ctx.gpr[5] = 0xFFFu;
    return native_089B263C(rt, ctx, memory);
}

// 0x089BD534(attachment a0, flags a1, time f12): an attachment's animation (an object of bit 0x10 of +2).
// Its clip: (s8)attachment[25], clamped to (u8)attachment[24] when negative or past it, a 48-byte record
// from attachment[20]. Flags & 1: the clip's time steps by speed (+28) x time from +32, against start
// (+20) and end (+24); crossing the end going forward, or the start going back, it stops there (loop mode
// +14 zero) or wraps to the other end. Flags & 2: the frame. With no channel list (+12 zero) the time's
// floor and the next frame and the fraction go to +40/+42, +44/+46 and +36. Otherwise each of the +13
// channels (8-byte entries from +8: kind +0, flags +2, a table of shorts at +4) finds the frame in its
// table (runs: a positive count n with one value, the next run's first value n frames later, between them
// by the fraction; a negative count -n with n values, one a frame; a zero count, the last value), then either
// stores the two frames and the fraction (kinds 3 and 11 with flag 0x80: +40/+42 or +44/+46, and +36; mode 1
// steps them by the fraction) or gives the value (mode 1: between the two by the fraction) to
// 0x089BD344(attachment, kind, value).
inline bool native_089BD534(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 48u;
    const std::uint32_t attachment = ctx.gpr[4], flags = ctx.gpr[5];
    const float time = ctx.fpr[12];
    const std::uint32_t saved_s0 = ctx.gpr[16], saved_s1 = ctx.gpr[17], saved_s2 = ctx.gpr[18], saved_s3 = ctx.gpr[19];
    const float saved_f20 = ctx.fpr[20], saved_f21 = ctx.fpr[21];
    m.w32(frame, 4, saved_s1);
    m.w32(frame, 16, ra);
    m.w32(frame, 12, saved_s3);
    m.w32(frame, 8, saved_s2);
    m.w32(frame, 0, saved_s0);
    m.wf(frame, 36, saved_f21);
    m.wf(frame, 32, saved_f20);
    const auto leave = [&](bool set_v0, std::uint32_t v0) {
        ctx.gpr[16] = saved_s0, ctx.gpr[17] = saved_s1, ctx.gpr[18] = saved_s2, ctx.gpr[19] = saved_s3;
        ctx.fpr[20] = saved_f20, ctx.fpr[21] = saved_f21;
        ctx.gpr[29] = sp;
        ctx.gpr[31] = ra;
        if (set_v0) ctx.gpr[2] = v0;
        ctx.pc = ra;
        return true;
    };
    if (attachment == 0u) return leave(false, 0u);
    if ((m.u16(attachment, 2) & 0x10u) == 0u) return leave(true, 0u);
    ctx.gpr[17] = attachment;
    std::int32_t clip = static_cast<std::int8_t>(m.u8(attachment, 25));
    const std::int32_t clips = static_cast<std::int32_t>(m.u8(attachment, 24));
    if (clip < 0 || clips < clip) clip = clips;
    const std::uint32_t record = m.u32(attachment, 20) + static_cast<std::uint32_t>(clip) * 48u;
    if (record == 0u) return leave(true, flags & 1u);
    ctx.gpr[16] = record;
    if ((flags & 1u) != 0u) {   // the time
        const float speed = m.f32(record, 28), now = m.f32(record, 32), end = m.f32(record, 24);
        const float step = psprecomp::psprecomp_mul_s(speed, time);
        const bool stop = m.u8(record, 14) == 0u;
        const float start = m.f32(record, 20);
        float t = now + step;
        if (end <= t && now <= end && !(now == t)) t = stop ? end : start;
        else if (t <= start && start <= now && !(now == t)) t = stop ? start : end;
        m.wf(record, 32, t);
    }
    if ((flags & 2u) == 0u) return leave(true, 0u);
    const float now = m.f32(record, 32);
    ctx.fpr[20] = now;
    const std::uint32_t listed = m.u16(record, 12);
    if (listed == 0u) {   // no channels: the floor, the next frame and the fraction
        const std::int32_t whole = static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<3u>(now));
        const float fraction = now - static_cast<float>(whole);
        const std::int32_t first = static_cast<std::int16_t>(whole);
        const std::int32_t next = static_cast<std::int16_t>(first + 1);
        m.w16(record, 44, static_cast<std::uint32_t>(first));
        m.wf(record, 36, fraction);
        m.w16(record, 46, static_cast<std::uint32_t>(next));
        m.w16(record, 40, static_cast<std::uint32_t>(first));
        m.w16(record, 42, static_cast<std::uint32_t>(next));
        return leave(true, static_cast<std::uint32_t>(first));
    }
    std::uint32_t channels = m.u8(record, 13);
    ctx.fpr[21] = 0.0f;
    if (channels == 0u) return leave(true, listed);
    ctx.gpr[19] = 1u;
    for (std::uint32_t i = 0;;) {
        const std::uint32_t channel = m.u32(record, 8) + (i << 3u);
        std::uint32_t table = m.u32(channel, 4);
        std::int32_t at;
        float local;
        if (now < 0.0f) {
            at = 0, local = 0.0f;
        } else {
            at = static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<1u>(now)), local = now;
        }
        // The frame in the table: the two values around it and the fraction.
        std::int32_t first, second;
        float fraction;
        std::int32_t run = m.s16(table, 0);
        std::uint32_t values = table + 2u;
        for (;;) {
            if (run == 0) {   // the table's end: its last value
                first = second = m.s16(values, 0);
                fraction = 0.0f;
                break;
            }
            std::int32_t length;
            if (run > 0) {   // n frames from this value to the next run's first
                if (at < run) {
                    first = m.s16(values, 0);
                    second = m.s16(table, 6);
                    fraction = local / static_cast<float>(run);
                    break;
                }
                length = run;
                table += 4u;
            } else {   // n values, one a frame
                length = -run;
                if (at < length) {
                    const std::uint32_t after = static_cast<std::uint32_t>(at) + 1u == static_cast<std::uint32_t>(length)
                                                    ? static_cast<std::uint32_t>(at) + 2u
                                                    : static_cast<std::uint32_t>(at) + 1u;
                    const float whole = static_cast<float>(at);
                    first = m.s16(values + (static_cast<std::uint32_t>(at) << 1u), 0);
                    second = m.s16(values + (after << 1u), 0);
                    fraction = local - whole;
                    break;
                }
                table = values + (static_cast<std::uint32_t>(length) << 1u);
            }
            run = m.s16(table, 0);
            at -= length;
            local = local - static_cast<float>(length);
            values = table + 2u;
        }
        const std::uint32_t channel_flags = m.u16(channel, 2), kind = m.u16(channel, 0);
        const std::uint32_t mode = channel_flags & 0xFu;
        if ((channel_flags & 0x80u) != 0u && (kind == 3u || kind == 11u)) {   // the frames themselves
            std::int32_t out_first = first, out_second = second;
            if (mode == 1u && first != second) {
                float position = psprecomp::psprecomp_mul_s(fraction, static_cast<float>(second - first));
                position = position + static_cast<float>(first);
                const std::int32_t below = static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<3u>(position));
                if (first < second) {
                    const float floor_value = static_cast<float>(below);
                    out_first = below, out_second = below + 1;
                    fraction = position - floor_value;
                } else {
                    out_second = below, out_first = below + 1;
                    const float above = static_cast<float>(out_first);
                    fraction = above - position;
                }
            }
            m.wf(record, 36, fraction);
            m.w16(record, kind == 11u ? 44 : 40, static_cast<std::uint32_t>(out_first));
            m.w16(record, kind == 11u ? 46 : 42, static_cast<std::uint32_t>(out_second));
        } else {   // the value, to 0x089BD344
            float value = static_cast<float>(first);
            if (mode == 1u) value = value + psprecomp::psprecomp_mul_s(fraction, static_cast<float>(second - first));
            ctx.gpr[18] = i;
            ctx.gpr[4] = attachment, ctx.gpr[5] = kind, ctx.fpr[12] = value;
            ctx.gpr[29] = frame;
            ctx.gpr[31] = 0x089BD6B4u;
            ctx.pc = kAttachmentValue;
            if (!(rt.invoke_chained_call(ctx, &memory) && ctx.pc == 0x089BD6B4u)) return true;
            channels = m.u8(record, 13);
        }
        ++i;
        if (!(static_cast<std::int32_t>(i) < static_cast<std::int32_t>(channels))) break;
    }
    return leave(true, 0u);
}

// 0x089BD344(attachment a0, kind a1, value f12): one channel's value into the attachment (a leaf). The
// attachment's clip record as 0x089BD534 picks it; by the kind, through the jump table at 0x089D26A8 (40
// entries; kinds 40 and up return): kind 1, 0x089BCF88(attachment, floor(value)) as a tail call; 3 and 11,
// floor(value) as both frames (+40/+42, +44/+46 of the record, if there is one); 16-19, the value over the
// texture's size rounded up to a power of two (+18 or +20 of the texture at attachment[12]) into +32, +36,
// +40 or +44 of the attachment, bit 0x20 set in its +2; 32 and 34-39, floor(value)'s low byte into +48 and
// +50-55. v0 as it leaves it.
inline bool native_089BD344(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t attachment = ctx.gpr[4], kind = ctx.gpr[5], ra = ctx.gpr[31];
    const float value = ctx.fpr[12];
    std::int32_t clip = static_cast<std::int8_t>(m.u8(attachment, 25));
    const std::int32_t clips = static_cast<std::int32_t>(m.u8(attachment, 24));
    const std::uint32_t texture = m.u32(attachment, 12);
    const std::uint32_t whole = ctx.fpu_float_to_word_ct<3u>(value);
    if (clip < 0 || clips < clip) clip = clips;
    const std::uint32_t record = m.u32(attachment, 20) + static_cast<std::uint32_t>(clip) * 48u;
    if (!(kind < 40u)) {
        ctx.gpr[2] = static_cast<std::uint32_t>(clip) * 48u;
        ctx.pc = ra;
        return true;
    }
    constexpr std::uint32_t kTable = 0x089D26A8u;
    const std::uint32_t entry = kTable + (kind << 2u), target = m.u32(entry, 0);
    std::uint32_t v0 = entry;
    const auto scaled = [&](std::int32_t size_at, std::int32_t into) {
        if (texture == 0u) return;
        const std::uint32_t less = m.u16(texture, size_at) - 1u;
        const std::uint32_t leading = less == 0u ? 32u : static_cast<std::uint32_t>(__builtin_clz(less));
        v0 = 0u - leading;
        const std::uint32_t power = 1u << (v0 & 31u);
        m.w16(attachment, 2, m.u16(attachment, 2) | 0x20u);
        m.wf(attachment, into, value / static_cast<float>(static_cast<std::int32_t>(power)));
    };
    switch (target) {
    case 0x089BD3D4u: break;
    case 0x089BD3DCu:   // tail call 0x089BCF88(attachment, floor(value))
        ctx.gpr[2] = entry, ctx.gpr[3] = kTable;
        ctx.gpr[4] = attachment, ctx.gpr[5] = whole, ctx.gpr[6] = attachment, ctx.gpr[7] = record;
        ctx.gpr[8] = texture, ctx.gpr[9] = kind;
        ctx.fpr[0] = std::bit_cast<float>(whole);
        ctx.pc = 0x089BCF88u;
        (void)rt.invoke_chained_call(ctx, &memory);
        return true;
    case 0x089BD3E4u:
    case 0x089BD3F8u:
        v0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(whole)));
        if (record != 0u) {
            m.w16(record, target == 0x089BD3E4u ? 40 : 44, v0);
            m.w16(record, target == 0x089BD3E4u ? 42 : 46, v0);
        }
        break;
    case 0x089BD40Cu: scaled(18, 32); break;
    case 0x089BD448u: scaled(20, 36); break;
    case 0x089BD484u: scaled(18, 40); break;
    case 0x089BD4C0u: scaled(20, 44); break;
    case 0x089BD4FCu: psprecomp::aot_at_store8(psprecomp::aot_host(m.ram, attachment), 48, static_cast<std::uint8_t>(whole)); break;
    case 0x089BD504u: case 0x089BD50Cu: case 0x089BD514u: case 0x089BD51Cu: case 0x089BD524u: case 0x089BD52Cu: {
        const std::int32_t at = 50 + static_cast<std::int32_t>((target - 0x089BD504u) >> 3u);
        psprecomp::aot_at_store8(psprecomp::aot_host(m.ram, attachment), at, static_cast<std::uint8_t>(whole));
        break;
    }
    default: return false;   // (a table the game changed: the generated code)
    }
    ctx.gpr[2] = v0;
    ctx.pc = ra;
    return true;
}

// 0x089B9150(object a0, a1, state a2, weight f13): called by 0x089B1994 for its channels of the other kind.
// 0x089B86C4(object, a1, a 64-byte block on its own stack) first; when that gives non-zero: with bit 0x100 of
// object[2], 0x089B83AC(state[12] + 256 * object[14], object[13], 0, the block, weight) (object[14] below
// state[32]); otherwise with bit 0x200, 0x089B81B4(state[20] + 16 * object[14], object[13], 0, the block,
// weight) (below state[36]). An object[14] of 0xFFFF passes 0xFFFF itself as the first argument. Null
// object, a1 or state: nothing. a3 and f12 go to 0x089B86C4 as the caller left them; v0 as it leaves it.
inline bool native_089B9150(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 96u;
    const std::uint32_t object = ctx.gpr[4], second = ctx.gpr[5], state = ctx.gpr[6];
    const float weight = ctx.fpr[13];
    const std::uint32_t saved_s0 = ctx.gpr[16], saved_s1 = ctx.gpr[17];
    const float saved_f20 = ctx.fpr[20];
    m.w32(frame, 68, saved_s1);
    m.w32(frame, 64, saved_s0);
    m.wf(frame, 80, saved_f20);
    m.w32(frame, 72, ra);
    const auto leave = [&] {
        ctx.gpr[16] = saved_s0, ctx.gpr[17] = saved_s1, ctx.fpr[20] = saved_f20;
        ctx.gpr[29] = sp, ctx.gpr[31] = ra;
        ctx.pc = ra;
        return true;
    };
    if (object == 0u || second == 0u || state == 0u) return leave();
    ctx.gpr[16] = object, ctx.gpr[17] = state, ctx.fpr[20] = weight;
    ctx.gpr[6] = frame;
    ctx.gpr[29] = frame, ctx.gpr[31] = 0x089B918Cu, ctx.pc = 0x089B86C4u;
    if (!(rt.invoke_chained_call(ctx, &memory) && ctx.pc == 0x089B918Cu)) return true;
    const std::uint32_t got = ctx.gpr[2];
    ctx.gpr[8] = got;
    if (got == 0u) return leave();
    const std::uint32_t bits = m.u16(object, 2);
    ctx.gpr[3] = bits;
    const std::uint32_t which = m.u8(object, 13);
    ctx.gpr[5] = which;
    const bool skin = (bits & 0x100u) != 0u;
    if (!skin && (bits & 0x200u) == 0u) {
        ctx.gpr[2] = 0u;
        return leave();
    }
    const std::uint32_t index = m.u16(object, 14);
    ctx.gpr[7] = index;
    std::uint32_t first;
    if (index == 0xFFFFu) {   // ((index + 1) & ~0xFFFF) set: the index itself
        ctx.gpr[2] = 0x10000u;
        first = index;
    } else {
        const std::uint32_t limit = m.u16(state, skin ? 32 : 36);
        ctx.gpr[2] = index << (skin ? 8u : 4u);   // (the branch's delay slot: set either way)
        if (!(index < limit)) return leave();
        ctx.gpr[3] = m.u32(state, skin ? 12 : 20);
        first = ctx.gpr[3] + ctx.gpr[2];
    }
    ctx.gpr[4] = first;
    if (first == 0u) return leave();
    ctx.fpr[12] = weight;
    ctx.gpr[6] = 0u, ctx.gpr[7] = frame;
    const std::uint32_t back = skin ? 0x089B91E4u : 0x089B9248u;
    ctx.gpr[29] = frame, ctx.gpr[31] = back, ctx.pc = skin ? 0x089B83ACu : 0x089B81B4u;
    if (!(rt.invoke_chained_call(ctx, &memory) && ctx.pc == back)) return true;
    return leave();
}

namespace model {

using psprecomp::psprecomp_mul_s;
inline float flip(float x) { return std::bit_cast<float>(std::bit_cast<std::uint32_t>(x) ^ 0x80000000u); }

// 0x089B7F58: a key time's half float, by integers (the exponent rebased by 112 when the magnitude is not zero).
inline float half_time(std::uint32_t h) {
    std::uint32_t e = (h >> 10u) & 0x1Fu;
    if ((h & 0x7FFFu) != 0u) e += 112u;
    return std::bit_cast<float>(((h & 0x8000u) << 16u) | ((h & 0x3FFu) << 13u) | (e << 23u));
}
inline float half_value(std::uint32_t h) {   // vh2f
    return std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(h)));
}

// 0x089B7DF0(format, time, first key's time, last key's): the time wrapped into the keys by the format's modes
// (above the last: format & 0xF000; below the first: format & 0xF00): held at the end, looped, or bounced.
inline float wrap_time(const psprecomp::AllegrexContext &ctx, std::uint32_t format, float time, float first, float last) {
    float t = time - first;
    float length = last - first;
    const auto whole = [&](float x) {
        return static_cast<float>(static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<1u>(x)));
    };
    if (!(t < 0.0f)) {
        if (!(length <= t)) return t + first;
        const std::uint32_t mode = format & 0xF000u;
        if (mode == 0x2000u) {   // bounce
            length = length + length;
            const float k = whole(t / length);
            t = t - psprecomp_mul_s(length, k);
            const float back = length - t;
            if (back < t) t = back;
        } else if (mode == 0u || mode == 0x3000u || mode == 0x4000u) {
            t = length;
        } else if (mode == 0x1000u) {   // loop
            const float k = whole(t / length);
            t = t - psprecomp_mul_s(length, k);
        }
        return t + first;
    }
    const std::uint32_t mode = format & 0xF00u;
    if (mode == 0x200u) {
        length = length + length;
        const float k = whole(t / length);
        const float rest = t - psprecomp_mul_s(length, k);
        t = length + rest;
        const float back = length - t;
        if (back < t) t = back;
    } else if (mode == 0u || mode == 0x300u || mode == 0x400u) {
        t = 0.0f;
    } else if (mode == 0x100u) {
        const float k = whole(t / length);
        const float rest = t - psprecomp_mul_s(length, k);
        t = length + rest;
    }
    return t + first;
}

// 0x089B7F8C(p0, p1, p2, p3, x): the parameter at which the cubic Bezier through p0..p3 reaches x: up to eight
// halvings of the curve (de Casteljau), then the remaining piece as a quadratic. Constants 0x089D22B0-22D4.
inline float cubic_time(const Mem &m, float p0, float p1, float p2, float p3, float x) {
    const auto C = [&](std::int32_t o) { return m.f32(kConstants, o); };
    float f0, f1, f2, f3, f4, f5, f6, f7, f8;
    std::uint32_t steps = 0;
    f1 = p3 - p0;
    f0 = C(8880);
    f2 = C(8884);
    f5 = psprecomp_mul_s(f1, f0);
    if (f5 < f2) {
        f5 = f2;
        f8 = C(8888);
    } else {
        f8 = flip(f5);
    }
    f7 = C(8892);
    f6 = 0.0f;
    goto check;
next:
    f1 = p3 - p0;
check:
    f2 = f1;
    if (f8 < f1) {
        if (f1 < f5) {
            f1 = p1 - p0;
            goto solve;
        }
    }
    f0 = p2 - p1;
    f1 = C(8896);
    f0 = f0 / f2;
    f1 = f0 - f1;
    f0 = C(8900);
    if (!(f0 < f1)) {
        f1 = C(8904);
    } else {
        f0 = C(8880);
        const bool flat = f1 < f0;
        f1 = C(8904);
        if (flat) goto span;
    }
    f0 = psprecomp_mul_s(p1, f1);
    f1 = psprecomp_mul_s(p2, f1);
    f0 = f0 + p0;
    f0 = f0 + f1;
    f1 = C(8908);
    f0 = f0 + p3;
    f4 = psprecomp_mul_s(f0, f1);
    {
        const bool lower_half = x < f4;
        f1 = p1 + p2;
        if (lower_half) {
            f3 = p1 + p0;
            f0 = C(8912);
            f2 = f7 + f6;
            ++steps;
            f1 = psprecomp_mul_s(f1, f0);
            p1 = psprecomp_mul_s(f3, f0);
            p3 = f4;
            f7 = psprecomp_mul_s(f2, f0);
            f1 = f1 + p1;
            p2 = psprecomp_mul_s(f1, f0);
            if (steps == 8u) goto last;
            goto next;
        }
    }
    f3 = p2 + p3;
    f0 = C(8912);
    f2 = f7 + f6;
    ++steps;
    f1 = psprecomp_mul_s(f1, f0);
    p2 = psprecomp_mul_s(f3, f0);
    p0 = f4;
    f6 = psprecomp_mul_s(f2, f0);
    f1 = f1 + p2;
    p1 = psprecomp_mul_s(f1, f0);
    if (steps != 8u) goto next;
last:
    f2 = p3 - p0;
span:
    f1 = p1 - p0;
solve:
    f0 = C(8904);
    f4 = 0.0f;
    f3 = psprecomp_mul_s(f1, f0);
    f2 = f2 - f3;
    {
        const bool linear = f2 == f4;
        p0 = p0 - x;
        if (linear) {
            if (f3 == f4) {
                f0 = f7 - f6;
                f1 = C(8912);
                f0 = psprecomp_mul_s(f1, f0);
                return f0 + f6;
            }
            f0 = flip(p0);
            f1 = f0 / f3;
            f0 = f7 - f6;
            f0 = psprecomp_mul_s(f1, f0);
            return f0 + f6;
        }
    }
    f0 = C(8916);
    f1 = psprecomp_mul_s(f3, f3);
    f0 = psprecomp_mul_s(f2, f0);
    f0 = psprecomp_mul_s(p0, f0);
    f1 = f1 + f0;
    {
        const bool below = f1 < f4;
        f0 = f3 + f2;
        bool negative_root;
        if (below) {
            f1 = f4;
            negative_root = f0 < f4;
            f1 = std::sqrt(f1);
        } else {
            negative_root = f0 < f4;
            f1 = std::sqrt(f1);
        }
        if (negative_root) {
            f1 = flip(f1);
            f0 = f2 + f2;
            f1 = f1 - f3;
            f1 = f1 / f0;
        } else {
            f1 = f1 - f3;
            f0 = f2 + f2;
            f1 = f1 / f0;
        }
    }
    f0 = f7 - f6;
    f0 = psprecomp_mul_s(f1, f0);
    return f0 + f6;
}

// The VFPU's registers as a local file of the 32 lanes of matrices 0 and 1 (the context's own lane mapping, at
// compile time), and the value evaluations 0x089B86C4 shares with 0x089B1994 (the same instructions there).
struct Lanes {
    std::size_t at[4];
};
constexpr Lanes lanes(std::uint32_t r, std::uint32_t n) {
    Lanes l{};
    for (std::uint32_t i = 0; i < n; ++i) l.at[i] = psprecomp::AllegrexContext::vfpu_vector_lane_index(r, n, i);
    return l;
}
constexpr std::size_t scalar(std::uint32_t r) { return psprecomp::AllegrexContext::vfpu_vector_lane_index(r, 1, 0); }

struct Vfpu {
    psprecomp::AllegrexContext &ctx;
    float v[32];
    std::uint32_t cc;
    bool eaten = false;   // prefixes set and consumed: left as the consuming instruction leaves them

    static constexpr Lanes q0 = lanes(0, 4), q1 = lanes(1, 4), q2 = lanes(2, 4), q3 = lanes(3, 4), q4 = lanes(4, 4),
                           q5 = lanes(5, 4), q6 = lanes(6, 4), q7 = lanes(7, 4), p1 = lanes(1, 2), p36 = lanes(36, 2),
                           p37 = lanes(37, 2), p38 = lanes(38, 2), p39 = lanes(39, 2), p65 = lanes(65, 2);
    static constexpr std::size_t s0 = scalar(0), s1 = scalar(1), s2 = scalar(2), s3 = scalar(3), s32 = scalar(32),
                                 s33 = scalar(33), s34 = scalar(34), s35 = scalar(35), s64 = scalar(64), s66 = scalar(66),
                                 s96 = scalar(96);
    static_assert(q7.at[3] < 32 && p39.at[1] < 32 && p65.at[1] < 32 && s96 < 32 &&
                  psprecomp::AllegrexContext::vfpu_matrix_index(36u, 4u, 3u, 3u) < 32);

    explicit Vfpu(psprecomp::AllegrexContext &c) : ctx(c), cc(c.vfpu_ctrl[3]) {
        for (std::size_t i = 0; i < 32u; ++i) v[i] = ctx.vfpu[i];
    }
    void store() {
        for (std::size_t i = 0; i < 32u; ++i) ctx.vfpu[i] = v[i];
        if (eaten) {
            ctx.vfpu_ctrl[0] = 0xE4u;
            ctx.vfpu_ctrl[1] = 0xE4u;
            ctx.vfpu_ctrl[2] = 0u;
            ctx.vfpu_ctrl[3] = cc;
        }
    }
    static float vocp(float x) {   // 1 - x (the forced -S + ONE)
        const float source = -x;
        return std::isnan(source) ? std::fabs(source) : 1.0f + source;
    }
    void put(const Lanes &q, const float *x) { for (int i = 0; i < 4; ++i) v[q.at[i]] = x[i]; }

    // Type 1: C000 = q4 + (q5 - q4) * S001, S001 the fraction.
    void lerp(const float *a, const float *b, float fraction) {
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i];
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q5.at[i]] - v[q4.at[i]];
        v[s1] = fraction;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
    }
    // Type 2: the Bezier through q4 (key), q6 + q4, q7 + q5, q5 (next), weights through quad 1 and vtfm4 of M_36.
    void bezier(float fraction) {
        for (int i = 0; i < 4; ++i) v[q6.at[i]] = v[q6.at[i]] + v[q4.at[i]];
        for (int i = 0; i < 4; ++i) v[q7.at[i]] = v[q7.at[i]] + v[q5.at[i]];
        v[s33] = fraction;
        v[s1] = vocp(v[s33]);
        {   // vscl by the T prefix's constant (0xFF00: three in every lane)
            float k[4]{};
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x0000FF00u>(k);
            for (int i = 0; i < 4; ++i) v[q6.at[i]] = v[q6.at[i]] * k[i];
            for (int i = 0; i < 4; ++i) v[q7.at[i]] = v[q7.at[i]] * k[i];
        }
        {
            const float x = v[p1.at[0]], y = v[p1.at[1]];
            v[p65.at[0]] = x * x;
            v[p65.at[1]] = y * y;
        }
        {   // vmul quad 1 by itself through the swizzles 0x14 and 0xEE
            float a[4], b[4];
            for (int i = 0; i < 4; ++i) a[i] = b[i] = v[q1.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000014u>(a);
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000000EEu>(b);
            for (int i = 0; i < 4; ++i) v[q1.at[i]] = a[i] * b[i];
        }
        {   // vtfm4 C000 = M_36 x quad 1: each row summed from 0 in column order
            float mx[16], t[4], r[4];
            for (std::uint32_t row = 0; row < 4u; ++row)
                for (std::uint32_t col = 0; col < 4u; ++col)
                    mx[row * 4u + col] = v[psprecomp::AllegrexContext::vfpu_matrix_index(36u, 4u, row, col)];
            for (int i = 0; i < 4; ++i) t[i] = v[q1.at[i]];
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int col = 0; col < 4; ++col) sum += mx[row * 4 + col] * t[col];
                r[row] = sum;
            }
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = r[i];
        }
        eaten = true;
    }
    // Euler angles in C000's first three lanes to a quaternion in C000 (0x089B1994's L_089B22EC): the half
    // angles' cosines and sines (the angles times 1/pi through vcos/vsin's quarter turns), their products in
    // pairs and threes, and C000 = q6 + q7 with lanes of q7 negated by the order (T prefix 0x000500E4 for kind
    // 73, 0x000600E4 for 74).
    void euler(bool order74) {
        static constexpr Lanes t0 = lanes(0, 3), t2 = lanes(2, 3), t3 = lanes(3, 3), t4 = lanes(4, 3), t5 = lanes(5, 3),
                               t6 = lanes(6, 3), t7 = lanes(7, 3), p96 = lanes(96, 2), p97 = lanes(97, 2),
                               p98 = lanes(98, 2), p103 = lanes(103, 2);
        static constexpr std::size_t s67 = scalar(67);
        static_assert(t7.at[2] < 32 && p96.at[1] < 32 && p97.at[1] < 32 && p98.at[1] < 32 && p103.at[1] < 32 && s67 < 32);
        constexpr float kQuarter = 1.57079632679489661923f;
        v[s1] = std::bit_cast<float>(0x3EA2F983u);
        {
            const float k = v[s1];
            for (int i = 0; i < 3; ++i) v[t0.at[i]] = v[t0.at[i]] * k;
        }
        v[s2] = std::cos(v[s0] * kQuarter);
        v[s3] = std::sin(v[s0] * kQuarter);
        v[s34] = std::cos(v[s32] * kQuarter);
        v[s35] = std::sin(v[s32] * kQuarter);
        v[s66] = std::cos(v[s64] * kQuarter);
        v[s67] = std::sin(v[s64] * kQuarter);
        const auto pair_product = [&](const Lanes &d, const Lanes &a, const Lanes &b) {
            const float x = v[a.at[0]] * v[b.at[0]], y = v[a.at[1]] * v[b.at[1]];
            v[d.at[0]] = x, v[d.at[1]] = y;
        };
        const auto rotate_product = [&](const Lanes &d, const Lanes &a) {   // (y z, z x, x y)
            const float x = v[a.at[0]], y = v[a.at[1]], z = v[a.at[2]];
            const float r0 = y * z, r1 = z * x, r2 = x * y;
            v[d.at[0]] = r0, v[d.at[1]] = r1, v[d.at[2]] = r2;
        };
        const auto triple_product = [&](const Lanes &d, const Lanes &a, const Lanes &b) {
            float r[3];
            for (int i = 0; i < 3; ++i) r[i] = v[a.at[i]] * v[b.at[i]];
            for (int i = 0; i < 3; ++i) v[d.at[i]] = r[i];
        };
        pair_product(p39, p96, p97);
        rotate_product(t4, t2);
        rotate_product(t5, t3);
        pair_product(p103, p39, p98);
        triple_product(t6, t4, t3);
        triple_product(t7, t5, t2);
        {
            float a[4], b[4];
            for (int i = 0; i < 4; ++i) a[i] = v[q6.at[i]], b[i] = v[q7.at[i]];
            if (order74) ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000600E4u>(b);
            else ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000500E4u>(b);
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i] + b[i];
        }
        eaten = true;
    }
    // Type 4: the slerp from q4 to q5 by the fraction, into C000 (0x089B1994's L_089B212C).
    void slerp(const float *a, const float *b, float fraction) {
        put(q4, a);
        put(q5, b);
        v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
        v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
        v[s2] = psprecomp::vfpu_saturate_m1_1(v[q4.at[0]] * v[q5.at[0]] + v[q4.at[1]] * v[q5.at[1]] +
                                              v[q4.at[2]] * v[q5.at[2]] + v[q4.at[3]] * v[q5.at[3]]);
        for (int i = 0; i < 4; ++i) {
            const float x = v[q5.at[i]], y = v[q4.at[i]];
            v[q6.at[i]] = x - y;
            v[q7.at[i]] = x + y;
        }
        {   // vcmp lt, quad 2 (S prefix 0x400) against quad 3 (T prefix 0x28010)
            float s[4], t[4];
            for (int i = 0; i < 4; ++i) s[i] = v[q2.at[i]], t[i] = v[q3.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000400u>(s);
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x00028010u>(t);
            const bool r0 = s[0] < t[0], r1 = s[1] < t[1], r2 = s[2] < t[2], r3 = s[3] < t[3];
            const std::uint32_t update = static_cast<std::uint32_t>(r0) | static_cast<std::uint32_t>(r1) << 1u |
                                         static_cast<std::uint32_t>(r2) << 2u | static_cast<std::uint32_t>(r3) << 3u |
                                         static_cast<std::uint32_t>(r0 || r1 || r2 || r3) << 4u |
                                         static_cast<std::uint32_t>(r0 && r1 && r2 && r3) << 5u;
            cc = (cc & ~0x3Fu) | update;
        }
        v[s33] = fraction;               // mtv t2, 33
        v[s66] = v[s2] * v[s2];          // vmul
        if (((cc >> 3u) & 1u) != 0u) {   // vcmov 5, 5 (S prefix: negate all), cc 3
            float s[4];
            for (int i = 0; i < 4; ++i) s[i] = v[q5.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x000F00E4u>(s);
            for (int i = 0; i < 4; ++i) v[q5.at[i]] = s[i];
        }
        {
            const float scale = v[s33];
            for (int i = 0; i < 4; ++i) v[q6.at[i]] *= scale;
            for (int i = 0; i < 4; ++i) v[q7.at[i]] *= scale;
        }
        v[s66] = vocp(v[s66]);
        eaten = true;
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q6.at[i]];
        if (((cc >> 0u) & 1u) == 0u) return;
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] - v[q7.at[i]];
        if (((cc >> 1u) & 1u) != 0u) return;
        v[s34] = std::asin(v[s2]) * 0.63661977236758134308f;   // the slerp itself
        v[s66] = std::fabs(std::sqrt(v[s66]));
        v[s1] = vocp(v[s33]);
        {
            float s[4]{v[s34]};
            ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);
            v[s34] = vocp(s[0]);
        }
        if (((cc >> 2u) & 1u) == 0u) v[s34] = std::asin(v[s66]) * 0.63661977236758134308f;
        {
            const float scale = v[s34];
            v[p1.at[0]] *= scale;
            v[p1.at[1]] *= scale;
        }
        v[s34] = std::sin(v[s34] * 1.57079632679489661923f);
        v[s1] = std::sin(v[s1] * 1.57079632679489661923f);
        v[s33] = std::sin(v[s33] * 1.57079632679489661923f);
        v[s34] = 1.0f / v[s34];
        {
            const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
            const float r0 = v[p36.at[0]] * t0 + v[p36.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
            const float r1 = v[p37.at[0]] * t0 + v[p37.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
            const float r2 = v[p38.at[0]] * t0 + v[p38.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
            const float r3 = v[p39.at[0]] * t0 + v[p39.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
            v[s0] = r0, v[s32] = r1, v[s64] = r2, v[s96] = r3;
        }
        {
            const float scale = v[s34];
            for (int i = 0; i < 4; ++i) v[q0.at[i]] *= scale;
        }
    }
};

// Type 3's value of one component: the Bernstein weights of u, the first two and the last two summed in pairs,
// on the key's value and the next one's (a, d) and the two others (b, c), in the generated code's order.
inline float bernstein(float one, float three, float u, float a, float b, float c, float d) {
    const float w = one - u;
    const float u2 = psprecomp_mul_s(u, u);
    const float w2 = psprecomp_mul_s(w, w);
    const float wu2 = psprecomp_mul_s(w, u2);
    const float uw2 = psprecomp_mul_s(u, w2);
    const float w3 = psprecomp_mul_s(w, w2);
    const float b1 = psprecomp_mul_s(uw2, three);
    const float b2 = psprecomp_mul_s(wu2, three);
    const float u3 = psprecomp_mul_s(u, u2);
    const float first = b1 + w3;
    const float last = b2 + u3;
    float sum = psprecomp_mul_s(first, a);
    sum = sum + psprecomp_mul_s(b1, b);
    sum = sum + psprecomp_mul_s(b2, c);
    return sum + psprecomp_mul_s(last, d);
}

}  // namespace model

// 0x089B86C4(channel a0, cursor a1, out a2, time f12): one channel of 0x089B9150's kind into a block of 16-byte
// groups (four components a group) at out. The channel: keys at +4, the format at +8 (type & 15, 0x80 half
// floats, the wrap modes & 0xFF00), the key count at +10, the components at +12. Each key: its time, then per
// component one word (three for type 2, five for type 3), half words for half keys. The keys around the time
// by the cursor (forwards or backwards from it, as 0x089B1994's search), the time wrapped by the format first
// (0x089B7DF0); the cursor stored; then per group the fraction from the unwrapped time and, by the format's type
// (read again for each group): 0 the key's values, 1 lerp, 2 Bezier, 4 slerp (0x089B1994's), others per
// component the cubic in time (0x089B7F8C) and its Bernstein weights. v0: the components' count (0 on a null
// argument or none); hi:lo as its madd leaves them; the VFPU registers as its instructions leave them.
inline bool native_089B86C4(psprecomp::CorpusRuntime &, psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    if (!ctx.vfpu_prefixes_default()) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t channel = ctx.gpr[4], cursor = ctx.gpr[5], ra = ctx.gpr[31];
    std::uint32_t out = ctx.gpr[6];
    const float time = ctx.fpr[12];
    const auto finish = [&](std::uint32_t v0) {
        ctx.gpr[2] = v0;
        ctx.pc = ra;
        return true;
    };
    if (channel == 0u || cursor == 0u || out == 0u) return finish(0u);
    const std::uint32_t format = m.u16(channel, 8);
    const std::uint32_t type = format & 0xFu;
    const std::uint32_t words = type == 2u ? 3u : type == 3u ? 5u : 1u;
    const bool half = (format & 0x80u) != 0u;
    const std::uint32_t count = m.u16(channel, 10);
    const std::uint32_t step = words << (half ? 3u : 4u);   // a group's four components
    std::uint32_t key, next;
    float lower, upper;
    if (count < 2u) {
        key = next = m.u32(channel, 4);
        lower = upper = 0.0f;
    } else {
        std::uint32_t stride = (m.u8(channel, 12) * words << 2u) + 4u;
        if (half) stride = static_cast<std::uint32_t>(static_cast<std::int32_t>(stride) >> 1);
        const std::uint32_t keys = m.u32(channel, 4);
        {   // mtlo keys; madd stride, count - 1
            const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(stride)) *
                                         static_cast<std::int64_t>(static_cast<std::int32_t>(count - 1u));
            const std::uint64_t sum = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | keys) + static_cast<std::uint64_t>(product);
            ctx.lo = static_cast<std::uint32_t>(sum);
            ctx.hi = static_cast<std::uint32_t>(sum >> 32u);
        }
        const std::uint32_t last = ctx.lo;
        const auto key_time = [&](std::uint32_t at) { return half ? half_time(m.u16(at, 0)) : m.f32(at, 0); };
        std::uint32_t k = keys + m.u16(cursor, 0);
        float t = time;
        if ((format & 0xFF00u) != 0u) t = wrap_time(ctx, format, time, key_time(keys), key_time(last));
        if (k < last) k += stride;
        float candidate = key_time(k);
        if (candidate <= t) {   // forwards
            upper = lower = candidate;
            for (;;) {
                if (!(k < last)) { stride = 0u; break; }
                const float later = key_time(k + stride);
                upper = later;
                if (t < later) break;
                lower = later;
                k += stride;
            }
        } else {   // backwards
            upper = candidate;
            lower = candidate;
            for (;;) {
                if (!(keys < k)) { stride = 0u; break; }
                k -= stride;
                lower = key_time(k);
                if (lower <= t) break;
                upper = lower;
            }
        }
        m.w16(cursor, 0, k - keys);
        key = k;
        next = (t == lower ? 0u : stride) + k;
    }
    std::uint32_t n = m.u8(channel, 12);
    if (n == 0u) return finish(0u);
    Vfpu f{ctx};
    const float three = m.f32(kConstants, 8928);
    const float one_once = m.f32(kConstants, 8924);
    for (std::uint32_t i = 0;;) {
        const float fraction = key == next ? 0.0f : (time - lower) / (upper - lower);
        const std::uint32_t kind = m.u16(channel, 8) & 0xFu;
        const auto values = [&](std::uint32_t at, float *x) {
            if (half) {
                for (int c = 0; c < 4; ++c) x[c] = half_value(m.u16(at, 2 + 2 * c));
            } else {
                for (int c = 0; c < 4; ++c) x[c] = m.f32(at, 4 + 4 * c);
            }
        };
        if (kind == 0u) {
            float a[4];
            values(key, a);
            f.put(Vfpu::q0, a);
        } else if (kind == 1u) {
            float a[4], b[4];
            values(key, a);
            values(next, b);
            f.lerp(a, b, fraction);
        } else if (kind == 2u) {
            for (int c = 0; c < 4; ++c) {
                if (half) {
                    f.v[Vfpu::q4.at[c]] = half_value(m.u16(key, 2 + 6 * c));
                    f.v[Vfpu::q5.at[c]] = half_value(m.u16(next, 2 + 6 * c));
                    f.v[Vfpu::q6.at[c]] = half_value(m.u16(key, 6 + 6 * c));
                    f.v[Vfpu::q7.at[c]] = half_value(m.u16(next, 4 + 6 * c));
                } else {
                    f.v[Vfpu::q4.at[c]] = m.f32(key, 4 + 12 * c);
                    f.v[Vfpu::q5.at[c]] = m.f32(next, 4 + 12 * c);
                    f.v[Vfpu::q6.at[c]] = m.f32(key, 12 + 12 * c);
                    f.v[Vfpu::q7.at[c]] = m.f32(next, 8 + 12 * c);
                }
            }
            f.bezier(fraction);
        } else if (kind == 4u) {
            float a[4], b[4];
            values(key, a);
            values(next, b);
            f.slerp(a, b, fraction);
        } else {   // the cubic in time, per component (five words each)
            float r[4];
            for (std::uint32_t c = 0; c < 4u; ++c) {
                if (half) {
                    const std::uint32_t a = key + 10u * c, b = next + 10u * c;
                    const float p1 = half_time(m.u16(a, 8)) + lower;
                    const float p2 = half_time(m.u16(b, 4)) + upper;
                    const float u = cubic_time(m, lower, p1, p2, upper, time);
                    r[c] = bernstein(m.f32(kConstants, 8924), three, u, half_time(m.u16(a, 2)), half_time(m.u16(a, 10)),
                                     half_time(m.u16(b, 6)), half_time(m.u16(b, 2)));
                } else {
                    const std::uint32_t a = key + 20u * c, b = next + 20u * c;
                    const float p1 = lower + m.f32(a, 16);
                    const float p2 = m.f32(b, 8) + upper;
                    const float u = cubic_time(m, lower, p1, p2, upper, time);
                    r[c] = bernstein(one_once, three, u, m.f32(a, 4), m.f32(a, 20), m.f32(b, 12), m.f32(b, 4));
                }
            }
            f.put(Vfpu::q0, r);
        }
        for (int c = 0; c < 4; ++c) m.wf(out, 4 * c, f.v[Vfpu::q0.at[c]]);
        n = m.u8(channel, 12);
        i += 4u;
        key += step;
        next += step;
        out += 16u;
        if (!(static_cast<std::int32_t>(i) < static_cast<std::int32_t>(n))) break;
    }
    f.store();
    return finish(n);
}

// 0x089B83AC(bone a0, kind a1, a2, values a3, t0, weight f12): one 0x089B9150 value (four floats at a3) into a
// bone, by kind. 72 and up, by the table of five bytes a kind at 0x089D21AC: the target (bone + byte 0) lerped
// toward the value by the weight (73/74: Euler angles made a quaternion first, then as 75; 75: slerped), then
// bone[66] and bone[2] by their clear and set bytes (1-2, 3-4). 66: trunc(value + the constant at 0x089D22D8)
// into bone[36], bit 0x800 into bone[2]. 67: unless bone[26] is t0 already, 0x089B0FE0(bone, 0x089D22F4, t0),
// and if bone[26] is t0 then: bone[2] = 0xFEFF, tail call 0x089BA46C(bone[12], bone[12], a3, t0, weight). 71:
// with no bone[48], 0x089B10D4(bone, 0x089D2650) first; with one: bits 0x40 of bone[2] and 0x10 of bone[66],
// tail call 0x089BA46C(bone[48], bone[48], a3, t0, weight). Others: nothing. v0 as it leaves it.
inline bool native_089B83AC(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    if (!ctx.vfpu_prefixes_default()) return false;
    using namespace model;
    const Mem m{memory.ram_base()};
    const std::uint32_t bone = ctx.gpr[4], kind = ctx.gpr[5], values = ctx.gpr[7], t0 = ctx.gpr[8];
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 32u;
    const float weight = ctx.fpr[12];
    const auto done = [&](std::uint32_t v0) {
        ctx.gpr[2] = v0;
        ctx.pc = ra;
        return true;
    };
    if (bone == 0u) return done(ctx.gpr[2]);
    const std::int32_t k = static_cast<std::int32_t>(kind);
    if (values == 0u) return done(k < 72 ? 1u : 0u);
    // The calls' frame and registers as the generated code has them (s0 bone, s1 values, s2 t0, f20 weight).
    const std::uint32_t saved_s0 = ctx.gpr[16], saved_s1 = ctx.gpr[17], saved_s2 = ctx.gpr[18];
    const float saved_f20 = ctx.fpr[20];
    const auto restore = [&] {
        ctx.gpr[16] = saved_s0, ctx.gpr[17] = saved_s1, ctx.gpr[18] = saved_s2, ctx.fpr[20] = saved_f20;
        ctx.gpr[29] = sp, ctx.gpr[31] = ra;
    };
    const auto call = [&](std::uint32_t target, std::uint32_t a1, std::uint32_t back) {
        m.w32(frame, 8, saved_s2), m.w32(frame, 4, saved_s1), m.w32(frame, 0, saved_s0);
        m.wf(frame, 16, saved_f20), m.w32(frame, 12, ra);
        ctx.gpr[16] = bone, ctx.gpr[17] = values, ctx.gpr[18] = t0, ctx.fpr[20] = weight;
        ctx.gpr[4] = bone, ctx.gpr[5] = a1;
        if (target == 0x089B0FE0u) ctx.gpr[6] = t0;   // (0x089B10D4 gets a2 as the caller left it)
        ctx.gpr[29] = frame, ctx.gpr[31] = back, ctx.pc = target;
        return rt.invoke_chained_call(ctx, &memory) && ctx.pc == back;
    };
    const auto tail = [&](std::uint32_t a0, std::uint32_t v0) {   // 0x089BA46C(a0, a0, values, t0, weight)
        restore();
        ctx.gpr[2] = v0;
        ctx.gpr[4] = a0, ctx.gpr[5] = a0, ctx.gpr[6] = values, ctx.gpr[7] = t0;
        ctx.fpr[12] = weight;
        ctx.pc = 0x089BA46Cu;
        (void)rt.invoke_chained_call(ctx, &memory);
        return true;
    };
    if (k < 72) {
        if (k == 67) {
            if (t0 != m.u16(bone, 26)) {
                if (!call(0x089B0FE0u, 0x089D22F4u, 0x089B861Cu)) return true;
                const std::uint32_t now = m.u16(bone, 26);
                if (t0 != now) {
                    restore();
                    return done(now);
                }
            }
            const std::uint32_t parent = m.u32(bone, 12);
            m.w16(bone, 2, 0xFEFFu);
            return tail(parent, 0xFFFFFEFFu);
        }
        if (k < 68) {
            if (k != 66) return done(66u);
            const float sum = m.f32(values, 0) + m.f32(kConstants, 8920);
            m.w16(bone, 2, m.u16(bone, 2) | 0x800u);
            m.w32(bone, 36, ctx.fpu_float_to_word_ct<1u>(sum));
            return done(kConstants);
        }
        if (k != 71) return done(79u);
        std::uint32_t attached = m.u32(bone, 48);
        if (attached == 0u) {
            if (!call(0x089B10D4u, 0x089D2650u, 0x089B86B0u)) return true;
            attached = m.u32(bone, 48);
            if (attached == 0u) {
                restore();
                return done(ctx.gpr[2]);
            }
        }
        const std::uint32_t extra = m.u16(bone, 66) | 0x10u;
        const std::uint32_t bits = m.u16(bone, 2) | 0x40u;
        m.w16(bone, 2, bits);
        m.w16(bone, 66, extra);
        return tail(attached, bits);
    }
    const std::uint32_t entry = 0x089D21ACu + kind * 5u;
    const std::uint32_t target = m.u8(entry, 0) + bone;
    Vfpu f{ctx};
    for (int c = 0; c < 4; ++c) f.v[Vfpu::q0.at[c]] = m.f32(values, 4 * c);
    float current[4], value[4];
    if (kind - 73u < 2u) f.euler(kind == 74u);
    for (int c = 0; c < 4; ++c) current[c] = m.f32(target, 4 * c), value[c] = f.v[Vfpu::q0.at[c]];
    if (kind - 73u < 3u) f.slerp(current, value, weight);
    else f.lerp(current, value, weight);
    for (int c = 0; c < 4; ++c) m.wf(target, 4 * c, f.v[Vfpu::q0.at[c]]);
    f.store();
    m.w16(bone, 66, (~m.u8(entry, 1) & m.u16(bone, 66)) | m.u8(entry, 2));
    const std::uint32_t old = m.u16(bone, 2);
    m.w16(bone, 2, (~m.u8(entry, 3) & old) | m.u8(entry, 4));
    return done(old);
}

// 0x089B81B4(object a0, kind a1, a2, values a3, mode t0, weight f12): one 0x089B9150 value into a material
// color by kind. 152: tail call 0x089B15F4(object, a2, values, values). 130-136: the color record by
// 0x089B0C0C(object, kind, 0) (when none: by 0x089B16D0(object, kind) if byte 1 of the kind's two at 0x089D21E0
// is 0, else 0x089B0C0C(object, 130, 0)); the color word at record + byte 0 (four unsigned bytes) moved toward
// the value (mode 1: its lanes first swizzled by the S prefix 0x7015) by the weight, clamped to [0, 1], back to
// bytes. Then kind 130 runs again as 133 (0x089B81B4 itself) and 131 tail calls 0x089BA46C(record + 60, the same,
// values + 16, 1, weight). Null object or values: nothing. The VFPU through the context's own operations, v0 as
// the generated code leaves it.
inline bool native_089B81B4(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_anim_on.load(std::memory_order_relaxed)) return false;
    if (!ctx.vfpu_prefixes_default()) return false;
    using namespace model;
    using C = psprecomp::AllegrexContext;
    const Mem m{memory.ram_base()};
    const std::uint32_t object = ctx.gpr[4], kind = ctx.gpr[5], a2 = ctx.gpr[6], values = ctx.gpr[7], mode = ctx.gpr[8];
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 48u;
    const float weight = ctx.fpr[12];
    const auto done = [&](std::uint32_t v0) {
        ctx.gpr[2] = v0;
        ctx.pc = ra;
        return true;
    };
    if (object == 0u) return done(ctx.gpr[2]);
    if (values == 0u) return done(kind - 130u);
    const std::uint32_t table = 0x089D21E0u + (kind << 1u);   // (s5)
    std::uint32_t saved[6];
    for (int i = 0; i < 6; ++i) saved[i] = ctx.gpr[16 + i];
    const float saved_f20 = ctx.fpr[20];
    const auto restore = [&] {
        for (int i = 0; i < 6; ++i) ctx.gpr[16 + i] = saved[i];
        ctx.fpr[20] = saved_f20;
        ctx.gpr[29] = sp, ctx.gpr[31] = ra;
    };
    const auto tail = [&](std::uint32_t target) {
        restore();
        ctx.fpr[12] = weight;
        ctx.pc = target;
        (void)rt.invoke_chained_call(ctx, &memory);
        return true;
    };
    if (kind - 130u >= 7u) {
        if (kind != 152u) return done(152u);
        ctx.gpr[2] = 152u;
        ctx.gpr[4] = object, ctx.gpr[5] = a2, ctx.gpr[6] = values;
        return tail(0x089B15F4u);
    }
    // Calls: the frame and the s registers as the generated code keeps them.
    for (int i = 0; i < 6; ++i) m.w32(frame, 4 * i, saved[i]);
    m.w32(frame, 24, ra), m.wf(frame, 32, saved_f20);
    ctx.gpr[16] = kind, ctx.gpr[17] = object, ctx.gpr[18] = values, ctx.gpr[19] = mode, ctx.gpr[20] = a2,
    ctx.gpr[21] = table, ctx.fpr[20] = weight;
    const auto call = [&](std::uint32_t target, std::uint32_t back) {
        ctx.gpr[29] = frame, ctx.gpr[31] = back, ctx.pc = target;
        return rt.invoke_chained_call(ctx, &memory) && ctx.pc == back;
    };
    ctx.gpr[4] = object, ctx.gpr[5] = kind, ctx.gpr[6] = 0u;
    if (!call(0x089B0C0Cu, 0x089B8254u)) return true;
    std::uint32_t record = ctx.gpr[2];
    if (record == 0u) {
        if (m.u8(table, 1) == 0u) {
            ctx.gpr[4] = object, ctx.gpr[5] = kind;
            if (!call(0x089B16D0u, 0x089B83A4u)) return true;
        } else {
            ctx.gpr[4] = object, ctx.gpr[5] = 130u, ctx.gpr[6] = 0u;
            if (!call(0x089B0C0Cu, 0x089B8388u)) return true;
        }
        record = ctx.gpr[2];
        if (record == 0u) {
            restore();
            return done(0u);
        }
    }
    const std::uint32_t color = m.u8(table, 0) + record;
    {   // lv.s C000 from the values (mode 1: vmov through the S prefix 0x7015)
        float x[4];
        for (int c = 0; c < 4; ++c) x[c] = m.f32(values, 4 * c);
        ctx.write_vfpu_vector_ct<0u, 4u>(x);
        if (mode == 1u) {
            ctx.vfpu_ctrl[0] = 0x00007015u;
            float y[4];
            ctx.read_vfpu_vector_with_source_prefix_ct<0u, 4u, 0u, 0x00007015u>(y);
            ctx.write_vfpu_vector_ct<0u, 4u>(y);
            ctx.eat_vfpu_prefixes();
        }
    }
    ctx.set_vfpu_scalar_bits_ct<5u>(m.u32(color, 0));
    ctx.execute_vfpu_vx2i(4u, 5u, 1u, 0u);   // vuc2i: the four bytes
    {
        float x[4], d[4];
        ctx.read_vfpu_vector_ct<4u, 4u>(x);
        const float scale = std::ldexp(1.0f, -31);
        for (int i = 0; i < 4; ++i) d[i] = static_cast<float>(static_cast<std::int32_t>(std::bit_cast<std::uint32_t>(x[i]))) * scale;
        ctx.write_vfpu_vector_ct<4u, 4u>(d);
        float c0[4];
        ctx.read_vfpu_vector_ct<0u, 4u>(c0);
        ctx.write_vfpu_vector_ct<5u, 4u>(c0);
    }
    ctx.set_vfpu_scalar_bits_ct<1u>(std::bit_cast<std::uint32_t>(weight));
    {
        float a[4], b[4], d[4];
        ctx.read_vfpu_vector_ct<5u, 4u>(a);
        ctx.read_vfpu_vector_ct<4u, 4u>(b);
        for (int i = 0; i < 4; ++i) d[i] = a[i] - b[i];
        ctx.write_vfpu_vector_ct<5u, 4u>(d);
    }
    ctx.execute_vfpu_vscl_ct<5u, 5u, 1u, 4u, 228u, 228u, 0u>();
    {
        float a[4], b[4], d[4];
        ctx.read_vfpu_vector_ct<4u, 4u>(a);
        ctx.read_vfpu_vector_ct<5u, 4u>(b);
        for (int i = 0; i < 4; ++i) d[i] = a[i] + b[i];
        for (int i = 0; i < 4; ++i) d[i] = d[i] <= 0.0f ? 0.0f : (d[i] > 1.0f ? 1.0f : d[i]);   // vsat0
        ctx.write_vfpu_vector_ct<0u, 4u>(d);
        const float k[1]{255.0f};
        ctx.write_vfpu_vector_ct<1u, 1u>(k);
    }
    ctx.execute_vfpu_vscl_ct<0u, 0u, 1u, 4u, 228u, 228u, 0u>();
    {   // vf2iz by 2^23
        float x[4];
        ctx.read_vfpu_vector_ct<0u, 4u>(x);
        const float scale = std::ldexp(1.0f, 23);
        for (int i = 0; i < 4; ++i) {
            std::int32_t r;
            if (std::isnan(x[i])) {
                r = std::numeric_limits<std::int32_t>::max();
            } else {
                const double t = static_cast<double>(x[i] * scale);
                if (t > static_cast<double>(std::numeric_limits<std::int32_t>::max())) r = std::numeric_limits<std::int32_t>::max();
                else if (t <= static_cast<double>(std::numeric_limits<std::int32_t>::min())) r = std::numeric_limits<std::int32_t>::min();
                else r = static_cast<std::int32_t>(std::trunc(t));
            }
            ctx.vfpu[C::vfpu_vector_lane_index(0u, 4u, static_cast<std::uint32_t>(i))] = std::bit_cast<float>(static_cast<std::uint32_t>(r));
        }
        ctx.eat_vfpu_prefixes();
    }
    ctx.execute_vfpu_vi2uc(0u, 0u, 4u);
    m.w32(color, 0, ctx.vfpu_scalar_bits_ct<0u>());
    if (kind == 130u) {   // again as 133
        ctx.fpr[12] = weight;
        ctx.gpr[4] = object, ctx.gpr[5] = 133u, ctx.gpr[6] = a2, ctx.gpr[7] = values, ctx.gpr[8] = mode;
        if (!call(0x089B81B4u, 0x089B8368u)) return true;
        restore();
        return done(ctx.gpr[2]);
    }
    if (kind != 131u) {
        restore();
        return done(131u);
    }
    ctx.gpr[2] = 131u;
    ctx.gpr[4] = record + 60u, ctx.gpr[5] = record + 60u, ctx.gpr[6] = values + 16u, ctx.gpr[7] = 1u;
    return tail(0x089BA46Cu);
}

// 0x089B2974(object a0): the skeleton's bone matrices. The root quaternion (bones + 96) made a rotation by
// dot products of its swizzles; then per bone (256 bytes each, from bones + 256): the parent's matrix (bone +
// 128 of the parent, or the object's +144 / the identity at 0x089D2650 with none), the bone's scale and
// translation, the rotation from the quaternion (software-pipelined: the next bone's quaternion made rows for
// the next round), vmmul into the bone's matrix at +128 of the bone before it, flag 2 scaling the parent's.
// The same VFPU operations as the generated code (the library's own, so the same rounding) on a local copy
// of the registers, which the compiler can keep out of memory: the generated code works on ctx.vfpu, which
// every guest store may alias, so it reloads lanes after each store. v0: the last bone's flags (or as left).
inline bool native_089B2974(psprecomp::CorpusRuntime &, psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_draw_on.load(std::memory_order_relaxed)) return false;
    if (!ctx.vfpu_prefixes_default()) return false;
    const std::uint32_t object = ctx.gpr[4], ra = ctx.gpr[31];
    if (object == 0u) {
        ctx.pc = ra;
        return true;
    }
    std::uint8_t *const ram = memory.ram_base();
    const auto load32 = [&](std::uint32_t at, std::int32_t offset) {
        return psprecomp::aot_at_load32(psprecomp::aot_host(ram, at), offset);
    };
    psprecomp::AllegrexContext v;   // (the VFPU registers only)
    v.vfpu = ctx.vfpu;
    v.vfpu_ctrl = ctx.vfpu_ctrl;
    const auto lvq = [&]<std::uint32_t R>(std::uint32_t at) {
        const float x[4]{std::bit_cast<float>(memory.aot_load32(at + 0u)), std::bit_cast<float>(memory.aot_load32(at + 4u)),
                         std::bit_cast<float>(memory.aot_load32(at + 8u)), std::bit_cast<float>(memory.aot_load32(at + 12u))};
        v.write_vfpu_vector_ct<R, 4u>(x);
    };
    const auto svq = [&]<std::uint32_t R>(std::uint32_t at) {
        float x[4]{};
        v.read_vfpu_vector_ct<R, 4u>(x);
        for (std::uint32_t i = 0; i < 4u; ++i) memory.aot_store32(at + 4u * i, std::bit_cast<std::uint32_t>(x[i]));
    };
    const auto swizzled = [&]<std::uint32_t D, std::uint32_t Prefix>() {   // vpfxs; vmov.q D, C130
        v.vfpu_ctrl[0u] = Prefix;
        float s[4]{};
        v.read_vfpu_vector_with_source_prefix_ct<7u, 4u, 0u, Prefix>(s);
        v.write_vfpu_vector_ct<D, 4u>(s);
        v.eat_vfpu_prefixes();
    };
    const auto mul3 = [&]<std::uint32_t D, std::uint32_t S, std::uint32_t T>() {
        float s[4]{}, t[4]{}, d[4]{};
        v.read_vfpu_vector_ct<S, 3u>(s);
        v.read_vfpu_vector_ct<T, 3u>(t);
        for (std::uint32_t i = 0; i < 3u; ++i) d[i] = s[i] * t[i];
        v.write_vfpu_vector_ct<D, 3u>(d);
    };
    const auto mov3 = [&]<std::uint32_t D, std::uint32_t S>() {
        float s[4]{};
        v.read_vfpu_vector_ct<S, 3u>(s);
        v.write_vfpu_vector_ct<D, 3u>(s);
    };
    const auto twice3 = [&]<std::uint32_t R>() {
        float s[4]{}, t[4]{}, d[4]{};
        v.read_vfpu_vector_ct<R, 3u>(s);
        v.read_vfpu_vector_ct<R, 3u>(t);
        for (std::uint32_t i = 0; i < 3u; ++i) d[i] = s[i] + t[i];
        v.write_vfpu_vector_ct<R, 3u>(d);
    };
    const auto unit_w = [&]<std::uint32_t R>() {   // vidt: (0, 0, 0, 1)
        float x[4]{};
        x[3u] = 1.0f;
        v.write_vfpu_vector_ct<R, 4u>(x);
    };
    const auto ones = [&]<std::uint32_t R, std::uint32_t L>() {
        const float x[4]{1.0f, 1.0f, 1.0f, 1.0f};
        v.write_vfpu_vector_ct<R, L>(x);
    };

    const std::uint32_t bones = load32(object, 12);
    lvq.template operator()<7u>(bones + 96u);
    swizzled.template operator()<4u, 0x000C001Bu>();
    swizzled.template operator()<5u, 0x0009004Eu>();
    swizzled.template operator()<6u, 0x000A00B1u>();
    swizzled.template operator()<8u, 0x000A001Bu>();
    swizzled.template operator()<9u, 0x000C004Eu>();
    swizzled.template operator()<10u, 0x000900B1u>();
    v.execute_vfpu_vdot_ct<0u, 4u, 8u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<32u, 4u, 9u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<64u, 4u, 10u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<1u, 5u, 8u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<33u, 5u, 9u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<65u, 5u, 10u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<2u, 6u, 8u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<34u, 6u, 9u, 4u, 228u, 228u, 0u>();
    v.execute_vfpu_vdot_ct<66u, 6u, 10u, 4u, 228u, 228u, 0u>();
    const std::uint32_t root = (load32(object, 48) & 1u) != 0u ? object + 144u : 0x089D2650u;
    const std::uint32_t count = psprecomp::aot_at_load16(psprecomp::aot_host(ram, object), 32);
    const std::uint32_t last = bones + (count << 8u) - 256u;
    std::uint32_t v0 = bones + (count << 8u);
    std::uint32_t at = bones + 256u;
    for (std::uint32_t i = 0; static_cast<std::int32_t>(count) > 0 && i != count; ++i, at += 256u) {
        const std::int32_t parent_index =
            static_cast<std::int16_t>(psprecomp::aot_at_load16(psprecomp::aot_host(ram, at), -192));
        const std::uint32_t quaternion = last < at ? last : at;
        const std::uint32_t parent = parent_index < 0 ? 0u : bones + (static_cast<std::uint32_t>(parent_index) << 8u);
        const std::uint32_t flags = psprecomp::aot_at_load16(psprecomp::aot_host(ram, at), -190);
        const std::uint32_t bone = at - 256u;
        v0 = flags;
        if (parent == 0u) {
            lvq.template operator()<4u>(root + 0u);
            lvq.template operator()<5u>(root + 16u);
            lvq.template operator()<6u>(root + 32u);
            lvq.template operator()<7u>(root + 48u);
            ones.template operator()<39u, 4u>();
        } else {
            lvq.template operator()<4u>(parent + 128u);
            lvq.template operator()<5u>(parent + 144u);
            lvq.template operator()<6u>(parent + 160u);
            lvq.template operator()<7u>(parent + 176u);
        }
        lvq.template operator()<3u>(bone + 80u);
        lvq.template operator()<12u>(bone + 112u);
        float q0 = psprecomp::aot_at_loadf(psprecomp::aot_host(ram, quaternion), 96);
        float q1 = psprecomp::aot_at_loadf(psprecomp::aot_host(ram, quaternion), 100);
        float q2 = psprecomp::aot_at_loadf(psprecomp::aot_host(ram, quaternion), 104);
        float q3 = psprecomp::aot_at_loadf(psprecomp::aot_host(ram, quaternion), 108);
        if ((flags & 16u) != 0u) {   // the bone's matrix given (bone + 48 points at it)
            const std::uint32_t given = load32(bone, 48);
            lvq.template operator()<0u>(given + 0u);
            lvq.template operator()<1u>(given + 16u);
            lvq.template operator()<2u>(given + 32u);
            lvq.template operator()<3u>(given + 48u);
            ones.template operator()<12u, 4u>();
        }
        mul3.template operator()<14u, 39u, 12u>();
        unit_w.template operator()<15u>();
        if ((flags & 1u) != 0u) {
            mov3.template operator()<15u, 39u>();
            if ((flags & 32u) == 0u) {
                mov3.template operator()<14u, 12u>();
            } else {
                ones.template operator()<14u, 3u>();
                mul3.template operator()<15u, 39u, 12u>();
            }
        }
        mul3.template operator()<3u, 3u, 39u>();
        v.execute_vfpu_vscl_ct<0u, 0u, 14u, 3u, 228u, 228u, 0u>();
        v.execute_vfpu_vscl_ct<1u, 1u, 46u, 3u, 228u, 228u, 0u>();
        v.execute_vfpu_vscl_ct<2u, 2u, 78u, 3u, 228u, 228u, 0u>();
        unit_w.template operator()<35u>();
        v.execute_vfpu_vmmul_ct<40u, 0u, 36u, 4u>();
        {   // the rotation rows from the quaternion (for the next round's vmmul)
            const float half = std::bit_cast<float>(16128u << 16u);
            const float xx = psprecomp::psprecomp_mul_s(q0, q0), yy = psprecomp::psprecomp_mul_s(q1, q1),
                        zz = psprecomp::psprecomp_mul_s(q2, q2), xy = psprecomp::psprecomp_mul_s(q0, q1),
                        yz = psprecomp::psprecomp_mul_s(q1, q2), zx = psprecomp::psprecomp_mul_s(q2, q0),
                        wx = psprecomp::psprecomp_mul_s(q3, q0), wy = psprecomp::psprecomp_mul_s(q3, q1),
                        wz = psprecomp::psprecomp_mul_s(q3, q2);
            q1 = half - yy;
            q2 = half - zz;
            q3 = yz + wx;
            const float f4 = zx + wy;
            const float f5 = xy + wz;
            q0 = q1 - xx;
            q1 = q1 - zz;
            q2 = q2 - xx;
            const float f6 = yz - wx, f7 = zx - wy, f8 = xy - wz;
            v.set_vfpu_scalar_bits_ct<66u>(std::bit_cast<std::uint32_t>(q0));
            v.set_vfpu_scalar_bits_ct<0u>(std::bit_cast<std::uint32_t>(q1));
            v.set_vfpu_scalar_bits_ct<33u>(std::bit_cast<std::uint32_t>(q2));
            v.set_vfpu_scalar_bits_ct<65u>(std::bit_cast<std::uint32_t>(q3));
            v.set_vfpu_scalar_bits_ct<2u>(std::bit_cast<std::uint32_t>(f4));
            v.set_vfpu_scalar_bits_ct<32u>(std::bit_cast<std::uint32_t>(f5));
            {
                float s[4]{};
                v.read_vfpu_vector_with_source_prefix_ct<15u, 4u, 0u>(s);
                v.write_vfpu_vector_with_destination_prefix_ct<43u, 4u>(s);
            }
            v.set_vfpu_scalar_bits_ct<34u>(std::bit_cast<std::uint32_t>(f6));
            v.set_vfpu_scalar_bits_ct<64u>(std::bit_cast<std::uint32_t>(f7));
            svq.template operator()<8u>(bone + 128u);
            v.set_vfpu_scalar_bits_ct<1u>(std::bit_cast<std::uint32_t>(f8));
        }
        twice3.template operator()<0u>();
        svq.template operator()<9u>(bone + 144u);
        twice3.template operator()<1u>();
        twice3.template operator()<2u>();
        svq.template operator()<10u>(bone + 160u);
        svq.template operator()<11u>(bone + 176u);
        if ((flags & 2u) != 0u) {   // the parent's matrix scaled by this bone's scale
            v.execute_vfpu_vscl_ct<4u, 4u, 100u, 3u>();
            v.execute_vfpu_vscl_ct<5u, 5u, 101u, 3u, 228u, 228u, 0u>();
            v.execute_vfpu_vscl_ct<6u, 6u, 102u, 3u, 228u, 228u, 0u>();
            unit_w.template operator()<39u>();
            svq.template operator()<4u>(parent + 128u);
            svq.template operator()<5u>(parent + 144u);
            svq.template operator()<6u>(parent + 160u);
        }
    }
    ctx.vfpu = v.vfpu;
    ctx.vfpu_ctrl = v.vfpu_ctrl;
    ctx.gpr[2] = v0;
    ctx.pc = ra;
    return true;
}

// 0x089B2CCC(object a0, bone a1, ancestor a2): whether a2 is a1 or one of its ancestors: up the parent chain
// (0x089B0F98: bones + index * 256, its s16 at +64; 0 for a null record), 12 bits an index, 0xFFF the root.
// v0 1 or 0. The bones' base (object + 12) read once: nothing in the loop writes memory (the generated code reads
// it, and its saved ra, again each step). A chain that loops without reaching either runs on, as the game's does.
inline bool native_089B2CCC(psprecomp::CorpusRuntime &, psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed) || !g_model_draw_on.load(std::memory_order_relaxed)) return false;
    std::uint8_t *const ram = memory.ram_base();
    const std::uint32_t object = ctx.gpr[4], ancestor = ctx.gpr[6];
    std::uint32_t index = ctx.gpr[5];
    std::uint32_t v0 = 1u;
    if (index != ancestor) {
        const std::uint32_t bones = psprecomp::aot_at_load32(psprecomp::aot_host(ram, object), 12);
        for (;;) {
            const std::uint32_t record = bones + (index << 8u);
            const std::uint32_t parent =
                record == 0u ? 0u
                             : static_cast<std::uint32_t>(static_cast<std::int16_t>(
                                   psprecomp::aot_at_load16(psprecomp::aot_host(ram, record), 64)));
            index = parent & 0xFFFu;
            if (index == 0xFFFu) {
                v0 = 0u;
                break;
            }
            if (index == ancestor) break;
        }
    }
    ctx.gpr[2] = v0;
    ctx.pc = ctx.gpr[31];
    return true;
}

}  // namespace d012
