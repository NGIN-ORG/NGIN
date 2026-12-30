#pragma once

#include "Geometry.hpp"
#include <NGIN/Scene/Document.hpp>
#include <NGIN/World/World.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Meadow
{
    enum class Interior { None, Sponza, Chapel };

    // The document identifies a cooked kit. Never treat annotations as file paths.
    inline auto InteriorOf(const NGIN::Scene::Document& document) -> Interior
    {
        const auto& meta = document.authoring;
        if (meta.Annotation("meadowSponza") == "true") return Interior::Sponza;
        if (meta.Annotation("meadowChapel") == "true") return Interior::Chapel;
        return Interior::None;
    }

    struct ArchitectureRange
    {
        unsigned model;
        std::uint64_t object;
        std::size_t firstIndex, indexCount;
    };
    using ArchitectureRanges = std::vector<ArchitectureRange>;

    struct ArchitecturePose
    {
        unsigned key;
        std::uint64_t object;
        NGIN::Math::AffineMatrix3D world;

        auto operator==(const ArchitecturePose&) const -> bool = default;

        // Transform just the newly appended part. Shadows and GI consume these
        // same world-space triangles, including edits under a scaled parent.
        void Apply(Model& model, std::size_t firstVertex, std::size_t firstIndex, std::array<double, 3> pivot) const
        {
            using namespace NGIN::Math;
            const auto linear = world.Linear();
            if (linear == AffineMatrix3D{}.Linear() &&
                std::abs(world(0, 3) - pivot[0]) < 1e-6 && std::abs(world(1, 3) - pivot[1]) < 1e-6 &&
                std::abs(world(2, 3) - pivot[2]) < 1e-6)
                return; // Keep original vertices and normals bit-identical.
            const auto inverse = TryInverse(linear);
            if (!inverse) throw std::runtime_error("singular architecture transform");
            const auto normalMatrix = Transpose(*inverse);
            for (std::size_t i = firstVertex; i < model.vertices.size(); ++i)
            {
                auto& v = model.vertices[i];
                const auto p = TransformPoint(world, Vector3<double>{v.x - pivot[0], v.y - pivot[1], v.z - pivot[2]});
                const Vector3<double> original{v.nx, v.ny, v.nz};
                const auto n = TryNormalize(normalMatrix * original).value_or(original);
                v.x = float(p.X()); v.y = float(p.Y()); v.z = float(p.Z());
                v.nx = float(n.X()); v.ny = float(n.Y()); v.nz = float(n.Z());
            }
            if (Determinant(linear) < 0)
                for (std::size_t i = firstIndex; i < model.indices.size(); i += 3)
                    std::swap(model.indices[i + 1], model.indices[i + 2]);
        }
    };
    using ArchitecturePoses = std::vector<ArchitecturePose>;

    inline auto ReadArchitecture(std::span<const NGIN::Scene::Object> objects, std::string_view annotation)
        -> ArchitecturePoses
    {
        ArchitecturePoses result;
        for (const auto& obj : objects)
        {
            const auto value = obj.Annotation(annotation);
            if (value.empty()) continue;
            unsigned key{};
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, key);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !key)
                throw std::runtime_error("architecture part must be a positive integer");
            auto world = obj.local;
            auto parent = obj.parent;
            std::size_t depth{};
            while (parent)
            {
                auto it = std::ranges::find(objects, parent, &NGIN::Scene::Object::id);
                if (it == objects.end() || ++depth >= objects.size())
                    throw std::runtime_error("missing or cyclic architecture parent");
                world = it->local * world;
                parent = it->parent;
            }
            result.push_back({key, obj.id, world});
        }
        return result;
    }

    inline bool AuthoredChapel(const NGIN::Scene::Document& doc)
    {
        return doc.authoring.Annotation("chapelParts") == "true";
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
