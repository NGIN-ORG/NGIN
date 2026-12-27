#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <algorithm>
#include <stdexcept>

namespace Forest
{
    struct FrameStatistics
    {
        double fps, p50, p95, p99, worst;
    };

    // Values are successive present intervals in milliseconds. Use nearest-rank percentiles.
    inline auto Summarize(NGIN::Containers::Vector<double> &intervals) -> FrameStatistics
    {
        const auto count = intervals.Size();
        if (!count) throw std::invalid_argument("No frame intervals");
        double total = 0;
        for (auto value : intervals) total += value;
        if (!(total > 0)) throw std::invalid_argument("Invalid benchmark duration");
        std::sort(intervals.begin(), intervals.end());
        const auto percentile = [&](unsigned p) { return intervals[(count * p - 1) / 100]; };
        return {1000.0 * count / total, percentile(50), percentile(95), percentile(99), intervals[count - 1]};
    }
}
