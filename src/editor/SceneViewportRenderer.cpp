#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/editor/SceneTransform.hpp>
#include <eg/engine/MeshGeometry.hpp>

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace eg::editor {
namespace {
using namespace DirectX;

bool RayBox(XMFLOAT3 origin, XMFLOAT3 direction, XMFLOAT3 minimum, XMFLOAT3 maximum,
            float& hit)
{
    float nearT = 0.0F;
    float farT = FLT_MAX;
    const float origins[] = {origin.x, origin.y, origin.z};
    const float directions[] = {direction.x, direction.y, direction.z};
    const float minimums[] = {minimum.x, minimum.y, minimum.z};
    const float maximums[] = {maximum.x, maximum.y, maximum.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(directions[axis]) < 1.0e-6F) {
            if (origins[axis] < minimums[axis] || origins[axis] > maximums[axis])
                return false;
            continue;
        }
        float first = (minimums[axis] - origins[axis]) / directions[axis];
        float second = (maximums[axis] - origins[axis]) / directions[axis];
        if (first > second)
            std::swap(first, second);
        nearT = (std::max)(nearT, first);
        farT = (std::min)(farT, second);
        if (nearT > farT)
            return false;
    }
    hit = nearT;
    return farT >= 0.0F;
}

bool RaySphere(XMFLOAT3 origin, XMFLOAT3 direction, XMFLOAT3 center, float radius,
               float& hit)
{
    const float x = origin.x - center.x;
    const float y = origin.y - center.y;
    const float z = origin.z - center.z;
    const float b = x * direction.x + y * direction.y + z * direction.z;
    const float c = x * x + y * y + z * z - radius * radius;
    const float discriminant = b * b - c;
    if (discriminant < 0.0F)
        return false;
    const float nearHit = -b - std::sqrt(discriminant);
    hit = nearHit >= 0.0F ? nearHit : -b + std::sqrt(discriminant);
    return hit >= 0.0F;
}

bool RayCylinder(XMFLOAT3 origin, XMFLOAT3 direction, float& hit)
{
    float nearest = FLT_MAX;
    const float a = direction.x * direction.x + direction.z * direction.z;
    if (a > 1.0e-6F) {
        const float b = origin.x * direction.x + origin.z * direction.z;
        const float c = origin.x * origin.x + origin.z * origin.z - 0.25F;
        const float discriminant = b * b - a * c;
        if (discriminant >= 0.0F) {
            const float root = std::sqrt(discriminant);
            const float candidates[] = {(-b - root) / a, (-b + root) / a};
            for (const float candidate : candidates) {
                const float y = origin.y + candidate * direction.y;
                if (candidate >= 0.0F && y >= -0.5F && y <= 0.5F)
                    nearest = (std::min)(nearest, candidate);
            }
        }
    }
    if (std::abs(direction.y) > 1.0e-6F) {
        for (const float capY : {-0.5F, 0.5F}) {
            const float candidate = (capY - origin.y) / direction.y;
            const float x = origin.x + candidate * direction.x;
            const float z = origin.z + candidate * direction.z;
            if (candidate >= 0.0F && x * x + z * z <= 0.25F)
                nearest = (std::min)(nearest, candidate);
        }
    }
    hit = nearest;
    return nearest < FLT_MAX;
}

bool RayCapsule(XMFLOAT3 origin, XMFLOAT3 direction, float& hit)
{
    float nearest = FLT_MAX;
    const float a = direction.x * direction.x + direction.z * direction.z;
    if (a > 1.0e-6F) {
        const float b = origin.x * direction.x + origin.z * direction.z;
        const float c = origin.x * origin.x + origin.z * origin.z - 0.25F;
        const float discriminant = b * b - a * c;
        if (discriminant >= 0.0F) {
            const float first = (-b - std::sqrt(discriminant)) / a;
            const float second = (-b + std::sqrt(discriminant)) / a;
            const float firstY = origin.y + first * direction.y;
            const float secondY = origin.y + second * direction.y;
            if (first >= 0.0F && firstY >= -0.5F && firstY <= 0.5F)
                nearest = first;
            else if (second >= 0.0F && secondY >= -0.5F && secondY <= 0.5F)
                nearest = second;
        }
    }
    float capHit = 0.0F;
    if (RaySphere(origin, direction, {0.0F, -0.5F, 0.0F}, 0.5F, capHit))
        nearest = (std::min)(nearest, capHit);
    if (RaySphere(origin, direction, {0.0F, 0.5F, 0.0F}, 0.5F, capHit))
        nearest = (std::min)(nearest, capHit);
    hit = nearest;
    return nearest < FLT_MAX;
}

} // namespace

