// A replay holds the fighters' buttons and nothing of where they went: the fight is worked out again as it plays, so it
// only comes out the same with the maths it was recorded with, to the last bit. Its save says who recorded it: a PSP
// signs a save with a key of its own, this program cannot (savedata_store.hpp, by_console).
#include "d012_replay_maths.hpp"

#include "psprecomp/log_printf.hpp"
#include "psprecomp/runtime.hpp"
#include "save_data/savedata_store.hpp"
#include "state/save_state.hpp"

namespace d012::replay_maths {
namespace {

bool g_psp_replay = false;   // the replay last loaded is a PSP's, until the menus come back

void set(bool on) {
    g_psp_replay = on;
    psprecomp::Runtime::set_psp_maths(on);
}

struct Install {
    Install() {
        portablekit::savedata::set_loaded_hook([](const std::string &folder, bool by_console) {
            if (folder.find("Replay") == std::string::npos) return;
            ::portablekit::log_printf("[maths] %s: recorded on %s\n", folder.c_str(), by_console ? "a PSP, played with its maths" : "this port");
            set(by_console);
        });
    }
} install;

} // namespace

void overlay_installed(const std::string &name) {
    if (name == "menu") set(false);
}

void state(portablekit::save_state::Archive &archive) {
    bool on = archive.reading() ? false : g_psp_replay;
    if (archive.reading() ? archive.more() : on) archive(on);
    if (archive.reading()) set(on);
}

} // namespace d012::replay_maths
