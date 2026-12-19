#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/editor/EditorCamera.hpp>

#include <DirectXMath.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace eg::editor {

// Supplies local-space model bounds for picking/selection/focus. Returns
// false when the model is not loaded (callers fall back to a unit box).
using ModelBoundsProvider =
    std::function<bool(const eg::SceneObject&, eg::Vec3&, eg::Vec3&)>;

// Local-space AABB: analytic bounds for primitives, provider bounds for
// models (unit-cube fallback). False only for ObjectType::Count.
bool LocalBounds(const eg::SceneObject& object,
                 const ModelBoundsProvider& boundsProvider, eg::Vec3& boundsMin,
                 eg::Vec3& boundsMax);

// World-space AABB center and bounding-sphere radius (for camera focus).
bool WorldBounds(const eg::SceneObject& object,
                 const ModelBoundsProvider& boundsProvider, eg::Vec3& center,
                 float& radius);

class SceneViewportRenderer {
public:
    // Primary: viewport matrices from a plain camera view (see CameraMath).
    void UpdateCameraState(const eg::CameraView& cameraView, float width, float height);
    // Editor-camera convenience wrapper.
    void UpdateCameraState(const EditorCamera& camera, float width, float height);
    bool ProjectToScreen(Vec3 world, float viewportX, float viewportY, float width,
                         float height, Vec3& screen) const;
    // World-space ray through a screen point. The single source of the ray
    // used by picking, ground intersection and the event mouse sampling.
    bool MakeRay(float screenX, float screenY, float viewportX, float viewportY,
                 float width, float height, Vec3& origin, Vec3& direction) const;
    bool IntersectGroundPlane(float screenX, float screenY, float viewportX,
                              float viewportY, float width, float height,
                              Vec3& position) const;
    std::uint64_t Pick(const Scene& scene, float screenX, float screenY,
                       float viewportX, float viewportY, float width, float height,
                       const ModelBoundsProvider& boundsProvider = nullptr) const;
    std::vector<std::uint64_t> SelectInRectangle(const Scene& scene, float left, float top,
                                                 float right, float bottom, float viewportX,
                                                 float viewportY, float width, float height,
                                                 const ModelBoundsProvider& boundsProvider =
                                                     nullptr) const;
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