bool LocalBounds(const SceneObject& object, const ModelBoundsProvider& boundsProvider,
                 Vec3& boundsMin, Vec3& boundsMax)
{
    switch (object.type) {
    case ObjectType::Cube:
    case ObjectType::Sphere:
    case ObjectType::Cylinder:
        boundsMin = {-0.5F, -0.5F, -0.5F};
        boundsMax = {0.5F, 0.5F, 0.5F};
        return true;
    case ObjectType::Capsule:
        boundsMin = {-0.5F, -1.0F, -0.5F};
        boundsMax = {0.5F, 1.0F, 0.5F};
        return true;
    case ObjectType::Plane:
        boundsMin = {-0.5F, -0.01F, -0.5F};
        boundsMax = {0.5F, 0.01F, 0.5F};
        return true;
    case ObjectType::Cone:
    case ObjectType::Torus:
    case ObjectType::Pyramid: {
        const float halfX = (std::max)(object.shape.dimensions.x, 0.001F) * 0.5F;
        const float halfY = (std::max)(object.shape.dimensions.y, 0.001F) * 0.5F;
        const float halfZ = (std::max)(object.shape.dimensions.z, 0.001F) * 0.5F;
        boundsMin = {-halfX, -halfY, -halfZ};
        boundsMax = {halfX, halfY, halfZ};
        return true;
    }
    case ObjectType::Mesh:
        if (MeshLocalBounds(object.mesh, boundsMin, boundsMax)) return true;
        boundsMin = {-0.5F, -0.5F, -0.5F};
        boundsMax = {0.5F, 0.5F, 0.5F};
        return true;
    case ObjectType::Model:
        if (boundsProvider && boundsProvider(object, boundsMin, boundsMax) &&
            boundsMin.x <= boundsMax.x && boundsMin.y <= boundsMax.y &&
            boundsMin.z <= boundsMax.z)
            return true;
        boundsMin = {-0.5F, -0.5F, -0.5F};
        boundsMax = {0.5F, 0.5F, 0.5F};
        return true;
    case ObjectType::Count:
        return false;
    }
    return false;
}

