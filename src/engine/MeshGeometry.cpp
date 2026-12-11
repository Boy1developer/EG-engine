#include <eg/engine/MeshGeometry.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace eg {
namespace {

constexpr float kEpsilon = 1.0e-6F;
constexpr float kPi = 3.14159265358979323846F;

Vec3 Add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(const Vec3& a, const float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const Vec3& value) { return std::sqrt(Dot(value, value)); }
Vec3 Normalize(const Vec3& value)
{
    const float length = Length(value);
    return length > kEpsilon ? Mul(value, 1.0F / length) : Vec3{0.0F, 1.0F, 0.0F};
}
Vec3 Lerp(const Vec3& a, const Vec3& b, const float t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
Vec2 Lerp(const Vec2& a, const Vec2& b, const float t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

std::uint32_t AddVertex(EditableMesh& mesh, const Vec3& position)
{
    mesh.vertices.push_back(position);
    return static_cast<std::uint32_t>(mesh.vertices.size() - 1);
}

void AddFace(EditableMesh& mesh, std::initializer_list<std::uint32_t> indices,
             std::initializer_list<Vec2> uvs)
{
    MeshFace face;
    face.indices.assign(indices.begin(), indices.end());
    face.uvs.assign(uvs.begin(), uvs.end());
    if (face.uvs.size() != face.indices.size())
        face.uvs.assign(face.indices.size(), Vec2{});
    mesh.faces.push_back(std::move(face));
}

void AddFace(EditableMesh& mesh, const std::vector<std::uint32_t>& indices,
             const std::vector<Vec2>& uvs)
{
    MeshFace face;
    face.indices = indices;
    face.uvs = uvs.size() == indices.size() ? uvs
                                            : std::vector<Vec2>(indices.size(), Vec2{});
    mesh.faces.push_back(std::move(face));
}

void AddFace(std::vector<MeshFace>& faces, const std::vector<std::uint32_t>& indices,
             const std::vector<Vec2>& uvs)
{
    MeshFace face;
    face.indices = indices;
    face.uvs = uvs.size() == indices.size() ? uvs
                                            : std::vector<Vec2>(indices.size(), Vec2{});
    faces.push_back(std::move(face));
}

Vec3 FaceNormal(const EditableMesh& mesh, const MeshFace& face)
{
    // Newell's method keeps n-gons stable and follows the polygon winding.
    Vec3 normal{};
    const std::size_t count = face.indices.size();
    for (std::size_t index = 0; index < count; ++index) {
        const Vec3& current = mesh.vertices[face.indices[index]];
        const Vec3& next = mesh.vertices[face.indices[(index + 1) % count]];
        normal.x += (current.y - next.y) * (current.z + next.z);
        normal.y += (current.z - next.z) * (current.x + next.x);
        normal.z += (current.x - next.x) * (current.y + next.y);
    }
    return Normalize(normal);
}

Vec3 FaceCentroid(const EditableMesh& mesh, const MeshFace& face)
{
    Vec3 center{};
    if (face.indices.empty()) return center;
    for (const std::uint32_t index : face.indices)
        center = Add(center, mesh.vertices[index]);
    return Mul(center, 1.0F / static_cast<float>(face.indices.size()));
}

void OrientFaceOutward(EditableMesh& mesh, std::vector<std::uint32_t>& indices,
                       const Vec3& referenceNormal)
{
    MeshFace probe;
    probe.indices = indices;
    probe.uvs.assign(indices.size(), Vec2{});
    if (Dot(FaceNormal(mesh, probe), referenceNormal) < 0.0F)
        std::reverse(indices.begin(), indices.end());
}

bool SanitizeMesh(EditableMesh& mesh)
{
    std::vector<MeshFace> faces;
    faces.reserve(mesh.faces.size());
    for (MeshFace& face : mesh.faces) {
        std::vector<std::uint32_t> indices;
        std::vector<Vec2> uvs;
        for (std::size_t index = 0; index < face.indices.size(); ++index) {
            const std::uint32_t vertex = face.indices[index];
            if (vertex >= mesh.vertices.size()) continue;
            if (!indices.empty() && indices.back() == vertex) continue;
            indices.push_back(vertex);
            uvs.push_back(index < face.uvs.size() ? face.uvs[index] : Vec2{});
        }
        while (indices.size() > 1 && indices.front() == indices.back()) {
            indices.pop_back();
            uvs.pop_back();
        }
        if (indices.size() < 3) continue;
        face.indices = std::move(indices);
        face.uvs = std::move(uvs);
        faces.push_back(std::move(face));
    }
    mesh.faces = std::move(faces);
    return !mesh.faces.empty();
}

void CompactMesh(EditableMesh& mesh)
{
    std::vector<std::uint32_t> remap(mesh.vertices.size(),
                                     std::numeric_limits<std::uint32_t>::max());
    std::vector<Vec3> vertices;
    vertices.reserve(mesh.vertices.size());
    for (MeshFace& face : mesh.faces) {
        for (std::uint32_t& index : face.indices) {
            if (index >= mesh.vertices.size()) continue;
            if (remap[index] == std::numeric_limits<std::uint32_t>::max()) {
                remap[index] = static_cast<std::uint32_t>(vertices.size());
                vertices.push_back(mesh.vertices[index]);
            }
            index = remap[index];
        }
    }
    mesh.vertices = std::move(vertices);
    SanitizeMesh(mesh);
}

std::vector<std::uint32_t> AllFaces(const EditableMesh& mesh,
                                    const std::vector<std::uint32_t>& faces)
{
    std::vector<std::uint32_t> result;
    if (!faces.empty()) {
        for (const std::uint32_t face : faces)
            if (face < mesh.faces.size()) result.push_back(face);
        return result;
    }
    result.resize(mesh.faces.size());
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = static_cast<std::uint32_t>(index);
    return result;
}

int CornerIndex(const MeshFace& face, const std::uint32_t vertex)
{
    for (std::size_t index = 0; index < face.indices.size(); ++index)
        if (face.indices[index] == vertex) return static_cast<int>(index);
    return -1;
}

void AppendFloat(std::string& output, const float value)
{
    char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "%.6g", static_cast<double>(value));
    output += buffer;
}

void BuildSmoothGrid(EditableMesh& mesh, const int sides, const int rings,
                     const float rx, const float ry, const float rz,
                     const bool capsule)
{
    const int safeSides = (std::max)(3, sides);
    const int safeRings = (std::max)(4, rings);
    const std::uint32_t bottom = AddVertex(mesh, {0.0F, -ry, 0.0F});
    const std::uint32_t top = AddVertex(mesh, {0.0F, ry, 0.0F});
    std::vector<std::vector<std::uint32_t>> rows(
        static_cast<std::size_t>(safeRings - 1));
    for (int ring = 1; ring < safeRings; ++ring) {
        const float latitude =
            -kPi * 0.5F + kPi * static_cast<float>(ring) / static_cast<float>(safeRings);
        const float cosLatitude = std::cos(latitude);
        const float sinLatitude = std::sin(latitude);
        float y = sinLatitude * ry;
        if (capsule) {
            y = sinLatitude >= 0.0F
                ? ry * 0.5F + sinLatitude * ry * 0.5F
                : -ry * 0.5F + sinLatitude * ry * 0.5F;
        }
        auto& row = rows[static_cast<std::size_t>(ring - 1)];
        row.reserve(static_cast<std::size_t>(safeSides));
        for (int side = 0; side < safeSides; ++side) {
            const float angle = 2.0F * kPi * static_cast<float>(side) /
                                static_cast<float>(safeSides);
            row.push_back(AddVertex(mesh,
                {cosLatitude * std::cos(angle) * rx, y,
                 cosLatitude * std::sin(angle) * rz}));
        }
    }
    const auto uv = [safeSides](const int side, const float v) {
        return Vec2{static_cast<float>(side) / static_cast<float>(safeSides), v};
    };
    const auto& firstRow = rows.front();
    for (int side = 0; side < safeSides; ++side) {
        AddFace(mesh,
            {bottom, firstRow[static_cast<std::size_t>(side)],
             firstRow[static_cast<std::size_t>((side + 1) % safeSides)]},
            {uv(side, 0.0F), uv(side, 0.1F), uv(side + 1, 0.1F)});
    }
    for (std::size_t ring = 0; ring + 1 < rows.size(); ++ring) {
        for (int side = 0; side < safeSides; ++side) {
            const int next = (side + 1) % safeSides;
            AddFace(mesh,
                {rows[ring][static_cast<std::size_t>(side)],
                 rows[ring + 1][static_cast<std::size_t>(side)],
                 rows[ring + 1][static_cast<std::size_t>(next)],
                 rows[ring][static_cast<std::size_t>(next)]},
                {uv(side, static_cast<float>(ring) / static_cast<float>(rows.size())),
                 uv(side, static_cast<float>(ring + 1) / static_cast<float>(rows.size())),
                 uv(next, static_cast<float>(ring + 1) / static_cast<float>(rows.size())),
                 uv(next, static_cast<float>(ring) / static_cast<float>(rows.size()))});
        }
    }
    const auto& lastRow = rows.back();
    for (int side = 0; side < safeSides; ++side) {
        AddFace(mesh,
            {top, lastRow[static_cast<std::size_t>((side + 1) % safeSides)],
             lastRow[static_cast<std::size_t>(side)]},
            {uv(side, 1.0F), uv(side + 1, 0.9F), uv(side, 0.9F)});
    }
}

} // namespace

ShapeParameters DefaultShapeParameters(const ObjectType type)
{
    ShapeParameters shape;
    switch (type) {
    case ObjectType::Pyramid: shape.sides = 4; break;
    case ObjectType::Cone: shape.sides = 32; break;
    case ObjectType::Torus:
        shape.sides = 24;
        shape.rings = 12;
        shape.dimensions = {1.0F, 0.35F, 1.0F};
        break;
    case ObjectType::Cylinder: shape.sides = 32; break;
    case ObjectType::Sphere:
        shape.sides = 32;
        shape.rings = 16;
        break;
    default: break;
    }
    return shape;
}

std::uint64_t NextMeshRevision()
{
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1);
}

