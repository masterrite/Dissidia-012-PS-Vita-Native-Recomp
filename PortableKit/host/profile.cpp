#include "profile.hpp"

#include <cstdlib>
#include <string>

namespace portablekit {

const char *env(const char *name) {
    // The prefix is fixed for the life of the process, so the name is built
    // once per call and never kept: getenv's result points into the
    // environment, not into this string.
    std::string full = game().env_prefix;
    full += '_';
    full += name;
    return std::getenv(full.c_str());
}

bool env_set(const char *name) { return env(name) != nullptr; }

std::string env_name(const char *name) { return std::string(game().env_prefix) + '_' + name; }

std::uint32_t active_extra_buttons() {
    static const bool off = env_set("NO_EXTRA_BUTTONS");
    return off ? 0u : game().extra_buttons;
}

namespace {
const ProfileVariant *g_active_variant = nullptr;
}

const ProfileVariant *find_variant(std::string_view executable_sha256) {
    for (const ProfileVariant &variant : game().variants)
        if (variant.executable_sha256 != nullptr && executable_sha256 == variant.executable_sha256) return &variant;
    return nullptr;
}

const ProfileVariant *find_variant_by_encrypted(std::string_view eboot_sha256) {
    for (const ProfileVariant &variant : game().variants)
        if (variant.encrypted_executable_sha256 != nullptr && eboot_sha256 == variant.encrypted_executable_sha256)
            return &variant;
    return nullptr;
}

bool is_known_executable(std::string_view executable_sha256) {
    return (game().executable_sha256 != nullptr && executable_sha256 == game().executable_sha256) ||
           find_variant(executable_sha256) != nullptr;
}

void set_active_variant(const ProfileVariant *variant) { g_active_variant = variant; }
const ProfileVariant *active_variant() { return g_active_variant; }

ExtraHleHook active_register_extra_hle() {
    if (g_active_variant != nullptr && g_active_variant->register_extra_hle != nullptr)
        return g_active_variant->register_extra_hle;
    return game().register_extra_hle;
}

PatchImageHook active_patch_loaded_image() {
    if (g_active_variant != nullptr && g_active_variant->patch_loaded_image != nullptr)
        return g_active_variant->patch_loaded_image;
    return game().patch_loaded_image;
}

std::span<const std::uint32_t> active_overlay_slots() {
    if (g_active_variant != nullptr && !g_active_variant->overlay_slots.empty()) return g_active_variant->overlay_slots;
    return game().overlay_slots;
}

namespace {
const RegionRelease *g_active_region_release = nullptr;
}

const RegionRelease *find_region_release(std::string_view disc_id) {
    for (const RegionRelease &release : game().region_releases)
        if (release.disc_id != nullptr && disc_id == release.disc_id) return &release;
    return nullptr;
}

const RegionRelease *find_region_release_by_encrypted(std::string_view eboot_sha256) {
    for (const RegionRelease &release : game().region_releases)
        if (release.encrypted_executable_sha256 != nullptr && eboot_sha256 == release.encrypted_executable_sha256)
            return &release;
    return nullptr;
}

bool is_supported_disc_id(std::string_view disc_id) {
    return disc_id == game().disc_id || find_region_release(disc_id) != nullptr;
}

std::string supported_discs_display() {
    std::string text = game().disc_id_display;
    const auto releases = game().region_releases;
    for (std::size_t i = 0; i < releases.size(); ++i)
        text += std::string(i + 1u == releases.size() ? " or " : ", ") + releases[i].disc_id_display;
    return text;
}

void set_active_region_release(const RegionRelease *release) { g_active_region_release = release; }
const RegionRelease *active_region_release() { return g_active_region_release; }

const char *active_disc_id() {
    return g_active_region_release != nullptr ? g_active_region_release->disc_id : game().disc_id;
}

const char *active_disc_id_display() {
    return g_active_region_release != nullptr ? g_active_region_release->disc_id_display : game().disc_id_display;
}

const char *active_save_game_name() {
    return g_active_region_release != nullptr ? g_active_region_release->save_game_name : game().save_game_name;
}

std::span<const SaveFolder> active_save_folders() {
    return g_active_region_release != nullptr ? g_active_region_release->save_folders : game().save_folders;
}

} // namespace portablekit
