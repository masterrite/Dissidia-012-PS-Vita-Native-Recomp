#include "input/stick.hpp"

#include <algorithm>
#include <cmath>

namespace portablekit::input::stick {

Vector deflection(float x, float y, float dead_zone, float full) {
    const float length = std::sqrt(x * x + y * y);
    if (!(length > dead_zone) || !(length > 0.0f)) return {};
    // A full point at or inside the dead zone would divide by nothing; past
    // the dead zone is then full at once.
    const float span = full - dead_zone;
    const float amount = span > 1e-4f ? std::min((length - dead_zone) / span, 1.0f) : 1.0f;
    return {x / length * amount, y / length * amount};
}

Vector to_square(Vector v) {
    const float longer = std::max(std::fabs(v.x), std::fabs(v.y));
    if (!(longer > 0.0f)) return {};
    // Scaling by length / longer axis makes the longer axis the length: the
    // circle of radius r goes to the square of half-side r.
    const float scale = std::sqrt(v.x * v.x + v.y * v.y) / longer;
    return {std::clamp(v.x * scale, -1.0f, 1.0f), std::clamp(v.y * scale, -1.0f, 1.0f)};
}

int nub_offset(float value) {
    if (!(value == value)) return 0;  // NaN
    value = std::clamp(value, -1.0f, 1.0f);
    // The centre is 0x80, so there are 128 steps below it and 127 above:
    // each side is scaled to its own end, and both ends are reached.
    return static_cast<int>(std::lround(value * (value < 0.0f ? 128.0f : 127.0f)));
}

Nub to_nub(float x, float y, const Tuning &tuning) {
    Vector v = deflection(x, y, tuning.dead_zone, tuning.full);
    if (tuning.square) v = to_square(v);
    return {static_cast<std::uint8_t>(0x80 + nub_offset(v.x)), static_cast<std::uint8_t>(0x80 + nub_offset(v.y))};
}

} // namespace portablekit::input::stick