bool WorldBounds(const SceneObject& object, const ModelBoundsProvider& boundsProvider,
                 Vec3& center, float& radius)
{
    Vec3 boundsMin{};
    Vec3 boundsMax{};
    if (!LocalBounds(object, boundsProvider, boundsMin, boundsMax))
        return false;
    const XMMATRIX world = WorldMatrix(object.transform);
    Vec3 worldMin{FLT_MAX, FLT_MAX, FLT_MAX};
    Vec3 worldMax{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (int corner = 0; corner < 8; ++corner) {
        const XMVECTOR local = XMVectorSet(
            (corner & 1) != 0 ? boundsMax.x : boundsMin.x,
            (corner & 2) != 0 ? boundsMax.y : boundsMin.y,
            (corner & 4) != 0 ? boundsMax.z : boundsMin.z, 1.0F);
        XMFLOAT3 transformed{};
        XMStoreFloat3(&transformed, XMVector3TransformCoord(local, world));
        worldMin.x = (std::min)(worldMin.x, transformed.x);
        worldMin.y = (std::min)(worldMin.y, transformed.y);
        worldMin.z = (std::min)(worldMin.z, transformed.z);
        worldMax.x = (std::max)(worldMax.x, transformed.x);
        worldMax.y = (std::max)(worldMax.y, transformed.y);
        worldMax.z = (std::max)(worldMax.z, transformed.z);
    }
    center = {(worldMin.x + worldMax.x) * 0.5F, (worldMin.y + worldMax.y) * 0.5F,
              (worldMin.z + worldMax.z) * 0.5F};
    const float dx = worldMax.x - worldMin.x;
    const float dy = worldMax.y - worldMin.y;
    const float dz = worldMax.z - worldMin.z;
    radius = 0.5F * std::sqrt(dx * dx + dy * dy + dz * dz);
    return std::isfinite(radius);
}

void SceneViewportRenderer::UpdateCameraState(const EditorCamera& camera, float width,
                                               float height)
{
    width = (std::max)(width, 1.0F);
    height = (std::max)(height, 1.0F);
    const Vec3 position = camera.Position();
    const Vec3 forward = camera.Forward();
    const XMMATRIX view = XMMatrixLookToLH(
        XMVectorSet(position.x, position.y, position.z, 1.0F),
        XMVectorSet(forward.x, forward.y, forward.z, 0.0F),
        XMVectorSet(0.0F, 1.0F, 0.0F, 0.0F));
    const CameraSettings& settings = camera.Settings();
    const float aspect = width / height;
    const XMMATRIX perspective = XMMatrixPerspectiveFovLH(
        XMConvertToRadians(settings.fieldOfViewDegrees), aspect, settings.nearClip,
        settings.farClip);
    const XMMATRIX orthographic = XMMatrixOrthographicLH(
        settings.orthographicSize * aspect, settings.orthographicSize, settings.nearClip,
        settings.farClip);
    const float blend = camera.ProjectionBlend();
    const XMMATRIX projection = perspective * (1.0F - blend) + orthographic * blend;

    XMStoreFloat4x4(&m_view, view);
    XMStoreFloat4x4(&m_projection, projection);
    m_cameraPosition = {position.x, position.y, position.z};
    m_orthographic = camera.Projection() == CameraProjection::Orthographic;
}

bool SceneViewportRenderer::ProjectToScreen(const Vec3 world, const float viewportX,
                                            const float viewportY, const float width,
                                            const float height, Vec3& screen) const
{
    if (width <= 0.0F || height <= 0.0F)
        return false;
    using namespace DirectX;
    const XMMATRIX viewProjection = XMLoadFloat4x4(&m_view) * XMLoadFloat4x4(&m_projection);
    XMFLOAT4 clip{};
    XMStoreFloat4(&clip, XMVector4Transform(
        XMVectorSet(world.x, world.y, world.z, 1.0F), viewProjection));
    if (clip.w <= 1.0e-5F)
        return false;
    const float x = clip.x / clip.w;
    const float y = clip.y / clip.w;
    const float z = clip.z / clip.w;
    if (z < 0.0F || z > 1.0F)
        return false;
    screen = {viewportX + (x + 1.0F) * width * 0.5F,
              viewportY + (1.0F - y) * height * 0.5F, z};
    return true;
}

bool SceneViewportRenderer::IntersectGroundPlane(const float screenX, const float screenY,
                                                  const float viewportX, const float viewportY,
                                                  const float width, const float height,
                                                  Vec3& position) const
{
    if (width <= 0.0F || height <= 0.0F) return false;
    const float ndcX = ((screenX - viewportX) / width) * 2.0F - 1.0F;
    const float ndcY = 1.0F - ((screenY - viewportY) / height) * 2.0F;
    const XMMATRIX view = XMLoadFloat4x4(&m_view);
    const XMMATRIX inverseView = XMMatrixInverse(nullptr, view);
    const XMVECTOR viewDirection = XMVector3Normalize(
        XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 1.0F, 0.0F));
    const XMVECTOR viewOrigin = m_orthographic
        ? XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 0.0F, 1.0F)
        : XMVectorZero();
    const XMVECTOR worldOrigin = m_orthographic
        ? XMVector3TransformCoord(viewOrigin, inverseView)
        : XMVectorSet(m_cameraPosition.x, m_cameraPosition.y, m_cameraPosition.z, 1.0F);
    const XMVECTOR worldDirection = XMVector3Normalize(
        XMVector3TransformNormal(viewDirection, inverseView));
    XMFLOAT3 origin{};
    XMFLOAT3 direction{};
    XMStoreFloat3(&origin, worldOrigin);
    XMStoreFloat3(&direction, worldDirection);
    if (std::abs(direction.y) < 1.0e-6F) return false;
    const float distance = -origin.y / direction.y;
    if (!std::isfinite(distance) || distance < 0.0F) return false;
    position = {origin.x + direction.x * distance, 0.0F,
                origin.z + direction.z * distance};
    return std::isfinite(position.x) && std::isfinite(position.z);
}