MeshEdge MeshEdgeFromKey(const std::uint64_t key)
{
    return {static_cast<std::uint32_t>(key >> 32U),
            static_cast<std::uint32_t>(key & 0xffffffffU)};
}

std::vector<MeshEdge> MeshEdges(const EditableMesh& mesh)
{
    std::set<std::uint64_t> keys;
    for (const MeshFace& face : mesh.faces) {
        for (std::size_t index = 0; index < face.indices.size(); ++index) {
            const std::uint32_t a = face.indices[index];
            const std::uint32_t b = face.indices[(index + 1) % face.indices.size()];
            if (a != b) keys.insert(MeshEdgeKey(a, b));
        }
    }
    std::vector<MeshEdge> edges;
    edges.reserve(keys.size());
    for (const std::uint64_t key : keys) edges.push_back(MeshEdgeFromKey(key));
    return edges;
}

bool MeshLocalBounds(const EditableMesh& mesh, Vec3& minimum, Vec3& maximum)
{
    if (mesh.vertices.empty()) return false;
    minimum = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
               std::numeric_limits<float>::max()};
    maximum = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
               -std::numeric_limits<float>::max()};
    for (const Vec3& vertex : mesh.vertices) {
        minimum.x = (std::min)(minimum.x, vertex.x);
        minimum.y = (std::min)(minimum.y, vertex.y);
        minimum.z = (std::min)(minimum.z, vertex.z);
        maximum.x = (std::max)(maximum.x, vertex.x);
        maximum.y = (std::max)(maximum.y, vertex.y);
        maximum.z = (std::max)(maximum.z, vertex.z);
    }
    return true;
}

