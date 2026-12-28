#pragma once

#include <filesystem>
#include <string>

namespace eg {

class Scene;

// Recovery file holding a scene's unsaved work. Inside a project it lives
// at "<projectRoot>/settings/recovery-<hash>.egscene" (hash of the scene
// name); without a project it lives at
// "<userConfigDir>/recovery/untitled.egscene".
std::filesystem::path RecoveryPath(const std::filesystem::path& projectRoot,
                                   const std::string& sceneName,
                                   const std::filesystem::path& userConfigDir);

// Writes the scene to `path` (creating the folder) through SaveScene.
bool WriteRecovery(const Scene& scene, const std::filesystem::path& path, std::string* error);

// True when a recovery file exists and is newer than the saved manifest at
// `manifestPath` (a missing or empty manifest always counts as older).
bool HasNewerRecovery(const std::filesystem::path& path, const std::filesystem::path& manifestPath);

// Removes the recovery file when present; harmless when it is not.
void DiscardRecovery(const std::filesystem::path& path);

} // namespace eg
