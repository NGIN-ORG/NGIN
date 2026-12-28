#pragma once

#include "Route.hpp"

namespace Forest
{
    struct Selection
    {
        NGIN::UInt64 object{}, tree{};
        float distance{176};
    };

    // Test authored geometry at rest. Leaf cards are perforated in the
    // renderer, so only solid surfaces may block a selection behind them.
    inline auto Select(const Grove& grove, const Route& route, Vec3 eye, Vec3 direction) -> Selection
    {
        struct Ray
        {
            Vec3 eye, direction;
            Selection result{};
            NGIN::UInt64 object{}, tree{};
        } ray{eye,direction};
        const auto intersect = [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3, unsigned material, Vec3) {
            auto& ray = *static_cast<Ray*>(data);
            if (!ray.object && !ray.tree && material != 0 && material != 1 && material != 4 && material != 6) return;
            const auto dot = [](Vec3 u, Vec3 v) { return u.x*v.x + u.y*v.y + u.z*v.z; };
            const auto p = Cross(ray.direction, c-a);
            const auto det = dot(b-a,p);
            if (std::abs(det) < 1e-8f) return;
            const auto u = dot(ray.eye-a,p)/det;
            if (u < 0 || u > 1) return;
            const auto q = Cross(ray.eye-a, b-a);
            const auto v = dot(ray.direction,q)/det;
            if (v < 0 || u+v > 1) return;
            const auto t = dot(c-a,q)/det;
            if (t >= .1f && t < ray.result.distance)
                ray.result = {ray.object,ray.tree,t};
        };
        route.Build(grove,intersect,&ray,false,&ray.object);
        ray.object = 0;
        const auto& land = grove.Landscape();
        for (const auto& tree : land.trees)
        {
            ray.tree = tree.id;
            PlantedTree(tree,land,intersect,&ray);
        }
        if (!ray.result.object && !ray.result.tree) return ray.result;
        ray.tree = 0;
        // Visit only cells whose expanded footprint intersects the shortened
        // segment. The halo includes roots and fallen trunks on either side.
        const auto reaches = [&](float x, float z, float size) {
            float nearT = 0, farT = ray.result.distance;
            const auto slab = [&](float origin, float d, float center) {
                if (std::abs(d) < 1e-6f) return std::abs(center-origin) <= size;
                const auto a = (center-origin-size)/d, b = (center-origin+size)/d;
                nearT = std::max(nearT,std::min(a,b));
                farT = std::min(farT,std::max(a,b));
                return nearT <= farT;
            };
            return slab(eye.x,direction.x,x) && slab(eye.z,direction.z,z);
        };
        if (reaches(0,0,38)) grove.BuildGrove(false,intersect,&ray);
        for (int z = -Cell::Radius; z < Cell::Radius; ++z)
            for (int x = -Cell::Radius; x < Cell::Radius; ++x)
                if (Cell{x,z}.Wild() && reaches(16*x+8,16*z+8,14))
                    Grow({x,z},false,intersect,&ray,land);
        return ray.result;
    }
}