bool BuildShapeMesh(const ObjectType type, const ShapeParameters& shape,
                    EditableMesh& mesh)
{
    mesh = {};
    const float halfX = (std::max)(shape.dimensions.x, 0.001F) * 0.5F;
    const float halfY = (std::max)(shape.dimensions.y, 0.001F) * 0.5F;
    const float halfZ = (std::max)(shape.dimensions.z, 0.001F) * 0.5F;
    switch (type) {
    case ObjectType::Cube: {
        const std::uint32_t v0 = AddVertex(mesh, {-halfX, -halfY, -halfZ});
        const std::uint32_t v1 = AddVertex(mesh, {halfX, -halfY, -halfZ});
        const std::uint32_t v2 = AddVertex(mesh, {halfX, halfY, -halfZ});
        const std::uint32_t v3 = AddVertex(mesh, {-halfX, halfY, -halfZ});
        const std::uint32_t v4 = AddVertex(mesh, {-halfX, -halfY, halfZ});
        const std::uint32_t v5 = AddVertex(mesh, {halfX, -halfY, halfZ});
        const std::uint32_t v6 = AddVertex(mesh, {halfX, halfY, halfZ});
        const std::uint32_t v7 = AddVertex(mesh, {-halfX, halfY, halfZ});
        AddFace(mesh, {v0, v3, v2, v1}, {{0, 1}, {0, 0}, {1, 0}, {1, 1}});
        AddFace(mesh, {v4, v5, v6, v7}, {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
        AddFace(mesh, {v0, v4, v7, v3}, {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
        AddFace(mesh, {v1, v2, v6, v5}, {{0, 1}, {0, 0}, {1, 0}, {1, 1}});
        AddFace(mesh, {v3, v7, v6, v2}, {{0, 1}, {0, 0}, {1, 0}, {1, 1}});
        AddFace(mesh, {v0, v1, v5, v4}, {{0, 0}, {1, 0}, {1, 1}, {0, 1}});
        break;
    }
    case ObjectType::Plane: {
        const std::uint32_t v0 = AddVertex(mesh, {-halfX, 0.0F, -halfZ});
        const std::uint32_t v1 = AddVertex(mesh, {-halfX, 0.0F, halfZ});
        const std::uint32_t v2 = AddVertex(mesh, {halfX, 0.0F, halfZ});
        const std::uint32_t v3 = AddVertex(mesh, {halfX, 0.0F, -halfZ});
        AddFace(mesh, {v0, v1, v2, v3}, {{0, 0}, {0, 1}, {1, 1}, {1, 0}});
        break;
    }
    case ObjectType::Cylinder: {
        const int sides = (std::max)(3, shape.sides);
        std::vector<std::uint32_t> bottom(static_cast<std::size_t>(sides));
        std::vector<std::uint32_t> top(static_cast<std::size_t>(sides));
        for (int side = 0; side < sides; ++side) {
            const float angle = 2.0F * kPi * static_cast<float>(side) /
                                static_cast<float>(sides);
            const float x = std::cos(angle);
            const float z = std::sin(angle);
            bottom[static_cast<std::size_t>(side)] =
                AddVertex(mesh, {x * halfX, -halfY, z * halfZ});
            top[static_cast<std::size_t>(side)] =
                AddVertex(mesh, {x * halfX, halfY, z * halfZ});
        }
        const auto uv = [sides](const int side, const float v) {
            return Vec2{static_cast<float>(side) / static_cast<float>(sides), v};
        };
        for (int side = 0; side < sides; ++side) {
            const int next = (side + 1) % sides;
            AddFace(mesh,
                {bottom[static_cast<std::size_t>(side)],
                 top[static_cast<std::size_t>(side)],
                 top[static_cast<std::size_t>(next)],
                 bottom[static_cast<std::size_t>(next)]},
                {uv(side, 1.0F), uv(side, 0.0F), uv(next, 0.0F), uv(next, 1.0F)});
        }
        AddFace(mesh, bottom, std::vector<Vec2>(bottom.size(), Vec2{0.5F, 0.5F}));
        AddFace(mesh, top, std::vector<Vec2>(top.size(), Vec2{0.5F, 0.5F}));
        // The top cap must face up; reverse it after creation.
        std::reverse(mesh.faces.back().indices.begin(),
                     mesh.faces.back().indices.end());
        break;
    }
    case ObjectType::Sphere:
        BuildSmoothGrid(mesh, shape.sides, shape.rings, halfX, halfY, halfZ, false);
        break;
    case ObjectType::Capsule:
        BuildSmoothGrid(mesh, shape.sides, shape.rings, halfX, halfY, halfZ, true);
        break;
    case ObjectType::Cone: {
        const int sides = (std::max)(3, shape.sides);
        std::vector<std::uint32_t> base(static_cast<std::size_t>(sides));
        for (int side = 0; side < sides; ++side) {
            const float angle = 2.0F * kPi * static_cast<float>(side) /
                                static_cast<float>(sides);
            base[static_cast<std::size_t>(side)] =
                AddVertex(mesh, {std::cos(angle) * halfX, -halfY,
                                 std::sin(angle) * halfZ});
        }
        const std::uint32_t apex = AddVertex(mesh, {0.0F, halfY, 0.0F});
        for (int side = 0; side < sides; ++side) {
            const int next = (side + 1) % sides;
            AddFace(mesh,
                {base[static_cast<std::size_t>(side)], apex,
                 base[static_cast<std::size_t>(next)]},
                {{static_cast<float>(side) / static_cast<float>(sides), 0.0F},
                 {static_cast<float>(side + 1) / static_cast<float>(sides), 1.0F},
                 {static_cast<float>(side + 1) / static_cast<float>(sides), 0.0F}});
        }
        AddFace(mesh, base, std::vector<Vec2>(base.size(), Vec2{0.5F, 0.5F}));
        std::reverse(mesh.faces.back().indices.begin(), mesh.faces.back().indices.end());
        break;
    }
    case ObjectType::Pyramid: {
        const int sides = (std::max)(3, shape.sides);
        std::vector<std::uint32_t> base(static_cast<std::size_t>(sides));
        for (int side = 0; side < sides; ++side) {
            const float angle = 2.0F * kPi * static_cast<float>(side) /
                                static_cast<float>(sides);
            base[static_cast<std::size_t>(side)] =
                AddVertex(mesh, {std::cos(angle) * halfX, -halfY,
                                 std::sin(angle) * halfZ});
        }
        const std::uint32_t apex = AddVertex(mesh, {0.0F, halfY, 0.0F});
        for (int side = 0; side < sides; ++side) {
            const int next = (side + 1) % sides;
            AddFace(mesh,
                {base[static_cast<std::size_t>(side)], apex,
                 base[static_cast<std::size_t>(next)]},
                {{0.0F, 0.0F}, {0.5F, 1.0F}, {1.0F, 0.0F}});
        }
        AddFace(mesh, base, std::vector<Vec2>(base.size(), Vec2{0.5F, 0.5F}));
        std::reverse(mesh.faces.back().indices.begin(), mesh.faces.back().indices.end());
        break;
    }
    case ObjectType::Torus: {
        const int sides = (std::max)(3, shape.sides);
        const int rings = (std::max)(3, shape.rings);
        const float tube = (std::max)(0.001F,
            (std::min)(shape.dimensions.y * 0.5F, halfX * 0.85F));
        const float major = (std::max)(0.001F, halfX - tube);
        const float zScale = (std::max)(shape.dimensions.z, 0.001F) /
                             (std::max)(shape.dimensions.x, 0.001F);
        std::vector<std::vector<std::uint32_t>> grid(
            static_cast<std::size_t>(sides));
        for (int side = 0; side < sides; ++side) {
            const float u = 2.0F * kPi * static_cast<float>(side) /
                            static_cast<float>(sides);
            auto& row = grid[static_cast<std::size_t>(side)];
            row.reserve(static_cast<std::size_t>(rings));
            for (int ring = 0; ring < rings; ++ring) {
                const float v = 2.0F * kPi * static_cast<float>(ring) /
                                static_cast<float>(rings);
                const float ringRadius = major + tube * std::cos(v);
                row.push_back(AddVertex(mesh,
                    {ringRadius * std::cos(u), tube * std::sin(v),
                     ringRadius * std::sin(u) * zScale}));
            }
        }
        for (int side = 0; side < sides; ++side) {
            const int nextSide = (side + 1) % sides;
            for (int ring = 0; ring < rings; ++ring) {
                const int nextRing = (ring + 1) % rings;
                const float u = static_cast<float>(side) / static_cast<float>(sides);
                const float v = static_cast<float>(ring) / static_cast<float>(rings);
                AddFace(mesh,
                    {grid[static_cast<std::size_t>(side)][static_cast<std::size_t>(ring)],
                     grid[static_cast<std::size_t>(side)][static_cast<std::size_t>(nextRing)],
                     grid[static_cast<std::size_t>(nextSide)][static_cast<std::size_t>(nextRing)],
                     grid[static_cast<std::size_t>(nextSide)][static_cast<std::size_t>(ring)]},
                    {{u, v}, {u, v + 1.0F / static_cast<float>(rings)},
                     {u + 1.0F / static_cast<float>(sides),
                      v + 1.0F / static_cast<float>(rings)},
                     {u + 1.0F / static_cast<float>(sides), v}});
            }
        }
        break;
    }
    case ObjectType::Mesh:
    case ObjectType::Model:
    case ObjectType::Count:
        return false;
    }
    return !mesh.vertices.empty() && !mesh.faces.empty();
}

bool BuildObjectRenderMesh(const SceneObject& object, ModelData& model)
{
    model = {};
    EditableMesh generated;
    const EditableMesh* mesh = nullptr;
    if (object.type == ObjectType::Mesh) {
        mesh = &object.mesh;
    } else if (object.type != ObjectType::Model && object.type != ObjectType::Count) {
        if (BuildShapeMesh(object.type, object.shape, generated)) mesh = &generated;
    }
    if (mesh == nullptr || mesh->Empty()) return false;

    Vec3 minimum{};
    Vec3 maximum{};
    if (MeshLocalBounds(*mesh, minimum, maximum)) {
        model.boundsMin = minimum;
        model.boundsMax = maximum;
    }
    std::uint32_t indexCount = 0;
    for (const MeshFace& face : mesh->faces) {
        if (face.indices.size() < 3) continue;
        const Vec3 normal = FaceNormal(*mesh, face);
        const std::uint32_t base = static_cast<std::uint32_t>(model.vertices.size());
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const Vec3& position = mesh->vertices[face.indices[corner]];
            const Vec2 uv = corner < face.uvs.size() ? face.uvs[corner] : Vec2{};
            MeshVertex vertex;
            vertex.px = position.x;
            vertex.py = position.y;
            vertex.pz = position.z;
            vertex.nx = normal.x;
            vertex.ny = normal.y;
            vertex.nz = normal.z;
            vertex.u = uv.x;
            vertex.v = uv.y;
            model.vertices.push_back(vertex);
        }
        for (std::size_t corner = 1; corner + 1 < face.indices.size(); ++corner) {
            model.indices.push_back(base);
            model.indices.push_back(base + static_cast<std::uint32_t>(corner));
            model.indices.push_back(base + static_cast<std::uint32_t>(corner + 1));
        }
        indexCount += static_cast<std::uint32_t>(face.indices.size() - 2) * 3;
    }
    if (model.indices.empty()) return false;
    SubMesh subMesh;
    subMesh.firstIndex = 0;
    subMesh.indexCount = indexCount;
    subMesh.materialSlot = 0;
    model.subMeshes.push_back(subMesh);
    return true;
}

std::string SceneMeshCacheKey(const SceneObject& object)
{
    if (object.type == ObjectType::Mesh)
        return "mesh#" + std::to_string(object.id) + "#" +
               std::to_string(object.mesh.revision) + "#" +
               std::to_string(object.mesh.vertices.size()) + "#" +
               std::to_string(object.mesh.faces.size());
    std::string key = "shape#";
    key += ObjectTypeName(object.type);
    key += '#';
    AppendFloat(key, object.shape.dimensions.x);
    key += ',';
    AppendFloat(key, object.shape.dimensions.y);
    key += ',';
    AppendFloat(key, object.shape.dimensions.z);
    key += '#';
    key += std::to_string(object.shape.sides);
    key += '#';
    key += std::to_string(object.shape.rings);
    return key;
}

bool MeshExtrude(EditableMesh& mesh, const std::vector<std::uint32_t>& faces,
                 const float distance)
{
    const std::vector<std::uint32_t> selected = AllFaces(mesh, faces);
    if (selected.empty()) return false;

    std::vector<Vec3> offsets(mesh.vertices.size());
    std::vector<std::uint32_t> counts(mesh.vertices.size());
    std::unordered_set<std::uint32_t> selectedSet(selected.begin(), selected.end());
    for (const std::uint32_t faceIndex : selected) {
        const MeshFace& face = mesh.faces[faceIndex];
        const Vec3 normal = FaceNormal(mesh, face);
        for (const std::uint32_t vertex : face.indices) {
            offsets[vertex] = Add(offsets[vertex], normal);
            ++counts[vertex];
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> duplicate;
    for (const std::uint32_t faceIndex : selected) {
        for (const std::uint32_t vertex : mesh.faces[faceIndex].indices) {
            if (duplicate.contains(vertex)) continue;
            const Vec3 direction = counts[vertex] > 0
                ? Normalize(offsets[vertex]) : Vec3{0.0F, 1.0F, 0.0F};
            duplicate.emplace(vertex,
                AddVertex(mesh, Add(mesh.vertices[vertex], Mul(direction, distance))));
        }
    }

    std::vector<MeshFace> result;
    result.reserve(mesh.faces.size() + selected.size() * 4);
    for (std::size_t index = 0; index < mesh.faces.size(); ++index) {
        if (!selectedSet.contains(static_cast<std::uint32_t>(index)))
            result.push_back(mesh.faces[index]);
    }
    struct Boundary {
        std::uint32_t a = 0;
        std::uint32_t b = 0;
        Vec3 normal{};
        Vec2 uvA{};
        Vec2 uvB{};
    };
    std::map<std::uint64_t, Boundary> boundary;
    std::unordered_map<std::uint64_t, int> incidence;
    for (const std::uint32_t faceIndex : selected) {
        const MeshFace& face = mesh.faces[faceIndex];
        const Vec3 normal = FaceNormal(mesh, face);
        MeshFace copy = face;
        for (std::uint32_t& vertex : copy.indices) vertex = duplicate.at(vertex);
        result.push_back(std::move(copy));
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const std::uint32_t a = face.indices[corner];
            const std::uint32_t b = face.indices[(corner + 1) % face.indices.size()];
            const std::uint64_t key = MeshEdgeKey(a, b);
            ++incidence[key];
            if (!boundary.contains(key)) {
                boundary.emplace(key, Boundary{a, b, normal,
                    corner < face.uvs.size() ? face.uvs[corner] : Vec2{},
                    corner + 1 < face.uvs.size() ? face.uvs[corner + 1] : Vec2{}});
            }
        }
    }
    for (const auto& [key, edge] : boundary) {
        if (incidence[key] != 1) continue;
        std::vector<std::uint32_t> side = {
            edge.a, edge.b, duplicate.at(edge.b), duplicate.at(edge.a)};
        const Vec3 edgeDirection = Normalize(
            Sub(mesh.vertices[edge.b], mesh.vertices[edge.a]));
        const Vec3 reference = Cross(edgeDirection, edge.normal);
        OrientFaceOutward(mesh, side, reference);
        std::vector<Vec2> sideUVs = {edge.uvA, edge.uvB, edge.uvB, edge.uvA};
        AddFace(result, side, sideUVs);
    }
    mesh.faces = std::move(result);
    CompactMesh(mesh);
    mesh.revision = NextMeshRevision();
    return !mesh.faces.empty();
}

bool MeshInset(EditableMesh& mesh, const std::vector<std::uint32_t>& faces,
               const float amount)
{
    const std::vector<std::uint32_t> selected = AllFaces(mesh, faces);
    if (selected.empty() || amount <= 0.0F) return false;
    std::unordered_set<std::uint32_t> selectedSet(selected.begin(), selected.end());
    std::vector<MeshFace> result;
    for (std::size_t index = 0; index < mesh.faces.size(); ++index) {
        if (!selectedSet.contains(static_cast<std::uint32_t>(index))) {
            result.push_back(mesh.faces[index]);
            continue;
        }
        const MeshFace face = mesh.faces[index];
        const Vec3 center = FaceCentroid(mesh, face);
        float averageDistance = 0.0F;
        for (const std::uint32_t vertex : face.indices)
            averageDistance += Length(Sub(mesh.vertices[vertex], center));
        averageDistance /= static_cast<float>((std::max)(face.indices.size(), std::size_t{1}));
        if (averageDistance < kEpsilon) {
            result.push_back(face);
            continue;
        }
        const float ratio = (std::min)((std::max)(amount / averageDistance, 0.0F), 0.95F);
        std::vector<std::uint32_t> inner;
        inner.reserve(face.indices.size());
        // Compute the average UV.
        Vec2 uvSum{};
        for (const Vec2& uv : face.uvs) {
            uvSum.x += uv.x;
            uvSum.y += uv.y;
        }
        if (!face.uvs.empty()) {
            uvSum.x /= static_cast<float>(face.uvs.size());
            uvSum.y /= static_cast<float>(face.uvs.size());
        }
        for (const std::uint32_t vertex : face.indices) {
            inner.push_back(AddVertex(mesh,
                Lerp(mesh.vertices[vertex], center, ratio)));
        }
        MeshFace innerFace;
        innerFace.indices = inner;
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const Vec2 uv = corner < face.uvs.size() ? face.uvs[corner] : Vec2{};
            innerFace.uvs.push_back(Lerp(uv, uvSum, ratio));
        }
        result.push_back(innerFace);
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const std::size_t next = (corner + 1) % face.indices.size();
            std::vector<std::uint32_t> ring = {
                face.indices[corner], face.indices[next],
                inner[next], inner[corner]};
            const Vec2 uvA = corner < face.uvs.size() ? face.uvs[corner] : Vec2{};
            const Vec2 uvB = next < face.uvs.size() ? face.uvs[next] : Vec2{};
            AddFace(result, ring,
                {uvA, uvB, innerFace.uvs[next], innerFace.uvs[corner]});
        }
    }
    mesh.faces = std::move(result);
    CompactMesh(mesh);
    mesh.revision = NextMeshRevision();
    return !mesh.faces.empty();
}

bool MeshDeleteFaces(EditableMesh& mesh, const std::vector<std::uint32_t>& faces)
{
    if (faces.empty()) return false;
    const std::unordered_set<std::uint32_t> selected(faces.begin(), faces.end());
    std::vector<MeshFace> result;
    for (std::size_t index = 0; index < mesh.faces.size(); ++index)
        if (!selected.contains(static_cast<std::uint32_t>(index)))
            result.push_back(mesh.faces[index]);
    if (result.size() == mesh.faces.size()) return false;
    mesh.faces = std::move(result);
    if (mesh.faces.empty()) {
        mesh = {};
        mesh.revision = NextMeshRevision();
        return true;
    }
    CompactMesh(mesh);
    mesh.revision = NextMeshRevision();
    return true;
}

bool MeshDeleteVertices(EditableMesh& mesh,
                        const std::vector<std::uint32_t>& vertices)
{
    if (vertices.empty()) return false;
    const std::unordered_set<std::uint32_t> selected(vertices.begin(), vertices.end());
    std::vector<MeshFace> result;
    for (const MeshFace& face : mesh.faces) {
        bool remove = false;
        for (const std::uint32_t vertex : face.indices)
            if (selected.contains(vertex)) { remove = true; break; }
        if (!remove) result.push_back(face);
    }
    if (result.size() == mesh.faces.size()) return false;
    mesh.faces = std::move(result);
    if (mesh.faces.empty()) {
        mesh = {};
        mesh.revision = NextMeshRevision();
        return true;
    }
    CompactMesh(mesh);
    mesh.revision = NextMeshRevision();
    return true;
}

bool MeshMergeVertices(EditableMesh& mesh,
                       const std::vector<std::uint32_t>& vertices)
{
    std::vector<std::uint32_t> unique;
    for (const std::uint32_t vertex : vertices) {
        if (vertex < mesh.vertices.size() &&
            std::find(unique.begin(), unique.end(), vertex) == unique.end())
            unique.push_back(vertex);
    }
    if (unique.size() < 2) return false;
    const std::uint32_t target = unique.front();
    Vec3 center{};
    for (const std::uint32_t vertex : unique) center = Add(center, mesh.vertices[vertex]);
    center = Mul(center, 1.0F / static_cast<float>(unique.size()));
    mesh.vertices[target] = center;
    std::vector<std::uint32_t> remap(mesh.vertices.size());
    for (std::size_t index = 0; index < remap.size(); ++index)
        remap[index] = static_cast<std::uint32_t>(index);
    for (const std::uint32_t vertex : unique) remap[vertex] = target;
    for (MeshFace& face : mesh.faces)
        for (std::uint32_t& index : face.indices) index = remap[index];
    CompactMesh(mesh);
    mesh.revision = NextMeshRevision();
    return !mesh.faces.empty();
}

bool MeshBevel(EditableMesh& mesh, const float width)
{
    if (width <= 0.0F || mesh.faces.empty()) return false;
    std::map<std::uint64_t, std::vector<std::uint32_t>> edgeFaces;
    for (std::size_t faceIndex = 0; faceIndex < mesh.faces.size(); ++faceIndex) {
        const MeshFace& face = mesh.faces[faceIndex];
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const std::uint32_t a = face.indices[corner];
            const std::uint32_t b = face.indices[(corner + 1) % face.indices.size()];
            edgeFaces[MeshEdgeKey(a, b)].push_back(static_cast<std::uint32_t>(faceIndex));
        }
    }
    for (const auto& [key, adjacent] : edgeFaces) {
        (void)key;
        if (adjacent.size() != 2) return false;
    }

    const std::size_t originalFaceCount = mesh.faces.size();
    std::vector<std::vector<std::uint32_t>> cornerVertices(originalFaceCount);
    std::vector<Vec3> positions = mesh.vertices;
    for (std::size_t faceIndex = 0; faceIndex < originalFaceCount; ++faceIndex) {
        const MeshFace& face = mesh.faces[faceIndex];
        cornerVertices[faceIndex].resize(face.indices.size());
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const Vec3& current = mesh.vertices[face.indices[corner]];
            const Vec3& previous = mesh.vertices[face.indices[
                (corner + face.indices.size() - 1) % face.indices.size()]];
            const Vec3& next = mesh.vertices[face.indices[
                (corner + 1) % face.indices.size()]];
            const Vec3 direction = Add(Normalize(Sub(current, previous)),
                                       Normalize(Sub(current, next)));
            positions.push_back(Add(current, Mul(direction, width)));
            cornerVertices[faceIndex][corner] =
                static_cast<std::uint32_t>(positions.size() - 1);
        }
    }

    std::vector<MeshFace> result;
    result.reserve(originalFaceCount * 2 + edgeFaces.size());
    mesh.vertices = positions;
    for (std::size_t faceIndex = 0; faceIndex < originalFaceCount; ++faceIndex) {
        MeshFace face = mesh.faces[faceIndex];
        face.indices = cornerVertices[faceIndex];
        result.push_back(std::move(face));
    }
    for (const auto& [key, adjacent] : edgeFaces) {
        const MeshEdge edge = MeshEdgeFromKey(key);
        const std::uint32_t faceA = adjacent[0];
        const std::uint32_t faceB = adjacent[1];
        const MeshFace& originalA = mesh.faces[faceA];
        const MeshFace& originalB = mesh.faces[faceB];
        const int aCornerA = CornerIndex(originalA, edge.first);
        const int bCornerA = CornerIndex(originalA, edge.second);
        const int aCornerB = CornerIndex(originalB, edge.first);
        const int bCornerB = CornerIndex(originalB, edge.second);
        if (aCornerA < 0 || bCornerA < 0 || aCornerB < 0 || bCornerB < 0)
            continue;
        const std::uint32_t aA = cornerVertices[faceA][static_cast<std::size_t>(aCornerA)];
        const std::uint32_t bA = cornerVertices[faceA][static_cast<std::size_t>(bCornerA)];
        const std::uint32_t aB = cornerVertices[faceB][static_cast<std::size_t>(aCornerB)];
        const std::uint32_t bB = cornerVertices[faceB][static_cast<std::size_t>(bCornerB)];
        std::vector<std::uint32_t> quad = {aA, bA, bB, aB};
        const Vec3 reference = Normalize(Add(FaceNormal(mesh, originalA),
                                             FaceNormal(mesh, originalB)));
        OrientFaceOutward(mesh, quad, reference);
        AddFace(result, quad, {{0, 0}, {1, 0}, {1, 1}, {0, 1}});
    }

    // Close the hole at every original vertex with a small cap polygon.
    std::vector<Vec3> vertexNormals(mesh.vertices.size());
    std::vector<std::vector<std::uint32_t>> vertexFaces(mesh.vertices.size());
    for (std::size_t faceIndex = 0; faceIndex < mesh.faces.size(); ++faceIndex) {
        const Vec3 normal = FaceNormal(mesh, mesh.faces[faceIndex]);
        for (const std::uint32_t vertex : mesh.faces[faceIndex].indices) {
            vertexNormals[vertex] = Add(vertexNormals[vertex], normal);
            vertexFaces[vertex].push_back(static_cast<std::uint32_t>(faceIndex));
        }
    }
    for (std::size_t vertex = 0; vertex < mesh.vertices.size(); ++vertex) {
        std::vector<std::uint32_t> cap;
        for (const std::uint32_t faceIndex : vertexFaces[vertex]) {
            const MeshFace& face = mesh.faces[faceIndex];
            const int corner = CornerIndex(face, static_cast<std::uint32_t>(vertex));
            if (corner >= 0) cap.push_back(cornerVertices[faceIndex][
                static_cast<std::size_t>(corner)]);
        }
        if (cap.size() < 3) continue;
        const Vec3 normal = Normalize(vertexNormals[vertex]);
        Vec3 center{};
        for (const std::uint32_t corner : cap)
            center = Add(center, positions[corner]);
        center = Mul(center, 1.0F / static_cast<float>(cap.size()));
        const Vec3 axis = std::abs(normal.y) < 0.9F ? Vec3{0.0F, 1.0F, 0.0F}
                                                     : Vec3{1.0F, 0.0F, 0.0F};
        const Vec3 tangent = Normalize(Cross(normal, axis));
        const Vec3 bitangent = Cross(normal, tangent);
        std::sort(cap.begin(), cap.end(), [&](const std::uint32_t a,
                                              const std::uint32_t b) {
            const Vec3 da = Sub(positions[a], center);
            const Vec3 db = Sub(positions[b], center);
            return std::atan2(Dot(da, bitangent), Dot(da, tangent)) <
                   std::atan2(Dot(db, bitangent), Dot(db, tangent));
        });
        OrientFaceOutward(mesh, cap, normal);
        std::vector<Vec2> uvs;
        uvs.reserve(cap.size());
        for (std::size_t index = 0; index < cap.size(); ++index) {
            const float angle = 2.0F * kPi * static_cast<float>(index) /
                                static_cast<float>(cap.size());
            uvs.push_back({0.5F + 0.5F * std::cos(angle),
                           0.5F + 0.5F * std::sin(angle)});
        }
        AddFace(result, cap, uvs);
    }

    mesh.vertices = std::move(positions);
    mesh.faces = std::move(result);
    SanitizeMesh(mesh);
    mesh.revision = NextMeshRevision();
    return !mesh.faces.empty();
}

