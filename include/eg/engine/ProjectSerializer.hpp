#pragma once

#include <eg/engine/EditorSettings.hpp>
#include <eg/engine/Project.hpp>
#include <eg/engine/Scene.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

// Project manifests (*.egproj) are versioned JSON documents owned by
// EG Engine. Version 2 embeds every scene document in full (see
// ProjectScene); version 1 manifests that list scene files by path still
// load and are upgraded on the next save. Unknown top-level keys are
// preserved verbatim (see Project::extensionFields); a manifest from a
// newer format version is refused with a clear error instead of being
// partially read.

bool SerializeProject(const Project& project, std::string& output, std::string* error = nullptr);
bool DeserializeProject(std::string_view input, Project& project, std::string* error = nullptr);

// Saves to project.manifestPath atomically: the previous manifest is kept
// as "<name>.egproj.bak" and a failed save leaves the old file intact.
bool SaveProject(const Project& project, std::string* error = nullptr);

// Loads and validates a manifest, filling in rootPath and manifestPath.
// Version 1 projects have their scene files read into the in-memory scenes
// (and legacy scene-relative paths rebased to the project root), so callers
// always receive a complete project.
bool LoadProject(const std::filesystem::path& manifestPath, Project& project,
                 std::string* error = nullptr);

// Loads a project like LoadProject, but when the manifest is missing, empty
// or not valid JSON it falls back to "<manifest>.bak" and sets usedBackup.
// A valid newer-version manifest still fails. A recovered project keeps the
// original manifestPath.
bool LoadProjectWithRecovery(const std::filesystem::path& manifestPath, Project& project,
                             bool& usedBackup, std::string* error = nullptr);

// Current UTC time as an ISO-8601 string ("2026-12-13T10:00:00Z"), for
// stamping manifest created/modified fields.
std::string CurrentUtcTimestamp();

// Creates a new project at manifestPath (which must end in .egproj): the
// assets/models, assets/materials and settings folders, one empty scene
// named "Scene 1", and the project file itself. An existing file at
// manifestPath is replaced (the save dialog already asked the user).
bool CreateProject(const std::filesystem::path& manifestPath, Project& project,
                   std::string* error = nullptr);

// Converts a loose scene file into a project in destinationFolder: copies
// referenced models and textures into assets/, rewrites references to
// project-relative form, and writes a project whose only scene is the
// converted scene document. The source scene file is never modified.
// References whose files cannot be found are kept verbatim (best effort,
// like the importer today).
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
