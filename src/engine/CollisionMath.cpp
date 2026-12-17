#include <eg/engine/CollisionMath.hpp>

#include <cmath>

namespace eg {

namespace {

constexpr float kAxisEpsilon = 1.0e-6F;
constexpr float kPlaneEpsilon = 1.0e-6F;
constexpr float kParallelEpsilon = 1.0e-9F;

Vec3 AddVec(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 SubVec(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 ScaleVec(const Vec3& value, const float scale)
{
    return {value.x * scale, value.y * scale, value.z * scale};
}
float DotVec(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 CrossVec(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float LengthVec(const Vec3& value) { return std::sqrt(DotVec(value, value)); }

bool FiniteVec(const Vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool FiniteMat(const Mat3& value)
{
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            if (!std::isfinite(value.m[row][column]))
                return false;
        }
    }
    return true;
}

Vec3 Row(const Mat3& matrix, const int index)
{
    return {matrix.m[index][0], matrix.m[index][1], matrix.m[index][2]};
}

float Component(const Vec3& value, const int index)
{
    return index == 0 ? value.x : index == 1 ? value.y : value.z;
}

Mat3 MultiplyMat(const Mat3& a, const Mat3& b)
{
    Mat3 result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            float sum = 0.0F;
            for (int inner = 0; inner < 3; ++inner)
                sum += a.m[row][inner] * b.m[inner][column];
            result.m[row][column] = sum;
        }
    }
    return result;
}

Vec3 MultiplyVec(const Vec3& value, const Mat3& matrix)
{
    return {
        value.x * matrix.m[0][0] + value.y * matrix.m[1][0] + value.z * matrix.m[2][0],
        value.x * matrix.m[0][1] + value.y * matrix.m[1][1] + value.z * matrix.m[2][1],
        value.x * matrix.m[0][2] + value.y * matrix.m[1][2] + value.z * matrix.m[2][2],
    };
}

bool InvertMat(const Mat3& matrix, Mat3& result)
{
    const float determinant =
        matrix.m[0][0] * (matrix.m[1][1] * matrix.m[2][2] - matrix.m[1][2] * matrix.m[2][1]) -
        matrix.m[0][1] * (matrix.m[1][0] * matrix.m[2][2] - matrix.m[1][2] * matrix.m[2][0]) +
        matrix.m[0][2] * (matrix.m[1][0] * matrix.m[2][1] - matrix.m[1][1] * matrix.m[2][0]);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1.0e-12F)
        return false;
    const float inverse = 1.0F / determinant;
    result.m[0][0] = (matrix.m[1][1] * matrix.m[2][2] - matrix.m[1][2] * matrix.m[2][1]) * inverse;
    result.m[0][1] = (matrix.m[0][2] * matrix.m[2][1] - matrix.m[0][1] * matrix.m[2][2]) * inverse;
    result.m[0][2] = (matrix.m[0][1] * matrix.m[1][2] - matrix.m[0][2] * matrix.m[1][1]) * inverse;
    result.m[1][0] = (matrix.m[1][2] * matrix.m[2][0] - matrix.m[1][0] * matrix.m[2][2]) * inverse;
    result.m[1][1] = (matrix.m[0][0] * matrix.m[2][2] - matrix.m[0][2] * matrix.m[2][0]) * inverse;
    result.m[1][2] = (matrix.m[0][2] * matrix.m[1][0] - matrix.m[0][0] * matrix.m[1][2]) * inverse;
    result.m[2][0] = (matrix.m[1][0] * matrix.m[2][1] - matrix.m[1][1] * matrix.m[2][0]) * inverse;
    result.m[2][1] = (matrix.m[0][1] * matrix.m[2][0] - matrix.m[0][0] * matrix.m[2][1]) * inverse;
    result.m[2][2] = (matrix.m[0][0] * matrix.m[1][1] - matrix.m[0][1] * matrix.m[1][0]) * inverse;
    return true;
}

// 2D helpers for the coplanar case.
float Orient2D(const float ax, const float ay, const float bx, const float by, const float cx,
               const float cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

bool PointInTriangle2D(const float px, const float py, const float ax, const float ay,
                       const float bx, const float by, const float cx, const float cy)
{
    const float d1 = Orient2D(px, py, ax, ay, bx, by);
    const float d2 = Orient2D(px, py, bx, by, cx, cy);
    const float d3 = Orient2D(px, py, cx, cy, ax, ay);
    const bool negative = d1 < 0.0F || d2 < 0.0F || d3 < 0.0F;
    const bool positive = d1 > 0.0F || d2 > 0.0F || d3 > 0.0F;
    return !(negative && positive);
}

bool SegmentsIntersect2D(const float ax, const float ay, const float bx, const float by,
                         const float cx, const float cy, const float dx, const float dy)
{
    const float d1 = Orient2D(cx, cy, dx, dy, ax, ay);
    const float d2 = Orient2D(cx, cy, dx, dy, bx, by);
    const float d3 = Orient2D(ax, ay, bx, by, cx, cy);
    const float d4 = Orient2D(ax, ay, bx, by, dx, dy);
    return ((d1 > 0.0F) != (d2 > 0.0F)) && ((d3 > 0.0F) != (d4 > 0.0F));
}

bool CoplanarTriangles(const Vec3& a0, const Vec3& a1, const Vec3& a2, const Vec3& b0,
                       const Vec3& b1, const Vec3& b2, const Vec3& normal)
{
    // Project onto the plane axis with the largest normal component.
    const float components[3] = {std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)};
    int drop = 0;
    if (components[1] > components[drop])
        drop = 1;
    if (components[2] > components[drop])
        drop = 2;
    const auto flat = [drop](const Vec3& value) {
        return drop == 0 ? std::pair<float, float>{value.y, value.z}
            : drop == 1  ? std::pair<float, float>{value.x, value.z}
                         : std::pair<float, float>{value.x, value.y};
    };
    const auto [a0x, a0y] = flat(a0);
    const auto [a1x, a1y] = flat(a1);
    const auto [a2x, a2y] = flat(a2);
    const auto [b0x, b0y] = flat(b0);
    const auto [b1x, b1y] = flat(b1);
    const auto [b2x, b2y] = flat(b2);

    const float ax[3] = {a0x, a1x, a2x};
    const float ay[3] = {a0y, a1y, a2y};
    const float bx[3] = {b0x, b1x, b2x};
    const float by[3] = {b0y, b1y, b2y};
    for (int first = 0; first < 3; ++first) {
        const int nextFirst = (first + 1) % 3;
        for (int second = 0; second < 3; ++second) {
            const int nextSecond = (second + 1) % 3;
            if (SegmentsIntersect2D(ax[first], ay[first], ax[nextFirst], ay[nextFirst],
                                   bx[second], by[second], bx[nextSecond], by[nextSecond]))
                return true;
        }
    }
    if (PointInTriangle2D(ax[0], ay[0], bx[0], by[0], bx[1], by[1], bx[2], by[2]))
        return true;
    if (PointInTriangle2D(bx[0], by[0], ax[0], ay[0], ax[1], ay[1], ax[2], ay[2]))
        return true;
    return false;
}

bool SegmentIntersectsTriangle(const Vec3& start, const Vec3& end, const Vec3& v0,
                               const Vec3& v1, const Vec3& v2)
{
    const Vec3 direction = SubVec(end, start);
    float distance = 0.0F;
    if (!RayIntersectsTriangle(start, direction, v0, v1, v2, distance))
        return false;
    return distance >= 0.0F && distance <= 1.0F;
}

} // namespace

Affine IdentityAffine()
{
    Affine identity;
    identity.linear.m[0][0] = 1.0F;
    identity.linear.m[1][1] = 1.0F;
    identity.linear.m[2][2] = 1.0F;
    return identity;
}

Affine Compose(const Affine& first, const Affine& second)
{
    Affine result;
    result.linear = MultiplyMat(first.linear, second.linear);
    result.translation = AddVec(MultiplyVec(first.translation, second.linear),
                                second.translation);
    return result;
}

bool InvertAffine(const Affine& value, Affine& result)
{
    if (!FiniteMat(value.linear) || !FiniteVec(value.translation))
        return false;
    Mat3 inverse;
    if (!InvertMat(value.linear, inverse))
        return false;
    result.linear = inverse;
    const Vec3 negated = ScaleVec(value.translation, -1.0F);
    result.translation = MultiplyVec(negated, inverse);
    return FiniteVec(result.translation);
}

Vec3 TransformPoint(const Affine& transform, const Vec3& point)
{
    return AddVec(MultiplyVec(point, transform.linear), transform.translation);
}

Vec3 TransformDirection(const Affine& transform, const Vec3& direction)
{
    return MultiplyVec(direction, transform.linear);
}

bool AabbOverlap(const Vec3& minA, const Vec3& maxA, const Vec3& minB, const Vec3& maxB)
{
    if (!FiniteVec(minA) || !FiniteVec(maxA) || !FiniteVec(minB) || !FiniteVec(maxB))
        return false;
    return minA.x < maxB.x && minB.x < maxA.x && minA.y < maxB.y && minB.y < maxA.y &&
        minA.z < maxB.z && minB.z < maxA.z;
}

bool AabbContains(const Vec3& minOuter, const Vec3& maxOuter, const Vec3& minInner,
                  const Vec3& maxInner)
{
    if (!FiniteVec(minOuter) || !FiniteVec(maxOuter) || !FiniteVec(minInner) ||
        !FiniteVec(maxInner))
        return false;
    return minOuter.x <= minInner.x && minOuter.y <= minInner.y && minOuter.z <= minInner.z &&
        maxInner.x <= maxOuter.x && maxInner.y <= maxOuter.y && maxInner.z <= maxOuter.z;
}

bool ObbOverlap(const Vec3& centerA, const Vec3& halfA, const Mat3& rotationA,
                const Vec3& centerB, const Vec3& halfB, const Mat3& rotationB)
{
    if (!FiniteVec(centerA) || !FiniteVec(centerB) || !FiniteMat(rotationA) ||
        !FiniteMat(rotationB))
        return false;
    if (halfA.x < 0.0F || halfA.y < 0.0F || halfA.z < 0.0F || halfB.x < 0.0F ||
        halfB.y < 0.0F || halfB.z < 0.0F)
        return false;
    const Vec3 delta = SubVec(centerB, centerA);
    const auto separated = [&delta](const Vec3& axis, const float radiusA,
                                    const float radiusB) {
        return std::abs(DotVec(delta, axis)) >= radiusA + radiusB;
    };
    Vec3 axes[2][3]{};
    for (int index = 0; index < 3; ++index) {
        axes[0][index] = Row(rotationA, index);
        axes[1][index] = Row(rotationB, index);
        for (int box = 0; box < 2; ++box) {
            const float length = LengthVec(axes[box][index]);
            if (!(length > kAxisEpsilon))
                return false;
            axes[box][index] = ScaleVec(axes[box][index], 1.0F / length);
        }
    }
    const Vec3* halves[2] = {&halfA, &halfB};
    for (int box = 0; box < 2; ++box) {
        for (int index = 0; index < 3; ++index) {
            float radiusA = 0.0F;
            float radiusB = 0.0F;
            for (int other = 0; other < 3; ++other) {
                radiusA += Component(*halves[0], other) *
                    std::abs(DotVec(axes[box][index], axes[0][other]));
                radiusB += Component(*halves[1], other) *
                    std::abs(DotVec(axes[box][index], axes[1][other]));
            }
            if (separated(axes[box][index], radiusA, radiusB))
                return false;
        }
    }
    for (int first = 0; first < 3; ++first) {
        for (int second = 0; second < 3; ++second) {
            Vec3 axis = CrossVec(axes[0][first], axes[1][second]);
            const float length = LengthVec(axis);
            if (!(length > kAxisEpsilon))
                continue; // near-parallel edges: the face axes already cover it
            axis = ScaleVec(axis, 1.0F / length);
            float radiusA = 0.0F;
            float radiusB = 0.0F;
            for (int other = 0; other < 3; ++other) {
                radiusA += Component(*halves[0], other) *
                    std::abs(DotVec(axis, axes[0][other]));
                radiusB += Component(*halves[1], other) *
                    std::abs(DotVec(axis, axes[1][other]));
            }
            if (separated(axis, radiusA, radiusB))
                return false;
        }
    }
    return true;
}

bool ObbContains(const Vec3& centerOuter, const Vec3& halfOuter, const Mat3& rotationOuter,
                 const Vec3& centerInner, const Vec3& halfInner, const Mat3& rotationInner)
{
    if (!FiniteVec(centerOuter) || !FiniteVec(centerInner) || !FiniteMat(rotationOuter) ||
        !FiniteMat(rotationInner))
        return false;
    if (halfOuter.x < 0.0F || halfOuter.y < 0.0F || halfOuter.z < 0.0F || halfInner.x < 0.0F ||
        halfInner.y < 0.0F || halfInner.z < 0.0F)
        return false;
    Vec3 outerAxes[3];
    Vec3 innerAxes[3];
    for (int index = 0; index < 3; ++index) {
        outerAxes[index] = Row(rotationOuter, index);
        innerAxes[index] = Row(rotationInner, index);
        for (int box = 0; box < 2; ++box) {
            Vec3& axis = box == 0 ? outerAxes[index] : innerAxes[index];
            const float length = LengthVec(axis);
            if (!(length > kAxisEpsilon))
                return false;
            axis = ScaleVec(axis, 1.0F / length);
        }
    }
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 local{(corner & 1) != 0 ? halfInner.x : -halfInner.x,
                         (corner & 2) != 0 ? halfInner.y : -halfInner.y,
                         (corner & 4) != 0 ? halfInner.z : -halfInner.z};
        const Vec3 offset = AddVec(AddVec(ScaleVec(innerAxes[0], local.x),
                                         ScaleVec(innerAxes[1], local.y)),
                                   ScaleVec(innerAxes[2], local.z));
        const Vec3 delta = SubVec(AddVec(centerInner, offset), centerOuter);
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(DotVec(delta, outerAxes[axis])) >
                Component(halfOuter, axis) + kAxisEpsilon)
                return false;
        }
    }
    return true;
}

