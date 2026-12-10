#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/editor/EditorCamera.hpp>

#include <DirectXMath.h>

#include <cstdint>
#include <vector>

namespace eg::editor {

class SceneViewportRenderer {
public:
    void UpdateCameraState(const EditorCamera& camera, float width, float height);
    bool ProjectToScreen(Vec3 world, float viewportX, float viewportY, float width,
                         float height, Vec3& screen) const;
    bool IntersectGroundPlane(float screenX, float screenY, float viewportX,
                              float viewportY, float width, float height,
                              Vec3& position) const;
    std::uint64_t Pick(const Scene& scene, float screenX, float screenY,
                       float viewportX, float viewportY, float width, float height) const;
    std::vector<std::uint64_t> SelectInRectangle(const Scene& scene, float left, float top,
                                                 float right, float bottom, float viewportX,
                                                 float viewportY, float width, float height) const;
    void DrawViewGizmo(EditorCamera& camera, float viewportX, float viewportY,
                       float viewportWidth);
    void ApplySelectionTransform(SceneObject& object, const SceneObject& primary,
                                 const Transform& primaryBefore, const Transform& objectBefore,
                                 Vec3 groupPivot);
    bool Manipulate(SceneObject& object, float viewportX, float viewportY,
                    float width, float height, int operation, bool localSpace,
                    bool snapEnabled, float moveSnap, float rotateSnap, float scaleSnap);
    bool IsViewGizmoHovered() const { return m_viewGizmoHovered; }

private:
    DirectX::XMFLOAT4X4 m_view{};
    DirectX::XMFLOAT4X4 m_projection{};
    DirectX::XMFLOAT3 m_cameraPosition{};
    bool m_orthographic = false;
    bool m_viewGizmoHovered = false;
};

} // namespace eg::editor