bool MeshLoopCut(EditableMesh& mesh, const std::uint32_t edgeA,
                 const std::uint32_t edgeB)
{
    if (edgeA >= mesh.vertices.size() || edgeB >= mesh.vertices.size() ||
        edgeA == edgeB)
        return false;
    std::map<std::uint64_t, std::vector<std::uint32_t>> edgeFaces;
    for (std::size_t faceIndex = 0; faceIndex < mesh.faces.size(); ++faceIndex) {
        const MeshFace& face = mesh.faces[faceIndex];
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const std::uint32_t a = face.indices[corner];
            const std::uint32_t b = face.indices[(corner + 1) % face.indices.size()];
            edgeFaces[MeshEdgeKey(a, b)].push_back(static_cast<std::uint32_t>(faceIndex));
        }
    }
    struct Split { std::uint32_t face; std::uint32_t edgeA; std::uint32_t edgeB; };
    std::vector<Split> splits;
    std::unordered_set<std::uint32_t> visited;
    const auto walk = [&](std::uint32_t startA, std::uint32_t startB,
                          const auto& self) -> void {
        std::uint32_t currentA = startA;
        std::uint32_t currentB = startB;
        for (;;) {
            const auto found = edgeFaces.find(MeshEdgeKey(currentA, currentB));
            if (found == edgeFaces.end()) break;
            std::uint32_t faceIndex = 0;
            bool haveFace = false;
            for (const std::uint32_t candidate : found->second) {
                if (!visited.contains(candidate)) {
                    faceIndex = candidate;
                    haveFace = true;
                    break;
                }
            }
            if (!haveFace) break;
            const MeshFace& face = mesh.faces[faceIndex];
            if (face.indices.size() != 4) break;
            int start = -1;
            for (std::size_t corner = 0; corner < 4; ++corner) {
                const std::uint32_t a = face.indices[corner];
                const std::uint32_t b = face.indices[(corner + 1) % 4];
                if ((a == currentA && b == currentB) ||
                    (a == currentB && b == currentA)) {
                    start = static_cast<int>(corner);
                    break;
                }
            }
            if (start < 0) break;
            const std::uint32_t oppositeA = face.indices[
                (static_cast<std::size_t>(start) + 2) % 4];
            const std::uint32_t oppositeB = face.indices[
                (static_cast<std::size_t>(start) + 3) % 4];
            splits.push_back({faceIndex, currentA, currentB});
            visited.insert(faceIndex);
            currentA = oppositeA;
            currentB = oppositeB;
            if (currentA == startA && currentB == startB) break;
            (void)self;
        }
    };
    walk(edgeA, edgeB, walk);
    walk(edgeA, edgeB, walk);
    if (splits.empty()) return false;

    std::unordered_map<std::uint64_t, std::uint32_t> midpoints;
    const auto midpoint = [&](const std::uint32_t a,
                              const std::uint32_t b) -> std::uint32_t {
        const std::uint64_t key = MeshEdgeKey(a, b);
        const auto found = midpoints.find(key);
        if (found != midpoints.end()) return found->second;
        const std::uint32_t index = AddVertex(mesh,
            Mul(Add(mesh.vertices[a], mesh.vertices[b]), 0.5F));
        midpoints.emplace(key, index);
        return index;
    };

    std::vector<MeshFace> result;
    std::unordered_set<std::uint32_t> splitFaces;
    for (const Split& split : splits) {
        if (!splitFaces.insert(split.face).second) continue;
        const MeshFace& face = mesh.faces[split.face];
        if (face.indices.size() != 4) continue;
        int start = -1;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::uint32_t a = face.indices[corner];
            const std::uint32_t b = face.indices[(corner + 1) % 4];
            if ((a == split.edgeA && b == split.edgeB) ||
                (a == split.edgeB && b == split.edgeA)) {
                start = static_cast<int>(corner);
                break;
            }
        }
        if (start < 0) {
            result.push_back(face);
            continue;
        }
        const std::size_t s = static_cast<std::size_t>(start);
        const std::uint32_t p0 = face.indices[s];
        const std::uint32_t p1 = face.indices[(s + 1) % 4];
        const std::uint32_t p2 = face.indices[(s + 2) % 4];
        const std::uint32_t p3 = face.indices[(s + 3) % 4];
        const std::uint32_t m1 = midpoint(p0, p1);
        const std::uint32_t m2 = midpoint(p2, p3);
        const auto uv = [&face](const std::size_t index) {
            return index < face.uvs.size() ? face.uvs[index] : Vec2{};
        };
        const Vec2 uv0 = uv(s);
        const Vec2 uv1 = uv((s + 1) % 4);
        const Vec2 uv2 = uv((s + 2) % 4);
        const Vec2 uv3 = uv((s + 3) % 4);
        const Vec2 m1uv = Lerp(uv0, uv1, 0.5F);
        const Vec2 m2uv = Lerp(uv2, uv3, 0.5F);
        AddFace(result, {p0, m1, m2, p3}, {uv0, m1uv, m2uv, uv3});
        AddFace(result, {m1, p1, p2, m2}, {m1uv, uv1, uv2, m2uv});
    }
    for (std::size_t index = 0; index < mesh.faces.size(); ++index)
        if (!splitFaces.contains(static_cast<std::uint32_t>(index)))
            result.push_back(mesh.faces[index]);
    mesh.faces = std::move(result);
    SanitizeMesh(mesh);
    mesh.revision = NextMeshRevision();
    return !mesh.faces.empty();
}

