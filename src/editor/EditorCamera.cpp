#include <eg/editor/EditorCamera.hpp>

#include <algorithm>
#include <cmath>

namespace eg::editor {
namespace {
constexpr float kMinimumOrbitDistance = 0.05F;
constexpr float kMinimumMoveSpeed = 0.1F;
constexpr float kMaximumMoveSpeed = 500.0F;
constexpr float kMaximumPitch = 1.55334306F;
constexpr float kMinimumPitch = -1.55334306F;
constexpr float kPi = 3.14159265358979323846F;
}

EditorCamera::EditorCamera() = default;

Vec3 EditorCamera::Add(const Vec3 a, const Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 EditorCamera::Subtract(const Vec3 a, const Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 EditorCamera::Multiply(const Vec3 value, const float scalar)
{
    return {value.x * scalar, value.y * scalar, value.z * scalar};
}

float EditorCamera::Length(const Vec3 value)
{
    return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

Vec3 EditorCamera::Normalize(const Vec3 value)
{
    const float length = Length(value);
    return length > 1.0e-6F ? Multiply(value, 1.0F / length) : Vec3{};
}

Vec3 EditorCamera::Forward() const
{
    const float cosinePitch = std::cos(m_pitch);
    return Normalize({std::sin(m_yaw) * cosinePitch, std::sin(m_pitch),
                      -std::cos(m_yaw) * cosinePitch});
}

Vec3 EditorCamera::Right() const
{
    // XMMatrixLookToLH uses cross(up, forward) for screen-right. The editor camera
    // looks down -Z at yaw zero, so its screen-right world direction is -X.
    return Normalize({-std::cos(m_yaw), 0.0F, -std::sin(m_yaw)});
}

Vec3 EditorCamera::Up() const
{
    const Vec3 forward = Forward();
    const Vec3 right = Right();
    return Normalize({forward.y * right.z - forward.z * right.y,
                      forward.z * right.x - forward.x * right.z,
                      forward.x * right.y - forward.y * right.x});
}

void EditorCamera::SetSpeed(const float speed)
{
    m_settings.moveSpeed = std::clamp(speed, kMinimumMoveSpeed, kMaximumMoveSpeed);
    m_speedOverlayTimer = 1.5F;
}

void EditorCamera::SetOrbitPivot(const Vec3 pivot, const bool preserveView)
{
    m_pivot = pivot;
    if (preserveView) {
        m_orbitDistance = (std::max)(Length(Subtract(m_position, m_pivot)), kMinimumOrbitDistance);
    }
}

void EditorCamera::SetPose(const Vec3 position, const Vec3 forward)
{
    m_position = position;
    const Vec3 direction = Normalize(forward);
    m_yaw = std::atan2(direction.x, -direction.z);
    m_pitch = std::clamp(std::asin(std::clamp(direction.y, -1.0F, 1.0F)),
                         kMinimumPitch, kMaximumPitch);
    m_orbitDistance = (std::max)(Length(Subtract(m_position, m_pivot)), kMinimumOrbitDistance);
}

float EditorCamera::FitOrbitDistance(const float boundsRadius) const
{
    // Fit the bounding sphere inside the vertical FOV (plus a small
    // margin) instead of a fixed multiple of the radius: at the default
    // 45-degree FOV the old 2.5x distance was closer than the
    // 1/sin(22.5deg) ~= 2.61x needed for the sphere to fit, so wide
    // models were clipped in the import preview (and the main viewport).
    const float safeRadius =
        std::isfinite(boundsRadius) && boundsRadius > 0.0F ? boundsRadius : 1.0F;
    const float halfFovRadians = std::clamp(
        m_settings.fieldOfViewDegrees * 0.5F * kPi / 180.0F, 0.05F, 1.45F);
    const float fitDistance = safeRadius / std::sin(halfFovRadians);
    float orbitDistance = fitDistance * 1.08F;
    // Keep the bounding sphere inside the far plane: the fit distance sits
    // ~2.8 radii away, which for large-unit models (e.g. centimeter FBX
    // exports against the default 500-unit far clip) can push the whole
    // model past the far plane and make it vanish instead of just clip.
    const float farLimit = m_settings.farClip - safeRadius;
    if (farLimit > kMinimumOrbitDistance)
        orbitDistance = (std::min)(orbitDistance, farLimit);
    // Keep the nearest sphere point in front of the near plane as well
    // (tiny-unit models against the default 0.05 near clip).
    orbitDistance =
        (std::max)(orbitDistance, safeRadius + m_settings.nearClip * 2.0F);
    return (std::max)(orbitDistance, kMinimumOrbitDistance);
}

void EditorCamera::Focus(const Vec3 pivot, const float boundsRadius)
{
    m_focusTargetPivot = pivot;
    m_orbitDistance = FitOrbitDistance(boundsRadius);
    m_focusTargetPosition = Subtract(m_focusTargetPivot, Multiply(Forward(), m_orbitDistance));
    m_focusAnimating = true;
}

void EditorCamera::FocusImmediate(const Vec3 pivot, const float boundsRadius)
{
    m_pivot = pivot;
    m_focusTargetPivot = pivot;
    m_orbitDistance = FitOrbitDistance(boundsRadius);
    UpdateOrbitPosition();
    m_focusTargetPosition = m_position;
    m_velocity = {};
    m_focusAnimating = false;
}

void EditorCamera::ToggleProjection()
{
    m_projectionTarget = m_projectionTarget < 0.5F ? 1.0F : 0.0F;
    m_projection = m_projectionTarget > 0.5F
        ? CameraProjection::Orthographic : CameraProjection::Perspective;
}

void EditorCamera::Reset()
{
    m_position = {0.0F, 1.5F, 6.0F};
    m_pivot = {};
    m_velocity = {};
    m_yaw = 0.0F;
    m_pitch = -0.22F;
    m_orbitDistance = 6.2F;
    m_flying = false;
    m_orbiting = false;
    m_panning = false;
    m_panUsesLeftButton = false;
    m_dollying = false;
    m_focusAnimating = false;
    m_projectionBlend = 0.0F;
    m_projectionTarget = 0.0F;
    m_projection = CameraProjection::Perspective;
}

void EditorCamera::ApplyZoom(const float wheelDelta)
{
    if (m_projection == CameraProjection::Orthographic) {
        m_settings.orthographicSize = std::clamp(
            m_settings.orthographicSize * std::exp(-wheelDelta * m_settings.zoomSensitivity),
            0.05F, 10000.0F);
        return;
    }
    m_orbitDistance = (std::max)(
        kMinimumOrbitDistance,
        m_orbitDistance * std::exp(-wheelDelta * m_settings.zoomSensitivity));
    UpdateOrbitPosition();
}

void EditorCamera::UpdateOrbitPosition()
{
    m_position = Subtract(m_pivot, Multiply(Forward(), m_orbitDistance));
}

void EditorCamera::Update(const CameraInput& input)
{
    const float deltaTime = std::clamp(input.deltaTime, 0.0F, 0.1F);
    m_speedOverlayTimer = (std::max)(0.0F, m_speedOverlayTimer - deltaTime);
    const float projectionBlend = 1.0F - std::exp(-m_settings.acceleration * deltaTime);
    m_projectionBlend += (m_projectionTarget - m_projectionBlend) * projectionBlend;
    if (m_flying && !input.rightDown)
        m_flying = false;
    if (m_dollying && !input.rightDown)
        m_dollying = false;
    if (m_orbiting && !input.leftDown)
        m_orbiting = false;
    if (m_panning && (m_panUsesLeftButton ? !input.leftDown : !input.middleDown))
        m_panning = false;

    const bool blockedByGizmo = input.gizmoOver || input.gizmoUsing;
    const bool canStart = input.viewportHovered && !blockedByGizmo;
    if (input.rightPressed && canStart) {
        if (input.alt)
            m_dollying = true;
        else
            m_flying = true;
    }
    if (input.alt && input.leftPressed && canStart && !input.control && !input.handTool)
        m_orbiting = true;
    if ((input.middlePressed || (input.alt && input.control && input.leftPressed) ||
         (input.handTool && input.leftPressed)) && canStart) {
        m_panning = true;
        m_panUsesLeftButton = !input.middleDown;
    }

    const float horizontalDelta = m_settings.invertX ? -input.mouseDeltaX : input.mouseDeltaX;
    const float verticalDelta = m_settings.invertY ? input.mouseDeltaY : -input.mouseDeltaY;
    if (m_flying) {
        m_yaw += horizontalDelta * m_settings.mouseSensitivity;
        m_pitch = std::clamp(m_pitch + verticalDelta * m_settings.mouseSensitivity,
                              kMinimumPitch, kMaximumPitch);

        if (input.scroll != 0.0F) {
            SetSpeed(m_settings.moveSpeed * std::exp(input.scroll * m_settings.zoomSensitivity));
        }

        Vec3 direction{};
        direction = Add(direction, Multiply(Forward(), input.moveForward ? 1.0F : 0.0F));
        direction = Add(direction, Multiply(Forward(), input.moveBackward ? -1.0F : 0.0F));
        direction = Add(direction, Multiply(Right(), input.moveRight ? 1.0F : 0.0F));
        direction = Add(direction, Multiply(Right(), input.moveLeft ? -1.0F : 0.0F));
        direction.y += input.moveUp ? 1.0F : 0.0F;
        direction.y -= input.moveDown ? 1.0F : 0.0F;
        direction = Normalize(direction);
        float speedScale = input.shift ? 2.0F : 1.0F;
        if (input.control || input.alt)
            speedScale *= 0.25F;
        const Vec3 targetVelocity = Multiply(direction, m_settings.moveSpeed * speedScale);
        if (m_settings.smoothing) {
            const float blend = 1.0F - std::exp(-m_settings.acceleration * deltaTime);
            m_velocity = Add(m_velocity, Multiply(Subtract(targetVelocity, m_velocity), blend));
        } else {
            m_velocity = targetVelocity;
        }
        m_position = Add(m_position, Multiply(m_velocity, deltaTime));
        m_orbitDistance = (std::max)(Length(Subtract(m_position, m_pivot)), kMinimumOrbitDistance);
    } else {
        m_velocity = {};
        if (input.viewportHovered && input.scroll != 0.0F)
            ApplyZoom(input.scroll);
    }

    if (m_orbiting) {
        m_yaw += horizontalDelta * m_settings.orbitSensitivity;
        m_pitch = std::clamp(m_pitch + verticalDelta * m_settings.orbitSensitivity,
                              kMinimumPitch, kMaximumPitch);
        UpdateOrbitPosition();
    }

    if (m_dollying) {
        ApplyZoom(-input.mouseDeltaY * 0.02F);
    }

    if (m_focusAnimating) {
        const float blend = 1.0F - std::exp(-m_settings.acceleration * deltaTime);
        m_position = Add(m_position, Multiply(Subtract(m_focusTargetPosition, m_position), blend));
        m_pivot = Add(m_pivot, Multiply(Subtract(m_focusTargetPivot, m_pivot), blend));
        if (Length(Subtract(m_focusTargetPosition, m_position)) < 0.01F &&
            Length(Subtract(m_focusTargetPivot, m_pivot)) < 0.01F) {
            m_position = m_focusTargetPosition;
            m_pivot = m_focusTargetPivot;
            m_focusAnimating = false;
        }
    }

    if (m_panning) {
        const float viewportHeight = (std::max)(input.viewportHeight, 1.0F);
        const float viewScale = m_projection == CameraProjection::Orthographic
            ? m_settings.orthographicSize * 2.0F
            : m_orbitDistance;
        const float worldUnitsPerPixel = viewScale * m_settings.panSensitivity / viewportHeight;
        const Vec3 delta = Add(Multiply(Right(), -input.mouseDeltaX * worldUnitsPerPixel),
                               Multiply(Up(), input.mouseDeltaY * worldUnitsPerPixel));
        m_position = Add(m_position, delta);
        m_pivot = Add(m_pivot, delta);
    }
}

} // namespace eg::editor
