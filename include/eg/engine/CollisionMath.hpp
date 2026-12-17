#pragma once

#include <eg/engine/ObjectMetrics.hpp>

namespace eg {

// Portable collision math shared by the event runtime and the editor.
// Row-vector convention like the rest of the engine: a point is transformed
// as v' = v * linear + translation. Every function is allocation free and
// treats non-finite input as "no collision".

struct Affine {
    Mat3 linear;
    Vec3 translation;
};

Affine IdentityAffine();
// Applies first, then second.
Affine Compose(const Affine& first, const Affine& second);
// False when the linear part is singular (zero or degenerate scale).
bool InvertAffine(const Affine& value, Affine& result);
Vec3 TransformPoint(const Affine& transform, const Vec3& point);
Vec3 TransformDirection(const Affine& transform, const Vec3& direction);

// Positive-volume overlap: touching faces are not an overlap.
bool AabbOverlap(const Vec3& minA, const Vec3& maxA, const Vec3& minB, const Vec3& maxB);
bool AabbContains(const Vec3& minOuter, const Vec3& maxOuter, const Vec3& minInner,
                  const Vec3& maxInner);

// Separating-axis test. Half extents are non-negative; the rows of each
// rotation matrix are the box's local axes.
bool ObbOverlap(const Vec3& centerA, const Vec3& halfA, const Mat3& rotationA,
                const Vec3& centerB, const Vec3& halfB, const Mat3& rotationB);

// True when box B is completely inside box A (all corners within A).
bool ObbContains(const Vec3& centerOuter, const Vec3& halfOuter, const Mat3& rotationOuter,
                 const Vec3& centerInner, const Vec3& halfInner, const Mat3& rotationInner);

bool TriangleIntersectsTriangle(const Vec3& a0, const Vec3& a1, const Vec3& a2,
                                const Vec3& b0, const Vec3& b1, const Vec3& b2);

// Moller-Trumbore. Direction need not be unit; distance is in the same units.
bool RayIntersectsTriangle(const Vec3& origin, const Vec3& direction, const Vec3& v0,
                           const Vec3& v1, const Vec3& v2, float& distance);

} // namespace eg
