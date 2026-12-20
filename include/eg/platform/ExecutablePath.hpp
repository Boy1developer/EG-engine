#pragma once

#include <filesystem>

namespace eg::platform {

// Full path of the running executable (the editor resolves its assets
// relative to it). Empty only if the OS refuses to report it.
std::filesystem::path ExecutablePath();

} // namespace eg::platform
