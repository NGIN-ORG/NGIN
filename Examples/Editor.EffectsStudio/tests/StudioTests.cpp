#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <NGIN/Editor/Extension.hpp>
#include <NGIN/Effects/Compiler.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

namespace SDK = NGIN::Editor::SDK;
namespace Fx = NGIN::Effects;
namespace
{
    using namespace SDK;
    void Check(bool test, const char* why)
    {
        if (!test) throw std::runtime_error(why);
    }

    auto Load(const wchar_t* path) -> const Extension&
    {
        auto library = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        Check(library, "Plugin failed to load");
        auto query = reinterpret_cast<Query>(GetProcAddress(library, "NGIN_QueryEditorExtension"));
        Check(query && !query(Version + 1, Build), "Incompatible ABI accepted");
        auto plugin = query(Version, Build);
        Check(plugin && plugin->size == sizeof(Extension), "Missing plugin");
        return *plugin;
    }

    auto Read(const std::filesystem::path& path) -> std::string
    {
        std::ifstream in(path);
        Check(in.good(), "Missing effect source");
        return {std::istreambuf_iterator<char>(in), {}};
    }

    Writer Output(std::string& text)
    {
        return {&text, [](void* dst, const char* value) { *static_cast<std::string*>(dst) = value; }};
    }

    auto Invoke(const Extension& plugin, const char* name, const std::string& source,
                std::map<std::string, std::string> args, bool success = true) -> std::string
    {
        Call c{.command = name,
               .document = source.c_str(),
               .context = &args,
               .argument = [](void* data, const char* key) -> const char* {
                   auto& map = *static_cast<decltype(args)*>(data);
                   return map.contains(key) ? map.at(key).c_str() : nullptr;
               },
               .target = "weld"};
        std::string value;
        for (auto& command : std::span(plugin.commands, plugin.commandCount))
        {
            if (std::string_view(command.id) != name) continue;
            const auto ok = command.run(c, Output(value));
            if (ok != success) throw std::runtime_error("Unexpected result from " + std::string(name) + " " + value);
            return value;
        }
        throw std::runtime_error("Missing command");
    }

    struct Dock
    {
        Frame f{.instance = "main", .target = "weld", .revision = 1};
        std::vector<std::pair<std::string, std::string>> ops;
        std::string labels;
        bool image{}, accept{true};

        Dock()
        {
            f.canvas = f.context = this;
            f.text = [](void* p, float, float, const char* s, U32) {
                static_cast<Dock*>(p)->labels += std::string(s) + " ";
            };
            f.line = f.rect = [](void*, float, float, float, float, U32) {};
            f.invoke = [](void* p, const char* id, const char* args) {
                auto& d = *static_cast<Dock*>(p);
                d.ops.emplace_back(id, args);
                return d.accept;
            };
            f.image = [](void* p, float, float, float, float, U32 w, U32 h, const unsigned char* pixels) {
                if (!w || !h || w > 1024 || h > 1024 || !pixels) return false;
                int bright = 0;
                for (U32 i = 0; i < w * h; ++i)
                {
                    if (pixels[4 * i + 3] != 255) return false;
                    bright += pixels[4 * i] > 160 || pixels[4 * i + 2] > 160;
                }
                static_cast<Dock*>(p)->image = bright > 20;
                return true;
            };
        }

        bool Send(const View& view, Event event, float x = 0, float y = 0)
        {
            f.width = (view.flags & Inspector) ? 303 : 842;
            f.height = 727;
            f.event = event;
            f.x = x;
            f.y = y;
            image = false;
            labels.clear();
            return view.send(f);
        }

        void Pair(const char* command, std::string_view arg)
        {
            Check(ops.size() == 2 && ops[0].first == command && ops[0].second.contains(arg) &&
                      ops[1].first == "document.commit",
                  "Expected one preview and one commit");
            ops.clear();
        }
    };
} // namespace

