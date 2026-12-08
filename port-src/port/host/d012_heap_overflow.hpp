#pragma once

// More memory for the game's heaps (d012_heap_overflow.cpp). MIT licence; see
// port-src/LICENSE.

namespace psprecomp {
class Runtime;
} // namespace psprecomp

namespace d012::heap_overflow {

// Before the game runs: keeps the game to the first 32 MiB of guest memory
// and lends the rest to heaps that run out.
void install(psprecomp::Runtime &runtime);

} // namespace d012::heap_overflow
