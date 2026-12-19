#pragma once

#include <eg/engine/ObjectMetrics.hpp>

namespace eg {

// Ray vs shape math shared by the editor picking and the event runtime.
// Shapes are the engine's unit primitives in local space, centered at the
// origin: box by its bounds, sphere radius 0.5, cylinder/capsule height 1 and
// radius 0.5. The direction must be normalized; distance is a ray parameter
// (world units). Every function treats non-finite input as "no hit" and is
// allocation free.
bool RayBox(const Vec3& origin, const Vec3& direction, const Vec3& minimum,
            const Vec3& maximum, float& distance);
bool RaySphere(const Vec3& origin, const Vec3& direction, const Vec3& center,
               float radius, float& distance);
bool RayCylinder(const Vec3& origin, const Vec3& direction, float& distance);
bool RayCapsule(const Vec3& origin, const Vec3& direction, float& distance);

} // namespace eg
