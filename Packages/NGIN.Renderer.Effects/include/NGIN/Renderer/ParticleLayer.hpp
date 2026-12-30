#pragma once
#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Renderer::Particles
{
    using Vector = std::array<float, 4>;
    // World xyz and diameter. End is the previous position for a streak or a ribbon segment.
    enum class Shape : unsigned
    {
        Sprite,
        Streak,
        Mesh,
        Ribbon,
        Volume
    };
    struct Sample
    {
        Vector positionSize, endAge, colorOpacity;
        float shape, variation, light, bend;
    };
    struct View
    {
        Vector eyeTime, forwardTan, rightAspect, upOrtho; // Orthographic half-height, or zero for perspective.
        Vector pane{}; // World z, half width (zero disables), minimum y, maximum y.
        Vector sun{.5f, .8f, .3f, 1.f};
        Vector depth{}; // x=0 for linear distance. Otherwise distance = x / (sample + y).
        Vector size{};  // Pixel width and height of the full-resolution depth input, downsample factor, debug mode.
    };
    struct Stream
    {
        Graphics::Buffer particles{}, arguments{}, count{}; // VertexRead and two IndirectRead buffers.
    };
    class Layer
    {
      public:
        explicit Layer(Graphics::Device &);
        ~Layer();
        // Writes an RGBA16F color attachment, sampling linear forward distance in metres.
        // Caller transitions the attachments. All work is recorded in graphics queue submission order.
        void Draw(Graphics::CommandRecorder &, const View &, Graphics::Texture color, Graphics::Texture depth,
                  std::span<const Sample>, Stream additive = {}, bool preserve = true);

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace NGIN::Renderer::Particles
