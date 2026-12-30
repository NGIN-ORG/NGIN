#pragma once

#include <NGIN/Scene/Light.hpp>
#include <NGIN/Scene/SurfaceQuality.hpp>
#include <stdexcept>
#include <string_view>

namespace NGIN::Renderer
{
    // One policy per view. A diagnostic view (indirect only, normals, etc.)
    // is orthogonal to the choice of transport.
    enum class IndirectMode { Off, SurfaceCache, IrradianceProbes, Hybrid, DDGI, SplitRC };
    enum class LocalMode { Off, Traced, Clustered };
    enum class Traversal { Automatic, Compute, Hardware };
    enum class ShadowPolicy { Coverage, Resolution };
    [[nodiscard]] constexpr auto ParseShadowPolicy(std::string_view value) -> ShadowPolicy
    {
        if (value == "coverage") return ShadowPolicy::Coverage;
        if (value == "resolution") return ShadowPolicy::Resolution;
        throw std::invalid_argument("Choose --shadow-policy coverage or resolution");
    }

    enum class Antialias { Off, Spatial, Quality, Supersample };

    [[nodiscard]] constexpr auto RenderSize(unsigned extent, Antialias aa) -> unsigned
    {
        if (extent == 0 || extent > 16384)
            throw std::invalid_argument("Invalid render extent");
        if (aa == Antialias::Quality) return extent + extent / 2;
        if (aa == Antialias::Supersample) return 2 * extent;
        return extent;
    }

    [[nodiscard]] constexpr auto ParseIndirect(std::string_view value) -> IndirectMode
    {
        if (value == "off") return IndirectMode::Off;
        if (value == "surface") return IndirectMode::SurfaceCache;
        if (value == "probes") return IndirectMode::IrradianceProbes;
        if (value == "hybrid") return IndirectMode::Hybrid;
        if (value == "ddgi") return IndirectMode::DDGI;
        if (value == "splitrc") return IndirectMode::SplitRC;
        throw std::invalid_argument("Choose --indirect off, surface, probes, hybrid, ddgi or splitrc");
    }

    [[nodiscard]] constexpr auto ParseLocal(std::string_view value) -> LocalMode
    {
        if (value == "off") return LocalMode::Off;
        if (value == "traced") return LocalMode::Traced;
        if (value == "clustered") return LocalMode::Clustered;
        throw std::invalid_argument("Choose --local off, traced or clustered");
    }

    [[nodiscard]] constexpr auto ParseTraversal(std::string_view value) -> Traversal
    {
        if (value == "auto") return Traversal::Automatic;
        if (value == "hardware") return Traversal::Hardware;
        if (value == "compute") return Traversal::Compute;
        throw std::invalid_argument("Choose auto, hardware or compute for ray traversal");
    }

    [[nodiscard]] constexpr auto ParseAntialias(std::string_view value) -> Antialias
    {
        if (value == "off") return Antialias::Off;
        if (value == "spatial") return Antialias::Spatial;
        if (value == "quality") return Antialias::Quality;
        if (value == "ssaa") return Antialias::Supersample;
        throw std::invalid_argument("Choose --aa off, spatial, quality or ssaa");
    }

    [[nodiscard]] constexpr auto UseRayQueries(Traversal choice, bool available) -> bool
    {
        if (choice == Traversal::Hardware && !available)
            throw std::runtime_error("Requested hardware ray queries are unavailable");
        return choice != Traversal::Compute && available;
    }

    // Only the clustered path consumes the local depth atlas. A view can
    // require ray geometry even with diffuse GI disabled, e.g. glossy probes.
    struct ViewPipeline
    {
        IndirectMode indirect{IndirectMode::Off};
        LocalMode local{LocalMode::Off};
        Traversal traversal{Traversal::Automatic};
        Antialias aa{Antialias::Spatial};
        unsigned shadowResolution{1024}, shadowBudget{Scene::MaxLights};
        bool softShadows{true}, traceReflections{};
        ShadowPolicy shadowPolicy{ShadowPolicy::Coverage};
        Scene::SurfaceQuality surface{};

        [[nodiscard]] constexpr auto NeedsRays() const -> bool
        {
            return indirect != IndirectMode::Off || local == LocalMode::Traced || traceReflections;
        }
        [[nodiscard]] constexpr auto ShadowSlots() const -> unsigned
        {
            if (shadowPolicy != ShadowPolicy::Coverage && shadowPolicy != ShadowPolicy::Resolution)
                throw std::invalid_argument("Invalid shadow allocation policy");
            if (shadowBudget > Scene::MaxLights || (shadowResolution != 512 && shadowResolution != 1024 && shadowResolution != 2048))
                throw std::invalid_argument("Choose 0-512 shadow slots and a 512, 1024 or 2048 face size");
            return local == LocalMode::Clustered ? shadowBudget : 0;
        }
    };
}
