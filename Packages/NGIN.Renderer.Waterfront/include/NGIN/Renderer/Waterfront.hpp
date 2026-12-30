#pragma once
#include <NGIN/Math/Vector.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Renderer/Display.hpp>
#include <array>
#include <memory>
#include <vector>

namespace NGIN::Renderer::Waterfront
{
    namespace G = NGIN::Graphics;
    using V = NGIN::Math::Vector3F;
    using Row = std::array<float, 4>;
    enum Surface : unsigned
    {
        Matte,
        Upright,
        Boards,
        Metal,
        Plaster,
        Stone,
        Deck,
        Paint,
        Glow,
        Cord,
        Ridge,
        Roof,
        Jetty,
        Sea,
        Glass,
        Strut,
        Cabin,
        Curtain
    };
    struct Vertex
    {
        Row positionMotion, normalMaterial, color;
    };
    struct Model
    {
        std::vector<Vertex> vertices;
        std::vector<unsigned> indices;
        // Triangle list split into opaque, reflective, then glass runs.
        unsigned opaque{}, surfaces{};
    };

    struct Fixture
    {
        Row positionRadius, radianceRange;
    };

    struct Pose
    {
        V eye;
        float yaw{}, pitch{}, time{}, opening{}, exposure{1}, wetness{1}, bounce{1};
        NGIN::Renderer::DisplaySettings display{};
        float tanHalfFov{.548f};
        Fixture pendant{}, left{}, right{};
        bool pendantShadow{true};
        float pavingLevel{}, waterLevel{-.82f};
        // Optional analytic workshop lighting preset. XYZ is the approximate
        // bench bounce location, W its strength. Leave off for open coastlines.
        bool workshop{};
        Row workshopBench{};
    };

    class Renderer
    {
      public:
        Renderer(G::Device& device, const Model& model, unsigned reflectionDivisor = 2);
        ~Renderer();
        void SetDisplayDirectory(const std::filesystem::path& path);
        void Drain();
        void Draw(const Pose& pose, const G::AcquiredImage& output);
        // Preserves the area outside the view. ColorAttachment on entry and exit.
        void DrawView(const Pose& pose, G::Texture target, G::Format format, G::Rect viewport);
        [[nodiscard]] auto Capture(const Pose& pose, unsigned width, unsigned height) -> std::vector<unsigned char>;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace NGIN::Renderer::Waterfront
