#pragma once

#include <cstdint>

// A gamepad's analog stick as the PSP's analog nub. Pure arithmetic: no SDL.
//
// A PSP game reads the nub as two bytes, X and Y, each 0..255 with the centre
// at 0x80, and the nub's range reaches its corners: pushed fully to a corner
// it reads near 0 or 255 on both axes. Many games treat each axis on its own,
// with a dead zone or a speed per axis. A modern stick's gate is a circle, so
// at a full diagonal each axis is only cos 45 degrees, about 0.71 of its
// travel. Passed on as it is, a full diagonal reaches a game as about 0.71 on
// each axis: a game with a large per-axis dead zone sees a smaller push, or
// nothing at all.
//
// So the stick is taken as a vector:
//   1. dead zones on its length, not per axis (radial), so a diagonal is not
//      cut or shortened more than a straight push: nothing within
//      `dead_zone` of the centre, and full deflection from `full` outwards,
//      with the length rescaled linearly in between;
//   2. circle to square (`square`): the vector is stretched along its own
//      direction until its longer axis equals its length, so a full push in
//      any direction reaches the edge of the nub's square range, a full
//      diagonal its corner. The direction is unchanged, and so is a straight
//      push;
//   3. each axis, -1..1, to a byte: -1 is 0, 0 is 0x80 and 1 is 255, rounded
//      to the nearest step.
namespace portablekit::input::stick {

// The length from which a push counts as full: sticks that stop a little
// short of the edge, worn or badly calibrated ones, still reach it.
inline constexpr float kFullDeflection = 0.95f;

struct Vector {
    float x{};
    float y{};
};

struct Tuning {
    float dead_zone{0.15f};            // fraction of the radius that does nothing
    float full{kFullDeflection};       // fraction of the radius that is a full push
    bool square{true};                 // circle to square, step 2 above
};

// Step 1: the stick at x, y (each -1..1, right and down positive) after the
// radial dead zones, same direction, length 0..1.
[[nodiscard]] Vector deflection(float x, float y, float dead_zone, float full = kFullDeflection);

// Step 2: a vector in the unit circle stretched onto the unit square.
[[nodiscard]] Vector to_square(Vector v);

// Step 3: one axis, -1..1, as an offset from the nub's centre 0x80:
// -128..127, so 0x80 plus it is 0..255.
[[nodiscard]] int nub_offset(float value);

struct Nub {
    std::uint8_t x{0x80u};
    std::uint8_t y{0x80u};
};

// All three steps: the stick at x, y as the nub's two bytes.
[[nodiscard]] Nub to_nub(float x, float y, const Tuning &tuning);

} // namespace portablekit::input::stick
