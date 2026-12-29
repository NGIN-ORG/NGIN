#include <NGIN/Graphics/DiagnosticLog.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <iostream>
#include <stdexcept>

int main()
try
{
    using Log = NGIN::Graphics::DiagnosticLog;
    using Level = Log::Level;
    auto check = [](bool ok, const char* message) {
        if (!ok) throw std::runtime_error(message);
    };
    Log log;
    log.Device({.api = NGIN::Graphics::Api::Vulkan, .adapter = "test", .driver = "123"});
    log.Record("app", Level::Info, "start");
    for (int i = 0; i < 10; ++i)
    {
        log.Record("graphics", Level::Warn, "validation");
        log.Record("graphics", Level::Warn, "another warning");
    }
    check(log.Events(Level::Warn).contains(R"("count":10)") && !log.Events(Level::Warn).contains("start"), "Repeat grouping");
    check(log.Events(Level::Error) == "[]" && log.Events(Level::Warn, "shader") == "[]", "Severity and subsystem");
    log.Record("shader", Level::Error, R"(C:\Users\someone\private.hlsl)");
    log.Record("app", Level::Error, "Authorization: Bearer abc");
    log.Record("graphics", Level::Error, "line\n\"two\"");
    for (int i = 1; i <= 126; ++i) log.Frame({1,2,3}, {0,0,-1}, 1920, 1080, i);
    log.Frame({}, {}, 0, 0, std::nan(""));
    const auto text = log.Report();
    check(!text.contains("private") && !text.contains("abc") && text.contains("[redacted]"), "Sensitive diagnostics");
    const auto report = NGIN::Serialization::JSON::Parse(text);
    check(bool(report), "Invalid JSON");
    const auto frames = report->Root().TryObject()->Find("frames")->TryArray();
    check(frames && frames->Size() == 120 && text.contains(R"("hitch":true)"), "Bounded frame history");
    for (int i = 0; i < 280; ++i) log.Record("graphics", Level::Info, std::to_string(i));
    check(!log.Events().contains("validation"), "Bounded event history");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
