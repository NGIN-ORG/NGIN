#pragma once

#include "Route.hpp"
#include <NGIN/Renderer/Woodland/Geometry.hpp>

namespace Forest
{
    struct Mesh : Geometry
    {
        enum class Part { World, Landmarks };

        explicit Mesh(const Grove& grove, bool voxel, const Route* route = nullptr, Part part = Part::World,
                      bool captureOwners = false)
        {
            wilderness = !voxel;
            generate = Grow;
            landscape = grove.Landscape();
            const auto emit = [&](TriangleSink sink, void* context, NGIN::UInt64* owner) {
                if (route && !voxel)
                {
                    route->Build(grove, sink, context, part == Part::World, owner);
                    if (owner) woodland = route->WoodlandId();
                }
                else grove.BuildGrove(voxel, sink, context);
            };
            const unsigned reserve = part == Part::Landmarks ? 8192 : voxel ? 150000 : 300000;
            if (captureOwners) Build<true>(reserve, emit);
            else Build<false>(reserve, emit);
        }
    };
}
