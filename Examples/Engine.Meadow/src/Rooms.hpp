#pragma once

#include "Architecture.hpp"
#include "Chapel.hpp"
#include "Sponza.hpp"

namespace Meadow
{
    // Cooked Sponza stores one world-space mesh per material. The document
    // expresses its rest pivot at the bounds centre rounded to a millimetre.
    inline auto SponzaPivot(const Model& mesh) -> std::array<double, 3>
    {
        const auto centre = [&](auto coordinate) {
            const auto [lo, hi] = std::ranges::minmax_element(mesh.vertices, {}, coordinate);
            return std::round((double((*lo).*coordinate) + (*hi).*coordinate) * 500.) / 1000.;
        };
        return {centre(&Vertex::x), centre(&Vertex::y), centre(&Vertex::z)};
    }

    inline auto BuildSponza(const std::filesystem::path& file, std::span<const ArchitecturePose> poses,
                            ArchitectureRanges* ranges = nullptr) -> Geometry
    {
        auto source = LoadSponza(file);
        Geometry result;
        for (const auto& pose : poses)
            if (std::ranges::find(source.models, pose.key, &Model::id) == source.models.end())
                throw std::runtime_error("unknown Sponza material group");
        for (auto& mesh : source.models)
        {
            if (std::ranges::find(poses, mesh.id, &ArchitecturePose::key) == poses.end()) continue;
            const auto pivot = SponzaPivot(mesh);
            // Keep a single draw/material even when the user duplicates a group.
            auto& out = result.models.emplace_back();
            out.id = mesh.id;
            out.worldSpace = true;
            out.albedo = std::move(mesh.albedo);
            out.normal = std::move(mesh.normal);
            for (const auto& pose : poses)
            {
                if (pose.key != mesh.id) continue;
                const auto base = out.vertices.size(), first = out.indices.size();
                out.vertices.insert(out.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
                for (auto index : mesh.indices) out.indices.push_back(unsigned(base) + index);
                pose.Apply(out, base, first, pivot);
                if (ranges) ranges->push_back({mesh.id, pose.object, first, mesh.indices.size()});
            }
        }
        return result;
    }

    struct RoomLayout
    {
        bool authored{};
        ArchitecturePoses poses;

        auto operator==(const RoomLayout&) const -> bool = default;

        static auto Read(const NGIN::Scene::Document& doc, std::span<const NGIN::Scene::Object> objects) -> RoomLayout
        {
            const auto kind = InteriorOf(doc);
            if (kind == Interior::Sponza && doc.authoring.Annotation("sponzaGroups") == "true")
                return {true, ReadArchitecture(objects, "sponzaGroup")};
            if (kind == Interior::Chapel && AuthoredChapel(doc))
                return {true, ReadArchitecture(objects, "chapelPart")};
            return {};
        }

        auto Build(const std::filesystem::path& directory, bool sponza, float door,
                   ArchitectureRanges* ranges = nullptr) const -> Geometry
        {
            if (sponza)
            {
                const auto file = directory / "sponza.bin";
                return authored ? BuildSponza(file, poses, ranges) : LoadSponza(file);
            }
            return authored ? BuildChapel(directory, door, poses, ranges) : BuildChapel(directory, door);
        }
    };
}
