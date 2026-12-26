#pragma once

#include <eg/engine/Scene.hpp>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace eg {

// Completed reads installed into the ready set per event tick. The worker
// thread may finish more, so progress advances in bounded steps and the
// main thread never waits on file IO.
inline constexpr std::size_t kPreloadInstallsPerTick = 4;

// Loads a fresh copy of a named scene for asset collection. Same shape as
// the scene provider the event runtime settings carry.
struct AssetSceneProvider {
    void* context = nullptr;
    bool (*load)(void* context, const std::string& name, Scene& outScene) = nullptr;
};

// Warms the asset file cache ahead of use: one worker thread reads the
// model and texture files a scene (or a single object) references, and the
// main thread installs up to a bounded number of finished reads per tick.
//
// Readiness is tracked per project-relative path: a path is ready once its
// read finished successfully and was installed, and failed paths stay
// unready forever (so progress for their scene never reaches 1). Scenes
// and objects with no file assets are trivially ready. Decoding and GPU
// upload stay with the renderer cache, which loads lazily as before; this
// only guarantees the bytes are read and counted.
//
// Threading: Request*/queries/Pump run on the main thread (the event tick
// calls them); the worker only touches the queues under the mutex. Stop
// cancels pending reads and joins the worker.
class AssetPreloader {
public:
    AssetPreloader() = default;
    AssetPreloader(const AssetPreloader&) = delete;
    AssetPreloader& operator=(const AssetPreloader&) = delete;
    ~AssetPreloader() { Stop(); }

    // Sets the folder asset paths resolve against and the scene supplier
    // used to learn another scene's assets. Call before the first request.
    void Configure(std::filesystem::path projectRoot, AssetSceneProvider provider);

    // Cancels pending reads and joins the worker thread. Safe to call when
    // idle; a later request starts the worker again. The ready/failed sets
    // and the cached asset lists are kept.
    void Stop();

    // Starts reading every asset of the named scene (no-op when the scene
    // cannot be loaded). Duplicate requests reuse the cached asset list
    // and the already-queued paths.
    void RequestScene(const std::string& name);
    // Starts reading every asset of one object.
    void RequestObject(const SceneObject& object);

    // Progress (0..1, ready paths / total paths) of a scene, loading its
    // asset list through the provider on first use. A scene with no assets
    // reports 1. Returns false for an unknown scene.
    bool SceneProgress(const std::string& name, float& outProgress);
    // True when every asset of the named scene is ready. Unknown scenes and
    // scenes with a failed asset are never preloaded.
    bool IsScenePreloaded(const std::string& name);
    // True when every file asset of the object is ready (trivially true for
    // an object without file assets, even before any request).
    bool IsObjectPreloaded(const SceneObject& object);

    // Moves up to `budget` finished reads into the ready/failed sets.
    // Called once per event tick. Returns how many were installed.
    std::size_t Pump(std::size_t budget);

    // Distinct asset paths ever queued (diagnostics and tests).
    std::size_t TrackedAssetCount() const { return m_queued.size(); }
    bool IsWorkerRunning() const { return m_workerStarted.load(); }

private:
    struct SceneAssets {
        std::vector<std::string> paths;
        bool loadFailed = false;
    };
    struct WorkItem {
        std::string path;
    };
    struct DoneItem {
        std::string path;
        bool ok = false;
    };

    const SceneAssets& AssetsForScene(const std::string& name);
    const std::vector<std::string>& AssetsForObject(const SceneObject& object);
    void EnqueuePath(const std::string& path);
    void EnsureWorker();
    void WorkerLoop();
    bool ReadAssetFile(const std::string& path) const;

    std::filesystem::path m_projectRoot;
    AssetSceneProvider m_provider;

    // Main-thread-only state (requests, queries, Pump).
    std::map<std::string, SceneAssets, std::less<>> m_sceneAssets;
    std::map<std::uint64_t, std::vector<std::string>> m_objectAssets;
    std::set<std::string> m_ready;
    std::set<std::string> m_failed;

    // Shared with the worker thread.
    std::mutex m_mutex;
    std::condition_variable m_workAvailable;
    std::queue<WorkItem> m_work;
    std::queue<DoneItem> m_done;
    std::set<std::string> m_queued; // main-thread writes, read by TrackedAssetCount
    std::thread m_worker;
    std::atomic<bool> m_workerStarted{false};
    std::atomic<bool> m_cancel{false};
};

// The project-relative file assets one object references: its model file
// and every texture path of its materials (the object material for
// primitives, every slot for models). Empty paths are skipped and
// duplicates removed, order preserved.
std::vector<std::string> CollectObjectAssets(const SceneObject& object);

} // namespace eg
