#pragma once

#include "kernel/kernel.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace portablekit {

using HleFunction = std::function<void(Runtime &, AllegrexContext &)>;

// PSP EABI argument registers: a0-a3 then t0-t3.
[[nodiscard]] inline std::uint32_t arg(const AllegrexContext &ctx, unsigned index) noexcept {
    return index < 4u ? ctx.gpr[4u + index] : ctx.gpr[8u + (index - 4u)];
}

// 64-bit arguments occupy an even-aligned register pair, low word first.
[[nodiscard]] inline std::uint64_t arg64(const AllegrexContext &ctx, unsigned low_index) noexcept {
    return static_cast<std::uint64_t>(arg(ctx, low_index)) |
           (static_cast<std::uint64_t>(arg(ctx, low_index + 1u)) << 32u);
}

[[nodiscard]] std::string read_cstring(const psprecomp::GuestMemory &memory, std::uint32_t address,
                                       std::size_t max_length = 512u);
void write_cstring(psprecomp::GuestMemory &memory, std::uint32_t address, std::string_view text,
                   std::size_t capacity);
void store64(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint64_t value);

// Registers HLE handlers by function name, resolving NIDs from the runtime's
// NID registry, and remembers what was bound so the profile can stub the rest.
class HleRegistrar {
public:
    explicit HleRegistrar(Runtime &runtime);

    void add(std::string_view library, std::string_view name, HleFunction function);
    // Binds `function` if the name is known; returns false otherwise.
    bool try_add(std::string_view library, std::string_view name, HleFunction function);
    // Binds `function` by NID, replacing whatever was bound to it before.
    void bind(const std::string &library, std::uint32_t nid, HleFunction function);
    // What is bound to the function now; empty when nothing is.
    [[nodiscard]] HleFunction bound_function(const std::string &library, std::uint32_t nid) const;
    [[nodiscard]] bool bound(const std::string &library, std::uint32_t nid) const;
    [[nodiscard]] std::size_t count() const noexcept { return bound_.size(); }

private:
    Runtime &runtime_;
    std::map<std::pair<std::string, std::string>, std::uint32_t> nids_by_name_;
    std::map<std::pair<std::string, std::uint32_t>, HleFunction> bound_;
};

// Reads from an open guest file descriptor without moving its position.
// Returns the number of bytes read; 0 when the descriptor is unknown.
std::size_t read_open_file(std::uint32_t fd, std::uint64_t offset, std::uint8_t *output, std::size_t size);
namespace hle_extension {
class FileFilter;
}
// What the game reads from an open file instead of its bytes (see
// hle_extension::set_file_filter); null restores them. False when `fd` is not
// a readable file of bytes.
bool set_open_file_filter(std::uint32_t fd, std::shared_ptr<hle_extension::FileFilter> filter);
// A file the host serves at a guest path (see hle_extension::add_file_provider,
// which this is): asked with "disc0:/<path>" or "ms0:/<path>" and the
// descriptor of the file there, 0 when there is none; returns what the game
// reads instead, or null.
using FileProvider = std::function<std::shared_ptr<hle_extension::FileFilter>(std::string_view path, std::uint32_t fd)>;
void add_file_provider(FileProvider provider);
// Opens a guest path for reading, reads from it and closes it again, without
// the game seeing a descriptor. Returns the number of bytes read, or the
// negative error sceIoOpen would have returned.
std::int64_t read_guest_file(const std::string &path, std::uint64_t offset, std::uint8_t *output, std::size_t size);
// The extra buttons (input::kExtra*) held when the game last read its pad, 0
// before it first does (see hle_extension::extra_buttons).
[[nodiscard]] std::uint32_t pad_extra_buttons();
// Player 2's gamepad (gpu::VulkanRenderer::set_second_pad_wanted), for the
// extension interface's second_pad().
void want_second_pad(bool wanted);
struct SecondPadSample {
    bool connected{};
    std::uint32_t buttons{};
    std::uint32_t extra{};
    std::uint8_t analog_x{0x80u};
    std::uint8_t analog_y{0x80u};
    std::uint8_t right_x{0x80u};
    std::uint8_t right_y{0x80u};
};
[[nodiscard]] SecondPadSample second_pad_sample();
// Player 1's pad sampled now, as the game's own read would get it, without
// waiting for a vblank (the extension interface's first_pad_now()).
[[nodiscard]] SecondPadSample first_pad_sample_now();
// Player 1 has a gamepad, not only the keyboard.
[[nodiscard]] bool first_pad_connected();

// True when <prefix>_TRACE_SYNC is set: logs kernel object activity.
[[nodiscard]] bool trace_sync();
void log_sync(const std::string &message);

// Prints a message the first time `key` is seen.
void log_once(const std::string &key, const std::string &message);

// A movie is being decoded: the game has a sceMpeg instance (hle_mpeg.cpp).
[[nodiscard]] bool mpeg_active();
// Whether the game's save-data utility is at work (hle_savedata.cpp).
[[nodiscard]] bool savedata_active();
// The game has ad hoc networking initialised (hle_adhoc.cpp).
[[nodiscard]] bool adhoc_networking_on();

void register_threadman(HleRegistrar &hle);
void register_sysmem(HleRegistrar &hle);
void register_io(HleRegistrar &hle, const std::filesystem::path &disc_image, const std::filesystem::path &memory_stick);
// The disc image register_io opened as disc0:, empty without one. A port
// that reads the disc itself opens its own IsoImage on it.
[[nodiscard]] const std::filesystem::path &disc_image_path();
// The host folder register_io backs ms0: with; empty before it runs.
[[nodiscard]] const std::filesystem::path &memory_stick_path();
void register_system(HleRegistrar &hle);
void register_media(HleRegistrar &hle);
void register_atrac(HleRegistrar &hle);
void register_mpeg(HleRegistrar &hle);
void register_psmfplayer(HleRegistrar &hle);
void register_psmf(HleRegistrar &hle);
// A picture the CPU wrote into a VRAM framebuffer, handed to the renderer
// (hle_media.cpp).
void show_cpu_picture_in_vram(Runtime &rt, std::uint32_t address, std::uint32_t width, std::uint32_t height,
                              std::uint32_t stride, std::uint32_t pixel_mode);
void register_net_offline(HleRegistrar &hle);
void register_font(HleRegistrar &hle);
void register_utility(HleRegistrar &hle, const std::filesystem::path &memory_stick);
void register_savedata(HleRegistrar &hle, const std::filesystem::path &memory_stick);
void register_adhoc(HleRegistrar &hle);


} // namespace portablekit
