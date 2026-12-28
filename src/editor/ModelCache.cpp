#include <eg/editor/ModelCache.hpp>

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

bool ModelCache::EnsureUploaded(const SceneObject& object,
                                const std::filesystem::path& absolutePath,
                                eg::render::IRenderer& renderer, std::string* error)
{
    const std::string key = KeyFor(object);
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
            return false;
        }
        ModelData data;
        std::string importError;
        ++m_importAttempts;
        if (!eg::ImportFbx(absolutePath, data, &importError)) {
            m_failures[key] = Failure{absolutePath, writeTime, importError};
            SetError(error, importError);
            return false;
        }
        m_failures.erase(key);
        found = m_entries.emplace(key, Entry{std::move(data), eg::render::InvalidMeshHandle,
                                             nullptr})
                    .first;
    }
    Entry& entry = found->second;
    if (entry.mesh != eg::render::InvalidMeshHandle && renderer.HasMesh(key))
        return true;
    const eg::render::MeshHandle handle = renderer.UploadMesh(key, entry.data);
    if (handle == eg::render::InvalidMeshHandle) {
        SetError(error, "Failed to upload model '" + object.modelPath + "' to the GPU.");
        return false;
    }
    entry.mesh = handle;
    return true;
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
}

} // namespace eg::editor
