#pragma once

#include <string>

namespace retopo {

// Compares two version strings such as "0.1.0", "v0.2.0", "1.4" or
// "2.0.0-beta.1". Only the numeric release components participate; a build
// suffix after '+' is ignored. A pre-release ("-rc1") sorts before the final
// release of the same version.
//
// Returns false when either string is not a usable version (for example an
// empty string). Update checks treat an unparsable candidate as "not newer" so
// a malformed feed can never trigger a downgrade or a bogus notification.
bool isNewerVersion(const std::string& candidate, const std::string& current);

} // namespace retopo
