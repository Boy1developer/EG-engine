#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eg {

// Bounds catch-up work so a long frame cannot cause an unbounded update spiral.
class FixedTimestep {
public:
    explicit FixedTimestep(double stepSeconds = 1.0 / 60.0, std::size_t maxStepsPerFrame = 8)
        : m_stepSeconds(stepSeconds > 0.0 && std::isfinite(stepSeconds) ? stepSeconds : 1.0 / 60.0),
          m_maxStepsPerFrame((std::max)(maxStepsPerFrame, std::size_t{1}))
    {
    }

    template <typename Update>
    std::size_t Advance(double frameSeconds, Update&& update)
    {
        if (!std::isfinite(frameSeconds) || frameSeconds <= 0.0)
            return 0;

        const double maxAccumulated = m_stepSeconds * static_cast<double>(m_maxStepsPerFrame);
        const double safeFrame = (std::min)(frameSeconds, maxAccumulated * 4.0);
        m_accumulator += safeFrame;
        if (m_accumulator > maxAccumulated) {
            m_droppedSeconds += m_accumulator - maxAccumulated;
            m_accumulator = maxAccumulated;
        }

        std::size_t steps = 0;
        while (m_accumulator >= m_stepSeconds && steps < m_maxStepsPerFrame) {
            update(m_stepSeconds);
            m_accumulator -= m_stepSeconds;
            ++steps;
        }
        return steps;
    }

    void Reset() { m_accumulator = 0.0; m_droppedSeconds = 0.0; }
    double StepSeconds() const { return m_stepSeconds; }
    double InterpolationAlpha() const { return m_accumulator / m_stepSeconds; }
    double DroppedSeconds() const { return m_droppedSeconds; }

private:
    double m_stepSeconds;
    std::size_t m_maxStepsPerFrame;
    double m_accumulator = 0.0;
    double m_droppedSeconds = 0.0;
};

} // namespace eg
