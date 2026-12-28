#pragma once
#include "Radiance.hpp"

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/World/World.hpp>

#include <array>
#include <filesystem>
#include <memory>
#include <vector>

namespace Meadow
{
    struct Geometry;
    struct StreamStats;
    struct StreamSettings;

    enum class ShadowMode
    {
        Live,
        Cached,
        Proxy
    };

    struct Weather
    {
        float azimuth{119.f}, elevation{46.f}, intensity{1.f};
        float cloud{.48f}, fog{1.f}, wetness{}, exposure{1.f}, wind{1.f};
        unsigned quality{1};
        ShadowMode shadows{ShadowMode::Cached};
        bool ravine{}, reflections{true};
        bool cullRegions{true};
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
    };

    struct Image
    {
        unsigned width, height;
        std::vector<unsigned char> rgba;
    };

    class Renderer
    {
      public:
        explicit Renderer(NGIN::Graphics::Device&, unsigned shadowSize = 2048, bool supersample = false);
        ~Renderer();
        void Load(const Geometry&);
        void OpenWorld(const std::filesystem::path& kit, const StreamSettings& settings,
                       const Geometry* extra = nullptr);
        void SetLighting(const Lighting&);
        void ReplaceArchitecture(const Geometry&);
        [[nodiscard]] auto Streaming() const -> StreamStats;
        void Present(const Frame&, const NGIN::Graphics::AcquiredImage&);
        void Preview(const Frame&, const NGIN::Graphics::AcquiredImage&, NGIN::Graphics::Rect region);
        [[nodiscard]] auto Capture(const Frame&, unsigned width, unsigned height) -> Image;
        void Drain();
        [[nodiscard]] auto ShadowUpdates() const -> std::array<unsigned, 2>;
        [[nodiscard]] auto TriangleCount() const -> std::uint64_t;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Meadow
