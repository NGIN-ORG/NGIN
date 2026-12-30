#pragma once

#include <NGIN/Renderer/Interior/Geometry.hpp>
#include <NGIN/Renderer/Interior/Renderer.hpp>
#include <NGIN/Scene/Document.hpp>
#include <span>
#include <vector>

namespace AfterHours
{
    using namespace NGIN::Renderer::Interior;

    // CPU-only copy for editor ray selection. Standalone loading needs none.
    struct ShopPicker
    {
        struct Range
        {
            std::uint64_t object;
            unsigned first, count;
            float motion;
            Vec low, high;
        };
        std::vector<Range> ranges;
        std::vector<Vec> triangles;
        float lift{};
        Vec cart{};

        auto Pick(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                  std::array<double, 3>& position) const noexcept -> std::uint64_t;
    };

    auto ShopRevision(std::span<const NGIN::Scene::Object> objects) -> std::uint64_t;
    auto HasShopGeometry(std::span<const NGIN::Scene::Object> objects) -> bool;

    struct Shop : Geometry
    {
        Shop(const std::filesystem::path& directory, Settings settings,
             std::span<const NGIN::Scene::Object> objects, ShopPicker* picker = nullptr);
    };
} // namespace AfterHours
