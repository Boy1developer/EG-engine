#include <eg/engine/Light.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <cmath>

namespace eg {
namespace {

constexpr float kPi = 3.14159265359F;
constexpr float kMinimumHalfExtent = 0.5F;

float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float Length(const Vec3& value)
{
    return std::sqrt(Dot(value, value));
}

Vec3 Add(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Subtract(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 ScaleBy(const Vec3& value, const float scale)
{
    return {value.x * scale, value.y * scale, value.z * scale};
}

float ClampFloat(const float value, const float minimum, const float maximum)
{
    return (std::max)(minimum, (std::min)(maximum, value));
}

float DegToRad(const float degrees)
{
    return degrees * kPi / 180.0F;
}

float RadToDeg(const float radians)
{
    return radians * 180.0F / kPi;
}

// Row-vector axis rotations (the same application order as the editor
// world matrix: X first, then Y, then Z).
Vec3 RotateAroundX(const Vec3& value, const float degrees)
{
    const float radians = DegToRad(degrees);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {value.x, value.y * cosine - value.z * sine,
            value.y * sine + value.z * cosine};
}

Vec3 RotateAroundY(const Vec3& value, const float degrees)
{
    const float radians = DegToRad(degrees);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {value.x * cosine + value.z * sine, value.y,
            -value.x * sine + value.z * cosine};
}

Vec3 RotateAroundZ(const Vec3& value, const float degrees)
{
    const float radians = DegToRad(degrees);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {value.x * cosine - value.y * sine,
            value.x * sine + value.y * cosine, value.z};
}

} // namespace

Vec3 NormalizeOr(const Vec3& value, const Vec3& fallback)
{
    const float length = Length(value);
    if (!(length > 1.0e-8F) || !std::isfinite(length))
        return fallback;
    return ScaleBy(value, 1.0F / length);
}

Vec3 DirectionFromEulerDegrees(const Vec3& rotationDegrees)
{
    Vec3 direction{0.0F, 0.0F, 1.0F};
    direction = RotateAroundX(direction, rotationDegrees.x);
    direction = RotateAroundY(direction, rotationDegrees.y);
    direction = RotateAroundZ(direction, rotationDegrees.z);
    return direction;
}

Vec3 EulerDegreesFromDirection(const Vec3& direction)
{
    const Vec3 normalized = NormalizeOr(direction, {0.0F, 0.0F, 0.0F});
    if (normalized == Vec3{})
        return {};
    // With roll = 0 the travel direction is
    // (cos(pitch) * sin(yaw), -sin(pitch), cos(pitch) * cos(yaw)).
    const float pitch = std::asin(ClampFloat(-normalized.y, -1.0F, 1.0F));
    const float yaw = std::atan2(normalized.x, normalized.z);
    return {RadToDeg(pitch), RadToDeg(yaw), 0.0F};
}

HemisphereAmbient CombineHemisphereLights(const std::vector<HemisphereLight>& lights)
{
    HemisphereAmbient combined{};
    for (const HemisphereLight& light : lights) {
        if (!light.enabled)
            continue;
        const Vec3 up = NormalizeOr(light.up, {0.0F, 1.0F, 0.0F});
        const Vec3 halfSum = ScaleBy(Add(light.skyColor, light.groundColor),
                                     0.5F * light.intensity);
        const Vec3 spread = ScaleBy(Subtract(light.skyColor, light.groundColor),
                                    0.5F * light.intensity);
        combined.termA = Add(combined.termA, halfSum);
        combined.columnX = Add(combined.columnX, ScaleBy(spread, up.x));
        combined.columnY = Add(combined.columnY, ScaleBy(spread, up.y));
        combined.columnZ = Add(combined.columnZ, ScaleBy(spread, up.z));
    }
    return combined;
}

ShadowCameraFit FitShadowCamera(const Vec3& boundsMin, const Vec3& boundsMax,
                                const Vec3& lightTravelDirection,
                                const std::uint32_t shadowMapSize)
{
    ShadowCameraFit fit{};
    const Vec3 fallback{0.57735027F, -0.57735027F, 0.57735027F};
    fit.travelDirection = NormalizeOr(lightTravelDirection, fallback);

    Vec3 upHint{0.0F, 1.0F, 0.0F};
    if (std::abs(Dot(fit.travelDirection, upHint)) > 0.9F)
        upHint = {1.0F, 0.0F, 0.0F};
    fit.right = NormalizeOr(Cross(upHint, fit.travelDirection), {1.0F, 0.0F, 0.0F});
    fit.up = NormalizeOr(Cross(fit.travelDirection, fit.right), upHint);

    const Vec3 boundsCenter = ScaleBy(Add(boundsMin, boundsMax), 0.5F);
    float minX = 0.0F;
    float maxX = 0.0F;
    float minY = 0.0F;
    float maxY = 0.0F;
    float minZ = 0.0F;
    float maxZ = 0.0F;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 point{(corner & 1) != 0 ? boundsMax.x : boundsMin.x,
                         (corner & 2) != 0 ? boundsMax.y : boundsMin.y,
                         (corner & 4) != 0 ? boundsMax.z : boundsMin.z};
        const Vec3 relative = Subtract(point, boundsCenter);
        const float x = Dot(relative, fit.right);
        const float y = Dot(relative, fit.up);
        const float z = Dot(relative, fit.travelDirection);
        if (corner == 0) {
            minX = maxX = x;
            minY = maxY = y;
            minZ = maxZ = z;
        } else {
            minX = (std::min)(minX, x);
            maxX = (std::max)(maxX, x);
            minY = (std::min)(minY, y);
            maxY = (std::max)(maxY, y);
            minZ = (std::min)(minZ, z);
            maxZ = (std::max)(maxZ, z);
        }
    }

    fit.halfWidth = (std::max)((maxX - minX) * 0.5F, kMinimumHalfExtent);
    fit.halfHeight = (std::max)((maxY - minY) * 0.5F, kMinimumHalfExtent);
    const float halfDepth = (std::max)((maxZ - minZ) * 0.5F, 0.0F);

    fit.center = boundsCenter;
    fit.center = Add(fit.center, ScaleBy(fit.right, (minX + maxX) * 0.5F));
    fit.center = Add(fit.center, ScaleBy(fit.up, (minY + maxY) * 0.5F));
    fit.center = Add(fit.center, ScaleBy(fit.travelDirection, (minZ + maxZ) * 0.5F));

    // Snap the light-space center to whole texels so a sub-texel bounds
    // change keeps the same snapped origin and shadow edges stay still.
    if (shadowMapSize > 0) {
        const float texelX = 2.0F * fit.halfWidth / static_cast<float>(shadowMapSize);
        const float texelY = 2.0F * fit.halfHeight / static_cast<float>(shadowMapSize);
        if (texelX > 0.0F) {
            const float coordinate = Dot(fit.center, fit.right);
            const float snapped = std::round(coordinate / texelX) * texelX;
            fit.center = Add(fit.center, ScaleBy(fit.right, snapped - coordinate));
        }
        if (texelY > 0.0F) {
            const float coordinate = Dot(fit.center, fit.up);
            const float snapped = std::round(coordinate / texelY) * texelY;
            fit.center = Add(fit.center, ScaleBy(fit.up, snapped - coordinate));
        }
        // Padding by one texel absorbs the snap shift (at most half a
        // texel per axis) so every bound corner stays inside the box.
        fit.halfWidth += texelX;
        fit.halfHeight += texelY;
    }

    fit.eyeDistance = halfDepth + 0.55F;
    fit.nearZ = 0.1F;
    fit.farZ = 2.0F * halfDepth + 1.0F;
    return fit;
}

std::vector<DirectionalShadowKey> BuildDirectionalShadowKeys(const Scene& scene)
{
    std::vector<ShadowCasterKey> casters;
    for (const SceneObject& object : scene.Objects()) {
        if (object.runtimeDead || !object.castShadow ||
            object.type == ObjectType::DirectionalLight)
            continue;
        casters.push_back({object.id, object.transform.position,
                           object.transform.rotation, object.transform.scale,
                           object.castShadow});
    }

    std::vector<DirectionalShadowKey> keys;
    for (const SceneObject& object : scene.Objects()) {
        if (object.runtimeDead || object.type != ObjectType::DirectionalLight ||
            !object.directionalLight.enabled ||
            !object.directionalLight.shadowsEnabled)
            continue;
        keys.push_back({object.id, object.transform.position, object.transform.rotation,
                        object.directionalLight.shadowQuality, casters});
    }
    return keys;
}

} // namespace eg
