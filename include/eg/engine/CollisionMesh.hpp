#pragma once

#include <eg/engine/CollisionMath.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ModelData.hpp>

#include <cstdint>
#include <vector>

namespace eg {

// Collision mesh: flat triangle soup plus a flat BVH, built once per model
// content hash (never per instance, never inside a tick). Nodes are 32 bytes:
// a box, and either a child index (inner, two contiguous children) or the
// first triangle and its count (leaf).
struct BvhNode {
    Vec3 minimum;
    Vec3 maximum;
    std::uint32_t first = 0;  // inner: left child index (right = first + 1); leaf: first triangle
    std::uint32_t count = 0;  // 0 = inner node, otherwise the leaf's triangle count
};

struct CollisionMesh {
    std::vector<Vec3> positions;
    std::vector<std::uint32_t> indices; // 3 per triangle
    std::vector<BvhNode> nodes;
    Vec3 localMinimum;
    Vec3 localMaximum;
    bool closed = false; // every edge shared by exactly two triangles

    std::size_t TriangleCount() const { return indices.size() / 3; }
    bool Empty() const { return indices.empty(); }
};

// The importer's own limit is the hard cap; collision meshes stay below it so
// a play session never has to build a huge BVH.
inline constexpr std::size_t kMaximumCollisionTriangles = 100000;
inline constexpr std::size_t kBvhLeafTriangles = 6;

// False when the model is empty, degenerate or above the triangle limit
// (the caller falls back to the oriented box and warns once).
bool BuildCollisionMesh(const ModelData& model, CollisionMesh& mesh);

// Shared low-poly meshes for the curved primitives (sphere, capsule,
// cylinder). Cube and plane use the oriented box instead.
void BuildPrimitiveCollisionMesh(ObjectType type, CollisionMesh& mesh);

// Surface intersection between two instanced meshes, in world space. The
// relative transform is computed once; traversal is a fixed stack with no
// allocation and stops at the first intersecting triangle pair.
bool MeshIntersectsMesh(const CollisionMesh& first, const Affine& firstToWorld,
                        const CollisionMesh& second, const Affine& secondToWorld,
                        std::uint64_t* triangleTests = nullptr);

// Point-in-mesh by ray parity (only meaningful for a closed mesh).
bool MeshContainsPoint(const CollisionMesh& mesh, const Affine& meshToWorld,
                       const Vec3& worldPoint);

} // namespace eg
