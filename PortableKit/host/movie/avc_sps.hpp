#pragma once

// The few things of an H.264 sequence parameter set that the PS Vita's
// hardware decoder must be told before it decodes anything: the coded size
// and the number of reference frames. Read from an Annex B access unit (start
// codes, as the PSMF demuxer hands them over). Written from the H.264
// specification (7.3.2.1.1); no other decoder's code was used.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace portablekit::movie {

struct SpsInfo {
    std::uint32_t width{};   // coded size, whole macroblocks (before cropping)
    std::uint32_t height{};
    std::uint32_t crop_left{}, crop_right{}, crop_top{}, crop_bottom{};  // in pixels (4:2:0)
    std::uint32_t ref_frames{};
    std::uint8_t profile{};
    bool full_range{};  // VUI video_full_range_flag, when the VUI says
};

namespace sps_detail {

class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> rbsp) : data_(rbsp) {}

    bool ok() const noexcept { return !overrun_; }

    std::uint32_t bit() {
        if (position_ >= data_.size() * 8u) {
            overrun_ = true;
            return 0u;
        }
        const std::uint32_t value = (data_[position_ / 8u] >> (7u - position_ % 8u)) & 1u;
        ++position_;
        return value;
    }
    std::uint32_t bits(unsigned count) {
        std::uint32_t value = 0u;
        for (unsigned i = 0; i < count; ++i) value = (value << 1u) | bit();
        return value;
    }
    // ue(v): Exp-Golomb, unsigned.
    std::uint32_t ue() {
        unsigned zeros = 0u;
        while (bit() == 0u) {
            if (!ok() || ++zeros > 31u) {
                overrun_ = true;
                return 0u;
            }
        }
        if (zeros == 0u) return 0u;
        return ((1u << zeros) - 1u) + bits(zeros);
    }
    // se(v): Exp-Golomb, signed.
    std::int32_t se() {
        const std::uint32_t k = ue();
        return (k & 1u) ? static_cast<std::int32_t>((k + 1u) / 2u) : -static_cast<std::int32_t>(k / 2u);
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t position_{};
    bool overrun_{};
};

// NAL unit payload with the emulation-prevention bytes (00 00 03) taken out.
inline std::vector<std::uint8_t> unescape(std::span<const std::uint8_t> nal) {
    std::vector<std::uint8_t> out;
    out.reserve(nal.size());
    unsigned zeros = 0u;
    for (const std::uint8_t b : nal) {
        if (zeros >= 2u && b == 3u) {
            zeros = 0u;
            continue;
        }
        zeros = b == 0u ? zeros + 1u : 0u;
        out.push_back(b);
    }
    return out;
}

inline void skip_scaling_list(BitReader &r, unsigned size) {
    std::int32_t last = 8, next = 8;
    for (unsigned j = 0; j < size && r.ok(); ++j) {
        if (next != 0) next = (last + r.se() + 256) % 256;
        last = next == 0 ? last : next;
    }
}

