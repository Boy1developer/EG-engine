#include <eg/engine/CollisionMesh.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace eg {

namespace {

constexpr float kAxisEpsilon = 1.0e-6F;
constexpr std::size_t kTraversalStackSize = 256;

Vec3 SubVec(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

float Component(const Vec3& value, const int index)
{
    return index == 0 ? value.x : index == 1 ? value.y : value.z;
}

Vec3 MinVec(const Vec3& a, const Vec3& b)
{
    return {(std::min)(a.x, b.x), (std::min)(a.y, b.y), (std::min)(a.z, b.z)};
}

Vec3 MaxVec(const Vec3& a, const Vec3& b)
{
    return {(std::max)(a.x, b.x), (std::max)(a.y, b.y), (std::max)(a.z, b.z)};
}

// Conservative world box of a local box under an affine transform.
void TransformBox(const Affine& transform, const Vec3& minimum, const Vec3& maximum,
                  Vec3& resultMinimum, Vec3& resultMaximum)
{
    resultMinimum = {(std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(),
                     (std::numeric_limits<float>::max)()};
    resultMaximum = {-(std::numeric_limits<float>::max)(), -(std::numeric_limits<float>::max)(),
                     -(std::numeric_limits<float>::max)()};
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 point{(corner & 1) != 0 ? maximum.x : minimum.x,
                         (corner & 2) != 0 ? maximum.y : minimum.y,
                         (corner & 4) != 0 ? maximum.z : minimum.z};
        const Vec3 world = TransformPoint(transform, point);
        resultMinimum = MinVec(resultMinimum, world);
        resultMaximum = MaxVec(resultMaximum, world);
    }
}

bool BoxesSeparated(const Vec3& minA, const Vec3& maxA, const Vec3& minB, const Vec3& maxB)
{
    return minA.x > maxB.x || minB.x > maxA.x || minA.y > maxB.y || minB.y > maxA.y ||
        minA.z > maxB.z || minB.z > maxA.z;
}

float BoxExtent(const BvhNode& node)
{
    return (node.maximum.x - node.minimum.x) + (node.maximum.y - node.minimum.y) +
        (node.maximum.z - node.minimum.z);
}

bool RayBox(const Vec3& origin, const Vec3& direction, const Vec3& minimum,
            const Vec3& maximum)
{
    float nearT = 0.0F;
    float farT = (std::numeric_limits<float>::max)();
    for (int axis = 0; axis < 3; ++axis) {
        const float o = Component(origin, axis);
        const float d = Component(direction, axis);
        const float lo = Component(minimum, axis);
        const float hi = Component(maximum, axis);
        if (std::abs(d) < kAxisEpsilon) {
            if (o < lo || o > hi)
                return false;
            continue;
        }
        float first = (lo - o) / d;
        float second = (hi - o) / d;
        if (first > second)
            std::swap(first, second);
        nearT = (std::max)(nearT, first);
        farT = (std::min)(farT, second);
        if (nearT > farT)
            return false;
    }
    return true;
}

struct TriangleRef {
    Vec3 minimum;
    Vec3 maximum;
    Vec3 centroid;
    std::uint32_t original = 0;
};

// Builds the BVH for the current positions/indices, reorders the indices into
// leaf order, computes bounds and closedness. Shared by models and primitives.
bool FinalizeMesh(CollisionMesh& mesh)
{
    const std::size_t triangleCount = mesh.TriangleCount();
    if (triangleCount == 0 || mesh.positions.empty())
        return false;
    std::vector<TriangleRef> triangles(triangleCount);
    for (std::size_t triangle = 0; triangle < triangleCount; ++triangle) {
        TriangleRef& reference = triangles[triangle];
        reference.original = static_cast<std::uint32_t>(triangle);
        reference.minimum = {(std::numeric_limits<float>::max)(),
                             (std::numeric_limits<float>::max)(),
                             (std::numeric_limits<float>::max)()};
        reference.maximum = {-(std::numeric_limits<float>::max)(),
                             -(std::numeric_limits<float>::max)(),
                             -(std::numeric_limits<float>::max)()};
        for (int corner = 0; corner < 3; ++corner) {
            const Vec3& position =
                mesh.positions[mesh.indices[triangle * 3 + static_cast<std::size_t>(corner)]];
            reference.minimum = MinVec(reference.minimum, position);
            reference.maximum = MaxVec(reference.maximum, position);
        }
        reference.centroid = {(reference.minimum.x + reference.maximum.x) * 0.5F,
                              (reference.minimum.y + reference.maximum.y) * 0.5F,
                              (reference.minimum.z + reference.maximum.z) * 0.5F};
    }

    mesh.nodes.clear();
    mesh.nodes.reserve(triangleCount * 2);
    mesh.nodes.push_back({});
    // Explicit recursion over ranges; children stay contiguous so an inner
    // node only stores the left child index.
    struct Work {
        std::uint32_t node;
        std::uint32_t begin;
        std::uint32_t end;
    };
    std::vector<Work> work;
    work.push_back({0, 0, static_cast<std::uint32_t>(triangleCount)});
    while (!work.empty()) {
        const Work current = work.back();
        work.pop_back();
        Vec3 minimum = triangles[current.begin].minimum;
        Vec3 maximum = triangles[current.begin].maximum;
        Vec3 centroidMinimum = triangles[current.begin].centroid;
        Vec3 centroidMaximum = triangles[current.begin].centroid;
        for (std::uint32_t index = current.begin; index < current.end; ++index) {
            minimum = MinVec(minimum, triangles[index].minimum);
            maximum = MaxVec(maximum, triangles[index].maximum);
            centroidMinimum = MinVec(centroidMinimum, triangles[index].centroid);
            centroidMaximum = MaxVec(centroidMaximum, triangles[index].centroid);
        }
        mesh.nodes[current.node].minimum = minimum;
        mesh.nodes[current.node].maximum = maximum;
        const std::uint32_t count = current.end - current.begin;
        if (count <= kBvhLeafTriangles) {
            mesh.nodes[current.node].first = current.begin;
            mesh.nodes[current.node].count = count;
            continue;
        }
        const Vec3 spread = SubVec(centroidMaximum, centroidMinimum);
        int axis = 0;
        if (spread.y > Component(spread, axis))
            axis = 1;
        if (spread.z > Component(spread, axis))
            axis = 2;
        const std::uint32_t middle = current.begin + count / 2;
        std::nth_element(triangles.begin() + current.begin, triangles.begin() + middle,
                         triangles.begin() + current.end,
                         [axis](const TriangleRef& a, const TriangleRef& b) {
                             return Component(a.centroid, axis) < Component(b.centroid, axis);
                         });
        const std::uint32_t left = static_cast<std::uint32_t>(mesh.nodes.size());
        mesh.nodes.push_back({});
        mesh.nodes.push_back({});
        mesh.nodes[current.node].first = left;
        mesh.nodes[current.node].count = 0;
        work.push_back({left + 1, middle, current.end});
        work.push_back({left, current.begin, middle});
    }

    // The triangles are now sorted in leaf order; rewrite the index buffer to
    // match (leaf.first is a position in this order).
    std::vector<std::uint32_t> sortedIndices(mesh.indices.size());
    for (std::size_t triangle = 0; triangle < triangleCount; ++triangle) {
        const std::uint32_t original = triangles[triangle].original;
        for (int corner = 0; corner < 3; ++corner) {
            sortedIndices[triangle * 3 + static_cast<std::size_t>(corner)] =
                mesh.indices[original * 3 + static_cast<std::size_t>(corner)];
        }
    }
    mesh.indices = std::move(sortedIndices);

    mesh.localMinimum = mesh.nodes[0].minimum;
    mesh.localMaximum = mesh.nodes[0].maximum;

    std::unordered_map<std::uint64_t, int> edges;
    for (std::size_t triangle = 0; triangle < triangleCount; ++triangle) {
        for (int edge = 0; edge < 3; ++edge) {
            std::uint32_t a = mesh.indices[triangle * 3 + static_cast<std::size_t>(edge)];
            std::uint32_t b = mesh.indices[triangle * 3 + static_cast<std::size_t>((edge + 1) % 3)];
            if (a > b)
                std::swap(a, b);
            ++edges[(static_cast<std::uint64_t>(a) << 32) | b];
        }
    }
    mesh.closed = true;
    for (const auto& [edge, count] : edges) {
        if (count != 2) {
            mesh.closed = false;
            break;
        }
    }
    return true;
}

void PushTriangle(std::vector<std::uint32_t>& indices, const std::uint32_t a,
                  const std::uint32_t b, const std::uint32_t c)
{
    indices.push_back(a);
    indices.push_back(b);
    indices.push_back(c);
}

// Revolves a profile (radius, height) around +Y with flat ring quads.
void BuildLathe(const std::vector<std::pair<float, float>>& profile, const int segments,
                CollisionMesh& mesh)
{
    mesh = CollisionMesh{};
    const auto rings = static_cast<std::uint32_t>(profile.size());
    const auto sides = static_cast<std::uint32_t>(segments);
    for (std::uint32_t ring = 0; ring < rings; ++ring) {
        for (std::uint32_t side = 0; side < sides; ++side) {
            const float angle = static_cast<float>(side) / static_cast<float>(sides) *
                6.283185307F;
            mesh.positions.push_back({profile[ring].first * std::cos(angle), profile[ring].second,
                                      profile[ring].first * std::sin(angle)});
        }
    }
    for (std::uint32_t ring = 0; ring + 1 < rings; ++ring) {
        for (std::uint32_t side = 0; side < sides; ++side) {
            const std::uint32_t next = (side + 1) % sides;
            const std::uint32_t a = ring * sides + side;
            const std::uint32_t b = ring * sides + next;
            const std::uint32_t c = (ring + 1) * sides + side;
            const std::uint32_t d = (ring + 1) * sides + next;
            PushTriangle(mesh.indices, a, b, c);
            PushTriangle(mesh.indices, b, d, c);
        }
    }
    // Weld pole rings (radius zero) into one vertex so the surface is closed.
    const std::uint32_t backBase = (rings - 1) * sides;
    std::uint32_t frontPole = 0;
    std::uint32_t backPole = 0;
    bool hasFrontPole = false;
    bool hasBackPole = false;
    if (profile.front().first <= 1.0e-6F) {
        hasFrontPole = true;
        frontPole = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.push_back({0.0F, profile.front().second, 0.0F});
    }
    if (profile.back().first <= 1.0e-6F) {
        hasBackPole = true;
        backPole = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.push_back({0.0F, profile.back().second, 0.0F});
    }
    for (std::uint32_t& index : mesh.indices) {
        if (hasFrontPole && index < sides)
            index = frontPole;
        else if (hasBackPole && index >= backBase && index < backBase + sides)
            index = backPole;
    }
    // Caps when the profile does not close at a pole.
    if (profile.front().first > 1.0e-6F) {
        const std::uint32_t center = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.push_back({0.0F, profile.front().second, 0.0F});
        for (std::uint32_t side = 0; side < sides; ++side)
            PushTriangle(mesh.indices, center, (side + 1) % sides, side);
    }
    if (profile.back().first > 1.0e-6F) {
        const std::uint32_t center = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.push_back({0.0F, profile.back().second, 0.0F});
        const std::uint32_t base = (rings - 1) * sides;
        for (std::uint32_t side = 0; side < sides; ++side)
            PushTriangle(mesh.indices, center, base + side, base + (side + 1) % sides);
    }
    // Welding and caps can leave degenerate triangles; they would break the
    // closed-edge count and never collide anyway.
    std::vector<std::uint32_t> filtered;
    filtered.reserve(mesh.indices.size());
    for (std::size_t index = 0; index + 2 < mesh.indices.size(); index += 3) {
        const std::uint32_t a = mesh.indices[index];
        const std::uint32_t b = mesh.indices[index + 1];
        const std::uint32_t c = mesh.indices[index + 2];
        if (a == b || b == c || a == c)
            continue;
        filtered.push_back(a);
        filtered.push_back(b);
        filtered.push_back(c);
    }
    mesh.indices = std::move(filtered);
    (void)FinalizeMesh(mesh);
}

} // namespace

bool BuildCollisionMesh(const ModelData& model, CollisionMesh& mesh)
{
    mesh = CollisionMesh{};
    if (model.indices.empty() || model.vertices.empty())
        return false;
    if (model.indices.size() / 3 > kMaximumCollisionTriangles)
        return false;
    mesh.positions.reserve(model.vertices.size());
    for (const MeshVertex& vertex : model.vertices)
        mesh.positions.push_back({vertex.px, vertex.py, vertex.pz});
    mesh.indices = model.indices;
    for (const std::uint32_t index : mesh.indices) {
        if (index >= mesh.positions.size()) {
            mesh = CollisionMesh{};
            return false;
        }
    }
    return FinalizeMesh(mesh);
}

void BuildPrimitiveCollisionMesh(const ObjectType type, CollisionMesh& mesh)
{
    constexpr int kSegments = 20;
    std::vector<std::pair<float, float>> profile;
    switch (type) {
    case ObjectType::Sphere: {
        constexpr int kRings = 12;
        for (int ring = 0; ring <= kRings; ++ring) {
            const float y = -0.5F + static_cast<float>(ring) / static_cast<float>(kRings);
            profile.push_back({std::sqrt((std::max)(0.25F - y * y, 0.0F)), y});
        }
        break;
    }
    case ObjectType::Capsule: {
        // Cylinder from -0.5..0.5 with hemisphere caps, total height 2.
        constexpr int kCapRings = 6;
        for (int ring = 0; ring <= kCapRings; ++ring) {
            const float t = static_cast<float>(ring) / static_cast<float>(kCapRings);
            const float y = -1.0F + 0.5F * t;
            profile.push_back({std::sqrt((std::max)(0.25F - (y + 0.5F) * (y + 0.5F), 0.0F)), y});
        }
        profile.push_back({0.5F, 0.5F});
        for (int ring = 0; ring <= kCapRings; ++ring) {
            const float t = static_cast<float>(ring) / static_cast<float>(kCapRings);
            const float y = 0.5F + 0.5F * t;
            profile.push_back({std::sqrt((std::max)(0.25F - (y - 0.5F) * (y - 0.5F), 0.0F)), y});
        }
        break;
    }
    case ObjectType::Cylinder:
        profile = {{0.5F, -0.5F}, {0.5F, 0.5F}};
        break;
    default:
        mesh = CollisionMesh{};
        return;
    }
    BuildLathe(profile, kSegments, mesh);
}

bool MeshIntersectsMesh(const CollisionMesh& first, const Affine& firstToWorld,
                        const CollisionMesh& second, const Affine& secondToWorld,
                        std::uint64_t* triangleTests)
{
    if (first.Empty() || second.Empty() || first.nodes.empty() || second.nodes.empty())
        return false;
    Affine inverse;
    if (!InvertAffine(firstToWorld, inverse))
        return false;
    const Affine secondToFirst = Compose(secondToWorld, inverse);

    struct Entry {
        std::uint32_t a = 0;
        std::uint32_t b = 0;
    };
    Entry stack[kTraversalStackSize];
    std::size_t depth = 1;
    stack[0] = {0, 0};
    while (depth > 0) {
        const Entry entry = stack[--depth];
        const BvhNode& nodeA = first.nodes[entry.a];
        const BvhNode& nodeB = second.nodes[entry.b];
        Vec3 minimumB{};
        Vec3 maximumB{};
        TransformBox(secondToFirst, nodeB.minimum, nodeB.maximum, minimumB, maximumB);
        if (BoxesSeparated(nodeA.minimum, nodeA.maximum, minimumB, maximumB))
            continue;
        const bool leafA = nodeA.count > 0;
        const bool leafB = nodeB.count > 0;
        if (leafA && leafB) {
            for (std::uint32_t i = 0; i < nodeA.count; ++i) {
                const std::uint32_t triangleA = nodeA.first + i;
                const Vec3& a0 = first.positions[first.indices[triangleA * 3]];
                const Vec3& a1 = first.positions[first.indices[triangleA * 3 + 1]];
                const Vec3& a2 = first.positions[first.indices[triangleA * 3 + 2]];
                for (std::uint32_t j = 0; j < nodeB.count; ++j) {
                    const std::uint32_t triangleB = nodeB.first + j;
                    const Vec3 b0 = TransformPoint(
                        secondToFirst, second.positions[second.indices[triangleB * 3]]);
                    const Vec3 b1 = TransformPoint(
                        secondToFirst, second.positions[second.indices[triangleB * 3 + 1]]);
                    const Vec3 b2 = TransformPoint(
                        secondToFirst, second.positions[second.indices[triangleB * 3 + 2]]);
                    if (triangleTests != nullptr)
                        ++*triangleTests;
                    if (TriangleIntersectsTriangle(a0, a1, a2, b0, b1, b2))
                        return true;
                }
            }
            continue;
        }
        if (depth + 2 > kTraversalStackSize)
            return true; // cannot happen with a balanced BVH; stay conservative
        if (!leafB && (leafA || BoxExtent(nodeB) >= BoxExtent(nodeA))) {
            stack[depth++] = {entry.a, nodeB.first};
            stack[depth++] = {entry.a, nodeB.first + 1};
        } else {
            stack[depth++] = {nodeA.first, entry.b};
            stack[depth++] = {nodeA.first + 1, entry.b};
        }
    }
    return false;
}

bool MeshContainsPoint(const CollisionMesh& mesh, const Affine& meshToWorld,
                       const Vec3& worldPoint)
{
    if (mesh.Empty() || mesh.nodes.empty())
        return false;
    Affine inverse;
    if (!InvertAffine(meshToWorld, inverse))
        return false;
    const Vec3 origin = TransformPoint(inverse, worldPoint);
    // A skewed direction keeps the ray away from shared edges.
    const Vec3 direction{1.0F, 0.00037F, 0.00073F};
    std::uint32_t stack[kTraversalStackSize];
    std::size_t depth = 1;
    stack[0] = 0;
    std::size_t hits = 0;
    while (depth > 0) {
        const BvhNode& node = mesh.nodes[stack[--depth]];
        if (!RayBox(origin, direction, node.minimum, node.maximum))
            continue;
        if (node.count == 0) {
            if (depth + 2 > kTraversalStackSize)
                return false;
            stack[depth++] = node.first;
            stack[depth++] = node.first + 1;
            continue;
        }
        for (std::uint32_t index = 0; index < node.count; ++index) {
            const std::uint32_t triangle = node.first + index;
            float distance = 0.0F;
            if (RayIntersectsTriangle(origin, direction,
                                      mesh.positions[mesh.indices[triangle * 3]],
                                      mesh.positions[mesh.indices[triangle * 3 + 1]],
                                      mesh.positions[mesh.indices[triangle * 3 + 2]],
                                      distance))
                ++hits;
        }
    }
    return (hits % 2) == 1;
}

} // namespace eg
