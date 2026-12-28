#pragma once

#include <eg/engine/AssetPreloader.hpp>
#include <eg/engine/EventRuntime.hpp>
#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace eg {

// Owns the stack of scenes being played. Each entry has its own Scene copy
// and EventRuntime, so a paused scene below keeps its exact state while the
// scene above it runs. Switches requested by actions during a tick are
// applied only after that tick ends, never in the middle of a sheet:
//
// - Change: the current scene is replaced by a fresh copy of the named one.
// - PauseAndStart: the named scene is pushed; the current one stays paused.
// - Return: the current scene is popped and the one below resumes (its
//   SceneJustResumed condition holds for one tick). At the bottom of the
//   stack a return does nothing.
//
// A switch to a scene the provider cannot load silently does nothing.
class SceneRuntime {
public:
    // Called after a switch applied at the end of a tick pushed a new top
    // scene (never for the initial Start, which the caller sets up itself).
    using SwitchSink = void (*)(void* context, SceneRuntime& runtime);

    // The deepest stack a sheet can build by pushing scenes over scenes.
    static constexpr std::size_t kMaximumStackDepth = 64;

    // Starts the stack with a copy of `scene` running under `name`. The
    // settings become the base for every entry (each entry's sceneName is
    // set to its own name); `sceneProvider` in the settings supplies the
    // scenes that switches load.
    void Start(std::string name, Scene scene, const EventRuntimeSettings& settings);
    // Stops every runtime and drops the whole stack.
    void Stop();
    void SetSwitchSink(SwitchSink sink, void* context)
    {
        m_switchSink = sink;
        m_switchContext = context;
    }

    // Runs one fixed tick on the top scene, then applies the switch that
    // tick asked for (if any).
    void Tick(float fixedDelta, const InputSnapshot& input);
    // Forwards the game-resume latch to the top scene's runtime.
    void NotifyResumed();

    bool IsRunning() const { return !m_stack.empty(); }
    std::size_t Depth() const { return m_stack.size(); }
    Scene* ActiveScene() { return m_stack.empty() ? nullptr : &m_stack.back().scene; }
    const Scene* ActiveScene() const { return m_stack.empty() ? nullptr : &m_stack.back().scene; }
    EventRuntime* ActiveRuntime() { return m_stack.empty() ? nullptr : &m_stack.back().runtime; }
    const EventRuntime* ActiveRuntime() const
    {
        return m_stack.empty() ? nullptr : &m_stack.back().runtime;
    }
    const std::string& ActiveName() const
    {
        static const std::string kEmpty;
        return m_stack.empty() ? kEmpty : m_stack.back().name;
    }
    // The stack-owned preloader every entry's runtime shares (configured
    // from the Start settings' project root and scene provider).
    AssetPreloader& Preloader() { return m_preloader; }
    const AssetPreloader& Preloader() const { return m_preloader; }

private:
    struct Entry {
        std::string name;
        Scene scene;
        EventRuntime runtime;
    };

    // Pushes a fresh entry for `name` over the current top.
    bool PushEntry(std::string name, Scene&& scene);
    // Applies the switch the top runtime recorded during its tick.
    void ApplyPendingSwitch();
    bool LoadScene(const std::string& name, Scene& outScene) const;

    std::vector<Entry> m_stack;
    EventRuntimeSettings m_settings;
    AssetPreloader m_preloader;
    SwitchSink m_switchSink = nullptr;
    void* m_switchContext = nullptr;
};

} // namespace eg
