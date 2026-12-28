#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/World/World.hpp>

#include <array>
#include <memory>
#include <vector>

namespace Meadow
{
    struct Geometry;

    struct Frame
    {
        std::array<float, 3> eye, forward;
        float tanHalfFov, seconds;
        unsigned debug;
        const NGIN::World::Snapshot& snapshot;
        const NGIN::Assets::PackView* pack{};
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
        void Present(const Frame&, const NGIN::Graphics::AcquiredImage&);
        void Preview(const Frame&, const NGIN::Graphics::AcquiredImage&, NGIN::Graphics::Rect region);
        [[nodiscard]] auto Capture(const Frame&, unsigned width, unsigned height) -> Image;
        void Drain();

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Meadow
