#pragma once

#include "Ink.hpp"
#include "Paint.hpp"
#include <NGIN/Renderer/TwoD.hpp>

#include <stdexcept>

namespace Moss
{
    namespace G = Graphics;
    namespace R = Renderer;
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

    class Drawing
    {
    public:
        Drawing(G::Device& device, G::Format format, const Assets::PackView& pack, const Level& level);
        Drawing(const Drawing&) = delete;
        auto operator=(const Drawing&) -> Drawing& = delete;
        ~Drawing();
        void Drain();
        void Paint(const Level& level);
        void Load(const Assets::PackView& pack);
        void Present(const G::AcquiredImage& image, const Game& game, const Screen& screen);
        auto Capture(const Game& game, const Screen& screen, unsigned width, unsigned height) -> Image;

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
        // Each ferry emits eight rectangles. Include partially visible
        // platforms at both edges in addition to the HUD and effect budget.
        static constexpr unsigned MarkCount = 4096 + 8 * Rows * (Camera{}.width / Tile + 4);
        G::Device& m_device;
        G::Format m_format;
        Resources m_resources;
        Level m_level;
        Scenery m_scenery;
        G::Texture m_art{};
        G::Buffer m_indices{};
        G::Pipeline m_back{}, m_light{}, m_ink{};
        std::unique_ptr<R::Pipeline> m_actors;
        std::array<Frame, 3> m_frames{};
        unsigned m_index{};
        Ink m_hud;
        Containers::Vector<R::Instance> m_items;
        void Upload(G::CommandRecorder& cmd, G::Access before);
        auto Record(RG::Graph& graph, R::Target target, const Game& game, const Screen& screen) -> Frame&;
    };
}
