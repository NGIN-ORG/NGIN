#pragma once

#include <NGIN/Renderer/Lighting.hpp>
#include <vector>

namespace NGIN::Renderer::Detail
{
    using Point = std::array<float, 3>;
    using Row = std::array<float, 4>;
    [[nodiscard]] auto ValidLightView(const LightView& view) -> bool;
    inline constexpr unsigned TilesX = 16, TilesY = 9, Slices = 16, Cells = TilesX * TilesY * Slices;
    inline constexpr unsigned TileSide = 512, ShadowLimit = Scene::MaxLights, MaxFaces = 6 * ShadowLimit;
    inline constexpr unsigned AtlasPixels = 96 * 1024 * 1024 / sizeof(float);
    inline constexpr unsigned Width = 128, Records = 256, Masks = Records + 4 * Scene::MaxLights;
    inline constexpr unsigned Height = (Masks + Cells * (Scene::MaxLights / 64) + 3 * MaxFaces + Width - 1) / Width;
    static_assert(Scene::MaxLights == 512 && Height == 234);

    struct Translation
    {
        Point offset{};
        unsigned first{~0u};
        auto operator==(const Translation&) const -> bool = default;
    };

    struct Face
    {
        Row origin, right, up, forward, projection;
        std::array<Translation, 2> motion{};
        auto operator==(const Face&) const -> bool = default;
        [[nodiscard]] auto Rect() const -> Graphics::Rect;
    };
    static_assert(sizeof(Face) == 112);

    struct Bounds
    {
        Point center, extent;
        unsigned start{}, count{};
        [[nodiscard]] auto Visible(const Face& face, Point offset = {}) const -> bool;
    };

    // One RGBA32F texel per group of 64 lights per cluster. Each component
    // stores a 16-bit integer exactly, including on devices that flush denormals.
    struct LightGrid
    {
        std::vector<Row> data;
        std::vector<Face> faces;
        // Physical atlas slots survive input reordering and circuit toggles.
        std::vector<unsigned> faceSlots, residentIds;
        LightStats stats{};
        unsigned atlasWidth{}, atlasHeight{};
        void Build(std::span<const Scene::Light> lights, const LightView& view, unsigned shadowBudget,
                   bool bruteForce);
    };
}
