#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

// Manifest format written by this build. The loader refuses newer versions.
inline constexpr std::uint32_t kCurrentProjectFormatVersion = 1;

// Engine version stamped into new manifests. Matches project(VERSION) in
// CMakeLists.txt; bump both together.
inline constexpr std::string_view kEngineVersion = "0.1.0";

// In-memory project: the data stored in the .egproj manifest plus the
// on-disk locations it was loaded from / will be saved to. Paths inside
// the manifest are project-relative, normalized, and UTF-8.
struct Project {
    std::filesystem::path rootPath;      // Folder containing the manifest.
    std::filesystem::path manifestPath;  // Full path of the .egproj file.
    std::string name;                    // Manifest "name" field; see DisplayName().
    std::string engineVersion;           // EG Engine version that last saved the project.
    std::string created;                 // ISO-8601 UTC timestamp, stored verbatim.
    std::string modified;                // ISO-8601 UTC timestamp, stored verbatim.
    std::string startupScene;            // Project-relative scene opened by default; empty = none.
    std::vector<std::string> scenes;     // Project-relative scene paths, normalized, unique.

    // Raw JSON value fragments for top-level manifest keys this build does
    // not know (key -> source text). Written back verbatim on save so newer
    // tools can add fields without breaking older builds.
    std::map<std::string, std::string> extensionFields;

    // Display name: the manifest file name wins, then the manifest "name"
    // field, then the project folder name. May be empty for a new project.
    std::string DisplayName() const;
};

} // namespace eg
