#include "Recipe.hpp"
#include "Studio.hpp"

namespace
{
    using namespace NGIN::Editor::SDK;
    using namespace Embers;

    template<class Operation>
    auto Run(Writer out, Operation operation) noexcept -> bool
    {
        try { out.Set(operation().c_str()); return true; }
        catch (const std::exception& e) { out.Set(e.what()); return false; }
        catch (...) { out.Set("Effect processing failed"); return false; }
    }

    auto Validate(const char* source, Writer out) noexcept -> bool
    {
        return Run(out, [&] { (void)Parse(source); return std::string("{}"); });
    }

    auto Bake(const char* source, Writer out) noexcept -> bool
    {
        return Run(out, [&] { return Cook(Parse(source)); });
    }

    auto Peak(const char* source, int percent, Writer out) noexcept -> bool
    {
        return Run(out, [&] {
            auto p = Parse(source);
            p.peak = percent;
            return Source(p);
        });
    }

    auto Execute(const Call& call, Writer out) noexcept -> bool
    {
        return Run(out, [&] {
            const auto arg = [&](const char* name) -> std::string_view {
                if (auto* s = call.Arg(name)) return s;
                throw std::runtime_error(std::string("Missing ") + name);
            };
            const auto number = [&](const char* name) { return Reader::Number(arg(name)); };
            const std::string_view command = call.command;
            auto p = Parse(call.document);
            if (command == "studio.effect.program") return Cook(p);
            if (command == "studio.effect.snapshot") return Replay(p, number("tick")).Snapshot();
            if (arg("emitter") != "9") throw std::runtime_error("Unknown emitter");
            if (command == "studio.effect.rate.preview") p.rate = number("particlesPerSecond");
            else if (command == "studio.effect.wind.preview") p.wind = number("wind");
            else if (command == "studio.effect.life.preview") p.life = number("lifeTicks");
            else if (command == "studio.effect.peak.preview") p.peak = number("peak");
            else if (command == "studio.effect.origin.preview") { p.x = number("x"); p.y = number("y"); }
            else throw std::runtime_error("Unsupported effect operation");
            return Source(p);
        });
    }

    constexpr Parameter Emitter{"emitter", Value::Identifier, "Stable emitter ID 9"};
    constexpr Parameter Rate[]{Emitter, {"particlesPerSecond", Value::Integer, "Particles per second from 0 to 120"}};
    constexpr Parameter Wind[]{Emitter, {"wind", Value::Integer, "Horizontal drift from -60 to 60 units per second"}};
    constexpr Parameter Life[]{Emitter, {"lifeTicks", Value::Integer, "Maximum lifetime in ticks from 12 to 240"}};
    constexpr Parameter Glow[]{Emitter, {"peak", Value::Integer, "Peak glow at 5 to 95 percent of lifetime"}};
    constexpr Parameter Origin[]{Emitter, {"x", Value::Integer, "X from -128 to 128"}, {"y", Value::Integer, "Y from -96 to 96"}};
    constexpr Parameter Tick[]{{"tick", Value::Integer, "Replay from reset at 60 Hz to tick 0 through 240"}};
    constexpr Command Commands[]{
        {"studio.effect.program", "Inspect effect preview program", Execute, Mode::Read, nullptr, 0, Studio::Type},
        {"studio.effect.snapshot", "Inspect effect tick", Execute, Mode::Read, Tick, 1, Studio::Type},
        {"studio.effect.rate.preview", "Adjust spawn rate", Execute, Mode::Preview, Rate, 2, Studio::Type},
        {"studio.effect.wind.preview", "Change drift", Execute, Mode::Preview, Wind, 2, Studio::Type},
        {"studio.effect.life.preview", "Set particle lifetime", Execute, Mode::Preview, Life, 2, Studio::Type},
        {"studio.effect.peak.preview", "Shape the glow envelope", Execute, Mode::Preview, Glow, 2, Studio::Type},
        {"studio.effect.origin.preview", "Move the emitter", Execute, Mode::Preview, Origin, 3, Studio::Type}
    };
    constexpr Studio::CurveV1 Curve{Peak};
    constexpr Service Services[]{{Studio::CurveId, 1, sizeof(Curve), &Curve}};
    constexpr Codec Codecs[]{{Studio::Type, 1, Validate, Bake}};
    constexpr Extension Domain{.id = "studio", .version = "1.0.0",
                               .commands = Commands, .commandCount = std::size(Commands),
                               .codecs = Codecs, .codecCount = 1, .services = Services, .serviceCount = 1};
}

NGIN_EDITOR_EXTENSION(Domain)
