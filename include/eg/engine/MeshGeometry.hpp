#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ModelData.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace eg {

// Builds the editable polygon mesh for a procedural primitive. Cone, torus and
// pyramid honour ShapeParameters (dimensions, sides and rings).
bool BuildShapeMesh(ObjectType type, const ShapeParameters& shape, EditableMesh& mesh);

// Converts any scene object (shape parameters or editable mesh) into flat
// shaded render data. Returns false when the object has no drawable geometry.
bool BuildObjectRenderMesh(const SceneObject& object, ModelData& model);

// Stable renderer cache key for generated geometry. Editable meshes include
// their revision so editing invalidates the cached GPU buffers.
std::string SceneMeshCacheKey(const SceneObject& object);

// Monotonic revision source for editable-mesh edits.
std::uint64_t NextMeshRevision();

using MeshEdge = std::pair<std::uint32_t, std::uint32_t>;
constexpr std::uint64_t MeshEdgeKey(std::uint32_t a, std::uint32_t b)
{
    return a < b ? (static_cast<std::uint64_t>(a) << 32U) | b
                 : (static_cast<std::uint64_t>(b) << 32U) | a;
}
MeshEdge MeshEdgeFromKey(std::uint64_t key);

std::vector<MeshEdge> MeshEdges(const EditableMesh& mesh);
bool MeshLocalBounds(const EditableMesh& mesh, Vec3& minimum, Vec3& maximum);

// --- Modeling operations -------------------------------------------------
// All operations edit `mesh` in place and return false when nothing changed.
bool MeshExtrude(EditableMesh& mesh, const std::vector<std::uint32_t>& faces,
                 float distance);
bool MeshInset(EditableMesh& mesh, const std::vector<std::uint32_t>& faces,
               float amount);
bool MeshDeleteFaces(EditableMesh& mesh, const std::vector<std::uint32_t>& faces);
bool MeshDeleteVertices(EditableMesh& mesh,
                        const std::vector<std::uint32_t>& vertices);
bool MeshMergeVertices(EditableMesh& mesh,
                       const std::vector<std::uint32_t>& vertices);
bool MeshBevel(EditableMesh& mesh, float width);
bool MeshLoopCut(EditableMesh& mesh, std::uint32_t edgeA, std::uint32_t edgeB);

// UV operations edit only the selected faces (all faces when the list is empty).
void MeshPlanarUV(EditableMesh& mesh, int axis,
                  const std::vector<std::uint32_t>& faces = {});
void MeshBoxUV(EditableMesh& mesh, const std::vector<std::uint32_t>& faces = {});
void MeshResetUV(EditableMesh& mesh, const std::vector<std::uint32_t>& faces = {});
void MeshTransformFaceUVs(EditableMesh& mesh,
                          const std::vector<std::uint32_t>& faces, float offsetU,
                          float offsetV, float scaleU, float scaleV,
                          float rotationDegrees);

} // namespace eg
