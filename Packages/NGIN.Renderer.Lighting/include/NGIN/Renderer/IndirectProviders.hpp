#pragma once

#include <NGIN/Renderer/ViewPipeline.hpp>
#include <NGIN/Scene/SurfaceQuality.hpp>

namespace NGIN::Renderer
{
    // Features provided by the host's data and passes, independent of the
    // example, editor and device. An atlas and a visible receiver cache are
    // different implementations of the same user-facing indirect method.
    struct IndirectInputs
    {
        bool atlas{}, receivers{}, architecture{}, boundedVolume{}, probes{};
    };

    struct IndirectProviders
    {
        unsigned mask{};
        Scene::SurfaceQuality surface{};

        [[nodiscard]] constexpr auto Supports(IndirectMode mode) const -> bool
        {
            return mode == IndirectMode::Off || (unsigned(mode) <= unsigned(IndirectMode::SplitRC) &&
                                                (mask & (1u << unsigned(mode))));
        }

        [[nodiscard]] constexpr auto Resolve(const Scene::SurfaceQuality& requested) const -> Scene::SurfaceQuality
        {
            if (!requested.Valid() || (requested.model != Scene::SurfaceModel::Default && requested.model != surface.model))
                throw std::invalid_argument("Surface GI settings are incompatible with this view's receivers");
            return requested.model == Scene::SurfaceModel::Default ? surface : requested;
        }
    };

    [[nodiscard]] constexpr auto SelectIndirectProviders(IndirectInputs inputs) -> IndirectProviders
    {
        IndirectProviders providers;
        const auto enable = [&](IndirectMode mode) { providers.mask |= 1u << unsigned(mode); };
        if (inputs.probes) enable(IndirectMode::IrradianceProbes);
        if (inputs.atlas || inputs.receivers) enable(IndirectMode::SurfaceCache);
        if (inputs.receivers && inputs.architecture)
        {
            providers.surface.model = Scene::SurfaceModel::Patches;
            if (inputs.probes) enable(IndirectMode::Hybrid);
            if (inputs.boundedVolume)
            {
                enable(IndirectMode::DDGI);
                enable(IndirectMode::SplitRC);
            }
        }
        else if (inputs.atlas) providers.surface.model = Scene::SurfaceModel::Atlas;
        return providers;
    }

    // Wait for the first adaptive samples before integrating the displayed
    // estimate. Keep accepting fresh values at the history limit.
    struct StationaryHistory
    {
        unsigned frames{};
        constexpr auto Advance(bool sameView, unsigned limit) -> unsigned
        {
            constexpr unsigned warmup = 8;
            if (!sameView) frames = 0;
            else if (frames < warmup + limit) ++frames;
            return frames > warmup ? frames - warmup : 0;
        }
    };
}
