#pragma once
#include <NGIN/Renderer/ParticleLayer.hpp>

namespace NGIN::Renderer::Particles
{
    // One immutable, already admitted birth. Tick values are integral at 60 Hz.
    struct Birth
    {
        Vector originTick, velocityLife, colorSize;
        float gravity, gain, peak, variation;
    };
    struct Audit
    {
        std::vector<Sample> samples;
        unsigned active{}, clipped{};
    };
    // Compacts visible-in-time births by stable index. Independent of camera visibility.
    class Ballistics
    {
      public:
        Ballistics(Graphics::Device &, std::span<const Birth>, unsigned limit);
        ~Ballistics();
        // Submit once per tick, then draw from the returned buffers in graphics queue order.
        [[nodiscard]] auto Evaluate(unsigned tick) -> Stream;
        // Synchronous diagnostic only. Never required for drawing.
        [[nodiscard]] auto Inspect() -> Audit;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace NGIN::Renderer::Particles
