#pragma once

#include <eg/engine/Scene.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

// Per-project editor settings stored in settings/editor.json: camera pose,
// viewport toggles, gizmo mode, and the last scene that was open.
struct EditorSettings {
    bool hasCamera = false;
    Vec3 cameraPosition{};
    Vec3 cameraForward{};
    Vec3 cameraPivot{};
    bool showGrid = true;
    bool snapEnabled = false;
    // Play Input Capture: hand the viewport mouse to the event sheets while
    // Play runs (Alt temporarily gives it back to the editor).
    bool mouseToEvents = true;
    std::string gizmoMode = "translate"; // hand | translate | rotate | scale | universal
    std::string lastScene;               // Legacy project-relative path (version 1 projects).
    std::string lastSceneName;           // Name of the scene open when the settings were saved.
};

bool SerializeEditorSettings(const EditorSettings& settings, std::string& output,
                             std::string* error = nullptr);
bool DeserializeEditorSettings(std::string_view input, EditorSettings& settings,
                               std::string* error = nullptr);
bool SaveEditorSettings(const EditorSettings& settings, const std::filesystem::path& path,
                        std::string* error = nullptr);
bool LoadEditorSettings(const std::filesystem::path& path, EditorSettings& settings,
                        std::string* error = nullptr);

} // namespace eg
