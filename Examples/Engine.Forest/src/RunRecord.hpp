#pragma once

#include "Benchmark.hpp"

#include <NGIN/Serialization/JSON/JsonBuilder.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Forest
{
    struct RunRecord
    {
        std::string_view api, adapter, driver;
        bool software;
        unsigned width, height, shadow;
        bool voxel, wind, dusk, hud, validation;
        unsigned warmup, samples;
        FrameStatistics stats;
        std::span<char *const> arguments;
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
        const JSON::ObjectMember fields[] = {
            {"version", checked(json.UInt(1))},
            {"benchmark", checked(json.String("Engine.Forest.Trail"))},
            {"command", checked(json.Array(command))},
            {"platform", checked(json.String(platform))},
            {"compiler", checked(json.String(compiler))},
            {"configuration", configuration},
            {"assertions", checked(json.Bool(assertions))},
            {"api", checked(json.String(run.api))},
            {"adapter", checked(json.String(run.adapter))},
            {"driver", checked(run.driver.empty() ? json.Null() : json.String(run.driver))},
            {"software", checked(json.Bool(run.software))},
            {"width", checked(json.UInt(run.width))},
            {"height", checked(json.UInt(run.height))},
            {"shadowSize", checked(json.UInt(run.shadow))},
            {"world", checked(json.String(run.voxel ? "voxel" : "forest"))},
            {"wind", checked(json.Bool(run.wind))},
            {"dusk", checked(json.Bool(run.dusk))},
            {"hud", checked(json.Bool(run.hud))},
            {"validation", checked(json.Bool(run.validation))},
            {"timing", checked(json.String("Host intervals between successful presents, nearest-rank percentiles"))},
            {"vsyncRequested", checked(json.Bool(false))},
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
