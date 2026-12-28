#include <eg/engine/AssetPreloader.hpp>

#include <eg/engine/ProjectPaths.hpp>

#include <algorithm>
#include <fstream>
#include <utility>

namespace eg {

namespace {

void AddPath(std::vector<std::string>& paths, const std::string& path)
{
    if (path.empty())
        return;
    if (std::find(paths.begin(), paths.end(), path) == paths.end())
        paths.push_back(path);
}

void AddMaterialAssets(std::vector<std::string>& paths, const Material& material)
{
    AddPath(paths, material.albedoMap);
    AddPath(paths, material.normalMap);
    AddPath(paths, material.roughnessMap);
    AddPath(paths, material.metallicMap);
    AddPath(paths, material.aoMap);
    AddPath(paths, material.emissiveMap);
    AddPath(paths, material.specularMap);
    AddPath(paths, material.heightMap);
    AddPath(paths, material.detailMaskMap);
}

} // namespace

std::vector<std::string> CollectObjectAssets(const SceneObject& object)
{
    std::vector<std::string> paths;
    AddPath(paths, object.modelPath);
    if (!object.materialSlots.empty()) {
        for (const Material& material : object.materialSlots)
            AddMaterialAssets(paths, material);
    } else {
        AddMaterialAssets(paths, object.material);
    }
    return paths;
}

void AssetPreloader::Configure(std::filesystem::path projectRoot, AssetSceneProvider provider)
{
    m_projectRoot = std::move(projectRoot);
    m_provider = provider;
}

void AssetPreloader::Stop()
{
    m_cancel.store(true);
    m_workAvailable.notify_all();
    if (m_worker.joinable())
        m_worker.join();
    m_workerStarted.store(false);
    std::lock_guard<std::mutex> lock(m_mutex);
    std::queue<WorkItem> emptyWork;
    m_work.swap(emptyWork);
    std::queue<DoneItem> emptyDone;
    m_done.swap(emptyDone);
}

void AssetPreloader::RequestScene(const std::string& name)
{
    const SceneAssets& assets = AssetsForScene(name);
    if (assets.loadFailed)
        return;
    for (const std::string& path : assets.paths)
        EnqueuePath(path);
}

void AssetPreloader::RequestObject(const SceneObject& object)
{
    for (const std::string& path : AssetsForObject(object))
        EnqueuePath(path);
}

bool AssetPreloader::SceneProgress(const std::string& name, float& outProgress)
{
    const SceneAssets& assets = AssetsForScene(name);
    if (assets.loadFailed)
        return false;
    if (assets.paths.empty()) {
        outProgress = 1.0F;
        return true;
    }
    std::size_t ready = 0;
    for (const std::string& path : assets.paths) {
        if (m_ready.contains(path))
            ++ready;
    }
    outProgress = static_cast<float>(ready) / static_cast<float>(assets.paths.size());
    return true;
}

bool AssetPreloader::IsScenePreloaded(const std::string& name)
{
    const SceneAssets& assets = AssetsForScene(name);
    if (assets.loadFailed)
        return false;
    for (const std::string& path : assets.paths) {
        if (!m_ready.contains(path))
            return false;
    }
    return true;
}

bool AssetPreloader::IsObjectPreloaded(const SceneObject& object)
{
    for (const std::string& path : AssetsForObject(object)) {
        if (!m_ready.contains(path))
            return false;
    }
    return true;
}

std::size_t AssetPreloader::Pump(const std::size_t budget)
{
    std::size_t installed = 0;
    std::lock_guard<std::mutex> lock(m_mutex);
    while (installed < budget && !m_done.empty()) {
        DoneItem done = std::move(m_done.front());
        m_done.pop();
        if (done.ok)
            m_ready.insert(std::move(done.path));
        else
            m_failed.insert(std::move(done.path));
        ++installed;
    }
    return installed;
}

const AssetPreloader::SceneAssets& AssetPreloader::AssetsForScene(const std::string& name)
{
    const auto found = m_sceneAssets.find(name);
    if (found != m_sceneAssets.end())
        return found->second;
    SceneAssets assets;
    assets.loadFailed = true;
    if (m_provider.load != nullptr) {
        Scene scene;
        if (m_provider.load(m_provider.context, name, scene)) {
            assets.loadFailed = false;
            for (const SceneObject& object : scene.Objects()) {
                if (object.runtimeDead)
                    continue;
                for (const std::string& path : CollectObjectAssets(object))
                    AddPath(assets.paths, path);
            }
        }
    }
    return m_sceneAssets.emplace(name, std::move(assets)).first->second;
}

const std::vector<std::string>& AssetPreloader::AssetsForObject(const SceneObject& object)
{
    const auto found = m_objectAssets.find(object.id);
    if (found != m_objectAssets.end())
        return found->second;
    return m_objectAssets.emplace(object.id, CollectObjectAssets(object)).first->second;
}

void AssetPreloader::EnqueuePath(const std::string& path)
{
    if (path.empty() || m_ready.contains(path) || m_failed.contains(path) ||
        m_queued.contains(path))
        return;
    m_queued.insert(path);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_work.push(WorkItem{path});
    }
    EnsureWorker();
    m_workAvailable.notify_one();
}

void AssetPreloader::EnsureWorker()
{
    if (m_workerStarted.load())
        return;
    m_cancel.store(false);
    m_worker = std::thread([this]() { WorkerLoop(); });
    m_workerStarted.store(true);
}

void AssetPreloader::WorkerLoop()
{
    for (;;) {
        WorkItem item;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_workAvailable.wait(lock, [this]() {
                return m_cancel.load() || !m_work.empty();
            });
            if (m_cancel.load())
                return;
            item = std::move(m_work.front());
            m_work.pop();
        }
        const bool ok = ReadAssetFile(item.path);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_done.push(DoneItem{std::move(item.path), ok});
        }
    }
}

bool AssetPreloader::ReadAssetFile(const std::string& path) const
{
    const std::optional<std::filesystem::path> resolved =
        ResolveProjectPath(m_projectRoot, path);
    if (!resolved)
        return false;
    std::ifstream stream(*resolved, std::ios::binary | std::ios::ate);
    if (!stream)
        return false;
    // Reading to the end is the warm-up: the bytes themselves stay with the
    // OS file cache that the lazy renderer loads will hit.
    stream.seekg(0, std::ios::beg);
    char buffer[8192]{};
    while (stream) {
        stream.read(buffer, sizeof(buffer));
    }
    return stream.eof();
}

} // namespace eg
