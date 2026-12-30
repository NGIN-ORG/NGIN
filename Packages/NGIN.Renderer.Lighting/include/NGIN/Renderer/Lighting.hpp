#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Scene/Light.hpp>
#include <NGIN/Renderer/ViewPipeline.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace NGIN::Renderer
{
    struct LightView
    {
        std::array<float, 3> eye{}, forward{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
        float tanHalfFov{1}, aspect{1};
        // All quality levels share a 96 MiB ceiling. Dense views shrink
        // face resolution, independently of the shadowed-light budget.
        unsigned shadowResolution{512};
        bool contactHardening{};
        ShadowPolicy shadowPolicy{ShadowPolicy::Coverage};
    };

    struct LightStats
    {
        unsigned lights{}, shadowed{}, faces{}, redrawn{}, unshadowed{};
        unsigned peak{}, memberships{}, occupied{}, bytes{};
        unsigned maskBytes{}, atlasBytes{}, draws{}, shadowResolution{}, casterTests{};
        std::uint64_t triangles{};
    };

    struct LightBindings
    {
        Graphics::Texture lights, atlas;
        LightStats stats;
        static constexpr std::array layout{
            Graphics::BindingLayout{9, Graphics::BindingType::SampledTexture},
            Graphics::BindingLayout{10, Graphics::BindingType::SampledTexture}};
    };

    // Each camera owns one view and atlas. Record and submit in order on
    // Graphics. The caller waits for the selected slot [0,2] before reuse.
    class Lighting
    {
      public:
        explicit Lighting(Graphics::Device& device);
        ~Lighting();

        // Opaque triangles in order: fixed, vertical shutter, translated group.
        // The last two ranges are optional. Both boundaries are vertex indices.
        void SetGeometry(std::span<const std::array<float, 3>> worldTriangles, unsigned firstShutterVertex = ~0u,
                         unsigned firstTranslatedVertex = ~0u);
        [[nodiscard]] auto Prepare(Graphics::CommandRecorder& cmd, std::span<const Scene::Light> lights,
                                   const LightView& view, unsigned slot, unsigned shadowBudget = Scene::MaxLights,
                                   float shutterYOffset = 0, bool bruteForce = false,
                                   std::array<float, 3> translation = {}) -> LightBindings;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
