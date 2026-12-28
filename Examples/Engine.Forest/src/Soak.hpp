#pragma once

#include <chrono>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace Forest
{
    inline auto WorkingSetBytes() -> std::uint64_t
    {
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS counters{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
            throw std::runtime_error("Cannot sample player working set");
        return counters.WorkingSetSize;
#else
        return 0; // Unavailable, never interpreted as a passing measurement.
#endif
    }

    class Soak
    {
        using Clock = std::chrono::steady_clock;
        Clock::time_point m_start = Clock::now(), m_next = m_start;
        std::chrono::seconds m_duration;
        std::uint64_t m_cap;
        std::ofstream m_log;

      public:
        Soak(unsigned seconds, unsigned mib, const char* log)
            : m_duration(seconds), m_cap(std::uint64_t(mib) << 20), m_log(log)
        {
            m_log.exceptions(std::ios::badbit | std::ios::failbit);
            m_log << "seconds,frames,workingSet,gpuUsage,gpuBudget,limit,active,pending,missed,peakUpload,drained\n";
        }

        auto Sample(unsigned frames, G::MemoryBudget budget, const Residency& cells, bool drained = false) -> bool
        {
            const auto now = Clock::now();
            const auto elapsed = now - m_start;
            if (drained && elapsed < m_duration) throw std::runtime_error("Soak interrupted");
            if (now >= m_next || drained)
            {
                const auto limit = std::min(m_cap, budget.budget / 5 * 4);
                const auto working = WorkingSetBytes();
                m_log << std::chrono::duration<double>(elapsed).count() << ',' << frames << ',' << working << ','
                      << budget.usage << ',' << budget.budget << ',' << limit << ',' << cells.active << ','
                      << cells.pending << ',' << cells.missed << ',' << cells.peakUpload << ',' << drained << std::endl;
                if (!budget.available || budget.usage > limit || working > (6ull << 30))
                    throw std::runtime_error("Soak memory cap exceeded or budget unavailable");
                m_next = now + std::chrono::seconds(1);
            }
            if (!cells.active || cells.missed || (drained && cells.pending))
                throw std::runtime_error("Incomplete streaming during soak");
            return elapsed >= m_duration;
        }
    };
}
