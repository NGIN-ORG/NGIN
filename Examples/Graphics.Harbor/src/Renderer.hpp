#pragma once

#include "Camera.hpp"
#include <NGIN/Graphics/Graphics.hpp>
#include <stdexcept>

namespace Harbor
{
    namespace G = NGIN::Graphics;

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message + " (" + std::to_string(result.error().nativeCode) + ")");
        return std::move(result).value();
    }

    struct Frame
    {
        Shot camera;
        float seconds;
        bool shadows;
        std::array<G::Texture, MapCount> materials;
    };

    struct Image
    {
        std::uint32_t width, height, visibleGroups;
        std::vector<std::uint8_t> rgba;
    };

    class Renderer
    {
    public:
        Renderer(G::Device&, Scene, std::uint32_t shadowSize);
        ~Renderer();
        void Present(const Frame&, const G::AcquiredImage&);
        auto Capture(const Frame&, std::uint32_t width, std::uint32_t height) -> Image;
        void Drain();

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
