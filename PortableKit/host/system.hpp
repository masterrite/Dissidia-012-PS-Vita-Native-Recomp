#pragma once

#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <filesystem>
#include <iterator>
#include <string_view>

namespace portablekit {

struct ProfilePaths {
    std::filesystem::path disc_image;    // UMD ISO; empty disables disc0:
    std::filesystem::path memory_stick;  // host directory backing ms0:
};

// Installs the kernel and HLE modules, binds logging stubs for the remaining
// imports (unless the STRICT_HLE variable is set) and prepares the loader
// thread that runs module_start.
void install_system(psprecomp::Runtime &runtime, const psprecomp::Elf32Image &elf, const ProfilePaths &paths);

// After the game has stopped: ends the renderer's present thread, which would
// otherwise still present while the program's statics are torn down.
void stop_presenting();

// The host directory that backs ms0:, where the game's saves live under
// PSP/SAVEDATA. This is the only place that decides it; the rest of the host
// receives the result, so moving saves to a per-user location changes only
// this function.
[[nodiscard]] std::filesystem::path memory_stick_directory(const std::filesystem::path &game_dir);

// The runtime's stop reasons for an ending the player or the game asked for:
// the window closed (its close button, the input script's quit, SIGTERM), Quit
// in the menu, or the game's own sceKernelExitGame. The process exits with 0
// after one of these and with 4 after any other stop, which is an error.
inline constexpr std::string_view kStopWindowClosed = "window closed";
inline constexpr std::string_view kStopQuitFromMenu = "quit from the menu";
inline constexpr std::string_view kStopGameExited = "guest called sceKernelExitGame";

[[nodiscard]] inline bool is_requested_stop(std::string_view reason) {
    return reason.empty() || reason == kStopWindowClosed || reason == kStopQuitFromMenu || reason == kStopGameExited;
}

} // namespace portablekit