void MeshPlanarUV(EditableMesh& mesh, const int axis,
                  const std::vector<std::uint32_t>& faces)
{
    Vec3 minimum{};
    Vec3 maximum{};
    if (!MeshLocalBounds(mesh, minimum, maximum)) return;
    const float sizeX = (std::max)(maximum.x - minimum.x, kEpsilon);
    const float sizeY = (std::max)(maximum.y - minimum.y, kEpsilon);
    const float sizeZ = (std::max)(maximum.z - minimum.z, kEpsilon);
    for (const std::uint32_t faceIndex : AllFaces(mesh, faces)) {
        MeshFace& face = mesh.faces[faceIndex];
        face.uvs.resize(face.indices.size());
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const Vec3& p = mesh.vertices[face.indices[corner]];
            if (axis == 0)
                face.uvs[corner] = {(p.z - minimum.z) / sizeZ,
                                    (p.y - minimum.y) / sizeY};
            else if (axis == 1)
                face.uvs[corner] = {(p.x - minimum.x) / sizeX,
                                    (p.z - minimum.z) / sizeZ};
            else
                face.uvs[corner] = {(p.x - minimum.x) / sizeX,
                                    (p.y - minimum.y) / sizeY};
        }
    }
    mesh.revision = NextMeshRevision();
}

