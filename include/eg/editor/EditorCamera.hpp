#pragma once

#include <eg/engine/Scene.hpp>

namespace eg::editor {

enum class CameraProjection {
    Perspective,
    Orthographic,
};

struct CameraSettings {
    float moveSpeed = 5.0F;
    float acceleration = 12.0F;
    float mouseSensitivity = 0.003F;
    float orbitSensitivity = 0.008F;
    float panSensitivity = 1.0F;
    float zoomSensitivity = 0.12F;
    float fieldOfViewDegrees = 45.0F;
    float nearClip = 0.05F;
    float farClip = 500.0F;
    float orthographicSize = 5.0F;
    bool smoothing = true;
    bool invertX = true;
    bool invertY = false;
};

struct CameraInput {
    float deltaTime = 0.0F;
    float mouseDeltaX = 0.0F;
    float mouseDeltaY = 0.0F;
    float scroll = 0.0F;
    float viewportHeight = 1.0F;
    bool viewportHovered = false;
    bool rightPressed = false;
    bool rightDown = false;
    bool leftPressed = false;
    bool leftDown = false;
    bool middlePressed = false;
    bool middleDown = false;
    bool alt = false;
    bool control = false;
    bool shift = false;
    bool moveForward = false;
    bool moveBackward = false;
    bool moveLeft = false;
    bool moveRight = false;
    bool moveUp = false;
    bool moveDown = false;
    bool gizmoOver = false;
    bool gizmoUsing = false;
    bool handTool = false;
};

class EditorCamera {
public:
    EditorCamera();

    void Update(const CameraInput& input);
    void Reset();
    void SetHandTool(bool enabled) { m_handTool = enabled; }

    Vec3 Position() const { return m_position; }
    Vec3 Forward() const;
    Vec3 Right() const;
    Vec3 Up() const;
    Vec3 Pivot() const { return m_pivot; }
    float Yaw() const { return m_yaw; }
    float Pitch() const { return m_pitch; }
    float OrbitDistance() const { return m_orbitDistance; }
    float Speed() const { return m_settings.moveSpeed; }
    bool IsFlying() const { return m_flying; }
    bool SpeedOverlayVisible() const { return m_speedOverlayTimer > 0.0F; }
    CameraProjection Projection() const { return m_projection; }
    float ProjectionBlend() const { return m_projectionBlend; }
    CameraSettings& Settings() { return m_settings; }
    const CameraSettings& Settings() const { return m_settings; }

    void SetSpeed(float speed);
    void SetOrbitPivot(Vec3 pivot, bool preserveView = true);
    void SetPose(Vec3 position, Vec3 forward);
    void Focus(Vec3 pivot, float boundsRadius);
    // Like Focus, but snaps straight to the framed pose instead of
    // animating toward it (used by the import preview, where a camera
    // pose changed by Spin every frame would fight the animation).
    void FocusImmediate(Vec3 pivot, float boundsRadius);
    void ToggleProjection();
    void SetProjection(CameraProjection projection) {
        m_projection = projection;
        m_projectionTarget = projection == CameraProjection::Orthographic ? 1.0F : 0.0F;
    }

private:
    static Vec3 Add(Vec3 a, Vec3 b);
    static Vec3 Subtract(Vec3 a, Vec3 b);
    static Vec3 Multiply(Vec3 value, float scalar);
    static float Length(Vec3 value);
    static Vec3 Normalize(Vec3 value);
    void ApplyZoom(float wheelDelta);
    void UpdateOrbitPosition();
    float FitOrbitDistance(float boundsRadius) const;

    CameraSettings m_settings{};
    Vec3 m_position{0.0F, 1.5F, 6.0F};
    Vec3 m_pivot{0.0F, 0.0F, 0.0F};
    Vec3 m_velocity{};
    float m_yaw = 0.0F;
    float m_pitch = -0.22F;
    float m_orbitDistance = 6.2F;
    float m_speedOverlayTimer = 0.0F;
    float m_projectionBlend = 0.0F;
    float m_projectionTarget = 0.0F;
    Vec3 m_focusTargetPivot{};
    Vec3 m_focusTargetPosition{};
    bool m_focusAnimating = false;
    bool m_flying = false;
    bool m_orbiting = false;
    bool m_panning = false;
    bool m_panUsesLeftButton = false;
    bool m_dollying = false;
    bool m_handTool = false;
    CameraProjection m_projection = CameraProjection::Perspective;
};

} // namespace eg::editor
