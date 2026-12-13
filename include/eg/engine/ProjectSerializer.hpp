#pragma once

#include <eg/engine/EditorSettings.hpp>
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

// Converts a loose scene file into a project in destinationFolder: creates
// the standard layout, copies the scene into scenes/, copies referenced
// models and textures into assets/, rewrites references to project-relative
// form, and writes a manifest whose startup scene is the converted scene.
// The source scene file is never modified. References whose files cannot be
// found are kept verbatim (best effort, like the importer today).
bool ConvertSceneFileToProject(const std::filesystem::path& sceneFile,
                               const std::filesystem::path& destinationFolder, Project& project,
                               std::string* error = nullptr);

// Brings a loose scene's referenced files along when the scene is saved to
// a new folder: models are copied into assets/models/ and textures into
// assets/models/textures/ under destinationDirectory, and the stored
// references are rewritten to those copies. Files that already live inside
// the destination folder are not copied again (their references are only
// re-expressed relative to it), and references whose files cannot be found
// are kept verbatim. Returns false only when a copy itself fails.
bool CopySceneAssetsToDirectory(Scene& scene, const std::filesystem::path& sourceDirectory,
                                const std::filesystem::path& destinationDirectory,
                                std::string* error = nullptr);

// Rewrites a scene's stored path references (model paths, material texture
// paths, material source files, including library master prototypes) from
// scene-relative to project-relative form by resolving each reference
// against sceneDirectory and re-expressing it against projectRoot.
// References that land outside the project are left unchanged.
void RebaseScenePathsToProjectRoot(Scene& scene, const std::filesystem::path& sceneDirectory,
                                   const std::filesystem::path& projectRoot);

} // namespace eg
