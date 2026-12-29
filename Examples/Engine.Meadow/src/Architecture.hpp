#pragma once

#include "Geometry.hpp"
#include <NGIN/Scene/Document.hpp>
#include <NGIN/World/World.hpp>
#include <stdexcept>

namespace Meadow
{
    enum class Interior { None, Sponza, Chapel };

    // Fixed building meshes come from the cooked kit. The document owns
    // the cameras, lights and grade. Never treat annotations as file paths.
    inline auto InteriorOf(const NGIN::Scene::Document& document) -> Interior
    {
        const auto& meta = document.authoring;
        if (meta.Annotation("meadowSponza") == "true") return Interior::Sponza;
        if (meta.Annotation("meadowChapel") == "true") return Interior::Chapel;
        return Interior::None;
    }

    inline void PlaceArchitecture(NGIN::World::Snapshot& snapshot, const Geometry& geometry)
    {
        for (const auto& model : geometry.models)
        {
            NGIN::World::Instance obj;
            obj.id = snapshot.objects.Size() + 1;
            obj.current = obj.previous = NGIN::Math::AffineMatrix3D{};
            obj.mesh.value = model.id;
            obj.tint.channels = {1, 1, 1, 1};
            snapshot.objects.PushBack(obj);
        }
    }
}
