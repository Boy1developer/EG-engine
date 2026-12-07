#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>

#include <cstdint>

namespace eg::editor {

class EditorPanels {
public:
    void Draw(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }

private:
    void DrawObjectList(Scene& scene);
    void DrawViewport(Scene& scene, SceneViewportRenderer& viewport, ID3D11DeviceContext* context);
    void DrawProperties(Scene& scene);

    std::uint64_t m_selectedObjectId = 0;
    float m_cameraYaw = 0.8F;
    float m_cameraPitch = 0.35F;
    float m_cameraDistance = 6.0F;
};

} // namespace eg::editor
