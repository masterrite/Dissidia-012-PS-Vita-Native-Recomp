#include "psprecomp/log_printf.hpp"
#include "../profile.hpp"
#include "audio/sas_core.hpp"
#include "state/save_state.hpp"

#include <algorithm>
#include <iostream>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#endif

namespace portablekit::audio {
namespace {

// The five SPU ADPCM predictor coefficient pairs, in 1/64ths.
constexpr std::int32_t kPredictorA[5] = {0, 60, 115, 98, 122};
constexpr std::int32_t kPredictorB[5] = {0, 0, -52, -55, -60};

constexpr std::uint32_t kPitchUnity = 0x1000u;
constexpr std::uint32_t kPitchMax = 0x4000u;
constexpr std::int32_t kVolumeUnity = 0x1000;

[[nodiscard]] std::int32_t clamp16(std::int32_t value) noexcept {
    return std::clamp(value, -32768, 32767);
}

struct EnvelopeRate {
    std::int32_t step{};
    std::int32_t period{1};
};

// The SPU rate encoding the SAS inherits: the low two bits pick the step and
// the rest a shift. Below a shift of 11 the envelope moves every sample by a
// larger step; above it, by the smallest step but only every 1<<(shift-11)
// samples. Exponential attack slows fourfold past three quarters of full
// scale; exponential decrease scales the step by the current level.
[[nodiscard]] EnvelopeRate decode_rate(std::uint32_t rate, bool increase, bool exponential,
                                       std::int32_t level) noexcept {
    const std::int32_t shift = static_cast<std::int32_t>((rate >> 2) & 0x1Fu);
    const auto step_index = static_cast<std::int32_t>(rate & 3u);
    EnvelopeRate result{};
    result.step = increase ? (7 - step_index) : (-8 + step_index);
    if (shift > 11)
        result.period = 1 << (shift - 11);
    else
        result.step <<= (11 - shift);
    if (exponential) {
        if (increase && level > 0x6000)
            result.period *= 4;
        else if (!increase)
            result.step = static_cast<std::int32_t>(static_cast<std::int64_t>(result.step) * level / 0x8000);
    }
    if (result.step == 0) result.step = increase ? 1 : -1;
    return result;
}

// The noise generator the SAS inherits from the SPU, as the SPU's public
// documentation describes it: a 16-bit shift register, clocked at a rate the
// voice's 6-bit noise clock picks (the top four bits a shift, the low two a
// step), whose feedback is the parity of bits 15, 12, 11 and 10, inverted.
// The register itself, read as a signed 16-bit value, is the sample.
[[nodiscard]] std::int16_t noise_sample(SasVoice &voice) noexcept {
    const std::int32_t shift = static_cast<std::int32_t>(voice.noise_clock >> 2u);
    const std::int32_t step = 4 + static_cast<std::int32_t>(voice.noise_clock & 3u);
    voice.noise_timer -= step;
    if (voice.noise_timer < 0) {
        const std::uint32_t r = voice.noise_register;
        const std::uint32_t parity = ((r >> 15) ^ (r >> 12) ^ (r >> 11) ^ (r >> 10) ^ 1u) & 1u;
        voice.noise_register = static_cast<std::uint16_t>((r << 1) | parity);
        voice.noise_timer += 0x20000 >> shift;
        if (voice.noise_timer < 0) voice.noise_timer += 0x20000 >> shift;
    }
    return static_cast<std::int16_t>(voice.noise_register);
}

constexpr std::uint32_t kErrorInvalidGrain = 0x80420001u;
constexpr std::uint32_t kErrorInvalidOutputMode = 0x80420003u;
constexpr std::uint32_t kErrorInvalidVoice = 0x80420010u;
constexpr std::uint32_t kErrorInvalidCurve = 0x80420013u;
constexpr std::uint32_t kErrorInvalidRate = 0x80420019u;

// The packed words of __sceSasSetSimpleADSR, read as the explicit envelope's
// rates and curves, so a voice switching from one to the other keeps its
// sound. A 7-bit rate code of 0x7F means no movement at all; otherwise the low
// two bits pick a step and the rest a right shift of it.
std::int64_t simple_rate(std::uint32_t code, int base_shift) noexcept {
    code &= 0x7Fu;
    if (code == 0x7Fu) return 0;
    const std::int64_t rate = (static_cast<std::int64_t>(7u - (code & 3u)) << base_shift) >> (code >> 2u);
    return rate == 0 ? 1 : rate;
}
std::int64_t shifted_rate(std::uint32_t shift) noexcept {
    return shift == 0u ? 0x7FFFFFFF : (static_cast<std::int64_t>(0x80000000u) >> shift);
}

[[nodiscard]] bool envelopes_disabled() {
    static const bool disabled = portablekit::env("SAS_NO_ENV") != nullptr;
    return disabled;
}

[[nodiscard]] bool tracing() {
    static const bool enabled = portablekit::env("TRACE_AUDIO") != nullptr;
    return enabled;
}

// Per-second view of what the SAS is actually doing, so a silent mix can be
// told apart from a mix nobody asked for.
struct RenderTrace {
    std::uint64_t frames{};
    std::uint64_t clipped{};
    std::uint64_t key_ons{};
    std::int32_t peak{};
    std::uint32_t voices{};
};
RenderTrace &trace() {
    static RenderTrace state;
    return state;
}

} // namespace

void SasCore::init(std::uint32_t grain, std::uint32_t max_voices, std::uint32_t output_mode) {
    grain_ = grain != 0u && grain <= 2048u ? grain : 256u;
    max_voices_ = std::clamp(max_voices, 1u, kSasMaxVoices);
    output_mode_ = output_mode;
    voices_ = {};
}

void SasCore::set_voice(std::uint32_t voice, std::uint32_t address, std::uint32_t size, bool looping) {
    if (voice >= kSasMaxVoices) return;
    SasVoice &v = voices_[voice];
    v.address = address;
    v.size = size & ~0xFu;
    v.looping = looping;
    v.pcm = false;
    v.noise = false;
    v.loop_block = 0u;
    v.source_ended = address == 0u || v.size < 16u;
}

void SasCore::set_voice_pcm(std::uint32_t voice, std::uint32_t address, std::uint32_t size, std::int32_t loop) {
    if (voice >= kSasMaxVoices) return;
    SasVoice &v = voices_[voice];
    v.address = address;
    v.size = size;
    v.looping = loop >= 0;
    v.pcm = true;
    v.noise = false;
    v.loop_block = 0u;
    v.source_ended = address == 0u || size < 2u;
}

void SasCore::set_noise(std::uint32_t voice, std::uint32_t clock) {
    if (voice >= kSasMaxVoices) return;
    SasVoice &v = voices_[voice];
    v.noise = true;
    v.pcm = false;
    v.noise_clock = clock & 0x3Fu;
    v.source_ended = false;
}

void SasCore::set_pitch(std::uint32_t voice, std::uint32_t pitch) {
    if (voice >= kSasMaxVoices) return;
    voices_[voice].pitch = std::min(pitch, kPitchMax);
}

void SasCore::set_volume(std::uint32_t voice, std::int32_t left, std::int32_t right) {
    if (voice >= kSasMaxVoices) return;
    voices_[voice].left = std::clamp(left, -kVolumeUnity, kVolumeUnity);
    voices_[voice].right = std::clamp(right, -kVolumeUnity, kVolumeUnity);
}

void SasCore::set_simple_adsr(std::uint32_t voice, std::uint32_t adsr1, std::uint32_t adsr2) {
    if (voice >= kSasMaxVoices) return;
    voices_[voice].adsr1 = adsr1 & 0xFFFFu;
    voices_[voice].adsr2 = adsr2 & 0xFFFFu;
    voices_[voice].have_adsr = true;
    voices_[voice].explicit_envelope = false;
}

void SasCore::make_envelope_explicit(SasVoice &v) {
    if (v.explicit_envelope) return;
    v.explicit_envelope = true;
    if (!v.have_adsr) {
        // Wide open until the game says otherwise: an instant attack and a
        // sustain that holds.
        v.rates = {kEnvelopeHeightMax, 0, 0, kEnvelopeHeightMax};
        v.curves = {static_cast<std::uint8_t>(SasCurve::Direct), static_cast<std::uint8_t>(SasCurve::LinearDecrease),
                    static_cast<std::uint8_t>(SasCurve::LinearDecrease), static_cast<std::uint8_t>(SasCurve::LinearDecrease)};
        v.sustain_level = kEnvelopeHeightMax;
        return;
    }
    const std::uint32_t adsr1 = v.adsr1;
    const std::uint32_t adsr2 = v.adsr2;
    const auto sustain_curve = static_cast<std::uint8_t>((adsr2 >> 14u) & 3u);
    const bool release_exponential = (adsr2 & 0x20u) != 0u;
    const std::uint32_t release_code = adsr2 & 0x1Fu;
    std::int64_t release = 0;
    if (release_code != 31u) {
        if (release_exponential) release = shifted_rate(release_code);
        else release = release_code == 30u ? 0x40000000 : release_code == 29u ? 1 : (0x10000000 >> release_code);
    }
    v.rates = {simple_rate(adsr1 >> 8u, 26), shifted_rate((adsr1 >> 4u) & 0xFu),
               sustain_curve == static_cast<std::uint8_t>(SasCurve::ExponentDecrease) ? simple_rate(adsr2 >> 6u, 24)
                                                                                    : simple_rate(adsr2 >> 6u, 26),
               release};
    v.curves = {static_cast<std::uint8_t>((adsr1 & 0x8000u) != 0u ? SasCurve::LinearBent : SasCurve::LinearIncrease),
                static_cast<std::uint8_t>(SasCurve::ExponentDecrease), sustain_curve,
                static_cast<std::uint8_t>(release_exponential ? SasCurve::ExponentDecrease : SasCurve::LinearDecrease)};
    v.sustain_level = static_cast<std::int64_t>((adsr1 & 0xFu) + 1u) << 26u;
}

std::uint32_t SasCore::set_adsr_rates(std::uint32_t voice, std::uint32_t flag, const std::array<std::int32_t, 4> &rates) {
    if (voice >= kSasMaxVoices) return kErrorInvalidVoice;
    for (std::uint32_t stage = 0; stage < 4u; ++stage)
        if ((flag & (1u << stage)) != 0u && rates[stage] < 0) return kErrorInvalidRate;
    SasVoice &v = voices_[voice];
    make_envelope_explicit(v);
    for (std::uint32_t stage = 0; stage < 4u; ++stage)
        if ((flag & (1u << stage)) != 0u) v.rates[stage] = rates[stage];
    return 0u;
}

std::uint32_t SasCore::set_adsr_curves(std::uint32_t voice, std::uint32_t flag, std::array<std::uint32_t, 4> curves) {
    if (voice >= kSasMaxVoices) return kErrorInvalidVoice;
    // Attack may only rise (an even curve), decay and release only fall (an
    // odd one); sustain may be any of the six. The top bit is ignored.
    for (std::uint32_t stage = 0; stage < 4u; ++stage) {
        curves[stage] &= 0x7FFFFFFFu;
        if ((flag & (1u << stage)) == 0u) continue;
        const std::uint32_t c = curves[stage];
        const bool valid = c <= 5u && (stage == 2u || (stage == 0u ? (c & 1u) == 0u : (c & 1u) == 1u));
        if (!valid) return kErrorInvalidCurve;
    }
    SasVoice &v = voices_[voice];
    make_envelope_explicit(v);
    for (std::uint32_t stage = 0; stage < 4u; ++stage)
        if ((flag & (1u << stage)) != 0u) v.curves[stage] = static_cast<std::uint8_t>(curves[stage]);
    return 0u;
}

std::uint32_t SasCore::set_sustain_level(std::uint32_t voice, std::int32_t level) {
    if (voice >= kSasMaxVoices) return kErrorInvalidVoice;
    SasVoice &v = voices_[voice];
    make_envelope_explicit(v);
    v.sustain_level = level;
    return 0u;
}

std::uint32_t SasCore::set_grain(std::uint32_t grain) {
    if (grain < 0x40u || grain > 0x800u || (grain & 0x1Fu) != 0u) return kErrorInvalidGrain;
    grain_ = grain;
    return 0u;
}

std::uint32_t SasCore::set_output_mode(std::uint32_t mode) {
    if (mode > 1u) return kErrorInvalidOutputMode;
    output_mode_ = mode;
    return 0u;
}

std::uint32_t SasCore::pause_flag() const noexcept {
    std::uint32_t flags = 0u;
    for (std::uint32_t voice = 0; voice < max_voices_; ++voice)
        if (voices_[voice].paused) flags |= 1u << voice;
    return flags;
}

void SasCore::set_pause(std::uint32_t mask, bool paused) {
    for (std::uint32_t voice = 0; voice < kSasMaxVoices; ++voice)
        if ((mask & (1u << voice)) != 0u) voices_[voice].paused = paused;
}

void SasCore::key_on(std::uint32_t voice) {
    if (voice >= kSasMaxVoices) return;
    SasVoice &v = voices_[voice];
    v.block = 0u;
    v.loop_block = 0u;
    v.index = 28;
    v.phase = 0u;
    v.history1 = 0;
    v.history2 = 0;
    v.previous = 0;
    v.current = 0;
    v.source_ended = !v.noise && (v.address == 0u || v.size < (v.pcm ? 2u : 16u));
    v.noise_timer = 0;
    v.primed = false;
    v.paused = false;
    v.playing = !v.source_ended;
    v.envelope_counter = 0;
    if (tracing()) ++trace().key_ons;
    if (v.explicit_envelope && !envelopes_disabled()) {
        v.stage = EnvelopeStage::Attack;
        v.height = 0;
        v.envelope = 0;
    } else if (v.have_adsr && !envelopes_disabled()) {
        v.stage = EnvelopeStage::Attack;
        v.envelope = 0;
    } else {
        v.stage = EnvelopeStage::Sustain;
        v.envelope = kEnvelopeMax;
    }
}

void SasCore::key_off(std::uint32_t voice) {
    if (voice >= kSasMaxVoices) return;
    SasVoice &v = voices_[voice];
    if (!v.playing) return;
    if ((v.have_adsr || v.explicit_envelope) && !envelopes_disabled()) {
        v.stage = EnvelopeStage::Release;
        v.envelope_counter = 0;
    } else {
        v.playing = false;
        v.stage = EnvelopeStage::Off;
        v.envelope = 0;
    }
}

std::uint32_t SasCore::end_flag() const noexcept {
    std::uint32_t flags = 0u;
    for (std::uint32_t voice = 0; voice < kSasMaxVoices; ++voice)
        if (!voices_[voice].playing) flags |= 1u << voice;
    return flags;
}

std::uint32_t SasCore::pause_flags() const noexcept {
    std::uint32_t flags = 0u;
    for (std::uint32_t voice = 0; voice < kSasMaxVoices; ++voice)
        if (voices_[voice].paused) flags |= 1u << voice;
    return flags;
}

std::int32_t SasCore::envelope_height(std::uint32_t voice) const noexcept {
    if (voice >= kSasMaxVoices) return 0;
    if (voices_[voice].explicit_envelope) return static_cast<std::int32_t>(voices_[voice].height);
    return voices_[voice].envelope << 15;
}

void SasCore::decode_block(const psprecomp::GuestMemory &memory, SasVoice &voice) {
    if (voice.block + 16u > voice.size) {
        voice.source_ended = true;
        return;
    }
    const std::uint8_t *block = memory.raw_pointer(voice.address + voice.block, 16u);
    if (block == nullptr) {
        voice.source_ended = true;
        return;
    }
    const std::uint32_t flags = block[1];
    // A terminator block carries no samples; everything else is decoded and the
    // flags only decide where playback goes next.
    if (flags == 7u) {
        voice.source_ended = true;
        return;
    }
    if ((flags & 4u) != 0u) voice.loop_block = voice.block;

    std::int32_t shift = block[0] & 0x0F;
    std::int32_t predictor = block[0] >> 4;
    if (predictor > 4) predictor = 0;
    if (shift > 12) shift = 9;
    for (std::int32_t sample = 0; sample < 28; ++sample) {
        const std::uint8_t byte = block[2 + sample / 2];
        const std::int32_t nibble = (sample & 1) != 0 ? (byte >> 4) : (byte & 0x0F);
        std::int32_t value = static_cast<std::int16_t>(nibble << 12) >> shift;
        value += (voice.history1 * kPredictorA[predictor] + voice.history2 * kPredictorB[predictor]) >> 6;
        value = clamp16(value);
        voice.decoded[static_cast<std::size_t>(sample)] = static_cast<std::int16_t>(value);
        voice.history2 = voice.history1;
        voice.history1 = value;
    }
    voice.index = 0;

    if ((flags & 1u) != 0u) {
        // Past this block playback either repeats or stops; a block offset at
        // the end of the sample makes the next decode report the end.
        voice.block = (flags & 2u) != 0u ? voice.loop_block : voice.size;
    } else {
        voice.block += 16u;
        if (voice.block + 16u > voice.size && voice.looping) voice.block = voice.loop_block;
    }
}

void SasCore::advance_source(const psprecomp::GuestMemory &memory, SasVoice &voice) {
    voice.previous = voice.current;
    if (voice.pcm) {
        const std::uint32_t offset = voice.block;
        if (offset + 2u > voice.size) {
            if (voice.looping) {
                voice.block = 0u;
            } else {
                voice.source_ended = true;
                voice.current = 0;
                return;
            }
        }
        const std::uint8_t *sample = memory.raw_pointer(voice.address + voice.block, 2u);
        voice.current = sample != nullptr ? static_cast<std::int16_t>(sample[0] | (sample[1] << 8))
                                          : static_cast<std::int16_t>(0);
        voice.block += 2u;
        return;
    }
    if (voice.index >= 28) {
        decode_block(memory, voice);
        if (voice.source_ended) {
            voice.current = 0;
            return;
        }
    }
    voice.current = voice.decoded[static_cast<std::size_t>(voice.index++)];
}

// One sample of the explicit envelope: the current stage's curve moved by its
// rate, then the stage's end test.
void SasCore::step_explicit_envelope(SasVoice &voice) {
    const auto stage_index = static_cast<std::size_t>(voice.stage) - 1u;  // Attack is 1
    const std::int64_t rate = voice.rates[stage_index];
    std::int64_t &h = voice.height;
    switch (static_cast<SasCurve>(voice.curves[stage_index])) {
    case SasCurve::LinearIncrease: h += rate; break;
    case SasCurve::LinearDecrease: h -= rate; break;
    case SasCurve::LinearBent: h += h <= kEnvelopeHeightMax * 3 / 4 ? rate : rate / 4; break;
    case SasCurve::ExponentDecrease: {
        // The distance below full scale grows by rate/2^32 of itself, then a
        // small fixed fall, so the level falls fast near the top and slowly
        // near zero.
        std::int64_t below = h - kEnvelopeHeightMax;
        below += (-below * rate) >> 32;
        h = below + kEnvelopeHeightMax - (rate + 3) / 4;
        break;
    }
    case SasCurve::ExponentIncrease: {
        std::int64_t below = h - kEnvelopeHeightMax;
        below += (-below * rate) >> 32;
        h = below + 0x4000 + kEnvelopeHeightMax;
        break;
    }
    case SasCurve::Direct: h = rate; break;
    }
    switch (voice.stage) {
    case EnvelopeStage::Attack:
        if (h >= kEnvelopeHeightMax || h < 0) {
            h = std::min(h, kEnvelopeHeightMax);
            voice.stage = EnvelopeStage::Decay;
        }
        break;
    case EnvelopeStage::Decay:
        if (h < voice.sustain_level) voice.stage = EnvelopeStage::Sustain;
        break;
    case EnvelopeStage::Sustain:
        if (h <= 0) {
            h = 0;
            voice.stage = EnvelopeStage::Release;
        }
        h = std::min(h, kEnvelopeHeightMax);
        break;
    case EnvelopeStage::Release:
        if (h <= 0) {
            h = 0;
            voice.stage = EnvelopeStage::Off;
            voice.playing = false;
        }
        break;
    case EnvelopeStage::Off:
        break;
    }
    voice.envelope = static_cast<std::int32_t>(std::clamp<std::int64_t>(h >> 15, 0, kEnvelopeMax));
}

void SasCore::step_envelope(SasVoice &voice) {
    if (voice.stage == EnvelopeStage::Off) return;
    if (voice.explicit_envelope && !envelopes_disabled()) {
        step_explicit_envelope(voice);
        return;
    }
    // Without an ADSR the guest drives the level with SetVolume alone, so the
    // envelope stays wide open.
    if (!voice.have_adsr || envelopes_disabled()) return;
    if (--voice.envelope_counter > 0) return;

    const std::uint32_t adsr1 = voice.adsr1;
    const std::uint32_t adsr2 = voice.adsr2;
    EnvelopeRate rate{};
    switch (voice.stage) {
    case EnvelopeStage::Attack:
        rate = decode_rate((adsr1 >> 8) & 0x7Fu, true, (adsr1 & 0x8000u) != 0u, voice.envelope);
        break;
    case EnvelopeStage::Decay:
        // Decay has no step field: the shift alone, always an exponential fall.
        rate = decode_rate(((adsr1 >> 4) & 0x0Fu) << 2u, false, true, voice.envelope);
        break;
    case EnvelopeStage::Sustain:
        rate = decode_rate((adsr2 >> 6) & 0x7Fu, (adsr2 & 0x4000u) == 0u, (adsr2 & 0x8000u) != 0u,
                           voice.envelope);
        break;
    case EnvelopeStage::Release:
        rate = decode_rate((adsr2 & 0x1Fu) << 2u, false, (adsr2 & 0x20u) != 0u, voice.envelope);
        break;
    case EnvelopeStage::Off:
        return;
    }
    voice.envelope_counter = rate.period;
    voice.envelope = std::clamp(voice.envelope + rate.step, 0, kEnvelopeMax);

    switch (voice.stage) {
    case EnvelopeStage::Attack:
        if (voice.envelope >= kEnvelopeMax) {
            voice.envelope = kEnvelopeMax;
            voice.stage = EnvelopeStage::Decay;
            voice.envelope_counter = 0;
        }
        break;
    case EnvelopeStage::Decay: {
        const std::int32_t sustain = std::min<std::int32_t>(
            (static_cast<std::int32_t>(adsr1 & 0x0Fu) + 1) * 0x800, kEnvelopeMax);
        if (voice.envelope <= sustain) {
            voice.envelope = sustain;
            voice.stage = EnvelopeStage::Sustain;
            voice.envelope_counter = 0;
        }
        break;
    }
    case EnvelopeStage::Release:
        if (voice.envelope <= 0) {
            voice.envelope = 0;
            voice.stage = EnvelopeStage::Off;
            voice.playing = false;
        }
        break;
    default:
        break;
    }
}

void SasCore::render(const psprecomp::GuestMemory &memory, std::int16_t *output, std::size_t frames) {
    // The voices add up at full precision and the sum is clamped once, at the
    // end. Clamping after each voice made the result depend on the order of
    // the voices, and a loud voice mixed early could clip away a quieter one
    // of the opposite sign that would have brought the sum back in range.
    // <prefix>_SAS_CLAMP_EACH clamps after every voice, as before.
    static const bool clamp_each = portablekit::env("SAS_CLAMP_EACH") != nullptr;
    mix_.assign(frames * 2u, 0);
    // Sampled before mixing: a short voice can finish inside this very block.
    if (tracing())
        trace().voices = std::max(trace().voices, static_cast<std::uint32_t>(std::popcount(
                                                      ~end_flag() & (max_voices_ >= 32u ? ~0u : (1u << max_voices_) - 1u))));
    for (std::uint32_t index = 0; index < max_voices_; ++index) {
        SasVoice &voice = voices_[index];
        if (!voice.playing || voice.paused) continue;

        // Keying on leaves the decoder empty, so the first two source samples
        // that the interpolator needs are fetched here.
        if (!voice.primed && !voice.noise) {
            voice.primed = true;
            advance_source(memory, voice);
            advance_source(memory, voice);
        }

        if (voice.noise || clamp_each) {
        for (std::size_t frame = 0; frame < frames; ++frame) {
            std::int32_t sample = 0;
            if (voice.noise) {
                sample = noise_sample(voice);
            } else {
                const std::int32_t span = voice.current - voice.previous;
                sample = voice.previous + ((span * static_cast<std::int32_t>(voice.phase)) >> 12);
            }
            step_envelope(voice);
            const std::int32_t scaled = (sample * voice.envelope) >> 15;
            const std::size_t slot = frame * 2u;
            mix_[slot] += (scaled * voice.left) >> 12;
            mix_[slot + 1u] += (scaled * voice.right) >> 12;
            if (clamp_each) {
                mix_[slot] = clamp16(mix_[slot]);
                mix_[slot + 1u] = clamp16(mix_[slot + 1u]);
            }

            if (!voice.noise) {
                voice.phase += voice.pitch;
                while (voice.phase >= kPitchUnity) {
                    voice.phase -= kPitchUnity;
                    advance_source(memory, voice);
                }
                if (voice.source_ended) {
                    voice.playing = false;
                    voice.stage = EnvelopeStage::Off;
                    voice.envelope = 0;
                    break;
                }
            }
            if (!voice.playing) break;
        }
        } else {
            std::int32_t *__restrict mix = mix_.data();
            std::uint32_t phase = voice.phase;
            const std::uint32_t pitch = voice.pitch;
            const std::int32_t left = voice.left, right = voice.right;
            const bool env_off = envelopes_disabled();
            const bool env_explicit = voice.explicit_envelope && !env_off;
            const bool env_simple = !env_explicit && voice.have_adsr && !env_off;
            for (std::size_t frame = 0; frame < frames; ++frame) {
                const std::int32_t previous = voice.previous;
                const std::int32_t span = voice.current - previous;
                const std::int32_t sample = previous + ((span * static_cast<std::int32_t>(phase)) >> 12);
                if (voice.stage != EnvelopeStage::Off) {
                    if (env_explicit) step_explicit_envelope(voice);
                    else if (env_simple && --voice.envelope_counter <= 0) { ++voice.envelope_counter; step_envelope(voice); }
                }
                const std::int32_t scaled = (sample * voice.envelope) >> 15;
                mix[frame * 2u] += (scaled * left) >> 12;
                mix[frame * 2u + 1u] += (scaled * right) >> 12;
                phase += pitch;
                while (phase >= kPitchUnity) {
                    phase -= kPitchUnity;
                    advance_source(memory, voice);
                }
                if (voice.source_ended) {
                    voice.playing = false;
                    voice.stage = EnvelopeStage::Off;
                    voice.envelope = 0;
                    break;
                }
                if (!voice.playing) break;
            }
            voice.phase = phase;
        }
    }
    for (std::size_t sample = 0; sample < frames * 2u; ++sample) {
        const std::int32_t value = mix_[sample];
        if (tracing() && (value > 32767 || value < -32768)) ++trace().clipped;
        output[sample] = static_cast<std::int16_t>(clamp16(value));
    }
    if (!tracing()) return;
    RenderTrace &stats = trace();
    stats.frames += frames;
    for (std::size_t sample = 0; sample < frames * 2u; ++sample)
        stats.peak = std::max(stats.peak, std::abs(static_cast<std::int32_t>(output[sample])));
    if (stats.frames >= 44'100u) {
        ::portablekit::log_printf("[sas] frames=%llu peak=%d voices=%u key_ons=%llu clipped=%llu\n",
                    static_cast<unsigned long long>(stats.frames), stats.peak, stats.voices,
                    static_cast<unsigned long long>(stats.key_ons), static_cast<unsigned long long>(stats.clipped));
        std::fflush(stdout);
        stats = RenderTrace{};
    }
}

namespace {

#if defined(__vita__)
// The grain being mixed ahead, on core 2.
struct Ahead {
    std::mutex lock;
    // One condition variable for each side (as the GE worker has): with a
    // single one, the worker's own wait straight after its notify took the
    // wake-up meant for the game, and the game stood still.
    std::condition_variable kicked, finished;
    std::atomic<bool> busy{false};  // the worker is mixing: the cores are its
    bool started = false, ready = false;
    SasCore *core = nullptr;
    const psprecomp::GuestMemory *memory = nullptr;
    std::uint32_t handle = 0u;
    std::size_t frames = 0u;
    std::vector<std::int16_t> grain;
    SasAnswers before;  // the core's answers when this grain began
    // Changes made to `core` while it mixes, applied in order when it is done.
    std::vector<std::function<void(SasCore &)>> queued;
};

Ahead &ahead() {
    static Ahead a;
    return a;
}

void mix_ahead() {
    // The fourth core (shared with the system): cores 1 and 2 are the renderer's.
    const int system = sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM);
    if (system < 0) sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    // Above the renderer's threads (0x9F): on core 2 they would otherwise hold
    // up a chunk the game is waiting for.
    const int priority = sceKernelChangeThreadPriority(sceKernelGetThreadId(), 0x60);
    std::cout << "[sas] mixing ahead on " << (system < 0 ? "core 2, with the renderer (the system core was refused)" : "the system core")
              << ", priority 0x60" << (priority < 0 ? " refused" : "") << std::endl;
    Ahead &a = ahead();
    std::unique_lock guard(a.lock);
    for (;;) {
        // (With a time limit: a wake-up lost for any reason costs 20 ms, not the game.)
        while (!a.busy.load()) a.kicked.wait_for(guard, std::chrono::milliseconds(20));
        guard.unlock();
        a.grain.resize(a.frames * 2u);
        a.core->render(*a.memory, a.grain.data(), a.frames);
        guard.lock();
        for (auto &change : a.queued) change(*a.core);
        a.queued.clear();
        a.ready = true;
        a.busy = false;
        a.finished.notify_all();
    }
}

void wait_for_mixing() {
    Ahead &a = ahead();
    if (!a.busy.load()) return;
    std::unique_lock guard(a.lock);
    while (a.busy.load()) a.finished.wait_for(guard, std::chrono::milliseconds(20));
}
#else
void wait_for_mixing() {}
#endif

std::map<std::uint32_t, SasCore> &cores() {
    static std::map<std::uint32_t, SasCore> all;
    return all;
}

} // namespace

