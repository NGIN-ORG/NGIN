#pragma once

#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <array>
#include <memory>
#include <stdexcept>

namespace NGIN::Renderer::Canvas
{
    namespace G = Graphics;
    namespace R = NGIN::Renderer;
    namespace RG = RenderGraph;

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Image
    {
        unsigned width{}, height{};
        Containers::Vector<UInt32> pixels;
        void Save(const char* path) const;
    };

    struct Mark
    {
        int x, y, w, h;
        unsigned tint;
    };

    struct Light
    {
        float x, y, inverseRange, intensity;
    };

    // Camera and lights in logical map pixels, origin at the top left.
    // Zoomed views may place the entire canvas behind a clipped viewport.
    struct Scene
    {
        int x{}, y{}, width{}, height{};
        float seconds{};
        bool grid{}, unshadowed{}, flatNormals{};
        std::array<Light, 4> lights{};
        std::span<const Mark> marks;
        std::span<const R::Instance> sprites;
        float centerX{}, centerY{}, scale{}; // Zero scale fits and centers the camera.
    };

    class Layers
    {
    public:
        static constexpr unsigned Planes = 7, MarkCount = 24576;
        Layers(G::Device& device, G::Format format, const Assets::PackView& pack,
               std::span<const Assets::AssetId> meshes, unsigned width, unsigned height, std::span<const UInt32> art);
        Layers(const Layers&) = delete;
        auto operator=(const Layers&) -> Layers& = delete;
        ~Layers();
        void Drain();
        void Paint(std::span<const UInt32> art);
        void Load(const Assets::PackView& pack, std::span<const Assets::AssetId> meshes);
        void Present(const G::AcquiredImage& image, const Scene& scene);
        // Keep the host attachment in ColorAttachment access and preserve pixels outside view.
        void Draw(R::Target target, G::Rect view, const Scene& scene);
        auto Capture(const Scene& scene, unsigned width, unsigned height) -> Image;

    private:
        struct Resources
        {
            G::Device& device;
            Containers::Vector<G::ResourceHandle> handles;
            ~Resources();
            template<class T>
            auto Own(G::Result<T> result) -> T
            {
                const auto handle = Require(std::move(result));
                handles.PushBack(handle);
                return handle;
            }
        };
        struct Frame
        {
            G::Buffer upload, view, marks;
            G::QueuePoint ready;
        };
        G::Device& m_device;
        G::Format m_format;
        Resources m_resources;
        unsigned m_width, m_height;
        G::Texture m_art{};
        G::Buffer m_indices{};
        G::Pipeline m_back{}, m_light{}, m_ink{};
        std::unique_ptr<R::Pipeline> m_actors;
        std::array<Frame, 3> m_frames{};
        unsigned m_index{};
        void Upload(G::CommandRecorder& cmd, G::Access before, std::span<const UInt32> art);
        auto Record(RG::Graph& graph, R::Target target, G::Rect viewport, const Scene& scene) -> Frame&;
    };
}
