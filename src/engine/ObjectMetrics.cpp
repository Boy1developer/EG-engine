#include <eg/engine/ObjectMetrics.hpp>

#include <eg/engine/AngleMath.hpp>
#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/MaterialQuery.hpp>
#include <eg/engine/ValueRange.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace eg {

namespace {

constexpr float kMinimumExtent = 1.0e-6F;

} // namespace

Mat3 RotationMatrix(const Vec3& eulerDegrees)
{
    const float pitch = eulerDegrees.x * kDegreesToRadians;
    const float yaw = eulerDegrees.y * kDegreesToRadians;
    const float roll = eulerDegrees.z * kDegreesToRadians;
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    const float cr = std::cos(roll);
    const float sr = std::sin(roll);
    // Same formula as DirectXMath's XMMatrixRotationRollPitchYaw scalar path.
    Mat3 result;
    result.m[0][0] = cr * cy + sr * sp * sy;
    result.m[0][1] = sr * cp;
    result.m[0][2] = sr * sp * cy - cr * sy;
    result.m[1][0] = cr * sp * sy - sr * cy;
    result.m[1][1] = cr * cp;
    result.m[1][2] = sr * sy + cr * sp * cy;
    result.m[2][0] = cp * sy;
    result.m[2][1] = -sp;
    result.m[2][2] = cp * cy;
    return result;
}

Vec3 RotateVector(const Mat3& rotation, const Vec3& value)
{
    // Row-vector convention: result = value * rotation.
    return {
        value.x * rotation.m[0][0] + value.y * rotation.m[1][0] + value.z * rotation.m[2][0],
        value.x * rotation.m[0][1] + value.y * rotation.m[1][1] + value.z * rotation.m[2][1],
        value.x * rotation.m[0][2] + value.y * rotation.m[1][2] + value.z * rotation.m[2][2],
    };
}

bool LocalBounds(const SceneObject& object, const BoundsProvider& provider, Vec3& minimum,
                 Vec3& maximum)
{
    switch (object.type) {
    case ObjectType::Cube:
    case ObjectType::Sphere:
    case ObjectType::Cylinder:
        minimum = {-0.5F, -0.5F, -0.5F};
        maximum = {0.5F, 0.5F, 0.5F};
        return true;
    case ObjectType::Capsule:
        minimum = {-0.5F, -1.0F, -0.5F};
        maximum = {0.5F, 1.0F, 0.5F};
        return true;
    case ObjectType::Plane:
        minimum = {-0.5F, -0.01F, -0.5F};
        maximum = {0.5F, 0.01F, 0.5F};
        return true;
    case ObjectType::Model:
        if (provider.read != nullptr &&
            provider.read(provider.context, object, minimum, maximum) &&
            minimum.x <= maximum.x && minimum.y <= maximum.y && minimum.z <= maximum.z)
            return true;
        minimum = {-0.5F, -0.5F, -0.5F};
        maximum = {0.5F, 0.5F, 0.5F};
        return true;
    case ObjectType::DirectionalLight:
    case ObjectType::Count:
        return false;
    }
    return false;
}

bool WorldBounds(const SceneObject& object, const BoundsProvider& provider, DerivedObject& result)
{
    result = DerivedObject{};
    Vec3 minimum{};
    Vec3 maximum{};
    if (!LocalBounds(object, provider, minimum, maximum))
        return false;

    const Vec3 scale = object.transform.scale;
    result.rotation = RotationMatrix(object.transform.rotation);
    const Vec3 localCenter{
        (minimum.x + maximum.x) * 0.5F,
        (minimum.y + maximum.y) * 0.5F,
        (minimum.z + maximum.z) * 0.5F,
    };
    const Vec3 scaledCenter{
        localCenter.x * scale.x,
        localCenter.y * scale.y,
        localCenter.z * scale.z,
    };
    const Vec3 rotatedCenter = RotateVector(result.rotation, scaledCenter);
    result.center = {
        object.transform.position.x + rotatedCenter.x,
        object.transform.position.y + rotatedCenter.y,
        object.transform.position.z + rotatedCenter.z,
    };

    const Vec3 halfLocal{
        (maximum.x - minimum.x) * 0.5F * std::abs(scale.x),
        (maximum.y - minimum.y) * 0.5F * std::abs(scale.y),
        (maximum.z - minimum.z) * 0.5F * std::abs(scale.z),
    };
    const Mat3& rotation = result.rotation;
    result.halfExtents = {
        std::abs(rotation.m[0][0]) * halfLocal.x + std::abs(rotation.m[1][0]) * halfLocal.y +
            std::abs(rotation.m[2][0]) * halfLocal.z,
        std::abs(rotation.m[0][1]) * halfLocal.x + std::abs(rotation.m[1][1]) * halfLocal.y +
            std::abs(rotation.m[2][1]) * halfLocal.z,
        std::abs(rotation.m[0][2]) * halfLocal.x + std::abs(rotation.m[1][2]) * halfLocal.y +
            std::abs(rotation.m[2][2]) * halfLocal.z,
    };
    result.minimum = {result.center.x - result.halfExtents.x, result.center.y - result.halfExtents.y,
                      result.center.z - result.halfExtents.z};
    result.maximum = {result.center.x + result.halfExtents.x, result.center.y + result.halfExtents.y,
                      result.center.z + result.halfExtents.z};
    result.valid = true;
    return true;
}

