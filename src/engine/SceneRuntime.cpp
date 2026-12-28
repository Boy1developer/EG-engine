#include <eg/engine/SceneRuntime.hpp>

#include <utility>

namespace eg {

void SceneRuntime::Start(std::string name, Scene scene, const EventRuntimeSettings& settings)
{
    Stop();
    m_settings = settings;
    m_preloader.Configure(settings.projectRoot,
                          AssetSceneProvider{settings.sceneProvider.context,
                                             settings.sceneProvider.load});
    m_stack.reserve(8);
    PushEntry(std::move(name), std::move(scene));
}

void SceneRuntime::Stop()
{
    for (Entry& entry : m_stack)
        entry.runtime.Stop();
    m_stack.clear();
    m_preloader.Stop();
}

void SceneRuntime::NotifyResumed()
{
    if (EventRuntime* runtime = ActiveRuntime())
        runtime->NotifyResumed();
}

void SceneRuntime::Tick(const float fixedDelta, const InputSnapshot& input)
{
    if (m_stack.empty())
        return;
    Entry& top = m_stack.back();
    top.runtime.Tick(top.scene, fixedDelta, input);
    ApplyPendingSwitch();
}

bool SceneRuntime::LoadScene(const std::string& name, Scene& outScene) const
{
    if (m_settings.sceneProvider.load == nullptr)
        return false;
    return m_settings.sceneProvider.load(m_settings.sceneProvider.context, name, outScene);
}

bool SceneRuntime::PushEntry(std::string name, Scene&& scene)
{
    Entry entry;
    entry.name = name;
    entry.scene = std::move(scene);
    EventRuntimeSettings settings = m_settings;
    settings.sceneName = entry.name;
    // The entries below never change while this entry lives, so the stack
    // context is a compile-time constant for its runtime.
    settings.pausedSceneNames.clear();
    settings.pausedSceneNames.reserve(m_stack.size());
    for (const Entry& below : m_stack)
        settings.pausedSceneNames.push_back(below.name);
    settings.previousSceneName = m_stack.empty() ? std::string() : m_stack.back().name;
    settings.preloader = &m_preloader;
    entry.runtime.Start(entry.scene, settings);
    m_stack.push_back(std::move(entry));
    return true;
}

void SceneRuntime::ApplyPendingSwitch()
{
    if (m_stack.empty())
        return;
    const SceneSwitchRequest request = m_stack.back().runtime.TakeSceneSwitch();
    switch (request.kind) {
    case SceneSwitchKind::None: return;
    case SceneSwitchKind::Return: {
        if (m_stack.size() <= 1)
            return; // nothing below: returning does nothing
        m_stack.back().runtime.Stop();
        m_stack.pop_back();
        m_stack.back().runtime.NotifySceneResumed();
        return;
    }
    case SceneSwitchKind::Change: {
        Scene loaded;
        if (!LoadScene(request.name, loaded))
            return; // unknown scene: silently keep the current stack
        if (request.stopOthers) {
            // Stop every paused scene too; the preloader keeps running.
            for (Entry& entry : m_stack)
                entry.runtime.Stop();
            m_stack.clear();
        } else {
            m_stack.back().runtime.Stop();
            m_stack.pop_back();
        }
        PushEntry(request.name, std::move(loaded));
        break;
    }
    case SceneSwitchKind::PauseAndStart: {
        if (m_stack.size() >= kMaximumStackDepth)
            return;
        Scene loaded;
        if (!LoadScene(request.name, loaded))
            return; // unknown scene: silently keep the current one
        PushEntry(request.name, std::move(loaded));
        break;
    }
    }
    if (m_switchSink != nullptr)
        m_switchSink(m_switchContext, *this);
}

} // namespace eg
