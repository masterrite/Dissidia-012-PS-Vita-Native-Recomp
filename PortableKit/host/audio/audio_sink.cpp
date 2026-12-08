#if defined(__vita__)
#include "kernel/stall_watchdog.hpp"
#include "psprecomp/log_printf.hpp"
#include <chrono>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <atomic>
#include <thread>
#endif
#include "../profile.hpp"
#include "audio/audio_sink.hpp"

#include "settings/settings.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>


namespace portablekit::audio {
namespace {

// ~372 ms of room.
constexpr std::size_t kRingFrames = 16384u;
// What is kept queued ahead of the device: ~93 ms. The game's mixer is a
// guest thread on the game's core; at 13-15 fps it gets its turn in bursts
// about 70 ms apart, and with less than that queued the sound ran dry
// between bursts (the music's stutter).
constexpr std::size_t kPrebufferFrames = 4096u;

[[nodiscard]] std::int16_t saturate(std::int32_t value) noexcept {
    return static_cast<std::int16_t>(std::clamp(value, -32768, 32767));
}

// Minimal 16-bit PCM WAV writer. The sizes are patched on close, so a run that
// is killed still leaves a file that most players will accept.
class WavWriter {
public:
    bool open(const std::string &path) {
        stream_.open(path, std::ios::binary | std::ios::trunc);
        if (!stream_) return false;
        static const char header[44] = {};
        stream_.write(header, sizeof(header));
        return true;
    }
    [[nodiscard]] bool active() const { return stream_.is_open(); }
    void write(const std::int16_t *samples, std::size_t count) {
        stream_.write(reinterpret_cast<const char *>(samples), static_cast<std::streamsize>(count * 2u));
        written_ += count;
    }
    void close() {
        if (!stream_.is_open()) return;
        flush();
        stream_.close();
    }
    // Rewrites the sizes in place so a run that is killed still leaves a file
    // that plays up to the last complete second.
    void flush() {
        if (!stream_.is_open()) return;
        const auto data_bytes = static_cast<std::uint32_t>(written_ * 2u);
        const std::uint32_t byte_rate = kSampleRate * kChannels * 2u;
        stream_.seekp(0);
        put("RIFF", 4);
        put32(36u + data_bytes);
        put("WAVEfmt ", 8);
        put32(16u);
        put16(1u);
        put16(static_cast<std::uint16_t>(kChannels));
        put32(kSampleRate);
        put32(byte_rate);
        put16(static_cast<std::uint16_t>(kChannels * 2u));
        put16(16u);
        put("data", 4);
        put32(data_bytes);
        stream_.seekp(0, std::ios::end);
        stream_.flush();
    }

private:
    void put(const char *text, std::size_t size) { stream_.write(text, static_cast<std::streamsize>(size)); }
    void put16(std::uint16_t value) {
        const std::uint8_t bytes[2] = {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8u)};
        stream_.write(reinterpret_cast<const char *>(bytes), 2);
    }
    void put32(std::uint32_t value) {
        const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8u),
                                       static_cast<std::uint8_t>(value >> 16u), static_cast<std::uint8_t>(value >> 24u)};
        stream_.write(reinterpret_cast<const char *>(bytes), 4);
    }
    std::ofstream stream_;
    std::size_t written_{};
};

} // namespace

struct AudioSink::Impl {
    std::mutex lock;
    std::vector<std::int16_t> ring = std::vector<std::int16_t>(kRingFrames * kChannels, 0);
    std::uint64_t read_position{};   // frames handed to the device
    std::uint64_t write_end{};       // frames any producer has written up to
    bool started{};
    bool closed{};
    bool enabled{true};
    bool trace{};

    WavWriter dump;
    std::vector<std::int16_t> scratch;

    // Statistics over the current one-second reporting window.
    std::uint64_t window_frames{};
    std::uint64_t window_silent{};
    std::uint64_t window_dropped{};
    std::int32_t window_peak{};
    double window_energy{};
    std::uint64_t total_frames{};
    std::uint64_t total_silent{};
    std::uint64_t total_dropped{};
    std::uint64_t seconds{};

    float gain{1.0f};
#if defined(__vita__)
    // The Vita's own output: a port, and a thread on core 2 that takes the
    // ring a grain at a time (sceAudioOutOutput returns when it has played).
    int port{-1};
    std::atomic<bool> paused{false};
    std::atomic<bool> stop{false};
    std::thread feeder;
#endif

