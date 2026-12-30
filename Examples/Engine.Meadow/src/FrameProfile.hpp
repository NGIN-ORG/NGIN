#pragma once

#include <NGIN/Renderer/Terrain/Renderer.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    // Match completed timestamps to the exact submission, never to whichever
    // frame happens to be on screen when the GPU finishes. Other command lists
    // on the same device (asset uploads, acceleration structures) are excluded.
    class FrameProfile
    {
        using Device = NGIN::Graphics::Device;
        using Point = NGIN::Graphics::QueuePoint;

        struct Pass
        {
            PassTiming submitted;
            double ms{-1};
        };
        struct FrameRecord
        {
            unsigned index{};
            bool warmup{};
            double cpu{}, interval{};
            std::vector<Pass> passes;
            [[nodiscard]] auto Complete() const -> bool
            {
                return !passes.empty() && std::ranges::all_of(passes, [](const Pass& pass) { return pass.ms >= 0; });
            }
        };
        struct Totals
        {
            std::size_t expected{}, observed{};
            std::vector<double> samples;
        };

    public:
        FrameProfile(Device& gpu, bool requested, bool disabled, unsigned limit, const std::filesystem::path& trace)
            : m_gpu(gpu), m_requested(requested), m_disabled(disabled), m_limit(limit), m_trace(trace)
        {
            if (disabled)
                std::cout << "GPU timings disabled\n";
            if (requested && !gpu.Info().gpuTimestamps)
                std::cout << "GPU timings unavailable on this device\n";
        }

        void Enable(Renderer& renderer, bool graph)
        {
            const bool enabled = !m_disabled && m_gpu.Info().gpuTimestamps && (m_requested || graph);
            if (m_enabled == enabled) return;
            Check(m_gpu.SetGpuTiming(enabled));
            renderer.Profile(enabled);
            m_enabled = enabled;
        }

        void Record(const Renderer& renderer, unsigned index, bool warmup, double cpuMs, double intervalMs,
                    Point overlay = {})
        {
            m_cpu = cpuMs;
            if (m_enabled)
            {
                FrameRecord record{index, warmup, cpuMs, intervalMs};
                record.passes.reserve(renderer.Timings().size() + 1);
                for (auto point : renderer.Timings()) record.passes.push_back({point});
                if (overlay.value) record.passes.push_back({{"Stats UI", overlay}});
                m_pending.push_back(std::move(record));
            }
            // The device ring holds 2048 lists. Drain every frame while
            // profiling, without waiting or assuming how far behind the GPU is.
            if (!m_pending.empty()) Collect(false);
        }

        auto Details(unsigned current) const -> std::vector<std::string>
        {
            const auto cpu = std::format("CPU SUBMIT {:5.2f} ms", m_cpu);
            if (m_disabled) return {cpu, "GPU TIMING DISABLED"};
            if (!m_gpu.Info().gpuTimestamps) return {cpu, "GPU TIMING UNAVAILABLE"};
            if (!m_latest || m_latest->warmup) return {cpu, "GPU PENDING"};
            const auto& frame = *m_latest;
            std::vector<std::string> lines;
            lines.push_back(std::format("CPU SUBMIT {:5.2f} ms", frame.cpu));
            if (!frame.Complete())
                lines.emplace_back("GPU INCOMPLETE");
            else
            {
                double sum{};
                for (const auto& pass : frame.passes) sum += pass.ms;
                lines.push_back(std::format("GPU LISTS  {:5.2f} ms  AGE {}", sum, current - frame.index));
            }
            for (const auto& pass : frame.passes)
            {
                std::string label(pass.submitted.label);
                if (label == "Meadow presentation") label = "Resolve";
                if (label == "GI surface cache") label = "GI";
                for (char& c : label) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
                lines.push_back(pass.ms < 0 ? label + " MISSING" : std::format("{:<16} {:5.2f} ms", label, pass.ms));
            }
            return lines;
        }

        // The player has drained the renderer and any separate UI submission.
        void Finish(Renderer& renderer)
        {
            if (m_enabled)
            {
                Check(m_gpu.SetGpuTiming(false));
                renderer.Profile(false);
                m_enabled = false;
            }
            if (!m_pending.empty()) Collect(true);
            if (!m_requested || !m_gpu.Info().gpuTimestamps) return;
            if (!m_trace.empty()) Write();
            std::cout << "GPU frames | " << m_frames << " measured, " << m_warmup << " warm-up, "
                      << m_missing << " incomplete\n";
            for (auto& [label, totals] : m_totals)
            {
                auto& times = totals.samples;
                std::cout << (label == "GI surface cache" ? "GI dispatch and composite" : label)
                          << " GPU | samples " << totals.observed << " of " << totals.expected;
                if (!times.empty())
                {
                    std::ranges::sort(times);
                    if (times.size() < totals.observed) std::cout << " (latest " << times.size() << ")";
                    std::cout << ", p50 " << times[(times.size() - 1) / 2] << " ms, p95 "
                              << times[std::size_t(std::ceil(times.size() * .95)) - 1] << " ms";
                }
                std::cout << '\n';
            }
            if (m_missing) throw std::runtime_error("Incomplete GPU profile. Inspect the missing pass samples");
        }

    private:
        static void Check(NGIN::Graphics::Result<void> result)
        {
            if (!result) throw std::runtime_error(result.error().message);
        }

        void Collect(bool final)
        {
            auto ready = m_gpu.DrainGpuTimings();
            if (!ready) throw std::runtime_error(ready.error().message);
            for (const auto& sample : *ready)
            {
                for (auto& frame : m_pending)
                {
                    auto it = std::ranges::find_if(frame.passes, [&](const Pass& pass) {
                        return pass.submitted.point == sample.point && pass.submitted.label == sample.label;
                    });
                    if (it == frame.passes.end()) continue;
                    it->ms = sample.nanoseconds * 1.e-6;
                    break;
                }
            }
            // Even a broken timer cannot grow the live queue indefinitely.
            while (!m_pending.empty() && (final || m_pending.size() > 64 || m_pending.front().Complete()))
            {
                auto record = std::move(m_pending.front());
                m_pending.pop_front();
                m_latest = record;
                if (!m_requested) continue;
                m_missing += !record.Complete();
                if (record.warmup) ++m_warmup;
                else
                {
                    ++m_frames;
                    for (auto& pass : record.passes)
                    {
                        auto& totals = m_totals[pass.submitted.label];
                        ++totals.expected;
                        if (pass.ms < 0) continue;
                        const auto slot = totals.observed++ % m_limit;
                        if (totals.samples.size() < m_limit) totals.samples.push_back(pass.ms);
                        else totals.samples[slot] = pass.ms;
                    }
                }
                if (!m_trace.empty()) m_traceFrames.push_back(std::move(record));
            }
        }

        void Write() const
        {
            auto path = m_trace;
            path += ".gpu.csv";
            std::ofstream out(path);
            out.exceptions(std::ios::badbit | std::ios::failbit);
            out << "frame,warmup,queue,submission,pass,gpu_ms,cpu_submit_ms,present_ms\n";
            for (const auto& frame : m_traceFrames)
                for (const auto& pass : frame.passes)
                {
                    const auto& point = pass.submitted.point;
                    out << frame.index << ',' << frame.warmup << ',' << point.queue << ',' << point.value << ','
                        << pass.submitted.label << ',';
                    if (pass.ms >= 0) out << pass.ms;
                    else out << "missing";
                    out << ',' << frame.cpu << ',' << frame.interval << '\n';
                }
            out.close();
        }

        Device& m_gpu;
        bool m_requested{}, m_disabled{}, m_enabled{};
        double m_cpu{};
        unsigned m_limit{}, m_frames{}, m_warmup{}, m_missing{};
        std::filesystem::path m_trace;
        std::optional<FrameRecord> m_latest;
        std::deque<FrameRecord> m_pending;
        std::vector<FrameRecord> m_traceFrames;
        std::map<std::string_view, Totals> m_totals;
    };
}