bool IsLightProperty(const ObjectProperty property)
{
    switch (property) {
    case ObjectProperty::LightIntensity:
    case ObjectProperty::LightColorR:
    case ObjectProperty::LightColorG:
    case ObjectProperty::LightColorB:
    case ObjectProperty::LightShadowStrength:
    case ObjectProperty::LightShadowBias: return true;
    default: return false;
    }
}

bool ReadObjectProperty(const SceneObject& object, const ObjectProperty property,
                        const BoundsProvider& provider, float& result)
{
    if (IsLightProperty(property)) {
        // A non-light object has no light values: fail instead of returning
        // the defaults of its unused light member.
        if (object.type != ObjectType::DirectionalLight)
            return false;
        const DirectionalLight& light = object.directionalLight;
        switch (property) {
        case ObjectProperty::LightIntensity: result = light.intensity; return true;
        case ObjectProperty::LightColorR: result = light.color.x; return true;
        case ObjectProperty::LightColorG: result = light.color.y; return true;
        case ObjectProperty::LightColorB: result = light.color.z; return true;
        case ObjectProperty::LightShadowStrength: result = light.shadowStrength; return true;
        case ObjectProperty::LightShadowBias: result = light.shadowBias; return true;
        default: return false;
        }
    }
    const Transform& transform = object.transform;
    switch (property) {
    case ObjectProperty::PositionX: result = transform.position.x; return true;
    case ObjectProperty::PositionY: result = transform.position.y; return true;
    case ObjectProperty::PositionZ: result = transform.position.z; return true;
    case ObjectProperty::Scale:
        result = (transform.scale.x + transform.scale.y + transform.scale.z) / 3.0F;
        return true;
    case ObjectProperty::ScaleX: result = transform.scale.x; return true;
    case ObjectProperty::ScaleY: result = transform.scale.y; return true;
    case ObjectProperty::ScaleZ: result = transform.scale.z; return true;
    case ObjectProperty::RotationX: result = WrapDegrees180(transform.rotation.x); return true;
    case ObjectProperty::RotationY: result = WrapDegrees180(transform.rotation.y); return true;
    case ObjectProperty::RotationZ: result = WrapDegrees180(transform.rotation.z); return true;
    case ObjectProperty::Opacity: return ObjectOpacity(object, result);
    case ObjectProperty::AlphaCutoff: return ObjectAlphaCutoff(object, result);
    case ObjectProperty::Transmission: return ObjectTransmission(object, result);
    default: break;
    }

    Vec3 minimum{};
    Vec3 maximum{};
    if (property == ObjectProperty::Width || property == ObjectProperty::Height ||
        property == ObjectProperty::Depth) {
        if (!LocalBounds(object, provider, minimum, maximum))
            return false;
        const float extentX = maximum.x - minimum.x;
        const float extentY = maximum.y - minimum.y;
        const float extentZ = maximum.z - minimum.z;
        const Vec3 scale = transform.scale;
        result = property == ObjectProperty::Width ? extentX * std::abs(scale.x)
            : property == ObjectProperty::Height      ? extentY * std::abs(scale.y)
                                                      : extentZ * std::abs(scale.z);
        return true;
    }

    DerivedObject bounds;
    if (!WorldBounds(object, provider, bounds))
        return false;
    switch (property) {
    case ObjectProperty::CenterX: result = bounds.center.x; return true;
    case ObjectProperty::CenterY: result = bounds.center.y; return true;
    case ObjectProperty::CenterZ: result = bounds.center.z; return true;
    case ObjectProperty::BoundsLeft: result = bounds.minimum.x; return true;
    case ObjectProperty::BoundsRight: result = bounds.maximum.x; return true;
    case ObjectProperty::BoundsBottom: result = bounds.minimum.y; return true;
    case ObjectProperty::BoundsTop: result = bounds.maximum.y; return true;
    case ObjectProperty::BoundsBack: result = bounds.minimum.z; return true;
    case ObjectProperty::BoundsFront: result = bounds.maximum.z; return true;
    case ObjectProperty::BoundsCenterX: result = bounds.center.x; return true;
    case ObjectProperty::BoundsCenterY: result = bounds.center.y; return true;
    case ObjectProperty::BoundsCenterZ: result = bounds.center.z; return true;
    default: return false;
    }
}