    // Takes `count` frames off the front of the ring into `out` (which may be
    // null when nobody is listening), zeroing them so the next lap starts
    // clean. Frames past `write_end` were never written and come out silent.
    void retire(std::size_t count, std::int16_t *out, bool played) {
        const std::uint64_t available = write_end > read_position ? write_end - read_position : 0u;
        const std::uint64_t silent = count > available ? count - available : 0u;
        for (std::size_t frame = 0; frame < count; ++frame) {
            const std::size_t slot = static_cast<std::size_t>((read_position + frame) % kRingFrames) * kChannels;
            const std::int16_t left = ring[slot];
            const std::int16_t right = ring[slot + 1u];
            ring[slot] = 0;
            ring[slot + 1u] = 0;
            if (out != nullptr) {
                out[frame * kChannels] = left;
                out[frame * kChannels + 1u] = right;
            }
            const std::int32_t magnitude = std::max(std::abs(static_cast<std::int32_t>(left)),
                                                    std::abs(static_cast<std::int32_t>(right)));
            window_peak = std::max(window_peak, magnitude);
            window_energy += static_cast<double>(left) * left + static_cast<double>(right) * right;
        }
        read_position += count;
        window_frames += count;
        window_silent += silent;
        total_frames += count;
        total_silent += silent;
        if (!played) {
            window_dropped += count;
            total_dropped += count;
        }
        if (dump.active() && out != nullptr) dump.write(out, count * kChannels);
        if (window_frames >= kSampleRate) report();
    }

    void report() {
        const double rms = std::sqrt(window_energy / static_cast<double>(window_frames * kChannels));
        ++seconds;
        if (dump.active()) dump.flush();
        if (trace) {
            ::portablekit::log_printf("[audio] %llus frames=%llu peak=%d rms=%.1f silent=%llu dropped=%llu\n",
                        static_cast<unsigned long long>(seconds),
                        static_cast<unsigned long long>(window_frames), window_peak, rms,
                        static_cast<unsigned long long>(window_silent),
                        static_cast<unsigned long long>(window_dropped));
            std::fflush(stdout);
        } else if (window_silent != 0u && window_silent < window_frames) {
            // (test 206) Always said: a second in which the game was writing
            // sound but the output still ran dry -- what a stutter sounds
            // like. A second of pure silence (nothing written) is not one.
            ::portablekit::log_printf("[audio] ran dry: %llu of %llu frames in second %llu (%.1f ms of silence while "
                                      "playing); the game core in the last second: %s\n",
                                      static_cast<unsigned long long>(window_silent),
                                      static_cast<unsigned long long>(window_frames),
                                      static_cast<unsigned long long>(seconds),
                                      1000.0 * static_cast<double>(window_silent) / kSampleRate,
                                      ::portablekit::stall_watchdog::recent_activity(1000).c_str());
        }
        window_frames = 0u;
        window_silent = 0u;
        window_dropped = 0u;
        window_peak = 0;
        window_energy = 0.0;
    }
};

namespace {


} // namespace

#if defined(__vita__)
namespace {

constexpr std::size_t kVitaGrain = 512u;  // 11.6 ms at 44.1 kHz

void feed_vita(AudioSink::Impl *impl) {
    // The fourth core (shared with the system): cores 1 and 2 are the renderer's.
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    // Above the game's threads: a late grain is a click.
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), 64);
    static std::int16_t grain[kVitaGrain * kChannels];
    while (!impl->stop.load()) {
        if (impl->paused.load()) {
            std::fill(std::begin(grain), std::end(grain), std::int16_t{0});
        } else {
            std::lock_guard<std::mutex> guard(impl->lock);
            impl->retire(kVitaGrain, grain, true);
        }
        sceAudioOutOutput(impl->port, grain);
    }
}

void vita_volume(int port, float gain) {
    int volume[2] = {static_cast<int>(gain * SCE_AUDIO_VOLUME_0DB), static_cast<int>(gain * SCE_AUDIO_VOLUME_0DB)};
    sceAudioOutSetVolume(port, static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), volume);
}

} // namespace
#endif

AudioSink::AudioSink() : impl_(std::make_unique<Impl>()) {}
AudioSink::~AudioSink() { shutdown(); }

AudioSink &AudioSink::instance() {
    static AudioSink sink;
    return sink;
}

void AudioSink::initialize() {
    Impl &impl = *impl_;
    if (impl.started) return;
    impl.started = true;
    impl.trace = portablekit::env("TRACE_AUDIO") != nullptr;
    impl.enabled = portablekit::env("NO_AUDIO") == nullptr;
    const settings::Settings &player = settings::current();
    impl.gain = player.mute ? 0.0f : static_cast<float>(player.volume) / 100.0f;

    if (const char *path = portablekit::env("AUDIO_DUMP")) {
        if (impl.dump.open(path))
            std::cout << "Audio: writing the mix to " << path << "\n";
        else
            std::cerr << "Audio: cannot write " << path << "\n";
    }

    if (!impl.enabled) {
        std::cout << "Audio: disabled by " << portablekit::env_name("NO_AUDIO") << "\n";
        return;
    }
#if defined(__vita__)
    // The BGM port takes the PSP's 44.1 kHz as it is (the main port is 48 kHz only).
    impl.port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, static_cast<int>(kVitaGrain),
                                    static_cast<int>(kSampleRate), SCE_AUDIO_OUT_MODE_STEREO);
    if (impl.port < 0) {
        std::cerr << "Audio: sceAudioOutOpenPort failed (0x" << std::hex << static_cast<unsigned>(impl.port) << std::dec
                  << "); running silent\n";
        return;
    }
    vita_volume(impl.port, impl.gain);
    impl.feeder = std::thread(feed_vita, &impl);
    std::cout << "Audio: 44100 Hz stereo playback open (Vita BGM port, " << kVitaGrain << " frames a grain)" << std::endl;
