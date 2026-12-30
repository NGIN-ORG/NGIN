#pragma once

#include <NGIN/Scene/Document.hpp>
#include <charconv>
#include <cmath>
#include <string_view>

namespace NGIN::Editor
{
    enum class LightItem : unsigned
    {
        Previous, Next, Add, Remove, Enabled, Spot, Shadow, Door, Surface, Direct, Cache, Probes, Hybrid, DDGI, SplitRC, NoAA, Spatial, Quality, SSAA,
        Coverage, Resolution, SmallMap, MediumMap, LargeMap, ApplyRendering,
        Intensity, Range, Radius, Circuit, X, Y, Z, Red, Green, Blue,
        AimX, AimY, AimZ, Inner, Outer,
        // Circuit switch controls carry the 16-bit circuit ID in their low bits.
        Switch = 65536
    };

    constexpr auto LightCommand(LightItem item) -> std::string_view
    {
        if (item >= LightItem::Switch) return "scene.setCircuit";
        if (item == LightItem::Door) return "scene.toggleDoor";
        if (item == LightItem::Surface) return "view.gi.surface";
        if (item == LightItem::Cache) return "view.indirect.surface";
        if (item == LightItem::Probes) return "view.indirect.probes";
        if (item == LightItem::Hybrid) return "view.indirect.hybrid";
        if (item == LightItem::DDGI) return "view.indirect.ddgi";
        if (item == LightItem::SplitRC) return "view.indirect.splitrc";
        if (item == LightItem::Coverage) return "view.shadow.coverage";
        if (item == LightItem::Resolution) return "view.shadow.resolution";
        if (item == LightItem::SmallMap) return "view.shadow.512";
        if (item == LightItem::MediumMap) return "view.shadow.1024";
        if (item == LightItem::LargeMap) return "view.shadow.2048";
        if (item == LightItem::ApplyRendering) return "scene.applyRendering";
        if (item == LightItem::NoAA) return "view.aa.off";
        if (item == LightItem::Spatial) return "view.aa.spatial";
        if (item == LightItem::Quality) return "view.aa.quality";
        if (item == LightItem::SSAA) return "view.aa.ssaa";
        if (item == LightItem::Direct) return "view.gi.direct";
        if (item == LightItem::Previous || item == LightItem::Next) return "inspector.selectLight";
        if (item == LightItem::Remove) return "scene.removeLight";
        return "scene.setLight";
    }

    constexpr auto IsLightSlider(LightItem item) -> bool
    {
        return item >= LightItem::Intensity && item < LightItem::Switch;
    }

    inline constexpr std::string_view LightLabels[]{
        "Previous", "Next", "Add", "Remove", "Enabled", "Spot", "Shadow", "Door", "Cached GI", "Direct",
        "Surface", "Probes", "Hybrid", "DDGI", "Split RC", "AA off", "Spatial", "150%", "200%",
        "More shadows", "Fixed size", "512 px", "1024 px", "2048 px", "Apply to scene",
        "Intensity", "Range (m)", "Radius (m)", "Circuit", "World X", "World Y", "World Z",
        "Red", "Green", "Blue", "Aim X", "Aim Y", "Aim Z", "Inner (deg)", "Outer (deg)"
    };

    inline auto LightValue(const Scene::Light& light, LightItem item) -> float
    {
        using enum LightItem;
        switch (item)
        {
        case Intensity: return light.intensity;
        case Range: return light.range;
        case Radius: return light.radius;
        case Circuit: return float(light.circuit);
        case Inner: return light.inner;
        case Outer: return light.outer;
        default:
            if (item >= AimX) return light.direction[unsigned(item)-unsigned(AimX)];
            if (item >= Red) return light.color[unsigned(item)-unsigned(Red)];
            return light.position[unsigned(item)-unsigned(X)];
        }
    }

    // Doors are authored transform nodes. Both the native switch and the
    // command are independent of project names, runtime providers and IDs.
    inline auto DoorLift(const Scene::Object& object) -> float
    {
        const auto text = object.Annotation("doorLift");
        if (text.empty()) return 0;
        float lift{};
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, lift);
        return parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(lift) && lift > 0 ? lift : 0;
    }

    inline auto SingleDoor(const Scene::Document& document) -> const Scene::Object*
    {
        const Scene::Object* door{};
        for (const auto& object : document.objects)
            if (DoorLift(object))
            {
                if (door) return nullptr;
                door = &object;
            }
        return door;
    }

    struct LightTools
    {
        bool open{};
        unsigned selected{};
        Containers::Vector<Scene::Light> preview;
        auto Index(std::span<const Scene::Light> lights) const -> UIntSize
        {
            for (UIntSize i = 0; i < lights.size(); ++i)
                if (lights[i].id == selected) return i;
            return 0;
        }
    };
}
