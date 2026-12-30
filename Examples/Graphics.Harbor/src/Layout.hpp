#pragma once

#include "Scene.hpp"
#include <NGIN/Scene/Document.hpp>
#include <filesystem>
#include <span>

namespace Harbor
{
    inline auto IsHarbor(const NGIN::Scene::Document& doc) -> bool
    {
        return doc.authoring.Annotation("portoLume") == "true";
    }

    struct Placement
    {
        unsigned key;
        std::uint64_t object;
        NGIN::Math::AffineMatrix3D world;
        auto operator==(const Placement&) const -> bool = default;
    };
    using Placements = std::vector<Placement>;

    struct Range
    {
        std::uint64_t object;
        std::size_t firstIndex, indexCount;
    };
    using Ranges = std::vector<Range>;

    auto DefaultCache() -> std::filesystem::path;
    auto ReadLayout(std::span<const NGIN::Scene::Object> objects) -> Placements;
    auto BuildScene(std::span<const Placement> layout, Ranges* ranges = nullptr) -> Scene;
}