bool WriteObjectProperty(SceneObject& object, const ObjectProperty property,
                         const ModifyOp modify, const float value,
                         const BoundsProvider& provider, bool* clamped)
{
    if (IsLightProperty(property)) {
        if (object.type != ObjectType::DirectionalLight)
            return false;
        DirectionalLight& light = object.directionalLight;
        float* field = nullptr;
        switch (property) {
        case ObjectProperty::LightIntensity: field = &light.intensity; break;
        case ObjectProperty::LightColorR: field = &light.color.x; break;
        case ObjectProperty::LightColorG: field = &light.color.y; break;
        case ObjectProperty::LightColorB: field = &light.color.z; break;
        case ObjectProperty::LightShadowStrength: field = &light.shadowStrength; break;
        case ObjectProperty::LightShadowBias: field = &light.shadowBias; break;
        default: return false;
        }
        const float target = ApplyModify(*field, modify, value);
        if (!std::isfinite(target))
            return false;
        const ValueRange range = PropertyRange(property);
        const float bounded = SafeClamp(target, range.lo, range.hi);
        if (!std::isfinite(bounded))
            return false;
        if (clamped != nullptr)
            *clamped = bounded != target;
        return CheckedWrite(*field, bounded);
    }
    Transform& transform = object.transform;
    switch (property) {
    case ObjectProperty::Opacity:
    case ObjectProperty::AlphaCutoff:
    case ObjectProperty::Transmission:
        return false; // material values are read-only from events
    case ObjectProperty::PositionX:
        return CheckedWrite(transform.position.x,
                            ApplyModify(transform.position.x, modify, value));
    case ObjectProperty::PositionY:
        return CheckedWrite(transform.position.y,
                            ApplyModify(transform.position.y, modify, value));
    case ObjectProperty::PositionZ:
        return CheckedWrite(transform.position.z,
                            ApplyModify(transform.position.z, modify, value));
    case ObjectProperty::Scale: {
        const Vec3 target{
            ApplyModify(transform.scale.x, modify, value),
            ApplyModify(transform.scale.y, modify, value),
            ApplyModify(transform.scale.z, modify, value),
        };
        if (std::abs(target.x) < kMinimumScale || std::abs(target.y) < kMinimumScale ||
            std::abs(target.z) < kMinimumScale)
            return false;
        return CheckedWrite(transform.scale, target);
    }
    case ObjectProperty::ScaleX: {
        const float target = ApplyModify(transform.scale.x, modify, value);
        if (std::abs(target) < kMinimumScale)
            return false;
        return CheckedWrite(transform.scale.x, target);
    }
    case ObjectProperty::ScaleY: {
        const float target = ApplyModify(transform.scale.y, modify, value);
        if (std::abs(target) < kMinimumScale)
            return false;
        return CheckedWrite(transform.scale.y, target);
    }
    case ObjectProperty::ScaleZ: {
        const float target = ApplyModify(transform.scale.z, modify, value);
        if (std::abs(target) < kMinimumScale)
            return false;
        return CheckedWrite(transform.scale.z, target);
    }
    case ObjectProperty::RotationX:
        return CheckedWrite(
            transform.rotation.x,
            WrapDegrees180(ApplyModify(transform.rotation.x, modify, value)));
    case ObjectProperty::RotationY:
        return CheckedWrite(
            transform.rotation.y,
            WrapDegrees180(ApplyModify(transform.rotation.y, modify, value)));
    case ObjectProperty::RotationZ:
        return CheckedWrite(
            transform.rotation.z,
            WrapDegrees180(ApplyModify(transform.rotation.z, modify, value)));
    case ObjectProperty::Width:
    case ObjectProperty::Height:
    case ObjectProperty::Depth: {
        Vec3 minimum{};
        Vec3 maximum{};
        if (!LocalBounds(object, provider, minimum, maximum))
            return false;
        if (property == ObjectProperty::Height && object.type == ObjectType::Plane)
            return false; // a plane is flat on Y; there is no height to scale
        float& scale = property == ObjectProperty::Width ? transform.scale.x
            : property == ObjectProperty::Height          ? transform.scale.y
                                                          : transform.scale.z;
        const float extent = property == ObjectProperty::Width ? maximum.x - minimum.x
            : property == ObjectProperty::Height              ? maximum.y - minimum.y
                                                              : maximum.z - minimum.z;
        if (extent <= kMinimumExtent)
            return false;
        const float current = extent * std::abs(scale);
        const float target = ApplyModify(current, modify, value);
        if (!std::isfinite(target))
            return false;
        if (target < kMinimumExtent)
            return false; // a size must stay positive
        const float sign = scale < 0.0F ? -1.0F : 1.0F;
        return CheckedWrite(scale, sign * target / extent);
    }
    default: break;
    }

    DerivedObject bounds;
    if (!WorldBounds(object, provider, bounds))
        return false;
    switch (property) {
    case ObjectProperty::CenterX: {
        const float target = ApplyModify(bounds.center.x, modify, value);
        return CheckedWrite(transform.position.x,
                            transform.position.x + (target - bounds.center.x));
    }
    case ObjectProperty::CenterY: {
        const float target = ApplyModify(bounds.center.y, modify, value);
        return CheckedWrite(transform.position.y,
                            transform.position.y + (target - bounds.center.y));
    }
    case ObjectProperty::CenterZ: {
        const float target = ApplyModify(bounds.center.z, modify, value);
        return CheckedWrite(transform.position.z,
                            transform.position.z + (target - bounds.center.z));
    }
    default:
        // Bounds positions are read-only: writing them has no direct
        // transform meaning, so the action is skipped.
        return false;
    }
}

