// Alternate vendor. This library knows only the SDK and the public Studio
// service. It never includes the simulator, recipe parser or timeline.
#include "Studio.hpp"
#include <algorithm>
#include <charconv>
#include <format>
#include <string>

namespace
{
    using namespace NGIN::Editor::SDK;

    auto Preset(const Call& call, Writer out) noexcept -> bool
    {
        const auto* curve = static_cast<const Studio::CurveV1*>(
            call.service(call.context, Studio::CurveId, 1, sizeof(Studio::CurveV1)));
        if (!curve) { out.Set("Studio curve service v1 is unavailable"); return false; }
        const char* name = call.Arg("shape");
        const std::string_view shape = name ? name : "";
        if (shape != "flare" && shape != "bloom") { out.Set("Expected flare or bloom"); return false; }
        return curve->setPeak(call.document, shape == "flare" ? 12 : 68, out);
    }

    struct Row
    {
        const char *group, *name, *key, *path, *command;
        int low, high;
    };
    constexpr Row Rows[]{
        {"SPAWN", "Rate / s", "particlesPerSecond", "/source/particlesPerSecond", "studio.effect.rate.preview", 0, 120},
        {"UPDATE", "Life (ticks)", "lifeTicks", "/source/lifeTicks", "studio.effect.life.preview", 12, 240},
        {nullptr, "Wind", "wind", "/source/wind", "studio.effect.wind.preview", -60, 60},
        {"SPRITES", "Peak %", "peak", "/source/peak", "studio.effect.peak.preview", 5, 95}
    };
    constexpr U32 Ink = 0xe9ece8, Muted = 0x97a8ae, Control = 0x32424b, Mark = 0x7adac0;

    auto Send(const Frame& f) noexcept -> bool
    try
    {
        const bool paint = f.event == Event::Paint;
        if (!paint && f.event != Event::Down && f.event != Event::Wheel) return false;
        const float right = f.width - 12;
        const auto text = [&](float x, float y, const std::string& value, U32 color = Ink) {
            f.text(f.canvas, x, y, value.c_str(), color);
        };
        if (f.width < 190)
        {
            if (paint) text(10, 10, "Widen panel", Muted);
            return paint;
        }
        f.Read("document.state");
        auto edit = [&](const char* command, const std::string& args) {
            if (!f.Invoke(command, args.c_str())) return false;
            if (!f.Invoke("document.commit")) f.Invoke("document.cancel");
            return true;
        };
        float y = 9;
        for (const auto& row : Rows)
        {
            if (row.group)
            {
                if (paint)
                {
                    text(12, y, row.group, Muted);
                    f.line(f.canvas, 90, y + 9, right, y + 9, Control);
                }
                y += 24;
            }
            const auto token = f.field(f.context, row.path);
            if (!token) return false;
            const std::string_view number(token);
            int current{};
            if (std::from_chars(token, token + number.size(), current).ec != std::errc{}) return false;
            if (paint)
            {
                text(12, y + 4, row.name);
                for (auto x : {right - 89, right - 22}) f.rect(f.canvas, x, y, 22, 24, Control);
                text(right - 82, y + 3, "-");
                text(right - 59, y + 3, std::to_string(current), Mark);
                text(right - 15, y + 3, "+");
            }
            else if (f.y >= y && f.y < y + 26)
            {
                int delta = 0;
                if (f.event == Event::Wheel) delta = (f.delta > 0) - (f.delta < 0);
                else if (f.x >= right - 89 && f.x <= right - 67) delta = -1;
                else if (f.x >= right - 22 && f.x <= right) delta = 1;
                const int next = std::clamp(current + delta * ((f.modifiers & 1) ? 10 : 1), row.low, row.high);
                return current != next && edit(row.command, std::format(R"({{"emitter":"9","{}":{}}})", row.key, next));
            }
            y += 34;
        }
        const auto half = (f.width - 32) / 2;
        if (paint)
        {
            for (float x : {12.f, 20 + half}) f.rect(f.canvas, x, y, half, 26, Control);
            text(21, y + 4, "Flare");
            text(29 + half, y + 4, "Bloom");
            text(12, y + 38, "Shift steps by 10", Muted);
            return true;
        }
        if (f.event != Event::Down || f.y < y || f.y > y + 26 || f.x < 12 || f.x > right) return false;
        if (f.x < 12 + half) return edit("detail.effect.fade.preview", R"({"shape":"flare"})");
        if (f.x >= 20 + half) return edit("detail.effect.fade.preview", R"({"shape":"bloom"})");
        return false;
    }
    catch (...) { return false; }

    constexpr const char* Dependencies[]{"studio"};
    constexpr Parameter Shape[]{{"shape", Value::String, "Flare early (flare) or brighten late (bloom)"}};
    constexpr Command Commands[]{
        {"detail.effect.fade.preview", "Choose glow preset", Preset, Mode::Preview, Shape, 1, Studio::Type}
    };
    constexpr View Views[]{{"detail.stack", "Emitter stack", Send, Open | Inspector, Studio::Type}};
    constexpr Extension Detail{.id = "detail", .version = "1.0.0", .dependencies = Dependencies, .dependencyCount = 1,
                               .commands = Commands, .commandCount = 1, .views = Views, .viewCount = 1};
}

NGIN_EDITOR_EXTENSION(Detail)
