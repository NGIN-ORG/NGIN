#include "../src/RunRecord.hpp"

#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <iostream>
#include <limits>

namespace
{
    void Check(bool success, const char *message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void ExpectFailure(auto action)
    {
        try
        {
            action();
        }
        catch (const std::runtime_error &)
        {
            return;
        }
        throw std::runtime_error("Expected benchmark record failure");
    }

    void Test()
    {
        char program[] = R"(C:\My Games\Engine.Forest.exe)";
        char file[] = "path with spaces\t\"record\".json";
        char *arguments[]{program, file};
        NGIN::Graphics::DeviceInfo device{.api = NGIN::Graphics::Api::OpenGL,
                                          .adapter = "GPU \"name\"\n\\",
                                          .driver = "Mesa"};
        Forest::RunRecord run{.api = "OpenGL",
                              .device = device,
                              .width = 1280,
                              .height = 720,
                              .shadow = 2048,
                              .voxel = true,
                              .wind = false,
                              .dusk = true,
                              .hud = false,
                              .validation = true,
                              .warmup = 30,
                              .samples = 120,
                              .stats = {87.5, 10.1, 15.2, 22.3, 25.4},
                              .arguments = arguments};

        const auto parse = [&] {
            auto result = NGIN::Serialization::JSON::Parse(Forest::EncodeRunRecord(run));
            Check(result.has_value(), "Invalid JSON record");
            return std::move(result).value();
        };
        const auto document = parse();
        const auto object = document.Root().TryObject().value();
        const auto field = [&](const char *key) { return object.Find(key).value(); };
        const auto command = field("command").TryArray().value();
        Check(command.Size() == 2 && command[0].TryString() == program && command[1].TryString() == file,
              "Arguments changed during serialization");
        Check(field("adapter").TryString() == device.adapter && field("driver").TryString() == "Mesa" &&
                  field("api").TryString() == "OpenGL" && field("software").TryBool() == false,
              "Wrong adapter details");
        Check(field("width").TryUInt64() == 1280 && field("shadowSize").TryUInt64() == 2048 &&
                  field("world").TryString() == "voxel" && field("wind").TryBool() == false &&
                  field("validation").TryBool() == true,
              "Wrong rendering settings");
        Check(field("warmup").TryUInt64() == 30 && field("samples").TryUInt64() == 120 &&
                  field("fps").TryDouble() == 87.5 && field("p95Ms").TryDouble() == 15.2 &&
                  field("p99Ms").TryDouble() == 22.3 && field("worstMs").TryDouble() == 25.4,
              "Wrong timing statistics");

        const auto missing = field("capabilities").TryObject().value();
        Check(field("wilderness").IsNull(), "Voxel record included inactive terrain");
        Check(field("temporalBytes").TryUInt64() == 0 && field("scRgb").TryBool() == false,
              "Incorrect default display settings");
        run.voxel = false;
        run.expedition = true;
        run.resident.peakActive = 121;
        run.resident.totalBytes = 5000000000ULL;
        run.temporalBytes = 32 * run.width * run.height;
        run.probeBytes = 90000;
        run.probeBakeNs = 50000000;
        run.scRgb = true;
        const Forest::PassCost cost[]{{"Grove", 1, 2, 8000, 5000}};
        run.costs = cost;
        const auto expedition = parse();
        Check(expedition.Root().TryObject()->Find("temporalBytes")->TryUInt64() == 29491200,
              "Incorrect history and motion allocation");
        Check(expedition.Root().TryObject()->Find("probeBytes")->TryUInt64() == 90000 &&
              expedition.Root().TryObject()->Find("probeBakeNs")->TryUInt64() == 50000000 &&
              expedition.Root().TryObject()->Find("scRgb")->TryBool() == true,
              "Incorrect light probe data");
        const auto gpu = expedition.Root().TryObject()->Find("gpuTimings")->TryArray().value()[0].TryObject().value();
        Check(gpu.Find("pass")->TryString() == "Grove" && gpu.Find("samples")->TryUInt64() == 2 &&
              gpu.Find("meanUs")->TryDouble() == 4 && gpu.Find("peakUs")->TryDouble() == 5,
              "Incorrect GPU timing units or average");
        const auto terrain = expedition.Root().TryObject()->Find("wilderness")->TryObject().value();
        Check(terrain.Find("peakCells")->TryUInt64() == 121 &&
              terrain.Find("totalUploadedBytes")->TryUInt64() == 5000000000ULL,
              "Expedition record lost stream counts");
        Check(missing.Find("nativeMeshShader")->IsNull() && missing.Find("graphicsTimestampPeriodNs")->IsNull() &&
                  missing.Find("localUsageBytes")->IsNull(), "Unreported device properties should be null");
        device.nativeMeshShader = true;
        device.nativeTaskShader = false;
        device.graphicsTimestampValidBits = 48;
        device.graphicsTimestampPeriodNs = 1.25;
        device.queues = {0, 1, 0};
        run.budget = {0, 1ULL << 34, true};
        const auto populated = parse();
        const auto caps = populated.Root().TryObject()->Find("capabilities")->TryObject().value();
        Check(caps.Find("nativeMeshShader")->TryBool() == true && caps.Find("nativeTaskShader")->TryBool() == false &&
                  caps.Find("graphicsTimestampPeriodNs")->TryDouble() == 1.25 &&
                  caps.Find("computeQueue")->TryUInt64() == 1 && caps.Find("localUsageBytes")->TryUInt64() == 0 &&
                  caps.Find("localBudgetBytes")->TryUInt64() == (1ULL << 34), "Incorrect device properties");
        device.driver.clear();
        Check(parse().Root().TryObject().value().Find("driver").value().IsNull(), "Missing driver should be null");
        ExpectFailure([&] { Forest::WriteRunRecord("", run); });
        run.stats.fps = std::numeric_limits<double>::infinity();
        ExpectFailure([&] { Forest::EncodeRunRecord(run); });
        const Forest::HostInterval trace[]{{200, 300, 400}, {50, 0, 10000000000ULL}};
        Forest::WriteTrace("intervals.csv", trace);
        std::ifstream input("intervals.csv");
        std::string line;
        Check(std::getline(input, line) && line == "sample,pollAcquireNs,updateSubmitNs,presentNs" &&
                  std::getline(input, line) && line == "1,200,300,400" &&
                  std::getline(input, line) && line == "2,50,0,10000000000" && !std::getline(input, line),
              "Trace lost sample order or duration precision");
        ExpectFailure([&] { Forest::WriteTrace("", trace); });
        Forest::FrameClock clock;
        clock.Observe({"Forest page upload", {1, 0, 1}, 0, 0xfffffff0, 0xfffffff4, .5, 32}, 0);
        clock.Observe({"Upload camera", {1, 0, 2}, 0, 0xfffffff5, 0xfffffff9, .5, 32}, 0);
        clock.Observe({"Elsewhere", {1, 1, 1}}, 0);
        Check(!clock.Complete(0), "Partial frames cannot be published");
        clock.Observe({"Present", {1, 0, 3}, 0, 4, 8, .5, 32}, 0);
        Check(clock.Complete(1) && clock.milliseconds[0] == 12.0 / 1e6, "Incorrect graphics queue span");
        ExpectFailure([&] { Forest::WriteTrace("unused.csv", trace, {clock.milliseconds.data(), 1}); });
        ExpectFailure([&] { clock.Observe({"Present", {1, 0, 4}, 0, 10, 12, 1, 64}, 0); });
    }
}

int main()
{
    try
    {
        Test();
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
