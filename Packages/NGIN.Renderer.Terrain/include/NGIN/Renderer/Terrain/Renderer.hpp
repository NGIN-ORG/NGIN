#pragma once
#include "Radiance.hpp"

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/World/World.hpp>

#include <array>
#include <filesystem>
#include <memory>
#include <span>
#include <NGIN/Renderer/Display.hpp>
#include <NGIN/Renderer/Lighting.hpp>
#include <NGIN/Renderer/IndirectProviders.hpp>
#include <NGIN/Renderer/ViewPipeline.hpp>
#include <string_view>
#include <vector>

namespace NGIN::Renderer::Terrain
{
    constexpr auto Providers(bool architecture, bool streamed) -> IndirectProviders
    {
        return SelectIndirectProviders({.receivers = true, .architecture = architecture,
                                        .boundedVolume = !streamed, .probes = true});
    }

    struct Geometry;
    struct Model;
    struct StreamStats;
    struct StreamConfig;
    class TileProvider;

    enum class ShadowMode
    {
        Live,
        Cached,
        Proxy
    };

    enum class SunMap
    {
        Auto,
        // Numeric values are shared with SunVisibility.hlsli.
        Classic = 1,
        Split = 2,
        Detail = 3,
        Soft = 4
    };

    enum class SpatialFilter
    {
        Native,
        Edge,
        Morphological,
        Shared = 3
    };

    struct Weather
    {
        float azimuth{119.f}, elevation{46.f}, intensity{1.f};
        float cloud{.48f}, fog{1.f}, wetness{}, exposure{1.f}, wind{1.f};
        unsigned quality{1};
        ShadowMode shadows{ShadowMode::Cached};
        bool ravine{}, reflections{true};
        bool cullRegions{true};
        SunMap sunMap{SunMap::Auto};
        SpatialFilter spatial{SpatialFilter::Edge};
        bool traceContact{};
        enum class Contact { Off, GTAO, Filtered, Visibility, SSILVB } contact{};
        using SurfaceFilter = Scene::SurfaceFilter;
        SurfaceFilter surfaceFilter{};
        NGIN::Renderer::DisplaySettings display{};
        NGIN::Renderer::LocalMode localMode{NGIN::Renderer::LocalMode::Traced};
        unsigned localShadowSize{1024}, localShadowBudget{NGIN::Scene::MaxLights};
        bool softLocalShadows{true};
        ShadowPolicy shadowPolicy{ShadowPolicy::Coverage};
        // An empty span uses the built-in fixtures. Nonempty spans replace them.
        std::span<const NGIN::Scene::Light> localLights{};
    };

    struct Frame
    {
        std::array<float, 3> eye, forward;
        float tanHalfFov, seconds;
        unsigned debug;
        const NGIN::World::Snapshot& snapshot;
        const NGIN::Assets::PackView* pack{};
        Weather weather{};
        bool settle{};
        std::array<float, 3> secondEye{};
        bool secondView{};
        double elapsed{}; // Unscaled scene clock in seconds, independent of vegetation wind.
    };

    // Optional player-owned HDR pass. The color attachment is writable and depth is sampled read-only.
    struct SceneLayer
    {
        struct View
        {
            const Frame& frame;
            std::array<float, 4> eye, forward, right, up, sun;
            unsigned width, height;
            float nearPlane;
        };

        virtual ~SceneLayer() = default;
        virtual void Draw(NGIN::Graphics::CommandRecorder&, NGIN::Graphics::Texture color,
                          NGIN::Graphics::Texture depth, const View&) = 0;
    };

    struct Image
    {
        unsigned width, height;
        std::vector<unsigned char> rgba;
    };

    struct PassTiming
    {
        std::string_view label;
        NGIN::Graphics::QueuePoint point;
    };

    class Renderer
    {
      public:
        explicit Renderer(NGIN::Graphics::Device&, unsigned shadowSize = 2048, bool supersample = false);
        ~Renderer();
        void SetDisplayDirectory(const std::filesystem::path& directory);
        void Load(const Geometry&);
        void OpenWorld(const std::filesystem::path& kit, StreamConfig settings,
                       std::unique_ptr<TileProvider> stream, const Model& crown, const Model& blades,
                       const Geometry& geometry);
        void SetLighting(const Lighting&);
        void SetSceneLayer(SceneLayer* layer);
        void SetAntialias(NGIN::Renderer::Antialias);
        [[nodiscard]] auto LocalLighting() const -> NGIN::Renderer::LightStats;
        void SetLandscape(const NGIN::Scene::Landscape&);
        [[nodiscard]] auto PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                                    std::array<double, 3>& position) const -> std::uint64_t;
        void ReplaceArchitecture(const Geometry&);
        [[nodiscard]] auto Streaming() const -> StreamStats;
        // The host enables and drains device timestamps. Points refer to the
        // last render and remain valid until the next render on this instance.
        void Profile(bool enabled);
        [[nodiscard]] auto Timings() const -> std::span<const PassTiming>;
        [[nodiscard]] auto GeometryDraws() const -> std::uint64_t;
        void Present(const Frame&, const NGIN::Graphics::AcquiredImage&);
        void Preview(const Frame&, const NGIN::Graphics::AcquiredImage&, NGIN::Graphics::Rect region);
        [[nodiscard]] auto Capture(const Frame&, unsigned width, unsigned height,
                                   const std::filesystem::path& hdr = {}) -> Image;
        void Drain();
        [[nodiscard]] auto DetailDraws() const -> std::uint64_t;
        [[nodiscard]] auto ShadowUpdates() const -> std::array<unsigned, 2>;
        [[nodiscard]] auto TriangleCount() const -> std::uint64_t;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace NGIN::Renderer::Terrain
