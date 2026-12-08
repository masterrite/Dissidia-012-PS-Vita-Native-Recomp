// Picks the installer's front end: the port's own setup screens when the
// game's window can be created, the SDL dialogs otherwise.

#include "install/installer.hpp"


#include <iostream>

namespace portablekit::install {

std::unique_ptr<InstallerUi> make_installer_ui() {
    return make_dialog_ui();
}

bool report_problem(const std::string &title, const std::string &message, bool ask_setup) {
    std::cerr << title << ": " << message << "\n";
    return report_problem_in_dialog(title, message, ask_setup);
}

} // namespace portablekit::install
