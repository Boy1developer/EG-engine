#pragma once

#include <filesystem>
#include <string>

#include <imgui.h>

namespace eg {
class Scene;
}

namespace eg::editor {
struct SceneSnapshot;

namespace detail {

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path Utf8Path(const std::string& value);
std::filesystem::path UserConfigDirectory();
std::filesystem::path RecentProjectsStoragePath();

// Single capture point for scene snapshots so snapshot-based undo covers
// the whole scene state from one place.
SceneSnapshot CaptureSceneSnapshot(const Scene& scene);

// Keyboard-editable numeric field: click and type a value (Enter or losing
// focus commits, Up/Down step it). Clamps to [minimum, maximum] on commit.
bool NumericFloat(const char* label, float& value, const float step, const float minimum,
                  const float maximum, const char* format = "%.3f");

class ToolbarFlow {
public:
    void Place(const float width)
    {
        if (!m_hasPrevious)
            return;
        const float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        if (m_previousRight + ImGui::GetStyle().ItemSpacing.x + width <= rightEdge)
            ImGui::SameLine();
    }

    void Record()
    {
        m_previousRight = ImGui::GetItemRectMax().x;
        m_hasPrevious = true;
    }

private:
    float m_previousRight = 0.0F;
    bool m_hasPrevious = false;
};

} // namespace detail
} // namespace eg::editor
