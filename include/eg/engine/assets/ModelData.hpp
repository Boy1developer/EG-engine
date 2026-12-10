#pragma once

#include <eg/engine/Scene.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace eg {

struct MeshVertex {
    float px = 0.0F, py = 0.0F, pz = 0.0F;
    float nx = 0.0F, ny = 1.0F, nz = 0.0F;
    float u = 0.0F, v = 0.0F;
    bool operator==(const MeshVertex&) const = default;
};

struct SubMesh {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
};

// Raw bytes of a texture embedded in the FBX file. The name is only a
// file-name hint; callers that persist them choose the final relative path.
struct EmbeddedTexture {
    std::string name;
    std::vector<std::uint8_t> contents;
};

// CPU-side static mesh produced by ImportFbx (no graphics API types leak in).
// Vertices are already baked into model space with left-handed Y-up axes and
// meter units; normals are transformed by the inverse-transpose. Indices are
// grouped per (node instance, material) into subMeshes.
struct ModelData {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SubMesh> subMeshes;
    std::vector<Material> importedMaterials; // one entry per materialSlot
    std::vector<EmbeddedTexture> embeddedTextures;
    Vec3 boundsMin{};
    Vec3 boundsMax{};
    std::vector<std::string> warnings;
};

// Imports a static .fbx (binary or ASCII) into CPU model data. Safe on
// untrusted input: oversized files and scenes exceeding the triangle limit
// are rejected, missing textures degrade to empty paths plus warnings, and
// root axes are converted to left-handed Y-up with meter units. On failure
// `model` is left untouched and `error` (if given) describes the problem.
bool ImportFbx(const std::filesystem::path& path, ModelData& model,
               std::string* error = nullptr);

// FNV-1a 64-bit content hash of a model file (0 when the file cannot be read).
// Used as the stable identity of a library master and for cache keys.
std::uint64_t ComputeModelContentHash(const std::filesystem::path& path);

} // namespace eg
