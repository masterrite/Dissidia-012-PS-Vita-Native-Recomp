// Editions of a game (ProfileVariant): finding one by its executable's hash,
// and the hooks and overlay slots the running one sets. Other regions' discs
// (RegionRelease): finding one, and the disc id and saves the running one
// sets. No game data.

#include "profile.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace {

int g_failures = 0;

void check(bool condition, const char *what) {
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition) ++g_failures;
}

} // namespace

int main() {
    using namespace portablekit;
    const std::string patched(64, '1');
    const std::string other_eboot(64, '2');
    const std::string other(64, '3');
    const std::string unknown(64, '9');

    check(find_variant(patched) != nullptr && std::string(find_variant(patched)->key) == "patched",
          "a patched executable is found by its hash");
    check(find_variant(unknown) == nullptr && !is_known_executable(unknown), "an unknown executable is not known");
    check(is_known_executable(other), "an edition's executable is known");
    check(find_variant_by_encrypted(other_eboot) != nullptr &&
              std::string(find_variant_by_encrypted(other_eboot)->key) == "other",
          "an encrypted edition is found by its EBOOT.BIN's hash");

    check(active_variant() == nullptr && active_overlay_slots().empty() && active_patch_loaded_image() == nullptr,
          "before an edition is chosen, the profile's own hooks apply");
    set_active_variant(find_variant(patched));
    check(active_overlay_slots().size() == 2u && active_patch_loaded_image() != nullptr,
          "the patched edition's overlay slots and patch hook apply");
    set_active_variant(find_variant(other));
    check(active_overlay_slots().empty() && active_patch_loaded_image() == nullptr,
          "an edition that changes nothing keeps the profile's own");
    set_active_variant(nullptr);

    const std::string region_eboot(64, '4');
    check(is_supported_disc_id("TEST00001") && is_supported_disc_id("TEST00002") && !is_supported_disc_id("TEST00003"),
          "the profile's disc and its region release are supported, another disc is not");
    check(find_region_release("TEST00001") == nullptr, "the profile's own disc is not a region release");
    check(find_region_release_by_encrypted(region_eboot) == find_region_release("TEST00002") &&
              find_region_release_by_encrypted(unknown) == nullptr,
          "a region release is found by its EBOOT.BIN's hash");
    check(supported_discs_display() == "TEST-00001 or TEST-00002", "the supported discs are listed for the player");
    check(std::string(active_disc_id()) == "TEST00001" && std::string(active_save_game_name()) == "TEST00001" &&
              active_save_folders().size() == 3u,
          "before a disc is chosen, the profile's own disc id and saves apply");
    set_active_region_release(find_region_release("TEST00002"));
    check(std::string(active_disc_id()) == "TEST00002" && std::string(active_disc_id_display()) == "TEST-00002" &&
              std::string(active_save_game_name()) == "TEST00002" && active_save_folders().size() == 1u,
          "the region release's disc id and saves apply while it runs");
    check(std::string(game().disc_id) == "TEST00001", "the profile's own disc id stays for textures and ad hoc");
    set_active_region_release(nullptr);

    if (g_failures != 0) std::printf("%d failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
