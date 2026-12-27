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
        Forest::RunRecord run{.api = "OpenGL",
                              .adapter = "GPU \"name\"\n\\",
                              .driver = "Mesa",
                              .software = false,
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
        Check(field("adapter").TryString() == run.adapter && field("driver").TryString() == "Mesa" &&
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

        run.driver = {};
        Check(parse().Root().TryObject().value().Find("driver").value().IsNull(), "Missing driver should be null");
        ExpectFailure([&] { Forest::WriteRunRecord("", run); });
        run.stats.fps = std::numeric_limits<double>::infinity();
        ExpectFailure([&] { Forest::EncodeRunRecord(run); });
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
