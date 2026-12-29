#pragma once

#include <eg/engine/CollisionMesh.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ModelData.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace eg::editor {

// What ModelCache::EnsureUploaded reports about a model.
enum class ModelLoadState {
    Ready,   // Imported (when needed) and uploaded: the GPU mesh exists.
    Loading, // Import still running (or queued): keep showing the placeholder.
    Failed,  // Import or upload failed; `error` describes why.
};

// Editor-side cache of imported CPU model data keyed by the same identity the
// renderer uses for GPU meshes (project-relative path + content hash). Many
// scene instances of one model share a single CPU copy and a single GPU mesh.
// Imports run on worker threads (at most two at a time); GPU uploads always
// happen on the calling (main) thread.
class ModelCache {
public:
    const ModelData* Find(const SceneObject& object) const;
    bool BoundsFor(const SceneObject& object, Vec3& boundsMin, Vec3& boundsMax) const;
    // Shared collision mesh for the object's model, built on first use (never
    // in a tick). Null when the model has no usable triangles.
    const CollisionMesh* CollisionFor(const SceneObject& object);

    // Ensures the object's model is imported and uploaded. With `blocking`
    // a missing import is waited for (waiting for a free worker slot first
    // when necessary); without it, the call only starts/polls the import and
    // returns Loading. A failed import is remembered against the resolved
    // path and its last-write time (missing files have none) and is not
    // retried until either changes. Reports through `error` on failure only.
    ModelLoadState EnsureUploaded(const SceneObject& object,
                                  const std::filesystem::path& absolutePath,
                                  eg::render::IRenderer& renderer, bool blocking,
                                  std::string* error = nullptr);

    void Clear(eg::render::IRenderer& renderer);
    std::size_t Size() const { return m_entries.size(); }
    // Total imports started since the last Clear (test observability).
    std::size_t ImportAttempts() const { return m_importAttempts; }
    // True while any import is running or queued (not yet harvested).
    bool HasPending() const { return !m_pending.empty(); }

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
    struct ImportOutcome {
        bool ok = false;
        ModelData data;
        std::string error;
    };
    struct PendingImport {
        std::future<ImportOutcome> future;
        std::filesystem::path path;
        std::filesystem::file_time_type writeTime{};
    };

    // Moves finished imports into entries/failures and drops finished retired
    // futures. Runs at the top of EnsureUploaded and after blocking waits.
    void HarvestCompleted();
    void StartImport(std::string key, const std::filesystem::path& path,
                     std::filesystem::file_time_type writeTime);
    std::size_t RunningImports() const { return m_pending.size() + m_retired.size(); }

    static constexpr std::size_t kMaxConcurrentImports = 2;

    std::unordered_map<std::string, Entry> m_entries;
    std::unordered_map<std::string, Failure> m_failures;
    std::unordered_map<std::string, PendingImport> m_pending;
    // Imports abandoned by Clear: futures are kept until they finish so
    // destroying them never blocks the caller; their results are discarded.
    std::vector<std::future<ImportOutcome>> m_retired;
    std::size_t m_importAttempts = 0;
};

} // namespace eg::editor
