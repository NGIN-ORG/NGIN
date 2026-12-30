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

    namespace Canvas = R::Canvas;
    using Canvas::Image;
    using Canvas::Require;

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

        void Preview(R::Target target, G::Rect viewport, const Game& game, const Screen& screen,
                     float centerX = 0, float centerY = 0, float scale = 0);
    private:
        Level m_level;
        Scenery m_scenery;
        Canvas::Layers m_canvas;
        Ink m_hud;
        Containers::Vector<R::Instance> m_items;
        auto Scene(const Game& game, const Screen& screen) -> Canvas::Scene;
    };
}
