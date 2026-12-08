// A software reference for prepared draws; see soft_raster.cpp.
#pragma once

#include "gpu/ge_state.hpp"

namespace portablekit::gpu::soft {

// <prefix>_SOFT_RASTER_DIR and <prefix>_SOFT_RASTER_FRAMES are both set.
[[nodiscard]] bool active();
// A draw of the frame being drawn.
void submit(const DrawCall &call, const psprecomp::GuestMemory &memory);
// The game showed the frame buffer at `displayed_address`: one frame ends.
void flip(std::uint32_t displayed_address);

} // namespace portablekit::gpu::soft