#else
    std::cout << "Audio: built without SDL; running silent\n";
#endif
}

void AudioSink::shutdown() {
    Impl &impl = *impl_;
    if (impl.closed) return;
    impl.closed = true;
#if defined(__vita__)
    if (impl.port >= 0) {
        impl.stop = true;
        if (impl.feeder.joinable()) impl.feeder.join();
        sceAudioOutReleasePort(impl.port);
        impl.port = -1;
    }
#endif
    std::lock_guard<std::mutex> guard(impl.lock);
    if (impl.dump.active()) impl.dump.close();
    if (impl.trace) {
        ::portablekit::log_printf("[audio] total frames=%llu silent=%llu dropped=%llu\n",
                    static_cast<unsigned long long>(impl.total_frames),
                    static_cast<unsigned long long>(impl.total_silent),
                    static_cast<unsigned long long>(impl.total_dropped));
        std::fflush(stdout);
    }
}

void AudioSink::set_volume(float gain) {
    Impl &impl = *impl_;
    impl.gain = std::clamp(gain, 0.0f, 1.0f);
#if defined(__vita__)
    if (impl.port >= 0) vita_volume(impl.port, impl.gain);
#endif
}

std::uint64_t AudioSink::frames_ahead(std::uint64_t cursor) const {
    std::lock_guard<std::mutex> guard(impl_->lock);
    return cursor > impl_->read_position ? cursor - impl_->read_position : 0u;
}

std::uint64_t AudioSink::target_frames() { return kPrebufferFrames; }

bool AudioSink::has_device() const {
#if defined(__vita__)
    return impl_->port >= 0;
#else
    return false;
#endif
}

void AudioSink::set_paused(bool paused) {
#if defined(__vita__)
    impl_->paused = paused;
#else
    (void)paused;
#endif
}

void AudioSink::mix(std::uint64_t &cursor, const std::int16_t *frames, std::size_t count,
                    std::uint32_t left_volume, std::uint32_t right_volume) {
    if (count == 0u) return;
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> guard(impl.lock);

    // A buffer larger than the whole ring would overwrite its own start; only
    // its tail can survive, so drop the head rather than corrupt the lap.
    if (count > kRingFrames) {
        const std::size_t skipped = count - kRingFrames;
        frames += skipped * kChannels;
        cursor += skipped;
        count = kRingFrames;
    }

    // A cursor behind the device belongs to a producer that stalled; restart it
    // at the write target rather than writing frames that already played.
    if (cursor < impl.read_position + kPrebufferFrames / 4u) cursor = impl.read_position + kPrebufferFrames;

    // The ring cannot hold what a runaway producer wants to write. Retire the
    // oldest frames unplayed to make room: the device misses them, but the
    // stream stays continuous and the dump stays complete.
    const std::uint64_t end = cursor + count;
    if (end > impl.read_position + kRingFrames) {
        const auto excess = static_cast<std::size_t>(end - (impl.read_position + kRingFrames));
        impl.scratch.resize(excess * kChannels);
        impl.retire(excess, impl.scratch.data(), false);
    }

    const std::int32_t left_gain = static_cast<std::int32_t>(std::min<std::uint32_t>(left_volume, 0x8000u));
    const std::int32_t right_gain = static_cast<std::int32_t>(std::min<std::uint32_t>(right_volume, 0x8000u));
    for (std::size_t frame = 0; frame < count; ++frame) {
        const std::size_t slot = static_cast<std::size_t>((cursor + frame) % kRingFrames) * kChannels;
        const std::int32_t left = (static_cast<std::int32_t>(frames[frame * kChannels]) * left_gain) >> 15;
        const std::int32_t right = (static_cast<std::int32_t>(frames[frame * kChannels + 1u]) * right_gain) >> 15;
        impl.ring[slot] = saturate(impl.ring[slot] + left);
        impl.ring[slot + 1u] = saturate(impl.ring[slot + 1u] + right);
    }
    cursor += count;
    impl.write_end = std::max(impl.write_end, cursor);

    // Without a device nothing drains the ring, so keep it moving here.
#if defined(__vita__)
    const bool draining = impl.port >= 0;
#else
    const bool draining = false;
#endif
    if (!draining && impl.write_end > impl.read_position + kPrebufferFrames) {
        const auto ready = static_cast<std::size_t>(impl.write_end - impl.read_position - kPrebufferFrames);
        impl.scratch.resize(ready * kChannels);
        impl.retire(ready, impl.scratch.data(), true);
    }
}

} // namespace portablekit::audio
