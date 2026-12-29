#pragma once

#include <eg/engine/FixedTimestep.hpp>
#include <eg/engine/Scene.hpp>

#include <cstdint>
#include <optional>

namespace eg {

enum class RuntimeState { Stopped, Running, Paused };

class RuntimeSession {
public:
    void Start(const Scene& editScene)
    {
        m_scene = editScene;
        m_clock.Reset();
        m_ticks = 0;
        m_elapsedSeconds = 0.0;
        m_lastDeltaSeconds = 0.0;
        m_state = RuntimeState::Running;
    }

    // Clock-only mode for hosts that own the runtime scene themselves (the
    // editor's scene stack): same pause/tick bookkeeping, no scene copy.
    void StartClockOnly()
    {
        m_scene.reset();
        m_clock.Reset();
        m_ticks = 0;
        m_elapsedSeconds = 0.0;
        m_lastDeltaSeconds = 0.0;
        m_state = RuntimeState::Running;
    }

    void Pause() { if (m_state == RuntimeState::Running) m_state = RuntimeState::Paused; }
    void Resume() { if (m_state == RuntimeState::Paused) m_state = RuntimeState::Running; }
    void Stop()
    {
        m_scene.reset();
        m_clock.Reset();
        m_ticks = 0;
        m_elapsedSeconds = 0.0;
        m_lastDeltaSeconds = 0.0;
        m_state = RuntimeState::Stopped;
    }

    template <typename Update>
    std::size_t Advance(double frameSeconds, Update&& update)
    {
        if (m_state != RuntimeState::Running || !m_scene)
            return 0;
        return m_clock.Advance(frameSeconds, [&](double deltaSeconds) {
            m_lastDeltaSeconds = deltaSeconds;
            m_elapsedSeconds += deltaSeconds;
            ++m_ticks;
            update(*m_scene, deltaSeconds);
        });
    }

    // Clock-only counterpart of Advance for StartClockOnly sessions: the
    // update receives just the fixed delta.
    template <typename Update>
    std::size_t AdvanceClock(double frameSeconds, Update&& update)
    {
        if (m_state != RuntimeState::Running)
            return 0;
        return m_clock.Advance(frameSeconds, [&](double deltaSeconds) {
            m_lastDeltaSeconds = deltaSeconds;
            m_elapsedSeconds += deltaSeconds;
            ++m_ticks;
            update(deltaSeconds);
        });
    }

    RuntimeState State() const { return m_state; }
    bool IsPlaying() const { return m_state != RuntimeState::Stopped; }
    bool IsPaused() const { return m_state == RuntimeState::Paused; }
    Scene* RuntimeScene() { return m_scene ? &*m_scene : nullptr; }
    const Scene* RuntimeScene() const { return m_scene ? &*m_scene : nullptr; }
    std::uint64_t TickCount() const { return m_ticks; }
    double ElapsedSeconds() const { return m_elapsedSeconds; }
    double LastDeltaSeconds() const { return m_lastDeltaSeconds; }
    double FixedDeltaSeconds() const { return m_clock.StepSeconds(); }
    double InterpolationAlpha() const { return m_clock.InterpolationAlpha(); }

private:
    std::optional<Scene> m_scene;
    FixedTimestep m_clock;
    RuntimeState m_state = RuntimeState::Stopped;
    std::uint64_t m_ticks = 0;
    double m_elapsedSeconds = 0.0;
    double m_lastDeltaSeconds = 0.0;
};

} // namespace eg
