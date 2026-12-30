#pragma once
#include <NGIN/Renderer/IndirectProviders.hpp>

#include <NGIN/Renderer/Display.hpp>
#include <NGIN/Renderer/Lighting.hpp>
#include <NGIN/Renderer/ViewPipeline.hpp>

namespace NGIN::Renderer::Interior
{
    inline constexpr auto Providers = SelectIndirectProviders({.atlas = true, .probes = true});

    namespace G = NGIN::Graphics;
    using Vec = std::array<float, 3>;
    using NGIN::Renderer::Antialias;
    struct Geometry;
    struct Settings
    {
        bool compute{}, lab{}, neutralBall{};
        bool smoothProbes{true};
        unsigned reflectionSize{128};
        NGIN::Renderer::IndirectMode indirect{NGIN::Renderer::IndirectMode::IrradianceProbes};
        bool reflections{true};
        bool switchable{}; // Prepare both diffuse providers for live comparisons.
        float patchSize{}; // Metres. Zero selects the scene's default.
        auto NeedsRays() const -> bool
        {
            return NGIN::Renderer::ViewPipeline{.indirect = indirect, .traceReflections = reflections}.NeedsRays();
        }
    };
    // Optional player-owned HDR pass. Camera axes are shared with opaque shading.
    // The target preserves its linear contents and depth is sampled reversed Z.
    struct HdrLayer
    {
        virtual ~HdrLayer() = default;
        virtual void Draw(G::CommandRecorder& cmd, G::Texture color, G::Texture depth, unsigned w, unsigned h,
                          std::array<float, 4> eyeTime, std::array<float, 4> forwardTan,
                          std::array<float, 4> rightAspect, std::array<float, 4> up) = 0;
    };

    struct Frame
    {
        Vec eye{}, forward{0, 0, -1};
        float tanHalfFov{.55f}, time{}, shutter{};
        std::span<const NGIN::Scene::Light> lights;
        NGIN::Renderer::DisplaySettings display{};
        unsigned shadows{NGIN::Scene::MaxLights}, bounceLights{512}, rays{64}, bounces{2};
        Antialias aa{Antialias::Spatial};
        unsigned shadowResolution{1024};
        bool softShadows{true};
        ShadowPolicy shadowPolicy{ShadowPolicy::Coverage};
        // Number of independent angular batches per unchanged lighting state. One freezes the first solve.
        unsigned surfaceBatches{8}, surfaceSlices{8};
        float surfaceLimit{8}; // Per-channel radiance cap before accumulation.
        bool sampleBounceLight{}; // Experimental weighted visibility sampling at diffuse ray hits.
        Vec motion{}; // Displacement of the independently translated triangle group.
        bool brute{}, reflections{true}, fog{true}, glass{true}, gtao{true};
        HdrLayer* layer{}; // Borrowed for this draw only.
    };
    struct Stats
    {
        NGIN::Renderer::LightStats local;
        unsigned triangles{}, draws{}, bounced{}, rays{}, peakBounce{}, clippedCells{};
        std::uint64_t textureBytes{};
        Vec motion{};
        bool rebuilt{};
        unsigned patches{}, accumulatedBatches{};
        bool refined{};
    };
    class Renderer
    {
      public:
        Renderer(G::Device& gpu, G::Format format, const std::filesystem::path& directory, Settings settings, Geometry&& geometry);
        ~Renderer();
        auto Draw(const Frame& frame, G::Texture target, unsigned width, unsigned height, G::Rect viewport,
                  G::Access before = G::Access::ColorAttachment, G::Buffer readback = {}, unsigned pitch = 0,
                  bool present = false, G::Buffer linear = {}) -> Stats;
        void SelectIndirect(NGIN::Renderer::IndirectMode mode);
        void Drain();

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace NGIN::Renderer::Interior