bool TriangleIntersectsTriangle(const Vec3& a0, const Vec3& a1, const Vec3& a2,
                                const Vec3& b0, const Vec3& b1, const Vec3& b2)
{
    if (!FiniteVec(a0) || !FiniteVec(a1) || !FiniteVec(a2) || !FiniteVec(b0) ||
        !FiniteVec(b1) || !FiniteVec(b2))
        return false;
    const Vec3 normalB = CrossVec(SubVec(b1, b0), SubVec(b2, b0));
    const float lengthB = LengthVec(normalB);
    if (!(lengthB > kParallelEpsilon))
        return false; // degenerate triangle
    const Vec3 unitB = ScaleVec(normalB, 1.0F / lengthB);
    const float planeB = -DotVec(unitB, b0);
    const float da[3] = {DotVec(unitB, a0) + planeB, DotVec(unitB, a1) + planeB,
                         DotVec(unitB, a2) + planeB};
    if ((da[0] > kPlaneEpsilon && da[1] > kPlaneEpsilon && da[2] > kPlaneEpsilon) ||
        (da[0] < -kPlaneEpsilon && da[1] < -kPlaneEpsilon && da[2] < -kPlaneEpsilon))
        return false;

    const Vec3 normalA = CrossVec(SubVec(a1, a0), SubVec(a2, a0));
    const float lengthA = LengthVec(normalA);
    if (!(lengthA > kParallelEpsilon))
        return false;
    const Vec3 unitA = ScaleVec(normalA, 1.0F / lengthA);
    const float planeA = -DotVec(unitA, a0);
    const float db[3] = {DotVec(unitA, b0) + planeA, DotVec(unitA, b1) + planeA,
                         DotVec(unitA, b2) + planeA};
    if ((db[0] > kPlaneEpsilon && db[1] > kPlaneEpsilon && db[2] > kPlaneEpsilon) ||
        (db[0] < -kPlaneEpsilon && db[1] < -kPlaneEpsilon && db[2] < -kPlaneEpsilon))
        return false;

    const bool coplanar = std::abs(da[0]) <= kPlaneEpsilon &&
        std::abs(da[1]) <= kPlaneEpsilon && std::abs(da[2]) <= kPlaneEpsilon;
    if (coplanar)
        return CoplanarTriangles(a0, a1, a2, b0, b1, b2, unitA);

    const Vec3 a[3] = {a0, a1, a2};
    const Vec3 b[3] = {b0, b1, b2};
    for (int index = 0; index < 3; ++index) {
        const int next = (index + 1) % 3;
        if (SegmentIntersectsTriangle(a[index], a[next], b0, b1, b2))
            return true;
        if (SegmentIntersectsTriangle(b[index], b[next], a0, a1, a2))
            return true;
    }
    return false;
}

bool RayIntersectsTriangle(const Vec3& origin, const Vec3& direction, const Vec3& v0,
                           const Vec3& v1, const Vec3& v2, float& distance)
{
    distance = 0.0F;
    if (!FiniteVec(origin) || !FiniteVec(direction) || !FiniteVec(v0) || !FiniteVec(v1) ||
        !FiniteVec(v2))
        return false;
    const Vec3 edge1 = SubVec(v1, v0);
    const Vec3 edge2 = SubVec(v2, v0);
    const Vec3 p = CrossVec(direction, edge2);
    const float determinant = DotVec(edge1, p);
    if (std::abs(determinant) < kParallelEpsilon)
        return false;
    const float inverse = 1.0F / determinant;
    const Vec3 t = SubVec(origin, v0);
    const float u = DotVec(t, p) * inverse;
    if (u < 0.0F || u > 1.0F)
        return false;
    const Vec3 q = CrossVec(t, edge1);
    const float v = DotVec(direction, q) * inverse;
    if (v < 0.0F || u + v > 1.0F)
        return false;
    const float hit = DotVec(edge2, q) * inverse;
    if (!(hit > 0.0F) || !std::isfinite(hit))
        return false;
    distance = hit;
    return true;
}

} // namespace eg
