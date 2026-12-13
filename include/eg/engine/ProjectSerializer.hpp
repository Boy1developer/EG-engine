#pragma once

#include <eg/engine/Project.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

// Project manifests (*.egproj) are small versioned JSON documents owned by
// EG Engine. Unknown top-level keys are preserved verbatim (see
// Project::extensionFields); a manifest from a newer format version is
// refused with a clear error instead of being partially read.

bool SerializeProject(const Project& project, std::string& output, std::string* error = nullptr);
bool DeserializeProject(std::string_view input, Project& project, std::string* error = nullptr);

// Saves to project.manifestPath atomically: the previous manifest is kept
// as "<name>.egproj.bak" and a failed save leaves the old file intact.
bool SaveProject(const Project& project, std::string* error = nullptr);

// Loads and validates a manifest, filling in rootPath and manifestPath.
bool LoadProject(const std::filesystem::path& manifestPath, Project& project,
                 std::string* error = nullptr);

} // namespace eg