std::uint64_t SceneViewportRenderer::Pick(const Scene& scene, float screenX, float screenY,
                                          float viewportX, float viewportY, float width,
                                          float height,
                                          const ModelBoundsProvider& boundsProvider) const
{
    if (width <= 0.0F || height <= 0.0F)
        return 0;
    const float ndcX = ((screenX - viewportX) / width) * 2.0F - 1.0F;
    const float ndcY = 1.0F - ((screenY - viewportY) / height) * 2.0F;
    const XMMATRIX view = XMLoadFloat4x4(&m_view);
    const XMMATRIX inverseView = XMMatrixInverse(nullptr, view);
    const XMVECTOR viewDirection = XMVector3Normalize(
        XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 1.0F, 0.0F));
    const XMVECTOR viewOrigin = m_orthographic
        ? XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 0.0F, 1.0F)
        : XMVectorZero();
    const XMVECTOR worldOrigin = m_orthographic
        ? XMVector3TransformCoord(viewOrigin, inverseView)
        : XMVectorSet(m_cameraPosition.x, m_cameraPosition.y, m_cameraPosition.z, 1.0F);
    const XMVECTOR worldDirection = XMVector3Normalize(
        XMVector3TransformNormal(viewDirection, inverseView));
    float nearestWorld = FLT_MAX;
    std::uint64_t selected = 0;
    for (const SceneObject& object : scene.Objects()) {
        const Transform& transform = object.transform;
        if (std::abs(transform.scale.x) < 1.0e-6F ||
            std::abs(transform.scale.y) < 1.0e-6F ||
            std::abs(transform.scale.z) < 1.0e-6F)
            continue;
        const XMMATRIX world = WorldMatrix(transform);
        const XMMATRIX inverseWorld = XMMatrixInverse(nullptr, world);
        XMFLOAT3 localOrigin{};
        XMFLOAT3 localDirection{};
        XMStoreFloat3(&localOrigin, XMVector3TransformCoord(worldOrigin, inverseWorld));
        XMStoreFloat3(&localDirection,
                      XMVector3Normalize(XMVector3TransformNormal(worldDirection, inverseWorld)));
        float localHit = 0.0F;
        Vec3 boundsMin{};
        Vec3 boundsMax{};
        const bool haveBounds = LocalBounds(object, boundsProvider, boundsMin, boundsMax);
        bool hit = false;
        switch (object.type) {
        case ObjectType::Cube:
        case ObjectType::Plane:
        case ObjectType::Cone:
        case ObjectType::Torus:
        case ObjectType::Pyramid:
        case ObjectType::Mesh:
        case ObjectType::Model:
            hit = haveBounds &&
                  RayBox(localOrigin, localDirection,
                         {boundsMin.x, boundsMin.y, boundsMin.z},
                         {boundsMax.x, boundsMax.y, boundsMax.z}, localHit);
            break;
        case ObjectType::Cylinder:
            hit = RayCylinder(localOrigin, localDirection, localHit);
            break;
        case ObjectType::Sphere:
            hit = RaySphere(localOrigin, localDirection, {0.0F, 0.0F, 0.0F}, 0.5F,
                            localHit);
            break;
        case ObjectType::Capsule:
            hit = RayCapsule(localOrigin, localDirection, localHit);
            break;
        case ObjectType::Count:
            hit = false;
            break;
        }
        if (!hit)
            continue;
        const XMVECTOR localPoint = XMVectorSet(
            localOrigin.x + localDirection.x * localHit,
            localOrigin.y + localDirection.y * localHit,
            localOrigin.z + localDirection.z * localHit, 1.0F);
        const XMVECTOR worldPoint = XMVector3TransformCoord(localPoint, world);
        const float worldHit = XMVectorGetX(XMVector3Dot(
            XMVectorSubtract(worldPoint, worldOrigin), worldDirection));
        if (worldHit >= 0.0F && worldHit < nearestWorld) {
            nearestWorld = worldHit;
            selected = object.id;
        }
    }
    return selected;
}