void MeshBoxUV(EditableMesh& mesh, const std::vector<std::uint32_t>& faces)
{
    Vec3 minimum{};
    Vec3 maximum{};
    if (!MeshLocalBounds(mesh, minimum, maximum)) return;
    const float sizeX = (std::max)(maximum.x - minimum.x, kEpsilon);
    const float sizeY = (std::max)(maximum.y - minimum.y, kEpsilon);
    const float sizeZ = (std::max)(maximum.z - minimum.z, kEpsilon);
    for (const std::uint32_t faceIndex : AllFaces(mesh, faces)) {
        MeshFace& face = mesh.faces[faceIndex];
        const Vec3 normal = FaceNormal(mesh, face);
        const float ax = std::abs(normal.x);
        const float ay = std::abs(normal.y);
        const float az = std::abs(normal.z);
        const int axis = ax >= ay && ax >= az ? 0 : (ay >= az ? 1 : 2);
        face.uvs.resize(face.indices.size());
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            const Vec3& p = mesh.vertices[face.indices[corner]];
            if (axis == 0)
                face.uvs[corner] = {(p.z - minimum.z) / sizeZ,
                                    (p.y - minimum.y) / sizeY};
            else if (axis == 1)
                face.uvs[corner] = {(p.x - minimum.x) / sizeX,
                                    (p.z - minimum.z) / sizeZ};
            else
                face.uvs[corner] = {(p.x - minimum.x) / sizeX,
                                    (p.y - minimum.y) / sizeY};
        }
    }
    mesh.revision = NextMeshRevision();
}

