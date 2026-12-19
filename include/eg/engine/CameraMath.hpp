#pragma once

#include <eg/engine/Scene.hpp>

#include <cstdint>

namespace eg {

// Projection family of a camera view.
enum class CameraProjectionKind : std::uint8_t { Perspective = 0, Orthographic = 1 };

// A camera as the renderer, the picking code and the preview need it: a pose
// plus lens settings. Built from a scene camera object or from the editor
// camera; every consumer goes through SanitizeCameraView.
struct CameraView {
    Vec3 position{0.0F, 1.5F, -6.0F};
    Vec3 forward{0.0F, 0.0F, 1.0F};
    Vec3 up{0.0F, 1.0F, 0.0F};
    Vec3 clearColor{0.075F, 0.09F, 0.12F};
    CameraProjectionKind projection = CameraProjectionKind::Perspective;
    float fovDegrees = 60.0F;      // vertical, clamped to [1, 179]
    float nearClip = 0.1F;         // >= 0.001
    float farClip = 500.0F;        // > nearClip
    float orthoSize = 5.0F;        // full height in world units, > 0
    float projectionBlend = 0.0F;  // 0 = perspective, 1 = orthographic
};

// Hard limits shared by the sanitizer, the properties panel, the serializer
// and the camera events so they can never disagree.
inline constexpr float kMinCameraFovDegrees = 1.0F;
inline constexpr float kMaxCameraFovDegrees = 179.0F;
inline constexpr float kMinCameraClip = 1.0e-3F;
inline constexpr float kMaxCameraClip = 1.0e6F;
inline constexpr float kMinCameraOrthoSize = 1.0e-3F;
inline constexpr float kMaxCameraOrthoSize = 1.0e6F;

// Clamped, finite copy: bad numbers become safe defaults and the forward/up
// basis is orthonormalized. Never fails.
CameraView SanitizeCameraView(CameraView view);

// CameraView for a scene object: position from the transform, forward from
// its rotation (+Z convention), default lens until the camera data is read.
CameraView CameraViewFromObject(const SceneObject& object);

// Component-wise blend of the lens settings, position lerp and a forward/up
// slerp. t is clamped to [0, 1]; t = 0 returns `from` exactly.
CameraView LerpCameraView(const CameraView& from, const CameraView& to, float t);

// Row-major 4x4 matrices in the same layout DirectXMath stores (row-vector
// convention), matching the renderer's left-handed look-to projection.
// False for a null output, a degenerate basis or an invalid aspect.
bool BuildViewMatrix(const CameraView& view, float* out16);
bool BuildProjectionMatrix(const CameraView& view, float aspect, float* out16);
// out = view * projection (row-vector: point * view * projection).
bool BuildViewProjection(const CameraView& view, float aspect, float* out16);

// World ray through a screen point (pixels, viewport origin at 0,0).
// False on a non-finite point or a degenerate view.
bool MakeRay(const CameraView& view, float screenX, float screenY, float width,
             float height, Vec3& origin, Vec3& direction);

// Six planes (normal xyz, offset w) from a view-projection matrix. A point is
// inside when dot(normal, point) + offset >= 0 for every plane.
struct FrustumPlanes {
    float planes[6][4]{};
};
bool ExtractFrustumPlanes(const float* viewProjection16, FrustumPlanes& planes);
bool AabbIntersectsFrustum(const FrustumPlanes& planes, const Vec3& minimum,
                          const Vec3& maximum);

// Eight frustum corners; bit 0 = right, bit 1 = top, bit 2 = far
// (corner 0 is near-left-bottom, corner 7 far-right-top).
bool FrustumCorners(const CameraView& view, float aspect, Vec3 corners[8]);

} // namespace eg
