#pragma once

// Online play, phase 0 (docs/port/online-play.md, section 6): two copies
// that see the same clock. MIT licence; see port-src/LICENSE.

#include <cstdint>

namespace portablekit {
class HleRegistrar;
}
namespace psprecomp {
class GuestMemory;
}

namespace d012::sync {

// D012_SYNC_EPOCH=SECONDS: the PSP clock's wall time starts at that Unix time
// instead of the host's clock at boot, in UTC rather than the host's time
// zone (sceRtcGetCurrentClockLocalTime, sceRtcGetCurrentTick; the game reads
// no other wall time), so two copies see the same dates and times.
void install(portablekit::HleRegistrar &hle);

// Guest RAM as the input record checks it: `page_count` 64 KiB pages from 0x08000000,
// and one hash of pages [first, first + count).
[[nodiscard]] std::uint32_t page_count(psprecomp::GuestMemory &memory);
[[nodiscard]] std::uint64_t hash_pages(psprecomp::GuestMemory &memory, std::uint32_t first, std::uint32_t count);

} // namespace d012::sync