bool DistanceSquaredBetween(const SceneObject& first, const SceneObject& second,
                            const BoundsProvider& provider, float& result)
{
    DerivedObject firstBounds;
    DerivedObject secondBounds;
    if (!WorldBounds(first, provider, firstBounds) ||
        !WorldBounds(second, provider, secondBounds))
        return false;
    const float deltaX = firstBounds.center.x - secondBounds.center.x;
    const float deltaY = firstBounds.center.y - secondBounds.center.y;
    const float deltaZ = firstBounds.center.z - secondBounds.center.z;
    result = deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
    return std::isfinite(result);
}

float DistanceBetween(const SceneObject& first, const SceneObject& second,
                      const BoundsProvider& provider)
{
    float squared = 0.0F;
    return DistanceSquaredBetween(first, second, provider, squared) ? std::sqrt(squared) : 0.0F;
}

void DerivedCache::Reset(const std::size_t objectCount)
{
    m_entries.assign(objectCount, Entry{});
}

void DerivedCache::Invalidate(const std::uint32_t index)
{
    if (index < m_entries.size())
        ++m_entries[index].transformStamp;
}

std::uint32_t DerivedCache::Stamp(const std::uint32_t index) const
{
    return index < m_entries.size() ? m_entries[index].transformStamp : 0;
}

void DerivedCache::InvalidateAll()
{
    for (Entry& entry : m_entries)
        ++entry.transformStamp;
}

const DerivedObject& DerivedCache::Get(const std::uint32_t index, const SceneObject& object,
                                      const BoundsProvider& provider)
{
    Entry& entry = m_entries[index];
    if (entry.derivedStamp != entry.transformStamp) {
        WorldBounds(object, provider, entry.derived);
        entry.derivedStamp = entry.transformStamp;
    }
    return entry.derived;
}

} // namespace eg
