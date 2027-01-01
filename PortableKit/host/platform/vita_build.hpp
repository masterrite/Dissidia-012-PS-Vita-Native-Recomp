// The number of this Vita build in the test series: logged at start ("build:
// graphics test N"). What each one changed is in vita/CHANGELOG.md, not in the log.
#pragma once

namespace portablekit::vita_build {
inline constexpr int kGraphicsTest = 390;
// Where the source is, for the log: empty until it has a public address.
inline constexpr const char *kRepository = "";
}  // namespace portablekit::vita_build