void MeshResetUV(EditableMesh& mesh, const std::vector<std::uint32_t>& faces)
{
    for (const std::uint32_t faceIndex : AllFaces(mesh, faces)) {
        MeshFace& face = mesh.faces[faceIndex];
        face.uvs.resize(face.indices.size());
        for (std::size_t corner = 0; corner < face.indices.size(); ++corner) {
            if (face.indices.size() == 4) {
                constexpr Vec2 quadUVs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                face.uvs[corner] = quadUVs[corner];
            } else {
                const float angle = 2.0F * kPi * static_cast<float>(corner) /
                                    static_cast<float>(face.indices.size());
                face.uvs[corner] = {0.5F + 0.5F * std::cos(angle),
                                    0.5F + 0.5F * std::sin(angle)};
            }
        }
    }
    mesh.revision = NextMeshRevision();
}

void MeshTransformFaceUVs(EditableMesh& mesh,
                          const std::vector<std::uint32_t>& faces,
                          const float offsetU, const float offsetV,
                          const float scaleU, const float scaleV,
                          const float rotationDegrees)
{
    const float radians = rotationDegrees * kPi / 180.0F;
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    for (const std::uint32_t faceIndex : AllFaces(mesh, faces)) {
        MeshFace& face = mesh.faces[faceIndex];
        for (Vec2& uv : face.uvs) {
            const float x = (uv.x - 0.5F) * scaleU;
            const float y = (uv.y - 0.5F) * scaleV;
            uv.x = 0.5F + x * cosine - y * sine + offsetU;
            uv.y = 0.5F + x * sine + y * cosine + offsetV;
        }
    }
    mesh.revision = NextMeshRevision();
}

} // namespace eg
