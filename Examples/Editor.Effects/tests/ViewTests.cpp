#include "../Recipe.hpp"
#include "../Studio.hpp"
#include <iostream>
#include <vector>

namespace SDK = NGIN::Editor::SDK;
extern "C" const SDK::Extension* NGIN_QueryEditorExtension(SDK::U32, SDK::U32) noexcept;
namespace
{
    using namespace Embers;
    using namespace NGIN::Editor::SDK;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    struct Mock
    {
        Frame frame{.event = Event::Paint, .width = 374, .height = 400, .instance = "test"};
        std::string program = Cook(Program{});
        std::vector<std::pair<std::string,std::string>> commands;
        int marks{};
        int bright{}, halo{};

        Mock()
        {
            frame.canvas = frame.context = this;
            frame.rect = [](void* p, float, float, float, float, U32) { ++static_cast<Mock*>(p)->marks; };
            frame.line = frame.rect;
            frame.text = [](void* p, float, float, const char*, U32) { ++static_cast<Mock*>(p)->marks; };
            frame.read = [](void* p, const char*, const char*) { return static_cast<Mock*>(p)->program.c_str(); };
            frame.field = [](void*, const char*) { return "30"; };
            frame.invoke = [](void* p, const char* id, const char* args) {
                static_cast<Mock*>(p)->commands.emplace_back(id, args);
                return true;
            };
        }

        auto Send(const View& view, Event event, float x = 0, float y = 0) -> bool
        {
            frame.event = event;
            frame.x = x;
            frame.y = y;
            return view.send(frame);
        }
        void Committed(std::string_view command, std::string_view field)
        {
            Check(commands.size() == 2 && commands[0].first == command && commands[0].second.contains(field) &&
                  commands[1].first == "document.commit", "Expected one correct preview and commit");
            commands.clear();
        }
    };

    void Timeline(const Extension& extension)
    {
        Mock host;
        const auto& timeline = extension.views[0];
        const auto& curve = extension.views[1];
        Check(host.Send(timeline, Event::Paint) && host.marks > 100 && host.commands.empty(),
              "Timeline did not paint sprites or attempted a write");
        host.frame.image = [](void* data, float, float, float, float, U32 w, U32 h, const unsigned char* pixels) {
            if (!w || !h || w > 1024 || h > 1024 || !pixels) return false;
            auto& host = *static_cast<Mock*>(data);
            for (U32 i = 0; i < w*h; ++i)
            {
                const auto* p = pixels + i*4;
                if (p[3] != 255) return false;
                if (p[0] > 170) ++host.bright;
                if (p[0] > 50 && p[0] < 130 && p[0] > p[1]) ++host.halo;
            }
            return true;
        };
        Check(host.Send(timeline, Event::Paint) && host.bright > 10 && host.halo > 50, "Missing emissive sprites");
        std::string status;
        Writer out{&status, [](void* p, const char* text) { *static_cast<std::string*>(p) = text; }};
        Call call{.command = "reel.timeline.seek", .argument = [](void*, const char*) { return "60"; }};
        Check(extension.commands[2].run(call, out) && status == R"({"tick":60,"playing":false})", "Seek to tick");
        host.frame.key = 257;
        host.Send(timeline, Event::Key);
        call.command = "reel.timeline.play";
        Check(extension.commands[0].run(call, out) && status == R"({"tick":61,"playing":true})", "Keyboard stepping");
        host.Send(timeline, Event::Down, 80, 377);
        host.Send(timeline, Event::Move, 100, 377);
        host.Send(timeline, Event::Cancel);
        host.Send(timeline, Event::Up, 100, 377);
        Check(host.commands.empty(), "Cancelled rate changed source");
        host.Send(timeline, Event::Down, 80, 377);
        host.Send(timeline, Event::Up, 157, 377);
        host.Committed("studio.effect.rate.preview", R"("particlesPerSecond":48)");
        host.Send(timeline, Event::Down, 187, 260);
        host.Send(timeline, Event::Up, 240, 160);
        host.Committed("studio.effect.origin.preview", R"("x":39)");
        host.Send(timeline, Event::Down, 170, 335);
        host.Send(timeline, Event::Up, 220, 335);
        Check(host.commands.empty(), "Scrubbing mutated the document");
        host.Send(curve, Event::Down, 100, 100);
        host.Send(curve, Event::Up, 187, 100);
        host.Committed("studio.effect.peak.preview", R"("peak":50)");
        host.Send(curve, Event::Down, 100, 100);
        host.program = Cook(Program{.rate = 55});
        host.Send(curve, Event::Up, 187, 100);
        Check(host.commands.empty(), "Replaced a newer source revision");
    }

    void Stack(const Extension& extension)
    {
        Mock host;
        const auto& stack = extension.views[0];
        Check(host.Send(stack, Event::Paint) && host.marks && host.commands.empty(), "Stack did not paint");
        host.Send(stack, Event::Down, 350, 45);
        host.Committed("studio.effect.rate.preview", R"("particlesPerSecond":31)");
        host.frame.modifiers = 1;
        host.frame.delta = -1;
        host.Send(stack, Event::Wheel, 280, 45);
        host.Committed("studio.effect.rate.preview", R"("particlesPerSecond":20)");
        host.Send(stack, Event::Down, 45, 230);
        host.Committed("detail.effect.fade.preview", R"("shape":"flare")");

        static constexpr Studio::CurveV1 curve{
            [](const char*, int peak, Writer out) noexcept {
                out.Set(peak == 68 ? "bloom" : "other"); return true;
            }};
        std::string result;
        Writer out{&result, [](void* p, const char* text) { *static_cast<std::string*>(p) = text; }};
        Call call{.argument = [](void*, const char*) { return "bloom"; },
                  .service = [](void*, const char*, U32, U32) -> const void* { return nullptr; }};
        Check(!extension.commands[0].run(call, out), "Missing curve service was ignored");
        call.service = [](void*, const char* id, U32 version, U32 size) -> const void* {
            return std::string_view(id) == Studio::CurveId && version == 1 && size == sizeof(curve) ? &curve : nullptr;
        };
        Check(extension.commands[0].run(call, out) && result == "bloom", "Preset failed to use the domain service");
    }
}

int main()
try
{
    const auto* ext = NGIN_QueryEditorExtension(SDK::Version, SDK::Build);
    Check(ext && ext->dependencyCount == 1 && std::string_view(ext->dependencies[0]) == "studio", "Missing domain link");
    if (std::string_view(ext->id) == "reel") Timeline(*ext);
    else Stack(*ext);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
