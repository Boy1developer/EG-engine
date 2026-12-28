#pragma once

#include <eg/engine/CollisionMesh.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ModelData.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

namespace eg::editor {

// Editor-side cache of imported CPU model data keyed by the same identity the
// renderer uses for GPU meshes (project-relative path + content hash). Many
// scene instances of one model share a single CPU copy and a single GPU mesh.
class ModelCache {
public:
    const ModelData* Find(const SceneObject& object) const;
    bool BoundsFor(const SceneObject& object, Vec3& boundsMin, Vec3& boundsMax) const;
    // Shared collision mesh for the object's model, built on first use (never
    // in a tick). Null when the model has no usable triangles.
    const CollisionMesh* CollisionFor(const SceneObject& object);

    // Imports the model on first use and uploads it to the renderer when the
    // GPU copy is missing (first use or after device recovery). Returns false
    // and reports through `error` when the file cannot be imported/uploaded;
    // the CPU copy (if import succeeded) is kept for later retries. A failed
    // import is remembered against the resolved path and its last-write time
    // (missing files have none) and is not retried until either changes.
    bool EnsureUploaded(const SceneObject& object,
                        const std::filesystem::path& absolutePath,
                        eg::render::IRenderer& renderer, std::string* error = nullptr);

    void Clear(eg::render::IRenderer& renderer);
    std::size_t Size() const { return m_entries.size(); }
    // Total ImportFbx calls since the last Clear (test observability).
    std::size_t ImportAttempts() const { return m_importAttempts; }

private:
    struct Entry {
        ModelData data;
        eg::render::MeshHandle mesh = eg::render::InvalidMeshHandle;
        std::shared_ptr<const CollisionMesh> collision;
    };
    // A failed import, remembered so a broken model is not reimported every
    // frame. Retried only when the resolved path or the file's last-write
    // time changes; a missing file stores the epoch as its write time.
    struct Failure {
        std::filesystem::path path;
        std::filesystem::file_time_type writeTime{};
        std::string error;
    };
    std::unordered_map<std::string, Entry> m_entries;
    std::unordered_map<std::string, Failure> m_failures;
    std::size_t m_importAttempts = 0;
};

} // namespace eg::editor
