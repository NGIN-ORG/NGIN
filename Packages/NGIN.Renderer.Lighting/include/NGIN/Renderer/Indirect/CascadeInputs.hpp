#pragma once

#include <NGIN/Graphics/Graphics.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace NGIN::Renderer::Indirect
{
    namespace G = NGIN::Graphics;
    using G::Access;
    using G::Binding;
    using G::BindingLayout;
    using G::BindingType;
    using G::Format;
    using G::Memory;
    using Row = std::array<float, 4>;
    using Vec = std::array<float, 3>;
    using CascadeConstants = std::array<Row, 8>;

    // Strides for the host's shader bundle. Hardware traversal binds an
    // acceleration structure in place of the software node buffer.
    struct CascadeLayout
    {
        unsigned constants, triangle, node, column;
        bool hardware;
    };

    // The host owns the render targets and the traversal data. Bind outputs
    // for compute writes and inputs for compute reads before recording.
    struct CascadeInputs
    {
        unsigned width, height;
        G::Texture depth, normal, irradiance;
        G::Buffer hits, canopy;
        G::ResourceHandle trace;
    };

    struct ProbeView
    {
        Row eye, forward, right, up;
        std::array<Row, 2> bounds; // Probe grid origin and stride.
    };

    struct ProbeSettings
    {
        unsigned probeLevels, probeBudget, probeRays, giDiagnostic;
        bool probeRelocate, probeClassify, probeDirectional, probeScroll, probeRefine;
    };

    struct ContactInputs
    {
        G::Texture hdr, diffuse, contact;
        bool first{};
    };

    inline void Check(G::Result<void> result)
    {
        if (!result) throw std::runtime_error(result.error().message);
    }
}
