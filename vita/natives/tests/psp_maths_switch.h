// Included first by the tests' build scripts: PSP_MATHS=1 runs a test with the PSP's own maths on
// (psprecomp/psp_maths.hpp), in the hand-written functions and the generated code alike.
#pragma once
#include "psprecomp/psp_maths.hpp"

#include <cstdlib>

namespace {
[[maybe_unused]] const bool psp_maths_switch = [] {
    const char *text = std::getenv("PSP_MATHS");
    return psprecomp::psp_maths::g_alone = text != nullptr && *text == '1';
}();
}