std::vector<std::uint64_t> SceneViewportRenderer::SelectInRectangle(
    const Scene& scene, float left, float top, float right, float bottom,
    float viewportX, float viewportY, float width, float height,
    const ModelBoundsProvider& boundsProvider) const
{
    std::vector<std::uint64_t> selected;
    if (width <= 0.0F || height <= 0.0F) return selected;
    if (left > right) std::swap(left, right);
    if (top > bottom) std::swap(top, bottom);
    const XMMATRIX viewProjection = XMLoadFloat4x4(&m_view) * XMLoadFloat4x4(&m_projection);
    for (const SceneObject& object : scene.Objects()) {
        const Transform& transform = object.transform;
        const XMMATRIX world = WorldMatrix(transform);
        const XMMATRIX transformToClip = world * viewProjection;
        Vec3 boundsMin{};
        Vec3 boundsMax{};
        if (!LocalBounds(object, boundsProvider, boundsMin, boundsMax))
            continue;
        float minX = FLT_MAX;
        float minY = FLT_MAX;
        float maxX = -FLT_MAX;
        float maxY = -FLT_MAX;
        bool visible = true;
        for (int corner = 0; corner < 8; ++corner) {
            const float x = (corner & 1) != 0 ? boundsMax.x : boundsMin.x;
            const float y = (corner & 2) != 0 ? boundsMax.y : boundsMin.y;
            const float z = (corner & 4) != 0 ? boundsMax.z : boundsMin.z;
            const XMVECTOR clip = XMVector4Transform(XMVectorSet(x, y, z, 1.0F), transformToClip);
            const float w = XMVectorGetW(clip);
            if (w <= 1.0e-5F) {
                visible = false;
                break;
            }
            const float ndcX = XMVectorGetX(clip) / w;
            const float ndcY = XMVectorGetY(clip) / w;
            const float screenX = viewportX + (ndcX + 1.0F) * 0.5F * width;
            const float screenY = viewportY + (1.0F - ndcY) * 0.5F * height;
            minX = (std::min)(minX, screenX);
            minY = (std::min)(minY, screenY);
            maxX = (std::max)(maxX, screenX);
            maxY = (std::max)(maxY, screenY);
        }
        if (visible && maxX >= left && minX <= right && maxY >= top && minY <= bottom)
            selected.push_back(object.id);
    }
    return selected;
}

void SceneViewportRenderer::DrawViewGizmo(EditorCamera& camera, float viewportX,
                                           float viewportY, float viewportWidth)
{
    constexpr float gizmoSize = 112.0F;
    const Vec3 position = camera.Position();
    const Vec3 forward = camera.Forward();
    const XMVECTOR eye = XMVectorSet(position.x, position.y, position.z, 1.0F);
    const XMVECTOR direction = XMVectorSet(forward.x, forward.y, forward.z, 0.0F);
    const XMMATRIX view = XMMatrixLookToLH(eye, direction, XMVectorSet(0, 1, 0, 0));
    const ImVec2 location(viewportX + viewportWidth - gizmoSize - 10.0F,
                          viewportY + 10.0F);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    XMFLOAT4X4 viewStorage{};
    XMStoreFloat4x4(&viewStorage, view);
    ImGuizmo::ViewManipulate(&viewStorage._11, camera.OrbitDistance(), location,
                             ImVec2(gizmoSize, gizmoSize), IM_COL32(25, 29, 36, 210));
    m_viewGizmoHovered = ImGuizmo::IsViewManipulateHovered();
    const XMMATRIX manipulatedView = XMLoadFloat4x4(&viewStorage);
    const XMMATRIX inverseView = XMMatrixInverse(nullptr, manipulatedView);
    XMFLOAT3 newPosition{};
    XMStoreFloat3(&newPosition, inverseView.r[3]);
    const XMVECTOR newForwardVector = XMVector3Normalize(XMVector3TransformNormal(
        XMVectorSet(0.0F, 0.0F, 1.0F, 0.0F), inverseView));
    XMFLOAT3 newForward{};
    XMStoreFloat3(&newForward, newForwardVector);
    camera.SetPose({newPosition.x, newPosition.y, newPosition.z},
                   {newForward.x, newForward.y, newForward.z});
}

