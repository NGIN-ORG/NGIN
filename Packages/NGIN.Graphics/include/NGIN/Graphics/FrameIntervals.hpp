#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace NGIN::Graphics
{
    /// Completed Present intervals, independent of simulation ticks and GPU timestamps.
    /// Retain the shortest suffix covering one second, up to 1024 intervals.
    class FrameIntervals
    {
    public:
        void Reset()
        {
            m_head = m_count = 0;
            m_sum = 0;
        }

        void Record(double intervalMs)
        {
            if (!(intervalMs > 0) || !std::isfinite(intervalMs)) return;
            if (m_count == m_samples.size()) Pop();
            m_samples[(m_head + m_count++) % m_samples.size()] = intervalMs;
            m_sum += intervalMs;
            while (m_count > 1 && m_sum - At(0) >= 1000.) Pop();
        }

        [[nodiscard]] auto Count() const -> std::size_t { return m_count; }
        /// Chronological order, with index zero the oldest retained interval.
        [[nodiscard]] auto At(std::size_t index) const -> double
        {
            return index < m_count ? m_samples[(m_head + index) % m_samples.size()] : 0.;
        }
        [[nodiscard]] auto Fps() const -> double { return m_count ? 1000. * double(m_count) / m_sum : 0.; }
        [[nodiscard]] auto Milliseconds() const -> double { return m_count ? m_sum / double(m_count) : 0.; }

    private:
        void Pop()
        {
            m_sum -= m_samples[m_head];
            m_head = (m_head + 1) % m_samples.size();
            --m_count;
        }

        std::array<double, 1024> m_samples{};
        std::size_t m_head{}, m_count{};
        double m_sum{};
    };
}
