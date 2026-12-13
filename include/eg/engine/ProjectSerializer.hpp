#pragma once

#include <eg/engine/Project.hpp>
#include <eg/engine/Scene.hpp>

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

// Current UTC time as an ISO-8601 string ("2026-12-13T10:00:00Z"), for
// stamping manifest created/modified fields.
std::string CurrentUtcTimestamp();

// Creates a new project inside folderPath (which may not exist yet): the
// standard layout (scenes/, assets/models/, assets/materials/, settings/),
// an empty startup scene, and a manifest named after the folder. Refused
// when the folder already contains a .egproj manifest.
bool CreateProject(const std::filesystem::path& folderPath, Project& project,
                   std::string* error = nullptr);

// Rewrites a scene's stored path references (model paths, material texture
// paths, material source files, including library master prototypes) from
// scene-relative to project-relative form by resolving each reference
// against sceneDirectory and re-expressing it against projectRoot.
// References that land outside the project are left unchanged.
void RebaseScenePathsToProjectRoot(Scene& scene, const std::filesystem::path& sceneDirectory,
                                   const std::filesystem::path& projectRoot);

} // namespace eg