void SceneViewportRenderer::ApplySelectionTransform(SceneObject& object,
                                                       const SceneObject& primary,
                                                       const Transform& primaryBefore,
                                                       const Transform& objectBefore,
                                                       const Vec3 groupPivot)
{
    const Vec3 translationDelta{
        primary.transform.position.x - primaryBefore.position.x,
        primary.transform.position.y - primaryBefore.position.y,
        primary.transform.position.z - primaryBefore.position.z};
    const Vec3 previousOffset{objectBefore.position.x - groupPivot.x,
                              objectBefore.position.y - groupPivot.y,
                              objectBefore.position.z - groupPivot.z};
    const float scaleRatioX = primary.transform.scale.x /
        (std::abs(primaryBefore.scale.x) < 1.0e-5F ? 1.0F : primaryBefore.scale.x);
    const float scaleRatioY = primary.transform.scale.y /
        (std::abs(primaryBefore.scale.y) < 1.0e-5F ? 1.0F : primaryBefore.scale.y);
    const float scaleRatioZ = primary.transform.scale.z /
        (std::abs(primaryBefore.scale.z) < 1.0e-5F ? 1.0F : primaryBefore.scale.z);
    Transform rotationOnly{};
    rotationOnly.rotation = {
        primary.transform.rotation.x - primaryBefore.rotation.x,
        primary.transform.rotation.y - primaryBefore.rotation.y,
        primary.transform.rotation.z - primaryBefore.rotation.z};
    const XMMATRIX rotationDelta = WorldMatrix(rotationOnly);
    XMVECTOR offset = XMVectorSet(previousOffset.x * scaleRatioX,
                                  previousOffset.y * scaleRatioY,
                                  previousOffset.z * scaleRatioZ, 0.0F);
    offset = XMVector3TransformNormal(offset, rotationDelta);
    XMFLOAT3 rotatedOffset{};
    XMStoreFloat3(&rotatedOffset, offset);
    object.transform.position = {
        groupPivot.x + translationDelta.x + rotatedOffset.x,
        groupPivot.y + translationDelta.y + rotatedOffset.y,
        groupPivot.z + translationDelta.z + rotatedOffset.z};
    object.transform.rotation = {
        objectBefore.rotation.x + primary.transform.rotation.x - primaryBefore.rotation.x,
        objectBefore.rotation.y + primary.transform.rotation.y - primaryBefore.rotation.y,
        objectBefore.rotation.z + primary.transform.rotation.z - primaryBefore.rotation.z};
    object.transform.scale = {objectBefore.scale.x * scaleRatioX,
                              objectBefore.scale.y * scaleRatioY,
                              objectBefore.scale.z * scaleRatioZ};
}

