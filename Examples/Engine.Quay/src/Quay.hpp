#pragma once
#include <NGIN/Math/Vector.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Renderer/Display.hpp>
#include <array>
#include <memory>
#include <vector>

namespace Quay
{
    namespace G = NGIN::Graphics;
    using V = NGIN::Math::Vector3F;
    using Row = std::array<float, 4>;
    struct Vertex
    {
        Row positionMotion, normalMaterial, color;
    };
    struct Model
    {
        std::vector<Vertex> vertices;
        std::vector<unsigned> indices;
        unsigned opaque{}, surfaces{};
    };
    [[nodiscard]] auto Build() -> Model;

    struct Pose
    {
        V eye;
        float yaw{}, pitch{}, time{}, opening{}, exposure{1}, wetness{1}, bounce{1};
        NGIN::Renderer::DisplaySettings display{};
    };

    class Renderer
    {
      public:
        Renderer(G::Device& device, unsigned reflectionDivisor);
        ~Renderer();
        void SetDisplayDirectory(const std::filesystem::path& path);
        void Drain();
        void Draw(const Pose& pose, const G::AcquiredImage& output);
        [[nodiscard]] auto Capture(const Pose& pose, unsigned width, unsigned height) -> std::vector<unsigned char>;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Quay
