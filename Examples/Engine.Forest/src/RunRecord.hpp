#pragma once

#include "Benchmark.hpp"
#include "Grove.hpp"

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Serialization/JSON/JsonBuilder.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Forest
{
    struct HostInterval
    {
        NGIN::UInt64 pollAcquireNs, updateSubmitNs, presentNs;
    };

    // Queue completion is ordered, even when two drains split one frame.
    // Include page uploads before the camera and waits for dependent work.
    class FrameClock
    {
        NGIN::Graphics::QueuePoint m_first{};
        NGIN::UInt64 m_begin{};
        double m_period{};
        unsigned m_bits{};
        bool m_camera{};

      public:
        NGIN::Containers::Vector<double> milliseconds;

        void Observe(const NGIN::Graphics::GpuTiming& sample, unsigned graphicsQueue)
        {
            if (sample.point.queue != graphicsQueue) return;
            if (!m_bits)
            {
                if (!sample.validBits || sample.validBits > 64 || !(sample.periodNs > 0))
                    throw std::runtime_error("Invalid graphics timestamp");
                m_first = sample.point;
                m_begin = sample.beginTick;
                m_period = sample.periodNs;
                m_bits = sample.validBits;
            }
            if (sample.point.device != m_first.device || sample.point.value < m_first.value ||
                m_period != sample.periodNs || m_bits != sample.validBits)
                throw std::runtime_error("Inconsistent graphics timestamps");
            if (sample.label == "Upload camera")
            {
                if (m_camera) throw std::runtime_error("Missing GPU frame boundary");
                m_camera = true;
            }
            if (sample.label != "Present") return;
            if (!m_camera) throw std::runtime_error("Incomplete GPU frame");
            const auto ticks = (sample.endTick - m_begin) & (UINT64_MAX >> (64 - m_bits));
            milliseconds.PushBack(double(ticks) * m_period / 1e6);
            m_bits = 0;
            m_camera = false;
        }

        auto Complete(unsigned frames) const -> bool { return !m_bits && milliseconds.Size() == frames; }
    };

    struct PassCost
    {
        std::string label;
        unsigned queue{}, samples{};
        double totalNs{}, peakNs{};
    };

    inline void WriteTrace(const std::string &path, std::span<const HostInterval> intervals,
                           std::span<const double> graphicsMs = {})
    {
        if (!graphicsMs.empty() && intervals.size() != graphicsMs.size())
            throw std::runtime_error("GPU and CPU trace lengths differ");
        std::ofstream out(path, std::ios::binary);
        if (!out) throw std::runtime_error("Cannot open benchmark trace");
        out << "sample,pollAcquireNs,updateSubmitNs,presentNs" << (graphicsMs.empty() ? "\n" : ",graphicsSpanNs\n");
        unsigned sample = 0;
        for (const auto &row : intervals)
        {
            out << ++sample << ',' << row.pollAcquireNs << ',' << row.updateSubmitNs << ',' << row.presentNs;
            if (!graphicsMs.empty()) out << ',' << std::uint64_t(graphicsMs[sample - 1] * 1e6 + .5);
            out << '\n';
        }
        out.close();
        if (!out) throw std::runtime_error("Benchmark trace write failed");
    }

    struct RunRecord
    {
        std::string_view api;
        const NGIN::Graphics::DeviceInfo &device;
        NGIN::Graphics::MemoryBudget budget;
        unsigned width, height, shadow;
        bool voxel, wind, dusk, hud, validation;
        unsigned warmup, samples;
        FrameStatistics stats;
        std::span<char *const> arguments;
        bool trace = false;
        bool expedition = false;
        Residency resident{};
        bool mesh{};
        std::span<const PassCost> costs{};
        std::uint64_t pyramidBytes{};
        bool cameraRoute{};
        std::uint64_t temporalBytes{};
        std::uint64_t probeBytes{};
        std::uint64_t probeBakeNs{};
        bool scRgb{};
        bool paced{}, stationary{}, freezeStream{}, disableCull{};
        std::uint64_t firstPresentNs{}, peakWorkingSet{}, peakLocalUsage{}, minimumBudget{};
        double gpuP95Ms{};
    };

    // Build after timing finishes. Preserve argument boundaries even for paths containing spaces.
    inline auto EncodeRunRecord(const RunRecord &run) -> std::string
    {
        namespace JSON = NGIN::Serialization::JSON;
        const auto checked = [](auto result) {
            if (!result) throw std::runtime_error(result.error().message.CStr());
            return std::move(result).value();
        };

        JSON::Builder json;
        NGIN::Containers::Vector<JSON::NodeId> command;
        command.Reserve(run.arguments.size());
        for (const char *argument : run.arguments) command.PushBack(checked(json.String(argument)));

#ifdef _WIN32
        constexpr auto platform = "Windows";
#else
        constexpr auto platform = "Linux";
#endif
#if defined(__clang__)
        constexpr auto compiler = "Clang " __clang_version__;
#elif defined(__GNUC__)
        constexpr auto compiler = "GCC " __VERSION__;
#elif defined(_MSC_VER)
        const auto compiler = "MSVC " + std::to_string(_MSC_FULL_VER);
#else
        constexpr auto compiler = "unknown";
#endif
#ifdef NDEBUG
        constexpr bool assertions = false;
#else
        constexpr bool assertions = true;
#endif
#ifdef FOREST_BUILD_CONFIGURATION
        const auto configuration = checked(json.String(FOREST_BUILD_CONFIGURATION));
#else
        const auto configuration = checked(json.Null());
#endif
        const auto &info = run.device;
        const auto optionalUInt = [&](auto value) { return checked(value ? json.UInt(value) : json.Null()); };
        const auto optionalFeature = [&](auto value) { return checked(value ? json.Bool(*value) : json.Null()); };
        const JSON::ObjectMember capabilities[] = {
            {"vendorId", optionalUInt(info.vendorId)},
            {"deviceId", optionalUInt(info.deviceId)},
            {"graphicsQueue", checked(json.UInt(info.queues[0]))},
            {"computeQueue", checked(json.UInt(info.queues[1]))},
            {"transferQueue", checked(json.UInt(info.queues[2]))},
            {"maxDrawCount", checked(json.UInt(info.maxDrawCount))},
            {"maxSampledTextures", checked(json.UInt(info.maxSampledTextures))},
            {"maxTextureWidth", optionalUInt(info.maxTextureWidth)},
            {"maxTextureHeight", optionalUInt(info.maxTextureHeight)},
            {"nativeMeshShader", optionalFeature(info.nativeMeshShader)},
            {"nativeTaskShader", optionalFeature(info.nativeTaskShader)},
            {"graphicsTimestampPeriodNs", checked(info.graphicsTimestampValidBits
                                                       ? json.Double(info.graphicsTimestampPeriodNs) : json.Null())},
            {"graphicsTimestampValidBits", optionalUInt(info.graphicsTimestampValidBits)},
            {"localBudgetBytes", checked(run.budget.available ? json.UInt(run.budget.budget) : json.Null())},
            {"localUsageBytes", checked(run.budget.available ? json.UInt(run.budget.usage) : json.Null())},
        };
        const auto& r = run.resident;
        NGIN::Containers::Vector<JSON::NodeId> timings;
        for (const auto& cost : run.costs)
        {
            if (!cost.samples) throw std::runtime_error("Missing GPU timing samples");
            const JSON::ObjectMember row[] = {
                {"pass", checked(json.String(cost.label))},
                {"queue", checked(json.UInt(cost.queue))},
                {"samples", checked(json.UInt(cost.samples))},
                {"meanUs", checked(json.Double(cost.totalNs / cost.samples / 1000.))},
                {"peakUs", checked(json.Double(cost.peakNs / 1000.))},
            };
            timings.PushBack(checked(json.Object(row)));
        }
        const JSON::ObjectMember stream[] = {
            {"arenaBytes", checked(json.UInt(r.arenaBytes))},
            {"preparedBytes", checked(json.UInt(r.preparedBytes))},
            {"preparedCuts", checked(json.UInt(r.preparedCuts))},
            {"coldCuts", checked(json.UInt(r.coldCuts))},
            {"peakCells", checked(json.UInt(r.peakActive))},
            {"peakUpdateBytes", checked(json.UInt(r.peakUpload))},
            {"totalUploadedBytes", checked(json.UInt(r.totalBytes))},
            {"staleJobs", checked(json.UInt(r.stale))},
            {"innerCellMisses", checked(json.UInt(r.missed))},
            {"activeCells", checked(json.UInt(r.active))},
            {"refinedCells", checked(json.UInt(r.refined))},
            {"activeTrees", checked(json.UInt(r.trees))},
            {"activeClumps", checked(json.UInt(r.clumps))},
            {"candidateTriangles", checked(json.UInt(r.triangles))},
        };
        const JSON::ObjectMember fields[] = {
            {"version", checked(json.UInt(1))},
            {"benchmark", checked(json.String(run.stationary ? "Engine.Forest.Stationary"
                                          : run.expedition ? "Engine.Forest.Expedition"
                                          : run.cameraRoute ? "Engine.Forest.Camera" : "Engine.Forest.Trail"))},
            {"wilderness", checked(run.voxel ? json.Null() : json.Object(stream))},
            {"command", checked(json.Array(command))},
            {"platform", checked(json.String(platform))},
            {"compiler", checked(json.String(compiler))},
            {"configuration", configuration},
            {"assertions", checked(json.Bool(assertions))},
            {"api", checked(json.String(run.api))},
            {"adapter", checked(json.String(info.adapter))},
            {"driver", checked(info.driver.empty() ? json.Null() : json.String(info.driver))},
            {"software", checked(json.Bool(info.software))},
            {"capabilities", checked(json.Object(capabilities))},
            {"hostTrace", checked(json.Bool(run.trace))},
            {"gpuTimings", checked(json.Array(timings))},
            {"width", checked(json.UInt(run.width))},
            {"height", checked(json.UInt(run.height))},
            {"shadowSize", checked(json.UInt(run.shadow))},
            {"world", checked(json.String(run.voxel ? "voxel" : "forest"))},
            {"geometry", checked(json.String(run.mesh ? "mesh" : "indexed"))},
            {"pyramidBytes", checked(json.UInt(run.pyramidBytes))},
            {"temporalBytes", checked(json.UInt(run.temporalBytes))},
            {"probeBytes", checked(json.UInt(run.probeBytes))},
            {"probeBakeNs", checked(json.UInt(run.probeBakeNs))},
            {"scRgb", checked(json.Bool(run.scRgb))},
            {"wind", checked(json.Bool(run.wind))},
            {"dusk", checked(json.Bool(run.dusk))},
            {"hud", checked(json.Bool(run.hud))},
            {"validation", checked(json.Bool(run.validation))},
            {"timing", checked(json.String("Host intervals between successful presents, nearest-rank percentiles"))},
            {"vsyncRequested", checked(json.Bool(run.paced))},
            {"culling", checked(json.Bool(!run.disableCull))},
            {"frozenStream", checked(json.Bool(run.freezeStream))},
            {"streamWorkers", checked(json.UInt(r.workers))},
            {"pageStagingBytes", checked(json.UInt(r.stagingBytes))},
            {"maxRequestFrames", checked(json.UInt(r.maxRequestFrames))},
            {"peakPending", checked(json.UInt(r.peakPending))},
            {"firstPresentNs", optionalUInt(run.firstPresentNs)},
            {"peakWorkingSetBytes", optionalUInt(run.peakWorkingSet)},
            {"peakLocalUsageBytes", optionalUInt(run.peakLocalUsage)},
            {"minimumBudgetBytes", optionalUInt(run.minimumBudget)},
            {"graphicsSpanP95Ms", checked(run.gpuP95Ms ? json.Double(run.gpuP95Ms) : json.Null())},
            {"simulationHz", checked(json.UInt(60))},
            {"warmup", checked(json.UInt(run.warmup))},
            {"samples", checked(json.UInt(run.samples))},
            {"fps", checked(json.Double(run.stats.fps))},
            {"p50Ms", checked(json.Double(run.stats.p50))},
            {"p95Ms", checked(json.Double(run.stats.p95))},
            {"p99Ms", checked(json.Double(run.stats.p99))},
            {"worstMs", checked(json.Double(run.stats.worst))},
        };
        const auto document = checked(json.Finish(checked(json.Object(fields))));
        return checked(JSON::Writer::Write(document, {.pretty = true}));
    }

    inline void WriteRunRecord(const char *path, const RunRecord &run)
    {
        const auto json = EncodeRunRecord(run);
        std::ofstream out(path, std::ios::binary);
        if (!out) throw std::runtime_error("Cannot open benchmark record");
        out << json << '\n';
        out.close();
        if (!out) throw std::runtime_error("Benchmark record write failed");
    }
}