bool SceneViewportRenderer::Manipulate(SceneObject& object, float viewportX, float viewportY,
                                       float width, float height, int operation,
                                       bool localSpace, bool snapEnabled, float moveSnap,
                                       float rotateSnap, float scaleSnap)
{
    if (width <= 0.0F || height <= 0.0F)
        return false;
    const Transform& transform = object.transform;
    const XMMATRIX world = WorldMatrix(transform);
    XMFLOAT4X4 objectMatrix{};
    XMStoreFloat4x4(&objectMatrix, world);
    ImGuizmo::SetOrthographic(m_orthographic);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(viewportX, viewportY, width, height);
    const float translationSnap[] = {moveSnap, moveSnap, moveSnap};
    const float rotationSnap[] = {rotateSnap, rotateSnap, rotateSnap};
    const float scalingSnap[] = {scaleSnap, scaleSnap, scaleSnap};
    const float* snap = operation == ImGuizmo::ROTATE ? rotationSnap
        : operation == ImGuizmo::SCALE ? scalingSnap : translationSnap;
    const bool changed = ImGuizmo::Manipulate(
        &m_view._11, &m_projection._11, static_cast<ImGuizmo::OPERATION>(operation),
        localSpace ? ImGuizmo::LOCAL : ImGuizmo::WORLD, &objectMatrix._11, nullptr,
        snapEnabled ? snap : nullptr);
    if (changed) {
        float translation[3]{};
        float rotation[3]{};
        float scale[3]{};
        ImGuizmo::DecomposeMatrixToComponents(&objectMatrix._11, translation, rotation, scale);
        object.transform.position = {translation[0], translation[1], translation[2]};
        object.transform.rotation = {rotation[0], rotation[1], rotation[2]};
        object.transform.scale = {scale[0], scale[1], scale[2]};
    }
    return changed;
}

namespace {

bool PointInPolygon(const float x, const float y,
                    const std::vector<Vec3>& points)
{
    bool inside = false;
    for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
        const Vec3& a = points[i];
        const Vec3& b = points[j];
        const bool crosses = ((a.y > y) != (b.y > y)) &&
            (x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x);
        if (crosses) inside = !inside;
    }
    return inside;
}

float DistanceToSegment(const float x, const float y, const Vec3& a, const Vec3& b)
{
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float lengthSquared = dx * dx + dy * dy;
    float t = lengthSquared > 1.0e-6F
        ? ((x - a.x) * dx + (y - a.y) * dy) / lengthSquared
        : 0.0F;
    t = (std::max)(0.0F, (std::min)(1.0F, t));
    const float px = a.x + dx * t;
    const float py = a.y + dy * t;
    return std::sqrt((x - px) * (x - px) + (y - py) * (y - py));
}

} // namespace

bool SceneViewportRenderer::PickMeshElement(
    const SceneObject& object, const MeshElementKind kind, const float screenX,
    const float screenY, const float viewportX, const float viewportY,
    const float width, const float height, std::uint32_t& elementA,
    std::uint32_t& elementB) const
{
    elementA = 0;
    elementB = 0;
    if (object.type != ObjectType::Mesh || object.mesh.Empty() ||
        width <= 0.0F || height <= 0.0F)
        return false;
    const XMMATRIX world = WorldMatrix(object.transform);
    const auto project = [&](const Vec3& local, Vec3& screen) {
        XMFLOAT3 transformed{};
        XMStoreFloat3(&transformed,
            XMVector3TransformCoord(XMVectorSet(local.x, local.y, local.z, 1.0F), world));
        return ProjectToScreen({transformed.x, transformed.y, transformed.z},
                               viewportX, viewportY, width, height, screen);
    };
    if (kind == MeshElementKind::Vertex) {
        float nearest = 12.0F * 12.0F;
        bool found = false;
        for (std::size_t index = 0; index < object.mesh.vertices.size(); ++index) {
            Vec3 screen{};
            if (!project(object.mesh.vertices[index], screen)) continue;
            const float dx = screen.x - screenX;
            const float dy = screen.y - screenY;
            const float distance = dx * dx + dy * dy;
            if (distance <= nearest) {
                nearest = distance;
                elementA = static_cast<std::uint32_t>(index);
                found = true;
            }
        }
        return found;
    }
    if (kind == MeshElementKind::Edge) {
        float nearest = 8.0F;
        bool found = false;
        for (const MeshEdge& edge : MeshEdges(object.mesh)) {
            Vec3 a{};
            Vec3 b{};
            if (!project(object.mesh.vertices[edge.first], a) ||
                !project(object.mesh.vertices[edge.second], b))
                continue;
            const float distance = DistanceToSegment(screenX, screenY, a, b);
            if (distance <= nearest) {
                nearest = distance;
                elementA = edge.first;
                elementB = edge.second;
                found = true;
            }
        }
        return found;
    }
    std::vector<Vec3> polygon;
    float nearest = FLT_MAX;
    bool found = false;
    for (std::size_t faceIndex = 0; faceIndex < object.mesh.faces.size(); ++faceIndex) {
        const MeshFace& face = object.mesh.faces[faceIndex];
        polygon.clear();
        bool visible = true;
        float depth = 0.0F;
        for (const std::uint32_t vertex : face.indices) {
            Vec3 screen{};
            if (!project(object.mesh.vertices[vertex], screen)) {
                visible = false;
                break;
            }
            polygon.push_back(screen);
            depth += screen.z;
        }
        if (!visible || polygon.size() < 3) continue;
        depth /= static_cast<float>(polygon.size());
        if (PointInPolygon(screenX, screenY, polygon) && depth < nearest) {
            nearest = depth;
            elementA = static_cast<std::uint32_t>(faceIndex);
            found = true;
        }
    }
    return found;
}

