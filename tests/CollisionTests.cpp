// Collision math tests (see .codex/COLLISION_TRANSPARENCY_PLAN.md).
#include <eg/engine/CollisionMath.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool NearlyEqual(const float left, const float right, const float tolerance = 1.0e-4F)
{
    return std::abs(left - right) <= tolerance;
}

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

eg::Mat3 RotationFromEuler(const eg::Vec3& degrees)
{
    return eg::RotationMatrix(degrees);
}

eg::Mat3 Identity()
{
    eg::Mat3 identity;
    identity.m[0][0] = 1.0F;
    identity.m[1][1] = 1.0F;
    identity.m[2][2] = 1.0F;
    return identity;
}

eg::Vec3 AddVec(const eg::Vec3& a, const eg::Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

eg::Vec3 SubVec(const eg::Vec3& a, const eg::Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

float DotVec(const eg::Vec3& a, const eg::Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

bool PointInsideBox(const eg::Vec3& point, const eg::Vec3& center, const eg::Vec3& half,
                    const eg::Mat3& rotation)
{
    const eg::Vec3 delta = SubVec(point, center);
    for (int axis = 0; axis < 3; ++axis) {
        const eg::Vec3 row{rotation.m[axis][0], rotation.m[axis][1], rotation.m[axis][2]};
        const float limit = axis == 0 ? half.x : axis == 1 ? half.y : half.z;
        if (std::abs(DotVec(delta, row)) > limit)
            return false;
    }
    return true;
}

struct Box {
    eg::Vec3 center;
    eg::Vec3 half;
    eg::Mat3 rotation;
    eg::Vec3 corners[8];
};

Box MakeBox(const eg::Vec3& center, const eg::Vec3& half, const eg::Vec3& euler)
{
    Box box;
    box.center = center;
    box.half = half;
    box.rotation = RotationFromEuler(euler);
    int index = 0;
    for (int x = -1; x <= 1; x += 2) {
        for (int y = -1; y <= 1; y += 2) {
            for (int z = -1; z <= 1; z += 2) {
                const eg::Vec3 local{x * half.x, y * half.y, z * half.z};
                box.corners[index++] = AddVec(center, eg::RotateVector(box.rotation, local));
            }
        }
    }
    return box;
}

// Independent reference: surface triangles intersect, or one box contains a
// corner of the other.
bool BruteForceOverlap(const Box& a, const Box& b)
{
    for (const eg::Vec3& corner : a.corners) {
        if (PointInsideBox(corner, b.center, b.half, b.rotation))
            return true;
    }
    for (const eg::Vec3& corner : b.corners) {
        if (PointInsideBox(corner, a.center, a.half, a.rotation))
            return true;
    }
    static constexpr int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4},
                                        {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}};
    for (const auto& faceA : faces) {
        for (const auto& faceB : faces) {
            const eg::Vec3& a0 = a.corners[faceA[0]];
            const eg::Vec3& a1 = a.corners[faceA[1]];
            const eg::Vec3& a2 = a.corners[faceA[2]];
            const eg::Vec3& a3 = a.corners[faceA[3]];
            const eg::Vec3& b0 = b.corners[faceB[0]];
            const eg::Vec3& b1 = b.corners[faceB[1]];
            const eg::Vec3& b2 = b.corners[faceB[2]];
            const eg::Vec3& b3 = b.corners[faceB[3]];
            if (eg::TriangleIntersectsTriangle(a0, a1, a2, b0, b1, b2) ||
                eg::TriangleIntersectsTriangle(a0, a2, a3, b0, b1, b2) ||
                eg::TriangleIntersectsTriangle(a0, a1, a2, b0, b2, b3) ||
                eg::TriangleIntersectsTriangle(a0, a2, a3, b0, b2, b3))
                return true;
        }
    }
    return false;
}

struct Generator {
    std::uint64_t state = 0x9e3779b97f4a7c15ULL;
    std::uint32_t Next()
    {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return static_cast<std::uint32_t>((state * 2685821657736338717ULL) >> 32);
    }
    float Range(const float minimum, const float maximum)
    {
        return minimum + (maximum - minimum) *
            (static_cast<float>(Next() >> 8) / 16777216.0F);
    }
};

void TestAffine()
{
    const eg::Affine identity = eg::IdentityAffine();
    const eg::Vec3 point{1.0F, 2.0F, 3.0F};
    const eg::Vec3 transformed = eg::TransformPoint(identity, point);
    Check(transformed == point, "the identity leaves a point unchanged");

    eg::Affine first;
    first.linear = RotationFromEuler({0.0F, 90.0F, 0.0F});
    first.translation = {10.0F, 0.0F, 0.0F};
    eg::Affine second;
    second.linear = RotationFromEuler({0.0F, 0.0F, 90.0F});
    second.translation = {0.0F, 5.0F, 0.0F};
    const eg::Vec3 expectedNested =
        eg::TransformPoint(second, eg::TransformPoint(first, point));
    const eg::Vec3 composed = eg::TransformPoint(eg::Compose(first, second), point);
    Check(NearlyEqual(composed.x, expectedNested.x) && NearlyEqual(composed.y, expectedNested.y) &&
              NearlyEqual(composed.z, expectedNested.z),
          "compose applies the first transform then the second");

    eg::Affine inverse;
    Check(eg::InvertAffine(first, inverse), "an affine with a rotation is invertible");
    const eg::Vec3 roundTrip =
        eg::TransformPoint(inverse, eg::TransformPoint(first, point));
    Check(NearlyEqual(roundTrip.x, point.x) && NearlyEqual(roundTrip.y, point.y) &&
              NearlyEqual(roundTrip.z, point.z),
          "the inverse round trips a point");

    eg::Affine singular;
    singular.linear.m[0][0] = 0.0F; // zero scale on X
    Check(!eg::InvertAffine(singular, inverse), "a zero scale is not invertible");
    eg::Affine nonFinite;
    nonFinite.translation = {kNaN, 0.0F, 0.0F};
    Check(!eg::InvertAffine(nonFinite, inverse), "a non-finite affine is not invertible");
}

void TestAabb()
{
    const eg::Vec3 minA{-1.0F, -1.0F, -1.0F};
    const eg::Vec3 maxA{1.0F, 1.0F, 1.0F};
    Check(eg::AabbOverlap(minA, maxA, {0.0F, 0.0F, 0.0F}, {2.0F, 2.0F, 2.0F}),
          "overlapping boxes overlap");
    Check(!eg::AabbOverlap(minA, maxA, {1.0F, -1.0F, -1.0F}, {3.0F, 1.0F, 1.0F}),
          "touching faces are not an overlap");
    Check(!eg::AabbOverlap(minA, maxA, {2.0F, 0.0F, 0.0F}, {3.0F, 1.0F, 1.0F}),
          "separated boxes do not overlap");
    Check(eg::AabbOverlap(minA, maxA, {-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}),
          "a contained box overlaps");
    Check(eg::AabbContains(minA, maxA, {-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}),
          "a box contains a smaller box");
    Check(!eg::AabbContains(minA, maxA, {0.0F, 0.0F, 0.0F}, {2.0F, 0.5F, 0.5F}),
          "a box does not contain a box that sticks out");
    Check(!eg::AabbOverlap({kNaN, 0.0F, 0.0F}, maxA, minA, maxA),
          "a non-finite box never overlaps");
}

void TestObb()
{
    const eg::Mat3 identity = Identity();
    const eg::Vec3 half{1.0F, 2.0F, 3.0F};
    Check(eg::ObbOverlap({0, 0, 0}, half, identity, {1.0F, 0, 0}, half, identity),
          "overlapping oriented boxes overlap");
    Check(!eg::ObbOverlap({0, 0, 0}, half, identity, {2.0F, 0, 0}, half, identity),
          "touching oriented boxes are not an overlap");
    Check(!eg::ObbOverlap({0, 0, 0}, half, identity, {5.0F, 0, 0}, half, identity),
          "separated oriented boxes do not overlap");
    Check(eg::ObbOverlap({0, 0, 0}, half, identity, {0.5F, 0.5F, 0.5F},
                         {0.2F, 0.2F, 0.2F}, RotationFromEuler({30.0F, 40.0F, 10.0F})),
          "a rotated box inside another overlaps");

    // Two thin boxes rotated 45 degrees around Y: the world AABBs overlap but
    // the oriented boxes are separated.
    const eg::Mat3 diagonal = RotationFromEuler({0.0F, 45.0F, 0.0F});
    const eg::Vec3 thin{0.1F, 1.0F, 4.0F};
    const eg::Vec3 offset = eg::RotateVector(diagonal, {4.0F, 0.0F, 0.0F});
    Check(!eg::ObbOverlap({0, 0, 0}, thin, diagonal, offset, thin, diagonal),
          "the SAT catches a separation the AABBs miss");

    Check(!eg::ObbOverlap({0, 0, 0}, {-1.0F, 1.0F, 1.0F}, identity, {0, 0, 0}, half,
                          identity),
          "a negative half extent is rejected");
    Check(!eg::ObbOverlap({kNaN, 0, 0}, half, identity, {0, 0, 0}, half, identity),
          "a non-finite center never overlaps");
}

void TestTriangles()
{
    const eg::Vec3 a0{0.0F, 0.0F, 0.0F};
    const eg::Vec3 a1{1.0F, 0.0F, 0.0F};
    const eg::Vec3 a2{0.0F, 1.0F, 0.0F};
    Check(eg::TriangleIntersectsTriangle(a0, a1, a2, {0.2F, 0.2F, -1.0F},
                                        {0.2F, 0.2F, 1.0F}, {0.7F, 0.2F, 1.0F}),
          "a triangle crossing another intersects it");
    Check(!eg::TriangleIntersectsTriangle(a0, a1, a2, {0.2F, 0.2F, 1.0F},
                                         {0.2F, 0.2F, 2.0F}, {0.7F, 0.2F, 2.0F}),
          "triangles on separate sides do not intersect");
    Check(eg::TriangleIntersectsTriangle(a0, a1, a2, {0.1F, 0.1F, 0.0F},
                                        {0.6F, 0.1F, 0.0F}, {0.1F, 0.6F, 0.0F}),
          "coplanar overlapping triangles intersect");
    Check(!eg::TriangleIntersectsTriangle(a0, a1, a2, {2.0F, 2.0F, 0.0F},
                                         {3.0F, 2.0F, 0.0F}, {2.0F, 3.0F, 0.0F}),
          "coplanar separated triangles do not intersect");
    Check(eg::TriangleIntersectsTriangle(a0, a1, a2, {0.0F, 0.0F, 0.0F},
                                        {1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}),
          "triangles sharing an edge intersect");
    Check(eg::TriangleIntersectsTriangle(a0, a1, a2, {1.0F, 0.0F, 0.0F},
                                        {1.0F, 1.0F, 0.0F}, {1.0F, 0.0F, 1.0F}),
          "triangles sharing a vertex intersect");
    Check(!eg::TriangleIntersectsTriangle(a0, a1, a2, {2.0F, 2.0F, 2.0F},
                                         {3.0F, 2.0F, 2.0F}, {2.0F, 3.0F, 2.0F}),
          "distant triangles do not intersect");
    Check(!eg::TriangleIntersectsTriangle({kNaN, 0, 0}, a1, a2, {0, 0, 1}, {1, 0, 1},
                                         {0, 1, 1}),
          "a non-finite triangle never intersects");
    // Coplanar triangles that only share a vertex still intersect.
    Check(eg::TriangleIntersectsTriangle(a0, a1, a2, {1.0F, 0.0F, 0.0F},
                                        {2.0F, 0.0F, 0.0F}, {1.0F, -1.0F, 0.0F}),
          "coplanar triangles touching at one vertex intersect");
}

void TestRayTriangle()
{
    const eg::Vec3 v0{0.0F, 0.0F, 0.0F};
    const eg::Vec3 v1{1.0F, 0.0F, 0.0F};
    const eg::Vec3 v2{0.0F, 1.0F, 0.0F};
    float distance = 0.0F;
    Check(eg::RayIntersectsTriangle({0.2F, 0.2F, -2.0F}, {0.0F, 0.0F, 1.0F}, v0, v1, v2,
                                    distance) &&
              NearlyEqual(distance, 2.0F),
          "a ray through the triangle hits it at the plane distance");
    Check(!eg::RayIntersectsTriangle({2.0F, 2.0F, -2.0F}, {0.0F, 0.0F, 1.0F}, v0, v1, v2,
                                     distance),
          "a ray beside the triangle misses");
    Check(!eg::RayIntersectsTriangle({0.2F, 0.2F, 2.0F}, {0.0F, 0.0F, 1.0F}, v0, v1, v2,
                                     distance),
          "a ray pointing away misses");
    Check(!eg::RayIntersectsTriangle({0.2F, 0.2F, -2.0F}, {0.0F, 0.0F, 0.0F}, v0, v1, v2,
                                     distance),
          "a zero direction misses");
}

void TestRandomAgainstBruteForce()
{
    Generator generator;
    int overlaps = 0;
    for (int sample = 0; sample < 300; ++sample) {
        const Box a = MakeBox({generator.Range(-2.0F, 2.0F), generator.Range(-2.0F, 2.0F),
                               generator.Range(-2.0F, 2.0F)},
                              {generator.Range(0.1F, 2.0F), generator.Range(0.1F, 2.0F),
                               generator.Range(0.1F, 2.0F)},
                              {generator.Range(-180.0F, 180.0F),
                               generator.Range(-180.0F, 180.0F),
                               generator.Range(-180.0F, 180.0F)});
        const Box b = MakeBox({generator.Range(-2.0F, 2.0F), generator.Range(-2.0F, 2.0F),
                               generator.Range(-2.0F, 2.0F)},
                              {generator.Range(0.1F, 2.0F), generator.Range(0.1F, 2.0F),
                               generator.Range(0.1F, 2.0F)},
                              {generator.Range(-180.0F, 180.0F),
                               generator.Range(-180.0F, 180.0F),
                               generator.Range(-180.0F, 180.0F)});
        const bool sat = eg::ObbOverlap(a.center, a.half, a.rotation, b.center, b.half,
                                       b.rotation);
        const bool reference = BruteForceOverlap(a, b);
        if (sat)
            ++overlaps;
        if (sat != reference) {
            std::cerr << "SAT " << sat << " reference " << reference << " at sample "
                      << sample << '\n';
            Check(false, "the SAT agrees with the brute-force reference");
        }
    }
    Check(overlaps > 20 && overlaps < 290, "the random set contains both answers");
}

} // namespace

int main()
{
    TestAffine();
    TestAabb();
    TestObb();
    TestTriangles();
    TestRayTriangle();
    TestRandomAgainstBruteForce();
    std::cout << "All collision math checks passed\n";
    return EXIT_SUCCESS;
}