int wmain(int argc, wchar_t** argv)
try
{
    Check(argc == 5, "Pass domain, timeline, independent inspector and sample directory");
    const auto& domain = Load(argv[1]);
    const auto& studio = Load(argv[2]);
    const auto& reviewer = Load(argv[3]);
    const auto weld = Read(std::filesystem::path(argv[4]) / "weld.effect.json");
    const auto spill = Read(std::filesystem::path(argv[4]) / "spillway.effect.json");
    std::string bytes;
    const auto& codec = domain.codecs[0];
    Check(codec.version == 2 && codec.validate(weld.c_str(), Output(bytes)) &&
              codec.cook(weld.c_str(), Output(bytes)) && bytes == Fx::Cook(Fx::ParseSource(weld)),
          "Offline cook mismatch");
    Check(!codec.validate("{}", Output(bytes)), "Invalid source accepted");

    using Args = std::map<std::string, std::string>;
    const auto rate = Invoke(domain, "fx.emitter.rate.preview", weld, {{"emitter", "27"}, {"perSecond", "180"}});
    Check(rate == Invoke(domain, "fx.emitter.preview", weld, {{"emitter", "27"}, {"field", "rate"}, {"value", "180"}}),
          "Independent inspector diverged from timeline");
    Check(Fx::ParseSource(rate).emitters.front().rate == 180, "Rate failed");
    Invoke(domain, "fx.emitter.rate.preview", weld, {{"emitter", "27"}, {"perSecond", "-1"}}, false);
    Invoke(domain, "fx.emitter.preview", weld, {{"emitter", "99"}, {"field", "rate"}, {"value", "40"}}, false);
    const auto copy = Invoke(domain, "fx.emitter.copy.preview", weld, {{"emitter", "27"}, {"startTick", "17"}});
    const auto original = Fx::ParseSource(weld);
    const auto duplicate = Fx::ParseSource(copy);
    Check(duplicate.emitters.size() == 4 && duplicate.emitters.back().id != 27 &&
              duplicate.emitters.back().startTick == 17 && duplicate.emitters.back().outputs[0].curve == 9,
          "Unsafe duplicate");
    const auto key = Invoke(domain, "fx.curve.key.preview", weld,
                            {{"curve", "9"}, {"index", "1"}, {"age", "0.2"}, {"value", "0.72"}});
    Check(Fx::ParseSource(key).curves.at(0).keys.at(1).value == .72f, "Curve value missing");
    Invoke(domain, "fx.curve.key.preview", key, {{"curve", "9"}, {"index", "1"}, {"age", "1"}, {"value", "1"}}, false);
    Invoke(domain, "fx.output.bind.preview", key, {{"emitter", "27"}, {"output", "34"}, {"curve", "30"}}, false);
    Invoke(domain, "fx.module.move.preview", weld, {{"emitter", "27"}, {"module", "42"}, {"index", "0"}}, false);
    const auto moved =
        Invoke(domain, "fx.module.move.preview", weld, {{"emitter", "27"}, {"module", "41"}, {"index", "0"}});
    Check(Fx::ParseSource(moved).emitters.at(0).update[0].id == 41, "Module order not changed");
    const auto low =
        Invoke(domain, "fx.emitter.preview", weld, {{"emitter", "27"}, {"field", "capacity"}, {"value", "52"}});
    const auto stats = Invoke(domain, "fx.snapshot", low, {{"tick", "240"}});
    Check(stats.contains(R"("requested":1056)") && !stats.contains(R"("requested":1056,"rejected":0)"), "No pressure");
    std::cout << stats << '\n';

    Dock d;
    const auto& timeline = studio.views[0];
    const auto& stack = studio.views[1];
    d.f.document = weld.c_str();
    Check(d.Send(timeline, Event::Paint) && d.image && d.labels.contains("112 / 240"), "Weld preview missing");
    Check(d.Send(stack, Event::Paint) && d.labels.contains("264 / s") && d.ops.empty(), "Stack missing rate");
    // Focus the rate with Tab, enter a precise replacement, then nudge it.
    for (auto k : {9, int('1'), int('8'), int('0'), 13})
    {
        d.f.key = k;
        Check(d.Send(stack, Event::Key), "Lost keyboard edit");
    }
    d.Pair("fx.emitter.rate.preview", R"("perSecond":180)");
    d.f.document = rate.c_str();
    ++d.f.revision;
    d.Send(stack, Event::Paint);
    d.f.key = 258;
    d.Send(stack, Event::Key);
    d.Pair("fx.emitter.rate.preview", R"("perSecond":181)");
    d.f.document = weld.c_str();
    ++d.f.revision;
    d.Send(stack, Event::Paint);
    d.Send(stack, Event::Down, 151, 143);
    d.Send(stack, Event::Move, 130, 143);
    d.Send(stack, Event::Cancel);
    d.Send(stack, Event::Up, 130, 143);
    Check(d.ops.empty(), "Drag cancellation wrote an edit");
    d.Send(stack, Event::Down, 70, 143);
    d.Send(stack, Event::Move, 90, 143);
    d.Send(stack, Event::Up, 151.5f, 143);
    d.Pair("fx.emitter.rate.preview", R"("perSecond":250)");
    d.Send(stack, Event::Down, 70, 143);
    ++d.f.revision;
    d.Send(stack, Event::Up, 145, 143);
    Check(d.ops.empty(), "Committed drag after revision changed");
    d.Send(stack, Event::Down, 150, 15);
    d.Send(stack, Event::Paint);
    Check(d.labels.contains("Multiply"), "No expression view");
    d.Send(stack, Event::Down, 210, 129);
    d.Pair("fx.output.bind.preview", R"("curve":"10")");
    d.Send(stack, Event::Down, 151.5f, 317);
    d.Send(stack, Event::Up, 151.5f, 317);
    d.Pair("fx.output.preview", R"("field":"gain","value":0.5)");
    d.Send(stack, Event::Down, 49, 350);
    d.Send(stack, Event::Up, 151.5f, 394);
    d.Pair("fx.curve.key.preview", R"("age":0.5)");
    d.f.document = low.c_str();
    ++d.f.revision;
    d.Send(stack, Event::Down, 246, 15);
    d.Send(stack, Event::Paint);
    Check(d.labels.contains("Peak demand") && d.labels.contains("1056"), "Budget missing");
    d.Send(stack, Event::Down, 62, 426);
    d.Pair("fx.emitter.preview", R"("field":"capacity")");

    Invoke(studio, "flux.seek", weld, {{"tick", "81"}});
    d.f.target = "other";
    d.f.document = spill.c_str();
    d.f.revision = 1;
    Check(d.Send(timeline, Event::Paint) && d.image && d.labels.contains("112 / 240"), "Spillway borrowed weld clock");
    d.Send(stack, Event::Paint);
    Check(d.labels.contains("540 / s"), "Spillway borrowed budget");
    d.f.target = "weld";
    d.f.document = weld.c_str();
    ++d.f.revision;
    d.Send(timeline, Event::Paint);
    Check(d.labels.contains("81 / 240"), "Lost first playhead");
    d.Send(timeline, Event::Down, 540, 584);
    d.Send(timeline, Event::Up, 540, 584);
    Check(d.ops.empty(), "Scrub changed authored source");
    d.Send(reviewer.views[0], Event::Down, 270, 120);
    d.Pair("fx.emitter.preview", R"("value":265)");
    d.accept = false;
    d.Send(reviewer.views[0], Event::Down, 270, 120);
    Check(d.ops.size() == 1, "Rejected preview led to commit");
    d.Send(stack, Event::Close);
    d.Send(timeline, Event::Close);
    studio.stop();
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
