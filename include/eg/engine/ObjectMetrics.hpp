#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace eg {

// Local bounds of an object. Models get theirs from the editor's model cache;
// callers pass a function pointer + context (never std::function) so the
// runtime can keep the contract allocation-free.
struct BoundsProvider {
    void* context = nullptr;
    bool (*read)(void* context, const SceneObject& object, Vec3& minimum, Vec3& maximum) = nullptr;
};

// 3x3 rotation matrix in the engine's row-vector convention, the same layout
// as the upper-left 3x3 of DirectXMath's XMMATRIX (XMMatrixRotationRollPitchYaw).
struct Mat3 {
    float m[3][3]{};
};

// Euler degrees, x = pitch, y = yaw, z = roll - the engine's Transform order.
Mat3 RotationMatrix(const Vec3& eulerDegrees);
Vec3 RotateVector(const Mat3& rotation, const Vec3& value);

bool LocalBounds(const SceneObject& object, const BoundsProvider& provider, Vec3& minimum,
                 Vec3& maximum);

struct DerivedObject {
    bool valid = false; // false for objects without world bounds (lights)
    Mat3 rotation{};
    Vec3 center{};
    Vec3 minimum{};
    Vec3 maximum{};
    Vec3 halfExtents{}; // world axis-aligned box half size
};

bool WorldBounds(const SceneObject& object, const BoundsProvider& provider, DerivedObject& result);

// Reads one numeric object property in world units. Returns false when the
// object has no bounds for it (lights) or the value is undefined.
bool ReadObjectProperty(const SceneObject& object, ObjectProperty property,
                        const BoundsProvider& provider, float& result);

// True for the directional light numbers (intensity, color channels, shadow
// strength and bias): they read and write the light, never the bounds.
bool IsLightProperty(ObjectProperty property);

// Applies a modification to one property. Position and center values move the
// transform, width/height/depth rewrite the matching scale axis, and scale
// values touch all three axes where the property says so. Light values are
// clamped to their range and report it through `clamped` when asked. Returns
// false when the property cannot be written (bounds/center of a light, a zero
// base extent, division by zero or a non-finite result) - the caller skips the
// action and logs once.
bool WriteObjectProperty(SceneObject& object, ObjectProperty property, ModifyOp modify,
                         float value, const BoundsProvider& provider,
                         bool* clamped = nullptr);

// Center-to-center distance in 3D (squared variant for comparisons).
float DistanceBetween(const SceneObject& first, const SceneObject& second,
                      const BoundsProvider& provider);
bool DistanceSquaredBetween(const SceneObject& first, const SceneObject& second,
                            const BoundsProvider& provider, float& result);

// Per-object derived cache: the world center/box/rotation is recomputed only
// when the object's transform stamp changed (an action wrote its transform).
class DerivedCache {
public:
    void Reset(std::size_t objectCount);
    void Invalidate(std::uint32_t index);
    // Bumps every entry (external transform edits, e.g. the gizmo during Play).
    void InvalidateAll();
    // Read accessor for the current transform stamp (pair caches use it).
    std::uint32_t Stamp(std::uint32_t index) const;
    const DerivedObject& Get(std::uint32_t index, const SceneObject& object,
                             const BoundsProvider& provider);

private:
    struct Entry {
        std::uint32_t transformStamp = 1;
        std::uint32_t derivedStamp = 0;
        DerivedObject derived{};
    };
    std::vector<Entry> m_entries;
};

} // namespace eg
