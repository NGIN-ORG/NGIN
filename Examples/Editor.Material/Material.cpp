// Standalone editor extension. All authoring goes through public commands.
#include <NGIN/Editor/Extension.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN::Editor::SDK;
    constexpr U32 Ink = 0xe7eeed, Muted = 0x9caeb2, Accent = 0x79d6c6, Rail = 0x344348;
    constexpr float Margin = 14;
    constexpr const char* Fields[]{"roughness", "metallic"};

    auto Read(const Frame& f, const char* path) -> std::string
    {
        const auto token = f.field(f.context, path);
        return token ? token : "";
    }

    auto Unit(const std::string& value) -> float
    {
        float n{};
        const auto end = value.data() + value.size();
        const auto result = std::from_chars(value.data(), end, n);
        if (result.ec != std::errc{} || result.ptr != end || !(n >= 0 && n <= 1))
            throw std::runtime_error("Missing surface field");
        return n;
    }

    auto Gloss(const std::string& value) -> std::string
    {
        return R"({"nodes":[{"id":"gloss","op":"scalar","value":)" + value +
               R"(},{"id":"matte","op":"invert","inputs":["gloss"]}],"outputs":{"roughness":"matte"}})";
    }

    struct Gesture
    {
        std::string instance, before;
        Id mesh{};
        int row{-1};
        float value{};
    };
    Gesture drag;

    auto Surface(const Frame& f) -> bool
    {
        const std::string instance = f.instance ? f.instance : "";
        const bool active = drag.row >= 0 && instance == drag.instance;
        if (f.event == Event::Cancel || f.event == Event::Close)
        {
            if (active) drag = {};
            return active;
        }
        const bool paint = f.event == Event::Paint;
        if (!paint && f.event != Event::Down && !(active && (f.event == Event::Up || f.event == Event::Move)))
            return false;
        auto label = [&](float x, float y, const std::string& text, U32 color = Ink) {
            f.text(f.canvas, x, y, text.c_str(), color);
        };
        const auto width = f.width - 2 * Margin;
        if (width < 148 || !f.mesh || !f.read || !f.field)
        {
            if (active) drag = {};
            if (paint) label(Margin, 14, width < 148 ? "Widen panel" : "Select a mesh", Muted);
            return paint;
        }
        const auto id = std::format(R"("mesh":"{}")", f.mesh);
        const auto result = f.Read("material.inspect", ("{" + id + "}").c_str());
        const std::string response = result ? result : "";
        if (response.empty() || Read(f, "/parameters/roughness").empty())
        {
            if (active) drag = {};
            if (paint) label(Margin, 14, "Material unavailable", Muted);
            return paint;
        }
        // A drag previews only this view. A remote edit or changed selection
        // cancels it, and release sends one command for one undo entry.
        if (active && (drag.mesh != f.mesh || drag.before != response))
        {
            drag = {};
            if (!paint) return true;
        }
        const auto graph = Read(f, "/graph");
        const auto gloss = Read(f, "/graph/nodes/0/value");
        const bool ownGraph = !gloss.empty() && graph == Gloss(gloss);
        const bool empty = Read(f, "/graph/nodes") == "[]" && Read(f, "/graph/outputs") == "{}";
        const float amount = std::clamp(std::round(100 * (f.x - Margin) / width), 0.f, 100.f) / 100;
        const auto invoke = [&](const char* command, const std::string& fields) {
            return f.Invoke(command, ("{" + id + "," + fields + "}").c_str());
        };
        if (active && f.event == Event::Move) { drag.value = amount; return true; }
        if (active && f.event == Event::Up)
        {
            const auto row = drag.row;
            drag = {};
            if (row == 0 && ownGraph)
                return invoke("material.graph", R"("graph":)" + Gloss(std::format("{}", amount)));
            return invoke("material.set", std::format(R"("values":{{"{}":{}}})", Fields[row], amount));
        }

        const float right = f.width - Margin;
        const auto roughness = Unit(Read(f, "/parameters/roughness"));
        if (paint)
        {
            U32 swatch{};
            for (int i = 0; i < 3; ++i)
            {
                const auto n = Unit(Read(f, std::format("/parameters/baseColor/{}", i).c_str()));
                const auto srgb = n <= .0031308f ? 12.92f * n : 1.055f * std::pow(n, 1.f / 2.4f) - .055f;
                swatch = (swatch << 8) | U32(std::round(255 * srgb));
            }
            f.rect(f.canvas, Margin, 12, 19, 19, swatch);
            label(Margin + 28, 14, std::format("Mesh {}", f.mesh));
            if (width > 230)
            {
                const auto shader = Read(f, "/template");
                if (shader.size() > 2) label(right - 73, 14, shader.substr(1, shader.size() - 2), Muted);
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            const auto key = Fields[i];
            const float top = 46.f + i * 54;
            const bool invert = !i && ownGraph;
            const bool linked = !invert && !Read(f, std::format("/graph/outputs/{}", key).c_str()).empty();
            const bool reset = !linked && !invert && !Read(f, std::format("/overrides/{}", key).c_str()).empty();
            if (f.event == Event::Down && f.y >= top - 4 && f.y < top + 44 && !linked)
            {
                if (reset && f.y < top + 18 && f.x > right - 46)
                    return invoke("material.reset", std::format(R"("field":"{}")", key));
                if (f.y < top + 18) return false;
                drag = {instance, response, f.mesh, i, amount};
                return true;
            }
            if (!paint) continue;
            const float value = active && drag.row == i ? drag.value :
                                invert ? Unit(gloss) : i ? Unit(Read(f, "/parameters/metallic")) : roughness;
            label(Margin, top, invert ? "Gloss" : i ? "Metallic" : "Roughness");
            label(right - 89, top, std::format("{:.2f}", value), linked ? Muted : Ink);
            if (linked || reset) label(right - 43, top, linked ? "Graph" : "Reset", linked ? Muted : Accent);
            f.rect(f.canvas, Margin, top + 28, width, 3, Rail);
            if (value > 0) f.rect(f.canvas, Margin, top + 28, width * value, 3, linked ? Muted : Accent);
            f.rect(f.canvas, Margin + width * value - 2, top + 23, 4, 13, linked ? Muted : Ink);
        }
        if (paint)
        {
            f.rect(f.canvas, Margin, 156, width, 27, Rail);
            const float top = ownGraph ? 256.f : 207.f;
            const float side = std::min({width - 16.f, f.height - top - 46.f, 192.f});
            if (f.swatch && side >= 64)
            {
                f.rect(f.canvas,Margin,top,width,side + 16.f,0x191c1b);
                f.swatch(f.canvas,(f.width-side)*.5f,top+8,side,f.mesh,true);
                label(Margin,top+side+24,"Studio preview",Muted);
            }
            label(Margin + 8, 162, empty ? "Use gloss graph" : ownGraph ? "Restore parameters" : "Open graph");
            if (ownGraph && f.height >= 228)
            {
                const auto mid = f.width * .5f;
                const auto output = 1 - (active && drag.row == 0 ? drag.value : Unit(gloss));
                f.line(f.canvas, Margin + 4, 203, right - 4, 203, Rail);
                for (auto x : {Margin + 4, mid, right - 4}) f.rect(f.canvas, x - 3, 200, 6, 6, Accent);
                label(Margin, 212, "Gloss", Muted);
                label(mid - 24, 212, "Invert", Muted);
                label(right - 36, 212, std::format("{:.2f}", output), Accent);
            }
            return true;
        }
        if (f.event != Event::Down || f.y < 156 || f.y >= 183 || f.x < Margin || f.x > right) return false;
        // Only replace the exact two-node graph this inspector understands.
        // Editing all other recipes stays available in the full workspace.
        if (empty) return invoke("material.graph", R"("graph":)" + Gloss(std::format("{}", 1 - roughness)));
        if (ownGraph) return invoke("material.reset", R"("field":"graph")");
        return f.Invoke("assets.graph");
    }

    auto Send(const Frame& f) noexcept -> bool
    {
        try { return Surface(f); }
        catch (...) { drag = {}; return false; }
    }

    constexpr View Views[]{{"fieldcraft.material", "Surface mix", Send, Open | Inspector, "mesh"}};
    constexpr Placement Places[]{
        {"window/Materials", "fieldcraft.material.open", "Surface mix"},
        {"context/asset", "fieldcraft.material.open", "Inspect surface"}
    };
    constexpr Extension Material{.id = "fieldcraft", .version = "1.0.0", .views = Views, .viewCount = 1,
                                 .placements = Places, .placementCount = 2};
}

NGIN_EDITOR_EXTENSION(Material)
