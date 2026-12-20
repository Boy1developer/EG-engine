#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <vector>

namespace eg::editor {

struct FrameTimeSummary {
    double averageMilliseconds = 0.0;
    double p50Milliseconds = 0.0;
    double p95Milliseconds = 0.0;
    double p99Milliseconds = 0.0;
    double maxMilliseconds = 0.0;
    // Frames slower than twice the median: the hitch count the frame budget
    // forbids after the warm-up.
    std::size_t framesOverDoubleMedian = 0;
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
        // Same ceiling percentile as the original p95 formula.
        const auto percentileAt = [&sorted](const std::size_t percent) {
            return sorted[(sorted.size() * percent + 99) / 100 - 1];
        };
        const double median = percentileAt(50);
        result.averageMilliseconds = sum / static_cast<double>(sorted.size());
        result.p50Milliseconds = median;
        result.p95Milliseconds = percentileAt(95);
        result.p99Milliseconds = percentileAt(99);
        result.maxMilliseconds = sorted.back();
        for (double sample : sorted) {
            if (sample > median * 2.0) ++result.framesOverDoubleMedian;
        }
        return result;
    }

    void Reset() { m_samples.clear(); }

private:
    std::size_t m_capacity;
    std::deque<double> m_samples;
};

} // namespace eg::editor