SasCore &sas_core(std::uint32_t handle) {
    wait_for_mixing();
    return cores()[handle];
}

namespace {
SasAnswers answers_of(const SasCore &core) {
    SasAnswers a;
    a.grain = core.grain();
    a.output_mode = core.output_mode();
    a.pause_flag = core.pause_flag();
    a.pause_flags = core.pause_flags();
    a.end_flag = core.end_flag();
    for (std::uint32_t voice = 0; voice < kSasMaxVoices; ++voice) a.envelope_height[voice] = core.envelope_height(voice);
    return a;
}
} // namespace

SasAnswers sas_answers(std::uint32_t handle) {
#if defined(__vita__)
    Ahead &a = ahead();
    if (a.busy.load()) {
        std::lock_guard guard(a.lock);
        // (Still busy under the lock, and this core's grain: its values from
        // before it, unless changes made since are waiting to be applied.)
        if (a.busy.load() && a.handle == handle && a.queued.empty()) return a.before;
    }
#endif
    return answers_of(sas_core(handle));
}

void sas_change(std::uint32_t handle, std::function<void(SasCore &)> change) {
#if defined(__vita__)
    Ahead &a = ahead();
    if (a.busy.load()) {
        std::lock_guard guard(a.lock);
        if (a.busy.load() && a.handle == handle) {
            a.queued.push_back(std::move(change));
            return;
        }
    }
#endif
    change(sas_core(handle));
}