bool SceneViewportRenderer::IntersectViewPlane(
    const float screenX, const float screenY, const Vec3 planePoint,
    const float viewportX, const float viewportY, const float width,
    const float height, Vec3& hit) const
{
    if (width <= 0.0F || height <= 0.0F) return false;
    const float ndcX = ((screenX - viewportX) / width) * 2.0F - 1.0F;
    const float ndcY = 1.0F - ((screenY - viewportY) / height) * 2.0F;
    const XMMATRIX view = XMLoadFloat4x4(&m_view);
    const XMMATRIX inverseView = XMMatrixInverse(nullptr, view);
    const XMVECTOR viewDirection = XMVector3Normalize(
        XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 1.0F, 0.0F));
    const XMVECTOR viewOrigin = m_orthographic
        ? XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 0.0F, 1.0F)
        : XMVectorZero();
    const XMVECTOR worldOrigin = m_orthographic
        ? XMVector3TransformCoord(viewOrigin, inverseView)
        : XMVectorSet(m_cameraPosition.x, m_cameraPosition.y, m_cameraPosition.z, 1.0F);
    const XMVECTOR worldDirection = XMVector3Normalize(
        XMVector3TransformNormal(viewDirection, inverseView));
    XMFLOAT3 origin{};
    XMFLOAT3 direction{};
    XMFLOAT3 normal{};
    XMStoreFloat3(&origin, worldOrigin);
    XMStoreFloat3(&direction, worldDirection);
    const XMVECTOR cameraForward = XMVector3Normalize(
        XMVector3TransformNormal(XMVectorSet(0.0F, 0.0F, 1.0F, 0.0F), inverseView));
    XMStoreFloat3(&normal, cameraForward);
    const float denominator = direction.x * normal.x + direction.y * normal.y +
                              direction.z * normal.z;
    if (std::abs(denominator) < 1.0e-6F) return false;
    const float distance = ((planePoint.x - origin.x) * normal.x +
                            (planePoint.y - origin.y) * normal.y +
                            (planePoint.z - origin.z) * normal.z) / denominator;
    hit = {origin.x + direction.x * distance, origin.y + direction.y * distance,
           origin.z + direction.z * distance};
    return std::isfinite(hit.x) && std::isfinite(hit.y) && std::isfinite(hit.z);
}

Vec3 SceneViewportRenderer::WorldDeltaToLocal(const SceneObject& object,
                                              const Vec3 delta) const
{
    const XMMATRIX world = WorldMatrix(object.transform);
    const XMMATRIX inverse = XMMatrixInverse(nullptr, world);
    XMFLOAT3 local{};
    XMStoreFloat3(&local, XMVector3TransformNormal(
        XMVectorSet(delta.x, delta.y, delta.z, 0.0F), inverse));
    return {local.x, local.y, local.z};
}

} // namespace eg::editor
