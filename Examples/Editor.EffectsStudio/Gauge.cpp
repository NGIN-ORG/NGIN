#include "Canvas.hpp"
#include <NGIN/Effects/Compiler.hpp>
#include <format>

namespace
{
    namespace SDK = NGIN::Editor::SDK;
    namespace Fx = NGIN::Effects;
    using namespace Flux;

    // This inspector never links the timeline or holds client-side drafts.
    bool Send(const SDK::Frame& f) noexcept
    try
    {
        if (f.event != SDK::Event::Paint && f.event != SDK::Event::Down && f.event != SDK::Event::Wheel) return false;
        Canvas c{f};
        if (f.width < 203 || f.height < 172)
        {
            c.Text(14, 12, "Enlarge the inspector", Muted);
            return false;
        }
        const auto p = Fx::ParseSource(f.document);
        const float span = f.width - 28;
        c.Text(14, 14, "Rate review");
        c.Text(f.width - 83, 14, "60 Hz", Sea);
        c.Text(14, 40, "Wheel or +/-    Shift x10", Muted);
        float y = 73;
        for (const auto& e : p.emitters)
        {
            if (y + 90 > f.height)
            {
                c.Text(14, y, "Expand for more emitters", Muted);
                break;
            }
            const auto v = e.endTick ? e.rate : e.burst;
            const auto field = e.endTick ? "rate" : "burst";
            const auto suffix = e.endTick ? " / s" : " per hit";
            c.Box(14, y, span, 1, Seam);
            c.Text(14, y + 12, e.name.substr(0, 14));
            c.Text(f.width - 85, y + 12, std::format("ID {}", e.id), Muted);
            c.Text(14, y + 43, std::format("{}{}", v, suffix), Copper);
            const auto plus = c.Button(f.width - 51, y + 38, 37, "+");
            const auto minus = c.Button(f.width - 92, y + 38, 37, "-");
            const auto wheel = f.event == SDK::Event::Wheel && c.Over(14, y, span, 82);
            if (minus || plus || wheel)
            {
                int d = (plus || (wheel && f.delta > 0)) ? 1 : -1;
                const auto n = std::clamp(int(v) + ((f.modifiers & 1) ? 10 : 1) * d, 0, e.endTick ? 65536 : 16384);
                if (n == int(v)) return true;
                const auto args = std::format(R"({{"emitter":"{}","field":"{}","value":{}}})", e.id, field, n);
                if (f.Invoke("fx.emitter.preview", args.c_str()) && !f.Invoke("document.commit"))
                    f.Invoke("document.cancel");
                return true;
            }
            y += 85;
        }
        return true;
    }
    catch (...)
    {
        return false;
    }

    constexpr const char* Dependencies[]{"fx"};
    constexpr SDK::View Views[]{{"gauge.rates", "Rates", Send, SDK::Inspector, "fx.system"}};
    constexpr SDK::Placement Places[]{{"window/Effects", "gauge.rates.open", "Review rates"}};
    constexpr SDK::Extension Plugin{.id = "gauge",
                                    .version = "1.0.0",
                                    .dependencies = Dependencies,
                                    .dependencyCount = 1,
                                    .views = Views,
                                    .viewCount = 1,
                                    .placements = Places,
                                    .placementCount = 1};
} // namespace
NGIN_EDITOR_EXTENSION(Plugin)