void sas_render_grain(const psprecomp::GuestMemory &memory, std::uint32_t handle, std::int16_t *output,
                      std::size_t frames) {
    SasCore &core = sas_core(handle);  // (waits for the grain being mixed)
#if defined(__vita__)
    Ahead &a = ahead();
    std::lock_guard guard(a.lock);
    if (a.ready && a.handle == handle && a.frames == frames) std::copy(a.grain.begin(), a.grain.end(), output);
    else std::fill(output, output + frames * 2u, std::int16_t{0});
    a.ready = false;
    a.core = &core;
    a.memory = &memory;
    a.handle = handle;
    a.frames = frames;
    a.before = answers_of(core);
    if (!a.started) {
        a.started = true;
        std::thread(mix_ahead).detach();
    }
    a.busy = true;
    a.kicked.notify_one();
#else
    core.render(memory, output, frames);
#endif
}

void SasCore::archive(save_state::Archive &a) { a(grain_, max_voices_, output_mode_, voices_); }

void add_sas_state() {
    save_state::Part part{"voices", 0x10000u + static_cast<std::uint32_t>(sizeof(SasVoice)), {}};
    part.settle = [] { wait_for_mixing(); };
    part.run = [](save_state::Archive &a) {
        a.map(cores(), [&a](SasCore &core) { core.archive(a); });
#if defined(__vita__)
        if (a.reading()) {
            ahead().ready = false;  // (a grain of the game as it was)
            ahead().core = nullptr;
        }
#endif
    };
    save_state::add(std::move(part));
}

} // namespace portablekit::audio
