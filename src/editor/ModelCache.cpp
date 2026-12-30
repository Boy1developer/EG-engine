#include <eg/editor/ModelCache.hpp>

#include <chrono>
#include <system_error>
#include <utility>

namespace eg::editor {
namespace {

std::string KeyFor(const SceneObject& object)
{
    return eg::render::ModelMeshKey(object.modelPath, object.modelHash);
}

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

} // namespace

const ModelData* ModelCache::Find(const SceneObject& object) const
{
    const auto found = m_entries.find(KeyFor(object));
    return found == m_entries.end() ? nullptr : &found->second.data;
}

bool ModelCache::BoundsFor(const SceneObject& object, Vec3& boundsMin,
                           Vec3& boundsMax) const
{
    const ModelData* data = Find(object);
    if (data == nullptr || data->indices.empty()) return false;
    boundsMin = data->boundsMin;
    boundsMax = data->boundsMax;
    return true;
}

const CollisionMesh* ModelCache::CollisionFor(const SceneObject& object)
{
    const auto found = m_entries.find(KeyFor(object));
    if (found == m_entries.end())
        return nullptr;
    Entry& entry = found->second;
    if (!entry.collision) {
        auto mesh = std::make_shared<CollisionMesh>();
        if (!eg::BuildCollisionMesh(entry.data, *mesh))
            return nullptr;
        entry.collision = std::move(mesh);
    }
    return entry.collision.get();
}

void ModelCache::StartImport(std::string key, const std::filesystem::path& path,
                             const std::filesystem::file_time_type writeTime)
{
    ++m_importAttempts;
    PendingImport pending;
    pending.path = path;
    pending.writeTime = writeTime;
    // Pure file parsing on the worker: no cache or renderer access.
    pending.future = std::async(std::launch::async, [path] {
        ImportOutcome outcome;
        outcome.ok = eg::ImportFbx(path, outcome.data, &outcome.error);
        return outcome;
    });
    m_pending.emplace(std::move(key), std::move(pending));
}

void ModelCache::HarvestCompleted()
{
    for (auto pending = m_pending.begin(); pending != m_pending.end();) {
        if (pending->second.future.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready) {
            ++pending;
            continue;
        }
        ImportOutcome outcome = pending->second.future.get();
        if (outcome.ok) {
            m_entries.emplace(pending->first,
                              Entry{std::move(outcome.data),
                                    eg::render::InvalidMeshHandle, nullptr});
            m_failures.erase(pending->first);
        } else {
            m_failures[pending->first] = Failure{pending->second.path,
                                                 pending->second.writeTime,
                                                 std::move(outcome.error)};
        }
        pending = m_pending.erase(pending);
    }
    for (auto retired = m_retired.begin(); retired != m_retired.end();) {
        if (retired->wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            retired = m_retired.erase(retired);
        else
            ++retired;
    }
}

ModelLoadState ModelCache::EnsureUploaded(const SceneObject& object,
                                          const std::filesystem::path& absolutePath,
                                          eg::render::IRenderer& renderer,
                                          const bool blocking, std::string* error)
{
    const std::string key = KeyFor(object);
    HarvestCompleted();

    auto found = m_entries.find(key);
    if (found == m_entries.end()) {
        std::error_code timeError;
        std::filesystem::file_time_type writeTime =
            std::filesystem::last_write_time(absolutePath, timeError);
        if (timeError)
            writeTime = std::filesystem::file_time_type{};
        const auto failure = m_failures.find(key);
        if (failure != m_failures.end() && failure->second.path == absolutePath &&
            failure->second.writeTime == writeTime) {
            SetError(error, failure->second.error);
            return ModelLoadState::Failed;
        }

        const auto pending = m_pending.find(key);
        if (pending != m_pending.end()) {
            if (!blocking)
                return ModelLoadState::Loading; // HarvestCompleted collected it if ready.
            pending->second.future.wait();
            HarvestCompleted();
        } else {
            while (RunningImports() >= kMaxConcurrentImports) {
                if (!blocking)
                    return ModelLoadState::Loading; // Queued: a later call starts it.
                // Blocking callers wait for a free slot instead of exceeding
                // the concurrency cap; each wait finishes one import.
                if (!m_pending.empty())
                    m_pending.begin()->second.future.wait();
                else
                    m_retired.front().wait();
                HarvestCompleted();
            }
            StartImport(key, absolutePath, writeTime);
            if (!blocking)
                return ModelLoadState::Loading;
            m_pending.find(key)->second.future.wait();
            HarvestCompleted();
        }

        found = m_entries.find(key);
        if (found == m_entries.end()) {
            // The import just waited on failed; HarvestCompleted stored it.
            const auto stored = m_failures.find(key);
            SetError(error, stored != m_failures.end() ? stored->second.error
                                                       : std::string("Model import failed."));
            return ModelLoadState::Failed;
        }
    }

    Entry& entry = found->second;
    if (entry.mesh != eg::render::InvalidMeshHandle && renderer.HasMesh(key))
        return ModelLoadState::Ready;
    const eg::render::MeshHandle handle = renderer.UploadMesh(key, entry.data);
    if (handle == eg::render::InvalidMeshHandle) {
        SetError(error, "Failed to upload model '" + object.modelPath + "' to the GPU.");
        return ModelLoadState::Failed;
    }
    entry.mesh = handle;
    return ModelLoadState::Ready;
}

void ModelCache::Clear(eg::render::IRenderer& renderer)
{
    for (auto& [key, entry] : m_entries) {
        (void)key;
        if (entry.mesh != eg::render::InvalidMeshHandle)
            renderer.ReleaseMesh(entry.mesh);
    }
    m_entries.clear();
    m_failures.clear();
    m_importAttempts = 0;
    // Abandon in-flight imports: their futures move to the retired list so
    // destroying them cannot block this call; their results are discarded.
    for (auto& [key, pending] : m_pending) {
        (void)key;
        m_retired.push_back(std::move(pending.future));
    }
    m_pending.clear();
}

} // namespace eg::editor
