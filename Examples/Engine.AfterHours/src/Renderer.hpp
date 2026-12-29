#pragma once

#include <NGIN/Renderer/Display.hpp>
#include <NGIN/Renderer/Lighting.hpp>

namespace AfterHours
{
    namespace G = NGIN::Graphics;
    using Vec = std::array<float, 3>;
    enum class Antialias
    {
        Off,
        Spatial,
        Quality,
        Supersample
    };
    struct Settings
    {
        bool compute{}, lab{}, neutralBall{};
        bool smoothProbes{true};
        unsigned reflectionSize{128};
    };
    struct Frame
    {
        Vec eye{}, forward{0, 0, -1};
        float tanHalfFov{.55f}, time{}, shutter{};
        std::span<const NGIN::Scene::Light> lights;
        NGIN::Renderer::DisplaySettings display{};
        unsigned shadows{8}, bounceLights{512}, rays{64}, bounces{2};
        Antialias aa{Antialias::Spatial};
        unsigned shadowResolution{1024};
        bool softShadows{true};
        float ballX{-.52f};
        bool brute{}, reflections{true}, fog{true}, glass{true};
    };
    struct Stats
    {
        NGIN::Renderer::LightStats local;
        unsigned triangles{}, draws{}, bounced{}, rays{}, peakBounce{}, clippedCells{};
        std::uint64_t textureBytes{};
        bool rebuilt{};
    };
    class Renderer
    {
      public:
        Renderer(G::Device& gpu, G::Format format, const std::filesystem::path& directory, Settings settings = {});
        ~Renderer();
        auto Draw(const Frame& frame, G::Texture target, unsigned width, unsigned height, G::Rect viewport,
                  G::Access before = G::Access::ColorAttachment, G::Buffer readback = {}, unsigned pitch = 0,
                  bool present = false, G::Buffer linear = {}) -> Stats;
        void Drain();

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace AfterHours
