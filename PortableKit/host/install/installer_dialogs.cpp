// Installer front end built from SDL3's native dialogs: message boxes and the
// system file picker. The port's own setup screens (host/ui) replace it
// wherever the game's window can be created; this remains for systems where
// it cannot, such as a machine without a working Vulkan driver.

#include "../profile.hpp"
#include "install/installer.hpp"

#include "profile.hpp"
#include "install/user_data.hpp"

#include <cstdlib>
#include <iostream>


namespace portablekit::install {


std::unique_ptr<InstallerUi> make_dialog_ui() { return nullptr; }

bool report_problem_in_dialog(const std::string &, const std::string &, bool) { return false; }


} // namespace portablekit::install
