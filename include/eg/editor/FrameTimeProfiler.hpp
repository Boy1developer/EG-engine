#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <vector>

namespace eg::editor {

struct FrameTimeSummary {
    double averageMilliseconds = 0.0;
    double p95Milliseconds = 0.0;
    std::size_t sampleCount = 0;
};

class FrameTimeProfiler {
public:
    explicit FrameTimeProfiler(std::size_t capacity = 240)
        : m_capacity((std::max)(capacity, std::size_t{1}))
    {
    }

    void AddSample(double seconds)
    {
        if (!std::isfinite(seconds) || seconds <= 0.0) return;
        m_samples.push_back(seconds * 1000.0);
        if (m_samples.size() > m_capacity) m_samples.pop_front();
    }

    FrameTimeSummary Summary() const
    {
        FrameTimeSummary result{};
        result.sampleCount = m_samples.size();
        if (m_samples.empty()) return result;
        std::vector<double> sorted(m_samples.begin(), m_samples.end());
        double sum = 0.0;
        for (double sample : sorted) sum += sample;
        std::sort(sorted.begin(), sorted.end());
        const std::size_t percentile = (sorted.size() * 95 + 99) / 100 - 1;
        result.averageMilliseconds = sum / static_cast<double>(sorted.size());
        result.p95Milliseconds = sorted[percentile];
        return result;
    }

    void Reset() { m_samples.clear(); }

private:
    std::size_t m_capacity;
    std::deque<double> m_samples;
};

} // namespace eg::editor