// The SPS payload, after the one-byte NAL header.
inline std::optional<SpsInfo> parse_payload(std::span<const std::uint8_t> payload) {
    const std::vector<std::uint8_t> rbsp = unescape(payload);
    BitReader r(rbsp);
    SpsInfo info;
    info.profile = static_cast<std::uint8_t>(r.bits(8));
    r.bits(8);  // constraint flags and reserved bits
    r.bits(8);  // level_idc
    r.ue();     // seq_parameter_set_id
    std::uint32_t chroma_format = 1u;
    switch (info.profile) {
    case 100: case 110: case 122: case 244: case 44: case 83: case 86: case 118: case 128: case 138: case 139:
    case 134: case 135: {
        chroma_format = r.ue();
        if (chroma_format == 3u) r.bit();  // separate_colour_plane_flag
        r.ue();                            // bit_depth_luma_minus8
        r.ue();                            // bit_depth_chroma_minus8
        r.bit();                           // qpprime_y_zero_transform_bypass_flag
        if (r.bit()) {                     // seq_scaling_matrix_present_flag
            const unsigned lists = chroma_format == 3u ? 12u : 8u;
            for (unsigned i = 0; i < lists && r.ok(); ++i)
                if (r.bit()) skip_scaling_list(r, i < 6u ? 16u : 64u);
        }
        break;
    }
    default: break;
    }
    r.ue();  // log2_max_frame_num_minus4
    const std::uint32_t poc_type = r.ue();
    if (poc_type == 0u) {
        r.ue();  // log2_max_pic_order_cnt_lsb_minus4
    } else if (poc_type == 1u) {
        r.bit();  // delta_pic_order_always_zero_flag
        r.se();   // offset_for_non_ref_pic
        r.se();   // offset_for_top_to_bottom_field
        const std::uint32_t cycle = r.ue();
        for (std::uint32_t i = 0; i < cycle && i < 256u && r.ok(); ++i) r.se();
    }
    info.ref_frames = r.ue();
    r.bit();  // gaps_in_frame_num_value_allowed_flag
    const std::uint32_t width_mbs = r.ue() + 1u;
    const std::uint32_t height_units = r.ue() + 1u;
    const bool frame_mbs_only = r.bit() != 0u;
    if (!frame_mbs_only) r.bit();  // mb_adaptive_frame_field_flag
    r.bit();                       // direct_8x8_inference_flag
    info.width = width_mbs * 16u;
    info.height = (frame_mbs_only ? 1u : 2u) * height_units * 16u;
    if (r.bit()) {  // frame_cropping_flag
        // Crop units for 4:2:0 frames: 2 across, 2 (frames) or 4 (fields) down.
        const std::uint32_t unit_x = chroma_format == 0u || chroma_format == 3u ? 1u : 2u;
        const std::uint32_t unit_y = (chroma_format == 1u ? 2u : 1u) * (frame_mbs_only ? 1u : 2u);
        info.crop_left = r.ue() * unit_x;
        info.crop_right = r.ue() * unit_x;
        info.crop_top = r.ue() * unit_y;
        info.crop_bottom = r.ue() * unit_y;
    }
    if (!r.ok()) return std::nullopt;
    if (r.bit()) {  // vui_parameters_present_flag: only the colour range is wanted
        if (r.bit()) {  // aspect_ratio_info_present_flag
            if (r.bits(8) == 255u) {
                r.bits(16);
                r.bits(16);
            }
        }
        if (r.bit()) r.bit();  // overscan_info_present_flag, overscan_appropriate_flag
        if (r.bit()) {         // video_signal_type_present_flag
            r.bits(3);         // video_format
            const bool full = r.bit() != 0u;
            if (r.ok()) info.full_range = full;
        }
    }
    if (info.width == 0u || info.height == 0u || info.width > 4096u || info.height > 4096u) return std::nullopt;
    return info;
}

} // namespace sps_detail

// Calls `each(type, payload)` for every NAL unit of an Annex B buffer; the
// payload excludes the start code and includes the one-byte NAL header.
template <typename Each> void for_each_nal(std::span<const std::uint8_t> au, Each &&each) {
    const std::size_t n = au.size();
    std::size_t i = 0u;
    const auto start_code_at = [&](std::size_t at) {
        return at + 3u <= n && au[at] == 0u && au[at + 1u] == 0u && au[at + 2u] == 1u;
    };
    while (i < n && !start_code_at(i)) ++i;
    while (i < n) {
        const std::size_t begin = i + 3u;
        std::size_t end = begin;
        while (end < n && !start_code_at(end)) ++end;
        // A four-byte start code leaves a zero byte before the next one.
        std::size_t last = end;
        while (last > begin && au[last - 1u] == 0u && end < n) --last;
        if (begin < last) each(static_cast<std::uint8_t>(au[begin] & 0x1Fu), au.subspan(begin, last - begin));
        i = end;
    }
}

// The first SPS in an access unit, if there is one.
inline std::optional<SpsInfo> find_sps(std::span<const std::uint8_t> au) {
    std::optional<SpsInfo> found;
    for_each_nal(au, [&](std::uint8_t type, std::span<const std::uint8_t> nal) {
        if (!found && type == 7u && nal.size() > 1u) found = sps_detail::parse_payload(nal.subspan(1u));
    });
    return found;
}

} // namespace portablekit::movie
