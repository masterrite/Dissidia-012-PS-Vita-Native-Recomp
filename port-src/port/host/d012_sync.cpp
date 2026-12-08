// Online play, phase 0 (d012_sync.hpp): guest RAM hashed by page, and a
// pinned PSP clock.
//
// MIT licence; see port-src/LICENSE.

#include "d012_sync.hpp"

#include "hle/hle_common.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>
#include <vector>

namespace d012::sync {
namespace {

constexpr std::uint32_t kFirstPage = 0x08000000u;
constexpr std::uint32_t kPageSize = 0x10000u;
constexpr std::uint32_t kRtcGetCurrentClockLocalTime = 0xE7C27D1Bu;
constexpr std::uint32_t kRtcGetCurrentTick = 0x3F7AD767u;

std::uint64_t hash_page(const std::uint8_t *data) {
    std::uint64_t lanes[4] = {0x9E3779B97F4A7C15ull, 0xC2B2AE3D27D4EB4Full, 0x165667B19E3779F9ull,
                              0x85EBCA77C2B2AE63ull};
    for (std::uint32_t at = 0; at < kPageSize; at += 32u) {
        for (int k = 0; k < 4; ++k) {
            std::uint64_t word;
            std::memcpy(&word, data + at + k * 8u, 8u);
            lanes[k] = (lanes[k] ^ word) * 0x100000001B3ull;
            lanes[k] ^= lanes[k] >> 29;
        }
    }
    std::uint64_t h = lanes[0] ^ (lanes[1] * 3u) ^ (lanes[2] * 5u) ^ (lanes[3] * 7u);
    h ^= h >> 31;
    h *= 0x7FB5D329728EA185ull;
    return h ^ (h >> 27);
}

} // namespace

std::uint32_t page_count(psprecomp::GuestMemory &memory) {
    return (memory.size() - (kFirstPage - psprecomp::GuestMemory::kPhysicalBase)) / kPageSize;
}

std::uint64_t hash_pages(psprecomp::GuestMemory &memory, std::uint32_t first, std::uint32_t count) {
    std::uint64_t h = 0;
    for (std::uint32_t p = first; p < first + count; ++p) {
        const std::uint8_t *data = memory.raw_pointer(kFirstPage + p * kPageSize, kPageSize);
        h = (h ^ (data != nullptr ? hash_page(data) : 0u)) * 0x100000001B3ull;
    }
    return h;
}

void install(portablekit::HleRegistrar &hle) {
    const char *text = std::getenv("D012_SYNC_EPOCH");
    if (text == nullptr || *text == '\0') return;
    const std::uint64_t epoch_us = std::strtoull(text, nullptr, 10) * 1'000'000ull;
    const auto now_us = [epoch_us] { return epoch_us + portablekit::kernel().now_us(); };
    if (hle.bound_function("sceRtc", kRtcGetCurrentClockLocalTime)) {
        hle.bind("sceRtc", kRtcGetCurrentClockLocalTime,
                 [now_us](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
                     const std::uint64_t now = now_us();
                     const auto seconds = static_cast<std::time_t>(now / 1'000'000u);
                     std::tm tm{};
                     gmtime_r(&seconds, &tm);
                     psprecomp::GuestMemory &memory = rt.memory();
                     const std::uint32_t out = portablekit::arg(ctx, 0);
                     memory.store16(out, static_cast<std::uint16_t>(tm.tm_year + 1900));
                     memory.store16(out + 2u, static_cast<std::uint16_t>(tm.tm_mon + 1));
                     memory.store16(out + 4u, static_cast<std::uint16_t>(tm.tm_mday));
                     memory.store16(out + 6u, static_cast<std::uint16_t>(tm.tm_hour));
                     memory.store16(out + 8u, static_cast<std::uint16_t>(tm.tm_min));
                     memory.store16(out + 10u, static_cast<std::uint16_t>(tm.tm_sec));
                     memory.store32(out + 12u, static_cast<std::uint32_t>(now % 1'000'000u));
                     portablekit::kernel().finish(ctx, 0u);
                 });
    }
    if (hle.bound_function("sceRtc", kRtcGetCurrentTick)) {
        hle.bind("sceRtc", kRtcGetCurrentTick, [now_us](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
            // Microseconds since 0001-01-01, 719162 days before the Unix epoch.
            constexpr std::uint64_t kUnixEpochTick = 719'162ull * 86'400ull * 1'000'000ull;
            const std::uint32_t out = portablekit::arg(ctx, 0);
            if (out != 0u) {
                const std::uint64_t tick = kUnixEpochTick + now_us();
                rt.memory().store32(out, static_cast<std::uint32_t>(tick));
                rt.memory().store32(out + 4u, static_cast<std::uint32_t>(tick >> 32u));
            }
            portablekit::kernel().finish(ctx, 0u);
        });
    }
    std::cout << "[sync] the PSP clock starts at Unix time " << text << " (UTC)" << std::endl;
}

} // namespace d012::sync
