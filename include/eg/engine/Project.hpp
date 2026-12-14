#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

// Manifest format written by this build. The loader accepts version 1
// (scene files listed by path) for backward compatibility and refuses
// versions newer than this one.
inline constexpr std::uint32_t kCurrentProjectFormatVersion = 2;

// Engine version stamped into new manifests. Matches project(VERSION) in
// CMakeLists.txt; bump both together.
inline constexpr std::string_view kEngineVersion = "0.1.0";

// One scene stored inside a project file: a unique display name and the
// complete scene document. The document is the same JSON text a standalone
// .egscene file holds, so every object, transform, material and light value
// travels with the project.
struct ProjectScene {
    std::string name;      // Display name, unique within the project.
    std::string document;  // Serialized scene JSON.
    // Version 1 manifests list scene files by path instead of embedding
    // them. LoadProject reads each file into document and clears this;
    // it is never written back.
    std::string legacyPath;
};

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
    std::size_t activeScene = 0;          // Index into scenes of the scene to open.
    std::vector<ProjectScene> scenes;    // Ordered scenes, each embedded in full.

    // Raw JSON value fragments for top-level manifest keys this build does
    // not know (key -> source text). Written back verbatim on save so newer
    // tools can add fields without breaking older builds.
    std::map<std::string, std::string> extensionFields;

    // Display name: the manifest file name wins, then the manifest "name"
    // field, then the project folder name. May be empty for a new project.
    std::string DisplayName() const;
};

} // namespace eg
